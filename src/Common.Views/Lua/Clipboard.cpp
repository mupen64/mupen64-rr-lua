/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Clipboard.hpp>

#include <string>

#include <sol/sol.hpp>

namespace LuaCore
{
void Clipboard::register_functions(sol::state_view lua)
{
    auto clipboard = lua.create_named_table("clipboard");
    clipboard.set_function("get", &Clipboard::get, this);
    clipboard.set_function("get_content_type", &Clipboard::get_content_type, this);
    clipboard.set_function("set", &Clipboard::set, this);
    clipboard.set_function("clear", &Clipboard::clear, this);
}

sol::optional<std::string> Clipboard::get(const std::string &)
{
    unsupported("clipboard.get");
}

sol::optional<std::string> Clipboard::get_content_type()
{
    unsupported("clipboard.get_content_type");
}

bool Clipboard::set(const std::string &, sol::stack_object)
{
    unsupported("clipboard.set");
}

bool Clipboard::clear()
{
    unsupported("clipboard.clear");
}
} // namespace LuaCore
