/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Window.hpp>

#include <sol/sol.hpp>

namespace LuaCore
{
void Window::register_functions(sol::state_view lua)
{
    auto *L = lua.lua_state();
    luaL_newmetatable(L, WINDOW_MT);
    sol::table metatable(L, -1);
    lua_pop(L, 1);

    metatable.set_function("atpaint", &Window::atpaint, this);
    metatable.set_function("atkey", &Window::atkey, this);
    metatable.set_function("atmouse", &Window::atmouse, this);
    metatable.set_function("closed", &Window::closed, this);
    metatable.set_function("resize", &Window::resize, this);
    metatable.set_function("size", &Window::size, this);
    metatable.set_function("mouse_position", &Window::mouse_position, this);
    metatable["__index"] = metatable;
    metatable["__metatable"] = "Window";

    sol::table emu = lua["emu"];
    emu.set_function("create_window", &Window::create, this);
    emu.set_function("main_window", &Window::main, this);
}

sol::object Window::create(const sol::table &)
{
    unsupported("emu.create_window");
}

sol::object Window::main(sol::this_state)
{
    unsupported("emu.main_window");
}

void Window::atpaint(const sol::object &, const sol::function &, const sol::object &)
{
    unsupported("Window:atpaint");
}

void Window::atkey(const sol::object &, const sol::function &, const sol::object &)
{
    unsupported("Window:atkey");
}

void Window::atmouse(const sol::object &, const sol::function &, const sol::object &)
{
    unsupported("Window:atmouse");
}

void Window::closed(const sol::object &, const sol::function &, const sol::object &)
{
    unsupported("Window:closed");
}

void Window::resize(const sol::object &, lua_Integer, lua_Integer)
{
    unsupported("Window:resize");
}

sol::table Window::size(const sol::object &)
{
    unsupported("Window:size");
}

sol::table Window::mouse_position(const sol::object &)
{
    unsupported("Window:mouse_position");
}
} // namespace LuaCore
