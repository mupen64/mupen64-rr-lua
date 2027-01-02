/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <optional>
#include <sol/sol.hpp>
#include <string>
#include <utility>

namespace LuaCore
{
// Some legacy arguments accept any truthy Lua value, including zero and "".
inline bool truthy(const sol::object &value, bool fallback = false)
{
    if (!value.valid()) return fallback;
    return value.get_type() != sol::type::boolean || value.as<bool>();
}

// Preserve Lua's numeric string conversion and formatting for legacy APIs.
inline std::optional<std::string> as_string(const sol::object &value)
{
    if (value.get_type() == sol::type::string) return value.as<std::string>();
    if (value.get_type() != sol::type::number) return std::nullopt;
    const auto guard = sol::stack::push_pop(value);
    return lua_tostring(value.lua_state(), guard.index_of(value));
}

inline std::string check_string(const sol::object &value)
{
    auto text = as_string(value);
    if (!text) throw sol::error("expected a string");
    return std::move(*text);
}

inline const char *check_string(sol::stack_object value)
{
    const auto *text = lua_tostring(value.lua_state(), value.stack_index());
    if (!text) throw sol::error("expected a string");
    return text;
}

inline sol::table check_table(const sol::object &value)
{
    if (value.get_type() != sol::type::table) throw sol::error("expected a table");
    return value.as<sol::table>();
}

inline std::string error_message(const sol::protected_function_result &result)
{
    const auto *text = lua_tostring(result.lua_state(), result.stack_index());
    return text ? text : "Lua callback failed with a non-string error object";
}
} // namespace LuaCore
