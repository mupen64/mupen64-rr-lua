/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaScript.hpp"

#include <memory>
#include <optional>
#include <utility>

#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QTextBlock>
#include <QTextCursor>

#include "LuaHotkey.hpp"

LuaScript::LuaScript(QObject *parent) : QObject(parent)
{
    m_logDocument->setUndoRedoEnabled(false);
}

LuaScript::LuaScript(const QString &path, QObject *parent) : LuaScript(parent)
{
    m_path = path;
    m_name = QFileInfo(path).fileName();
}

LuaScript::~LuaScript()
{
    stop();
}

QString LuaScript::name() const
{
    if (!m_name.isEmpty()) return m_name;
    if (!m_path.isEmpty()) return QFileInfo(m_path).fileName();
    //% "Untitled Script"
    return qtTrId("lua.no-script-title");
}

void LuaScript::setPath(QStringView path)
{
    if (m_path == path) return;
    m_path = path.toString();
    m_name = QFileInfo(m_path).fileName();
    pathChanged();
    nameChanged();
}

void LuaScript::setTrusted(bool trusted)
{
    if (m_trusted == trusted) return;
    m_trusted = trusted;
    trustedChanged();
}

void LuaScript::setLastError(const QString &err)
{
    if (m_lastError == err) return;
    m_lastError = err;
    lastErrorChanged();
}

void LuaScript::clearLogs()
{
    m_logDocument->clear();
}

void LuaScript::appendLog(QStringView text)
{
    QTextCursor cursor(m_logDocument);
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text.toString());
    trimLog();
}

void LuaScript::trimLog()
{
    constexpr int maxLength = 0x10000;
    constexpr int keptLength = maxLength / 2;

    // the document always ends with an extra paragraph separator
    const int length = m_logDocument->characterCount() - 1;
    if (length <= maxLength) return;

    int cut = length - keptLength;
    // drop the line at the cut whole, unless it's so long that little else would be left
    const QTextBlock line = m_logDocument->findBlock(cut);
    if (line.position() < cut && line.length() <= keptLength) cut = line.next().position();

    QTextCursor cursor(m_logDocument);
    cursor.setPosition(cut, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
}

void LuaScript::setMainDisplay(EmuDisplay *display)
{
    m_mainDisplay = display;
}

void LuaScript::setRealmManager(LuaRealmManager *manager)
{
    m_realmManager = manager;
}

void LuaScript::start()
{
    if (m_running || !m_realmManager) return;

    m_restartsWithEmu = false;
    // remove any previously set error (it isn't applicable)
    setLastError(QString());

    if (m_path.isEmpty())
    {
        //% "Script path is empty"
        QString err = qtTrId("lua.error.empty-script-path");
        appendLog(err + "\n");
        setLastError(err);
        return;
    }

    if (!QFile::exists(m_path))
    {
        //% "Script file does not exist: %1"
        QString err = qtTrId("lua.error.script-does-not-exist").arg(m_path);
        appendLog(err + "\n");
        setLastError(err);
        return;
    }

    auto *realm = new LuaRealm(m_mainDisplay);
    const uint64_t run = ++m_run;
    // whether onRealmStartFailed() already reported how the run ended
    auto failed = std::make_shared<bool>(false);

    connect(realm, &LuaRealm::printed, this, &LuaScript::appendLog);
    connect(realm, &LuaRealm::hotkeyPromptRequested, this,
        [this, run](const QString &caption, const std::shared_ptr<LuaHotkeyPromise> &answer) {
            if (run == m_run) onHotkeyPromptRequested(caption, answer);
        });
    connect(realm, &LuaRealm::started, this, [this, run] {
        if (run == m_run) onRealmStarted();
    });
    connect(realm, &LuaRealm::startFailed, this, [this, run, failed](const QString &error) {
        if (run != m_run) return;
        *failed = true;
        onRealmStartFailed(error);
    });
    connect(realm, &LuaRealm::stoppingWithEmu, this, [this, run] {
        if (run == m_run) onRealmStoppingWithEmu();
    });
    connect(realm, &LuaRealm::stopped, this, [this, run, failed] {
        if (run == m_run) onRealmStopped();
        // logged for earlier runs too, after everything they printed while stopping
        //% "Script stopped: %1"
        if (!*failed) appendLog(qtTrId("lua.info.script-stopped").arg(name()) + u'\n');
    });

    m_realm = realm;
    m_running = true;
    runningChanged();

    LuaRealmManager *manager = m_realmManager;
    realm->moveToThread(manager->thread());
    QMetaObject::invokeMethod(
        manager, [manager, realm, path = m_path, trusted = m_trusted] { manager->start(realm, path, trusted); });
}

void LuaScript::stop()
{
    if (!m_running) return;

    LuaRealmManager *manager = m_realmManager;
    LuaRealm *realm = m_realm;
    if (manager && realm) QMetaObject::invokeMethod(manager, [manager, realm] { manager->stop(realm); });
    endRun();
}

void LuaScript::endRun()
{
    ++m_run;
    m_realm = nullptr;
    cancelHotkeyPrompt();
    m_running = false;
    runningChanged();
    stopped();
}

void LuaScript::onRealmStarted()
{
    started();
    //% "Script started: %1"
    appendLog(qtTrId("lua.info.script-started").arg(name()) + u'\n');
}

void LuaScript::onRealmStartFailed(const QString &error)
{
    appendLog(QString("[Error] %1\n").arg(error));
    setLastError(error);
    endRun();
    errorOccurred(error);
}

void LuaScript::onRealmStoppingWithEmu()
{
    m_restartsWithEmu = true;
}

void LuaScript::onRealmStopped()
{
    endRun();
}

void LuaScript::onHotkeyPromptRequested(const QString &caption, const std::shared_ptr<LuaHotkeyPromise> &answer)
{
    // scripts are being stopped for good, so nothing would close the prompt
    if (!m_realmManager)
    {
        answer->set_value(std::nullopt);
        return;
    }
    m_hotkeyAnswer = answer;
    hotkeyPromptRequested(caption);
}

bool LuaScript::answerHotkeyPrompt(const QString &combo)
{
    if (!m_hotkeyAnswer) return true;

    const auto hotkey = LuaInternal::fromCombo(combo);
    if (!hotkey) return false;
    std::exchange(m_hotkeyAnswer, nullptr)->set_value(hotkey);
    return true;
}

void LuaScript::cancelHotkeyPrompt()
{
    if (!m_hotkeyAnswer) return;
    std::exchange(m_hotkeyAnswer, nullptr)->set_value(std::nullopt);
    hotkeyPromptCancelled();
}

void LuaScript::restart()
{
    stop();
    start();
}
