/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

#include <chrono>
#include <cstdint>
#include <expected>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common.Views/Hotkey.hpp>
#include <Common/StrUtils.hpp>

#include <EmuDisplay.hpp>

#include "LuaHandlerList.hpp"

class LuaActionRegistry;
class LuaWindow;

/**
 * @brief Events that `LuaRealm` handles.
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

/** @brief Receives the answer to `hotkey.prompt`; nothing if it was cancelled. */
using LuaHotkeyPromise = std::promise<std::optional<Hotkey>>;

/**
 * @brief One run of a script: its Lua state and everything that lives and dies with it.
 * @note Not reusable; each run gets a new realm.
 */
class LuaRealm : public QObject
{
    Q_OBJECT

  public:
    /**
     * @brief Constructs a new `LuaRealm` tied to a specific display.
     * @param mainDisplay The display that `emu.main_window()` wraps; may be null.
     */
    explicit LuaRealm(EmuDisplay *mainDisplay, QObject *parent = nullptr);
    /** @brief Stops the script if it hasn't stopped yet. */
    ~LuaRealm() override;

    /** @brief The realm that owns a Lua state, or null. */
    static LuaRealm *fromState(lua_State *L);

    // Lifecycle
    // ============================================

    /**
     * @brief Sets up the Lua state and runs the script's top level. Call at most once.
     * @param path The script file.
     * @param trusted Whether the script is exempt from the sandbox.
     * @param actions Holds the actions the script adds; must outlive the realm's Lua state.
     * @return The error if the script failed; call stop() after reporting it. Calling `stop()` in Lua isn't an error.
     */
    std::expected<void, QString> start(const QString &path, bool trusted, LuaActionRegistry *actions);

    /** @brief Runs the `atstop` handlers, closes the script's windows, removes its actions and frees the Lua state. */
    void stop();

    /** @brief Stops the script once the current Lua call returns, without reporting the error that unwinds it. */
    void requestStop();

    /** @brief Whether the script's top level has finished and it hasn't been stopped. */
    bool isRunning() const { return m_running; }
    /** @brief Whether stop() is running; scripts can't create windows then. */
    bool isStopping() const { return m_stopping; }

    // Lua state
    // ============================================

    /** @brief The Lua state, or null before start() and after stop(). */
    lua_State *state() const { return m_lua ? m_lua->lua_state() : nullptr; }

    /** @brief The message handler that handlers and callbacks pass errors through. */
    const sol::reference &messageHandler() const { return m_messageHandler; }

    /** @brief Prints text to the script's console. */
    void print(const QString &text);

    /** @brief Prints an error raised by a handler or callback; does nothing once a stop is requested. */
    void logScriptError(const sol::error &err);

    /** @brief The value of a hint, or its default if the script hasn't set it. */
    std::string queryHint(std::string_view key) const;
    void setHint(std::string_view key, std::string_view value);

    /** @brief Input polls since this realm started (emu.inputcount). */
    uint64_t inputCount() const;

    // Handlers and callbacks
    // ============================================

    void addHandler(LuaEvent key, const sol::main_reference &func);
    /** @brief Returns false if `func` was not registered for `key`. */
    bool removeHandler(LuaEvent key, const sol::main_reference &func);

    /**
     * @brief Calls the handlers for an event with the top `nargs` values on the Lua stack, then pops them.
     * @note An error stops the script and skips its remaining handlers for the event.
     */
    void invokeHandlers(LuaEvent key, int nargs = 0);

    /** @brief Holds a one-shot callback until it is invoked or the script stops; returns its id. */
    uint64_t addPendingCallback(const sol::main_reference &func);
    /** @brief Calls a pending callback with the top `nargs` values on the Lua stack, then pops them. */
    void invokePendingCallback(uint64_t id, int nargs);

    // Actions
    // ============================================

    /** @brief The registry shared by all scripts, or null before start(). */
    LuaActionRegistry *actions() const { return m_actions; }

    // Windows
    // ============================================

    EmuDisplay *mainDisplay() const { return m_mainDisplay; }

    /** @brief This script's handle to the main window, or null without a Lua state. */
    LuaWindow *mainWindow();

    /** @brief The window whose handlers are running, else the main window; null without a Lua state. */
    LuaWindow *activeWindow();
    /** @brief Sets the window whose handlers are running, or null for none; returns the previous one, for restoring. */
    LuaWindow *setActiveWindow(LuaWindow *window);

    /** @brief The script-owned window with this id, including closed ones, or null. */
    LuaWindow *findWindow(std::string_view id) const;
    /** @brief Takes ownership of a script-owned window until the script stops. */
    LuaWindow *addWindow(std::unique_ptr<LuaWindow> window);

    /**
     * @brief Paints the main window and this script's windows that are due.
     * @param now The current time, checked against each window's target frame rate.
     * @param slack How long before it is due a paint may run, normally half the time between calls.
     * @param force Paints every window, ignoring target frame rates.
     */
    void paintWindows(std::chrono::steady_clock::time_point now, std::chrono::steady_clock::duration slack, bool force);

  signals:
    /** @brief The script printed text, or one of its handlers failed. */
    void printed(const QString &text);
    /**
     * @brief The script called `hotkey.prompt` and is waiting for `answer`; emitted on the GUI thread.
     * @note Dropping `answer` cancels the prompt.
     */
    void hotkeyPromptRequested(const QString &caption, const std::shared_ptr<LuaHotkeyPromise> &answer);
    /** @brief The script's top level finished; emitted by LuaRealmManager. */
    void started();
    /** @brief The script couldn't be started; emitted by LuaRealmManager, which then stops the realm. */
    void startFailed(const QString &error);
    /** @brief The script is about to be stopped along with emulation; emitted by LuaRealmManager. */
    void stoppingWithEmu();
    /** @brief The number of handlers registered for `key` changed by `delta`. */
    void handlerCountChanged(LuaEvent key, int delta);
    /** @brief Emitted once, at the end of stop(). Delete the realm with deleteLater() from here. */
    void stopped();

  private:
    /** @brief Runs the preludes, registers the API, applies the sandbox if needed, then runs the script. */
    std::expected<void, QString> runScript(const QString &path, bool trusted);

    /** @brief Counts text queued for the console, waiting for the GUI to catch up once 64 Ki characters are queued. */
    void limitQueuedOutput(qsizetype size);

    // m_lua must be declared before anything holding Lua references, so that they are destroyed before the state.
    std::optional<sol::state> m_lua;
    // Saved before any script runs, as scripts can overwrite sol's default handler.
    sol::reference m_messageHandler;
    LuaHandlerMap<LuaEvent> m_handlers;
    std::unordered_map<uint64_t, sol::main_protected_function> m_pendingCallbacks;
    uint64_t m_nextPendingId{};

    // Outlives the Lua state while it closes, so that finalizers using the window see it closed rather than freed.
    std::unique_ptr<LuaWindow> m_mainWindow;
    // Closed windows stay here until the script stops, keeping their ids taken, as on Windows.
    std::vector<std::unique_ptr<LuaWindow>> m_windows;
    // Set while a window's handlers run, as painter.get_target_fps() and set_target_fps() apply to that window.
    LuaWindow *m_activeWindow{};
    QPointer<EmuDisplay> m_mainDisplay;
    LuaActionRegistry *m_actions{};

    bool m_started{false};
    bool m_running{false};
    bool m_stopping{false};
    bool m_stopRequested{false};
    // EmuContext::inputPollCount() when this realm started
    uint64_t m_inputCountBase{0};
    // characters printed since the GUI last caught up
    qsizetype m_queuedOutput{0};
    StrUtils::unordered_string_map<std::string> m_hints;
};
