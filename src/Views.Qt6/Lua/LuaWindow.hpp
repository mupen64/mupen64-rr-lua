/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QMetaObject>
#include <QPointer>

#include <cstdint>
#include <vector>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common.Views/LuaEventArgs.hpp>

#include "LuaCallbackList.hpp"

class EmuDisplay;
class LuaInstance;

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
class LuaWindow
{
  public:
    LuaWindow(LuaInstance *owner, EmuDisplay *display);
    ~LuaWindow();

    LuaWindow(const LuaWindow &) = delete;
    LuaWindow &operator=(const LuaWindow &) = delete;

    LuaInstance *owner() const { return m_owner; }
    EmuDisplay *display() const { return m_display; }
    bool isClosed() const { return m_closed; }

    /** Pushes this window's userdata, which is the same object on every call. */
    void push(lua_State *L);

    void registerCallback(LuaWindowCallback key, const sol::main_reference &func);
    /** Returns false if `func` was not registered for `key`. */
    bool unregisterCallback(LuaWindowCallback key, const sol::main_reference &func);

    /** Marks the window closed, stops its input and runs its `closed` callbacks; returns false if one failed. */
    bool close();

    /** Drops every Lua reference; call before the owner's Lua state is closed. */
    void releaseLua();

    /** Registers the `Window` type. */
    static void registerType(sol::state_view &lua);

  private:
    /** Calls the callbacks for `key` with the top `nargs` stack values; stops the script on error. */
    bool invokeCallback(LuaWindowCallback key, int nargs);
    void disconnectInput();

    LuaInstance *m_owner;
    QPointer<EmuDisplay> m_display;
    bool m_closed{false};

    LuaCallbackMap<LuaWindowCallback> m_callbacks;
    sol::reference m_userdata;
    std::vector<QMetaObject::Connection> m_connections;
};
