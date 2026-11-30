/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QFileInfo>
#include <QObject>
#include <QPointer>
#include <QString>
#include <qqmlintegration.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Core/Types.hpp>

enum class LuaCallbackKey : uint8_t
{
    UpdateScreen,
    Paint,
    VI,
    Input,
    Stop,
    Interval,
    PlayMovie,
    StopMovie,
    LoadState,
    SaveState,
    Reset,
    SeekCompleted,
    Key,
    Mouse,
    _Count
};

class LuaInstance : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(bool trusted READ isTrusted WRITE setTrusted NOTIFY trustedChanged)
    Q_PROPERTY(QString logs READ logs NOTIFY logsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

  public:
    explicit LuaInstance(QObject *parent = nullptr);
    explicit LuaInstance(const QString &path, QObject *parent = nullptr);
    ~LuaInstance() override;

    QString name() const;
    QString path() const { return m_path; }
    void setPath(QStringView path);

    bool isRunning() const { return m_running; }
    bool isTrusted() const { return m_trusted; }
    void setTrusted(bool trusted);

    QString logs() const { return m_logs; }
    QString lastError() const { return m_lastError; }
    void setLastError(const QString &err);

    static LuaInstance *fromState(lua_State *L);

    lua_State *state() const { return m_l; }

    // Input polls seen by this instance (emu.inputcount).
    quint64 inputCount() const { return m_inputCount; }

    Q_INVOKABLE bool start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void clearLogs();
    Q_INVOKABLE void appendLog(QStringView text);

    std::string queryHint(const std::string &key) const;
    void setHint(const std::string &key, const std::string &value);

    void dispatchUpdateScreen();
    void dispatchPaint();
    void dispatchVI();
    void dispatchInput(int controllerIndex);
    void dispatchInterval();
    void dispatchReset();
    void dispatchSaveState();
    void dispatchLoadState();

    void registerCallback(LuaCallbackKey key, int luaFuncIndex);
    bool unregisterCallback(LuaCallbackKey key, int luaFuncIndex);

  signals:
    void nameChanged();
    void pathChanged();
    void runningChanged();
    void trustedChanged();
    void logsChanged();
    void lastErrorChanged();
    void logAdded(QStringView text);
    void errorOccurred(QStringView error);
    void started();
    void stopped();

  private:
    /**
     * Invokes one of the callbacks, using the top `nargs` arguments on the Lua stack as parameters.
     * @param key the callback key
     * @param nargs the number of arguments
     */
    void invokeCallback(LuaCallbackKey key, int nargs = 0);

    lua_State *m_l{nullptr};
    QString m_path;
    QString m_name;
    bool m_running{false};
    bool m_trusted{false};
    quint64 m_inputCount{0};
    QString m_logs;
    QString m_lastError;

    std::unordered_map<LuaCallbackKey, std::vector<int>> m_callbacks;
    std::unordered_map<std::string, std::string> m_hints;
};
