/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Global.hpp>

#include <cstddef>
#include <string>

#include <sol/sol.hpp>

namespace LuaCore
{
static std::string inspect_value(sol::state_view lua, const sol::object &value, bool single_line)
{
    const sol::object inspector = lua["__mupeninspect"];
    if (!inspector.is<sol::table>()) throw sol::error("__mupeninspect not in global scope");

    const sol::object inspect = inspector.as<sol::table>()["inspect"];
    if (!inspect.valid()) return "???";
    const sol::protected_function call(inspect.lua_state(), inspect, sol::reference(sol::lua_nil));
    const auto result = single_line ? call(value, lua.create_table_with("newline", "")) : call(value);
    // lua_tolstring preserves Lua's number formatting for numeric results.
    const char *inspected = lua_tolstring(lua.lua_state(), result.stack_index(), nullptr);
    if (!inspected) return "???";

    std::string str(inspected);
    // inspect quotes top-level strings. Keep the unquoted contents.
    if (str.size() > 1 &&
        ((str.front() == '"' && str.back() == '"') || (!single_line && str.front() == '\'' && str.back() == '\'')))
    {
        str = str.substr(1, str.size() - 2);
    }
    return str;
}

void Global::register_functions(sol::state_view lua)
{
    sol::table os = lua["os"];
    os.set_function("exit", &Global::exit, this);

    auto global = lua.globals();
    global.set_function("print", &Global::print, this);
    global.set_function("tostringex", &Global::tostringex, this);
    global.set_function("stop", &Global::stop_script, this);
}

void Global::print(sol::variadic_args args, sol::this_state state)
{
    for (size_t i = 0; i < args.size(); ++i)
    {
        m_host.print(inspect_value(state, args[i], false));
        if (i + 1 < args.size()) m_host.print("\t");
    }

    m_host.print_line("");
}

std::string Global::tostringex(sol::variadic_args args, sol::this_state state)
{
    std::string output;
    for (size_t i = 0; i < args.size(); ++i)
    {
        output += inspect_value(state, args[i], true);
        if (i + 1 < args.size()) output += "\t";
    }
    return output;
}

void Global::stop_script()
{
    throw sol::error("Stop requested");
}

void Global::exit()
{
    unsupported("os.exit");
}
} // namespace LuaCore
