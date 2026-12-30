/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Window.hpp>

class LuaRealm;
class LuaWindow;

/**
 * \brief Script windows backed by Win32 windows.
 */
class Win32Window : public LuaCore::Window
{
  public:
    explicit Win32Window(LuaRealm &realm);

    void stop() override;

    sol::object create(const sol::table &options) override;
    sol::object main(sol::this_state state) override;

    void atpaint(const sol::object &self, const sol::function &callback, const sol::object &remove) override;
    void atkey(const sol::object &self, const sol::function &callback, const sol::object &remove) override;
    void atmouse(const sol::object &self, const sol::function &callback, const sol::object &remove) override;
    void closed(const sol::object &self, const sol::function &callback, const sol::object &remove) override;
    void resize(const sol::object &self, lua_Integer requested_width, lua_Integer requested_height) override;
    sol::table size(const sol::object &self) override;
    sol::table mouse_position(const sol::object &self) override;

  private:
    static LuaWindow *check_window(const sol::object &self, bool allow_closed = false);
    static sol::object get_window(lua_State *L, LuaWindow *window);
    static void subscribe(
        const sol::object &self, const sol::function &callback, const sol::object &remove, uint8_t key);

    LuaRealm &m_realm;
    bool m_stopped{};
};
