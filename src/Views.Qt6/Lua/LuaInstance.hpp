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

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common/StrUtils.hpp>
#include <Core/Types.hpp>

#include <EmuDisplay.hpp>

#include "LuaHandlerList.hpp"

class LuaWindow;

/**
 * @brief Events that `LuaInstance` handles.
 */
enum class LuaEvent : uint8_t
{
    UpdateScreen = 0,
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

    //
    NumKeys,
};

/**
 * @brief Encapsulates a running Lua state.
 */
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

    lua_State *state() const { return m_lua ? m_lua->lua_state() : nullptr; }

    /** @brief The message handler that handlers and callbacks pass errors through. */
    const sol::reference &messageHandler() const { return m_messageHandler; }

    /** @brief The display that `emu.main_window()` wraps; takes effect from the next start. */
    void setMainDisplay(EmuDisplay *display);

    /** @brief This script's handle to the main window, or null if the script is not running. */
    LuaWindow *mainWindow();

    /** @brief The window whose handlers are running, else the main window; null if the script is not running. */
    LuaWindow *activeWindow();
    /** @brief Sets the window whose handlers are running, or null for none; returns the previous one, for restoring. */
    LuaWindow *setActiveWindow(LuaWindow *window) { return std::exchange(m_activeWindow, window); }

    EmuDisplay *mainDisplay() const { return m_mainDisplay; }

    /** @brief Whether stop() is running; scripts can't create windows then. */
    bool isStopping() const { return m_stopping; }

    /** @brief Stops the script once the current Lua call returns, without reporting the error that unwinds it. */
    void requestStop();

    /** @brief The script-owned window with this id, including closed ones, or null. */
    LuaWindow *findWindow(std::string_view id) const;
    /** @brief Takes ownership of a script-owned window until the script stops. */
    LuaWindow *addWindow(std::unique_ptr<LuaWindow> window);

    /**
     * @brief Paints the main window and this script's windows that are due.
     * @param now The current time, checked against each window's target frame rate.
     * @param force Paints every window, ignoring target frame rates.
     */
    void paintWindows(std::chrono::steady_clock::time_point now, bool force);

    /** @brief Input polls since this instance started (emu.inputcount). */
    quint64 inputCount() const;

    Q_INVOKABLE bool start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void clearLogs();
    Q_INVOKABLE void appendLog(QStringView text);

    std::string queryHint(std::string_view key) const;
    void setHint(std::string_view key, std::string_view value);

    void addHandler(LuaEvent key, const sol::main_reference &func);
    /** @brief Returns false if `func` was not registered for `key`. */
    bool removeHandler(LuaEvent key, const sol::main_reference &func);

    template <LuaEvent Key, class... Args> void dispatchEvent(Args &&...args);

    /** @brief Logs an error raised by a handler or callback. */
    void logScriptError(const sol::error &err);

    /** @brief Holds a one-shot callback until it is invoked or the script stops; returns its id. */
    uint64_t addPendingCallback(const sol::main_reference &func);
    /** @brief Calls a pending callback with the top `nargs` values on the Lua stack, then pops them. */
    void invokePendingCallback(uint64_t id, int nargs);

  signals:
    void nameChanged();
    void pathChanged();
    void runningChanged();
    void trustedChanged();
    void logsChanged();
    void lastErrorChanged();
    void logAdded(QStringView text);
    void errorOccurred(QStringView error);
    /** @brief The number of handlers registered for `key` changed by `delta`. */
    void handlerCountChanged(LuaEvent key, int delta);
    void started();
    void stopped();

  private:
    /**
     * @brief Invokes the handlers for an event, using the top `nargs` arguments on the Lua stack as parameters.
     * @param key the event
     * @param nargs the number of arguments
     */
    void invokeHandlers(LuaEvent key, int nargs = 0);

    // m_lua must be declared before anything holding Lua references, so that they are destroyed before the state.
    std::optional<sol::state> m_lua;
    // Saved before any script runs, as scripts can overwrite sol's default handler.
    sol::reference m_messageHandler;
    LuaHandlerMap<LuaEvent> m_handlers;
    std::unordered_map<uint64_t, sol::main_protected_function> m_pendingCallbacks;
    // not reset on restart, so a job from an earlier run finds no callback
    uint64_t m_nextPendingId{};
    // Outlives the Lua state while it closes, so that finalizers using the window see it closed rather than freed.
    std::unique_ptr<LuaWindow> m_mainWindow;
    // Closed windows stay here until the script stops, keeping their ids taken, as on Windows.
    std::vector<std::unique_ptr<LuaWindow>> m_windows;
    // Set while a window's handlers run, as painter.get_target_fps() and set_target_fps() apply to that window.
    LuaWindow *m_activeWindow{};
    QPointer<EmuDisplay> m_mainDisplay;

    QString m_path;
    QString m_name;
    bool m_running{false};
    bool m_stopping{false};
    bool m_stopRequested{false};
    bool m_trusted{false};
    // EmuContext::inputPollCount() when this instance started
    quint64 m_inputCountBase{0};
    QString m_logs;
    QString m_lastError;

    StrUtils::unordered_string_map<std::string> m_hints;
};

template <LuaEvent Key, class... Args> void LuaInstance::dispatchEvent(Args &&...args)
{
    if (!m_lua || !m_running) return;

    // invoke arguments
    sol::stack::multi_push(*m_lua, std::forward<Args>(args)...);
    invokeHandlers(Key, sizeof...(args));
}
