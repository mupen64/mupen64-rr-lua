/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <EmuContext.hpp>

#include "LuaActionRegistry.hpp"
#include "LuaRealm.hpp"

/**
 * @brief Runs every script's realm on the Lua thread, feeding them core events and paint ticks.
 * @note Unless noted, call its methods on the thread it lives on.
 */
class LuaRealmManager : public QObject
{
    Q_OBJECT

  public:
    explicit LuaRealmManager(QObject *parent = nullptr);
    /** @brief Stops the remaining scripts; threads waiting for a handler are released. */
    ~LuaRealmManager() override;

    /** @brief Sets the emulator whose events the scripts receive; null for none. */
    void setContext(EmuContext *context);

    /** @brief Sets the time between frames of the main display's screen, which paces painting when none arrive. */
    void setPaintInterval(std::chrono::milliseconds interval);

    // Scripts
    // ============================================

    /**
     * @brief Runs a script in a new realm, which reports the outcome through its signals.
     * @param realm A realm that hasn't started and already lives on this thread; the manager takes ownership.
     * @param path The script file.
     * @param trusted Whether the script is exempt from the sandbox.
     */
    void start(LuaRealm *realm, const QString &path, bool trusted);

    /** @brief Stops a script; does nothing if its realm has already stopped, even if it has been deleted. */
    void stop(LuaRealm *realm);

    /** @brief Stops every script, including those that keep running when emulation stops. */
    void stopAll();

    /**
     * @brief Runs `atpaint` for every script's windows now, ignoring their target frame rates; e.g. before a capture.
     */
    void paintNow();

    /**
     * @brief Queues `atpaint` for the windows that are due, unless a request is pending; call once per displayed frame.
     * @note Callable from any thread.
     */
    void requestPaint();

  private:
    // Core events
    // ============================================

    /** @brief Counts handlers across all scripts; an event is only connected while it has any. */
    void onHandlerCountChanged(LuaEvent key, int delta);

    /** @brief Connects the EmuContext signal feeding `key`, if any; the core waits for its handlers to finish. */
    void connectEvent(LuaEvent key);

    /** @brief Calls every script's handlers for an event without arguments. */
    void dispatch(LuaEvent key);

    /** @brief Calls every script's `atinput` handlers for a controller, counted from 0. */
    void dispatchInput(int32_t controller);

    /** @brief Stops scripts when emulation stops, except those with the hint restart_with_emu set to "0". */
    void onEmuStopping();

    // Realms
    // ============================================

    /** @brief Forgets a realm that has stopped and deletes it later, as it is still running stop(). */
    void onRealmStopped(LuaRealm *realm);

    // Painting
    // ============================================

    /** @brief Runs `atpaint` for the windows that are due, or all of them if `force` is set. */
    void paintAll(bool force);

    /** @brief Handles a request from requestPaint(), holding off the paint timer. */
    void onPaintRequested();

    /** @brief Paints when no frames are arriving, then ticks once per screen refresh until they do. */
    void onPaintTimeout();

    /** @brief Runs the paint timer while there are any scripts. */
    void updatePaintTimer();

    // In start order, which is also the order they receive events in, as on Windows.
    std::vector<LuaRealm *> m_realms;
    // The actions added by every script. A child of this, so that it changes threads with it.
    LuaActionRegistry m_actions;
    QPointer<EmuContext> m_context;

    // handlers registered for each event across all scripts
    std::array<int, static_cast<size_t>(LuaEvent::NumKeys)> m_handlerCounts{};
    std::array<QMetaObject::Connection, static_cast<size_t>(LuaEvent::NumKeys)> m_eventConnections;

    // Drives `atpaint` while no frames are displayed. A child of this, so that it changes threads with it.
    QTimer m_paintTimer;
    std::chrono::milliseconds m_paintInterval{17};
    std::chrono::steady_clock::time_point m_lastPaint{};
    // Set from requestPaint() until its paint is done, so that slow scripts skip frames instead of queueing paints.
    std::atomic<bool> m_paintRequested{false};
};
