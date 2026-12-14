/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QObject>
#include <QPointer>
#include <QSize>

#include <cstdint>
#include <memory>
#include <string>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common.Views/LuaEventArgs.hpp>

#include "LuaCallbackList.hpp"

class EmuDisplay;
class LuaInstance;
class LuaWindowHost;

enum class LuaWindowCallback : uint8_t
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
    /** A handle to an existing display, such as the main window's. */
    LuaWindow(LuaInstance *owner, EmuDisplay *display);
    /** A script-owned window; takes ownership of `host`, which is hidden on close and deleted with this. */
    LuaWindow(LuaInstance *owner, std::string id, LuaWindowHost *host);
    ~LuaWindow() override;

    LuaInstance *owner() const { return m_owner; }
    EmuDisplay *display() const { return m_display; }
    /** The script's id for the window; empty for the main window. */
    const std::string &id() const { return m_id; }
    /** The window this owns, or null for the main window. */
    LuaWindowHost *host() const { return m_host.get(); }
    bool isClosed() const { return m_closed; }

    /** The drawing area's actual size; for a hidden main display, the size last requested. */
    QSize size() const;
    /** Resizes the drawing area; does nothing for the main window while no ROM is running. */
    void resize(QSize size);

    /** Pushes this window's userdata, which is the same object on every call. */
    void push(lua_State *L);

    void registerCallback(LuaWindowCallback key, const sol::main_reference &func);
    /** Returns false if `func` was not registered for `key`. */
    bool unregisterCallback(LuaWindowCallback key, const sol::main_reference &func);

    /**
     * @brief Marks the window closed, hides it if it is script-owned, stops its input and runs its `closed` callbacks.
     * @return false if a callback failed.
     */
    bool close();

    /** Drops every Lua reference; call before the owner's Lua state is closed. */
    void releaseLua();

    /** Registers the `Window` type. */
    static void registerType(sol::state_view &lua);

    /** `emu.create_window`: creates and shows a script-owned window. See `WindowOptions` in `api.lua`. */
    static sol::stack_object luaCreate(sol::this_state L, const sol::stack_table &options);

  private:
    /** Calls the callbacks for `key` with the top `nargs` stack values; stops the script on error. */
    bool invokeCallback(LuaWindowCallback key, int nargs);
    void onKeyInput(const LuaKeyEventArgs &args);
    void onMouseInput(const LuaMouseEventArgs &args);
    /** Drops the connections to the display and host; the rest go when this is destroyed. */
    void disconnectSignals();

    struct DeleteLater
    {
        void operator()(LuaWindowHost *host) const;
    };

    LuaInstance *m_owner;
    std::string m_id;
    // Only places the window at creation: it doesn't follow the main window, and `_full` doesn't stretch it.
    // Wayland compositors ignore the placement.
    std::string m_anchor;
    // deleted later, as a stop can come from inside one of its event handlers
    std::unique_ptr<LuaWindowHost, DeleteLater> m_host;
    QPointer<EmuDisplay> m_display;
    bool m_closed{false};

    LuaCallbackMap<LuaWindowCallback> m_callbacks;
    sol::reference m_userdata;
};
