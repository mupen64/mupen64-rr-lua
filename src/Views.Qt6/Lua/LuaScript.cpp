/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaScript.hpp"

#include <utility>

#include <QFile>
#include <QFileInfo>

LuaScript::LuaScript(QObject *parent) : QObject(parent)
{
}

LuaScript::LuaScript(const QString &path, QObject *parent) : QObject(parent), m_path(path)
{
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
    m_logs.clear();
    logsChanged();
}

void LuaScript::appendLog(QStringView text)
{
    constexpr qsizetype maxLogLength = 0x10000;
    m_logs.append(text);
    if (m_logs.size() > maxLogLength)
    {
        m_logs.remove(0, m_logs.size() - maxLogLength / 2);
    }
    logAdded(text);
    logsChanged();
}

void LuaScript::setMainDisplay(EmuDisplay *display)
{
    m_mainDisplay = display;
}

void LuaScript::setRealmManager(LuaRealmManager * /*manager*/)
{
}

void LuaScript::start()
{
    if (m_realm) return;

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

    m_realm = new LuaRealm(m_mainDisplay);
    connect(m_realm, &LuaRealm::printed, this, &LuaScript::appendLog);
    connect(m_realm, &LuaRealm::handlerCountChanged, this, &LuaScript::handlerCountChanged);
    connect(m_realm, &LuaRealm::stopped, this, &LuaScript::onRealmStopped);

    if (const auto result = m_realm->start(m_path, m_trusted); !result)
    {
        // log the error
        const QString &error = result.error();
        appendLog(QString("[Error] %1\n").arg(error));
        setLastError(error);

        // stop the engine completely
        errorOccurred(error);
        stop();
        return;
    }

    // mark the script as running
    m_running = true;
    runningChanged();
    started();
    //% "Script started: %1"
    appendLog(qtTrId("lua.info.script-started").arg(name()) + u'\n');
}

void LuaScript::stop()
{
    if (m_realm) m_realm->stop();
}

void LuaScript::onRealmStarted()
{
}

void LuaScript::onRealmStartFailed(const QString & /*error*/)
{
}

void LuaScript::onRealmStoppingWithEmu()
{
}

void LuaScript::onRealmStopped()
{
    std::exchange(m_realm, nullptr)->deleteLater();

    if (m_running)
    {
        // mark the script as stopped
        m_running = false;
        runningChanged();
        stopped();
        //% "Script stopped: %1"
        appendLog(qtTrId("lua.info.script-stopped").arg(name()) + u'\n');
    }
}

void LuaScript::restart()
{
    stop();
    start();
}
