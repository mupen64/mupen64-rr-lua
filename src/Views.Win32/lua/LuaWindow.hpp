/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <lua/LuaRenderer.hpp>
#include <sol/sol.hpp>

class LuaRealm;

class LuaWindow
{
  public:
    LuaRealm *realm{};
    std::weak_ptr<LuaRealm> owner;
    HWND hwnd{};
    std::string id;
    std::string anchor;
    std::unique_ptr<LuaRenderer> renderer;
    bool closed{};
    bool closable{true};
    bool updating_anchor{};

    void reposition();
    void move_group();
    bool close();
    bool call(
        uint8_t key, const std::function<sol::protected_function_result(const sol::main_protected_function &)> &invoke);
    static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
};

void handle_lua_window_events(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

namespace LuaCore::Window
{
void register_types(lua_State *L);
sol::object create(const sol::table &options);
sol::object main(sol::this_state state);
} // namespace LuaCore::Window
