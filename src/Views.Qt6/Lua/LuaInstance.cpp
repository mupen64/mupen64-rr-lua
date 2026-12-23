/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstance.hpp"

#include <utility>

#include <QFile>
#include <QFileInfo>

LuaInstance::LuaInstance(QObject *parent) : QObject(parent)
{
}

LuaInstance::LuaInstance(const QString &path, QObject *parent) : QObject(parent), m_path(path)
{
    m_name = QFileInfo(path).fileName();
}

LuaInstance::~LuaInstance()
{
    stop();
}

QString LuaInstance::name() const
{
    if (!m_name.isEmpty()) return m_name;
    if (!m_path.isEmpty()) return QFileInfo(m_path).fileName();
    //% "Untitled Script"
    return qtTrId("lua.no-script-title");
}

void LuaInstance::setPath(QStringView path)
{
    if (m_path == path) return;
    m_path = path.toString();
    m_name = QFileInfo(m_path).fileName();
    pathChanged();
    nameChanged();
}

void LuaInstance::setTrusted(bool trusted)
{
    if (m_trusted == trusted) return;
    m_trusted = trusted;
    trustedChanged();
}

void LuaInstance::setLastError(const QString &err)
{
    if (m_lastError == err) return;
    m_lastError = err;
    lastErrorChanged();
}

void LuaInstance::clearLogs()
{
    m_logs.clear();
    logsChanged();
}

void LuaInstance::appendLog(QStringView text)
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

void LuaInstance::setMainDisplay(EmuDisplay *display)
{
    m_mainDisplay = display;
}

bool LuaInstance::start()
{
    if (m_realm) return false;

    // remove any previously set error (it isn't applicable)
    setLastError(QString());

    if (m_path.isEmpty())
    {
        //% "Script path is empty"
        QString err = qtTrId("lua.error.empty-script-path");
        appendLog(err + "\n");
        setLastError(err);
        return false;
    }

    if (!QFile::exists(m_path))
    {
        //% "Script file does not exist: %1"
        QString err = qtTrId("lua.error.script-does-not-exist").arg(m_path);
        appendLog(err + "\n");
        setLastError(err);
        return false;
    }

    m_realm = new LuaRealm(m_mainDisplay);
    connect(m_realm, &LuaRealm::printed, this, &LuaInstance::appendLog);
    connect(m_realm, &LuaRealm::handlerCountChanged, this, &LuaInstance::handlerCountChanged);
    connect(m_realm, &LuaRealm::stopped, this, &LuaInstance::onRealmStopped);

    if (const auto result = m_realm->start(m_path, m_trusted); !result)
    {
        // log the error
        const QString &error = result.error();
        appendLog(QString("[Error] %1\n").arg(error));
        setLastError(error);

        // stop the engine completely
        errorOccurred(error);
        stop();
        return false;
    }

    // mark the script as running
    m_running = true;
    runningChanged();
    started();
    //% "Script started: %1"
    appendLog(qtTrId("lua.info.script-started").arg(name()) + u'\n');
    return true;
}

void LuaInstance::stop()
{
    if (m_realm) m_realm->stop();
}

void LuaInstance::onRealmStopped()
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

void LuaInstance::restart()
{
    stop();
    start();
}
