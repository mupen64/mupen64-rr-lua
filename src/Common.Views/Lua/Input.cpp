/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Input.hpp>

#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Values.hpp>

namespace LuaCore
{
void Input::register_functions(sol::state_view lua)
{
    auto input = lua.create_named_table("input");
    input.set_function("get", &Input::get, this);
    input.set_function("diff", &Input::diff, this);
    input.set_function("prompt", &Input::prompt, this);
    input.set_function("get_key_name_text", &Input::get_key_name_text, this);
}

sol::table Input::get(sol::this_state)
{
    unsupported("input.get");
}

/*
    local oinp
    emu.atvi(function()
        local inp = input.get()
        local dinp = input.diff(inp, oinp)
        ...
        oinp = inp
    end)
*/
sol::table Input::diff(const sol::object &current, const sol::object &previous_value)
{
    const auto previous = check_table(previous_value);
    auto difference = sol::state_view(previous.lua_state()).create_table();
    if (!current.valid()) return difference;
    for (const auto &[key, value] : check_table(current))
    {
        const sol::object old_value = previous[key];
        if (!old_value.valid()) difference[key] = true;
    }
    return difference;
}

sol::optional<std::string> Input::prompt(const sol::object &, const sol::object &)
{
    unsupported("input.prompt");
}

sol::optional<std::string> Input::get_key_name_text(lua_Integer)
{
    unsupported("input.get_key_name_text");
}
} // namespace LuaCore
