/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QObject>
#include <QPointer>
#include <QSize>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common.Views/LuaEventArgs.hpp>

#include <Painter/PaintCommandBuffer.hpp>

#include "LuaHandlerList.hpp"

class EmuDisplay;
class LuaRealm;
class LuaWindowHost;
class PaintSurface;

enum class LuaWindowEvent : uint8_t
{
    Paint = 0,
    Key,
    Mouse,
    Closed,

    //
    NumKeys,
};

/**
 * @brief A script's handle to a window it can draw on and receive input from. See `Window` in `api.lua`.
 */
class LuaWindow : public QObject
{
    Q_OBJECT

  public:
    /** @brief A handle to an existing display, such as the main window's. */
    LuaWindow(LuaRealm *owner, EmuDisplay *display);
    /** @brief A script-owned window; takes ownership of `host`, which is hidden on close and deleted with this. */
    LuaWindow(LuaRealm *owner, std::string id, LuaWindowHost *host);
    ~LuaWindow() override;

    LuaRealm *owner() const { return m_owner; }
    /** @brief The surface this draws on, or null if it was created without a display. */
    const std::shared_ptr<PaintSurface> &surface() const { return m_surface; }
    /** @brief Whether this has a display that still exists. */
    bool hasDisplay() const;
    /** @brief The script's id for the window; empty for the main window. */
    const std::string &id() const { return m_id; }
    /** @brief The window this owns, or null for the main window. */
    LuaWindowHost *host() const { return m_host.get(); }
    bool isClosed() const { return m_closed; }

    /** @brief Resizes the drawing area; does nothing for the main window while no ROM is running. */
    void resize(QSize size);

    /** @brief Pushes this window's userdata, which is the same object on every call. */
    void push(lua_State *L);

    void addHandler(LuaWindowEvent key, const sol::main_reference &func);
    /** @brief Returns false if `func` was not registered for `key`. */
    bool removeHandler(LuaWindowEvent key, const sol::main_reference &func);

    /**
     * @brief Marks the window closed, hides it if it is script-owned, stops its input and runs its `closed` handlers.
     * @return false if a handler failed.
     */
    bool close();

    /** @brief Drops every Lua reference; call before the owner's Lua state is closed. */
    void releaseLua();

    /**
     * @brief Runs the `atpaint` handlers into this window's drawing layer, if a paint is due.
     * @param now The current time, checked against the target frame rate.
     * @param slack How long before it is due a paint may run, normally half the time between calls.
     * @param force Paints even if the target frame rate says it isn't due.
     * @return Whether a paint was due, even if there was nothing to paint.
     */
    bool paint(std::chrono::steady_clock::time_point now, std::chrono::steady_clock::duration slack, bool force);

    /** @brief The target paint rate, or nullopt to paint on every tick of the paint clock. */
    std::optional<double> targetFps() const { return m_targetFps; }
    /** @brief Sets the target paint rate, ignoring non-finite and non-positive rates; a new rate paints right away. */
    void setTargetFps(std::optional<double> fps);

    /** @brief Registers the `Window` type. */
    static void registerType(sol::state_view &lua);

    /** @brief `emu.create_window`: creates and shows a script-owned window. See `WindowOptions` in `api.lua`. */
    static sol::stack_object luaCreate(sol::this_state L, const sol::stack_table &options);

  private:
    /**
     * @brief Calls the handlers for `key` with the top `nargs` stack values; stops the script on error.
     * @param key The event whose handlers to call.
     * @param nargs The number of stack values to pass to each handler.
     * @param aroundEach Wraps each handler. See LuaHandlerList::AroundEach.
     * @param onError Runs after a handler fails, before the error is logged.
     */
    bool invokeHandlers(LuaWindowEvent key, int nargs, const LuaHandlerList::AroundEach &aroundEach = {},
        const std::function<void()> &onError = {});
    /** @brief Removes this window's drawing layer from the surface, if it has one. */
    void removePaintLayer();
    /** @brief Whether to handle input; events queued before a close or a failed handler still arrive afterwards. */
    bool acceptsInput() const { return !m_closed && !m_stopQueued; }
    void onKeyInput(const LuaKeyEventArgs &args);
    void onMouseInput(const LuaMouseEventArgs &args);
    /** @brief Drops the connections to the display and host; the rest go when this is destroyed. */
    void disconnectSignals();

    struct DeleteLater
    {
        void operator()(LuaWindowHost *host) const;
    };

    LuaRealm *m_owner;
    std::string m_id;
    // Only places the window at creation: it doesn't follow the main window, and `_full` doesn't stretch it.
    // Wayland compositors ignore the placement.
    std::string m_anchor;
    // deleted later, as a stop can come from inside one of its event handlers
    std::unique_ptr<LuaWindowHost, DeleteLater> m_host;
    QPointer<EmuDisplay> m_display;
    std::shared_ptr<PaintSurface> m_surface;
    bool m_closed{false};
    // Set once a handler has failed, as the script then stops.
    bool m_stopQueued{false};

    LuaHandlerMap<LuaWindowEvent> m_handlers;
    sol::reference m_userdata;

    // Created on the first paint; scripts sharing a display each draw into their own layer.
    std::optional<PaintLayerId> m_paintLayer;
    // While set, removePaintLayer() waits for the paint to finish, as its buffer is in use.
    bool m_painting{false};
    bool m_paintLayerRemovalPending{false};
    std::optional<double> m_targetFps;
    // When the next paint is due if there is a target frame rate; in floating point, so low rates can't overflow.
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> m_nextPaint{};
};
