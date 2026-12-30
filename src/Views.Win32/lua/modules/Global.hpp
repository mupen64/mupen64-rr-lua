/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>
#include <string>

#include "Main.hpp"
#include <lua/LuaRealmManager.hpp>

namespace LuaCore::Global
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

static void print(sol::variadic_args args, sol::this_state state)
{
    auto *realm = LuaRealmManager::instance().get_by_state(state);
    for (size_t i = 0; i < args.size(); ++i)
    {
        realm->print(realm, inspect_value(state, args[i], false));
        if (i + 1 < args.size()) realm->print(realm, "\t");
    }

    realm->print(realm, "\r\n");
}

static std::string tostringexs(sol::variadic_args args, sol::this_state state)
{
    std::string output;
    for (size_t i = 0; i < args.size(); ++i)
    {
        output += inspect_value(state, args[i], true);
        if (i + 1 < args.size()) output += "\t";
    }
    return output;
}

static void StopScript()
{
    throw sol::error("Stop requested");
}

// NOTE: The default os.exit implementation calls C++ destructors before closing the main window (WM_CLOSE +
// WM_DESTROY), thereby ripping the program apart for the remaining section of time until the exit, which causes
// extremely unpredictable crashes and an impossible program state. We therefore use our own softer os.exit.
static void Exit()
{
    // FIXME: Exit-code and close params are ignored
    PostMessage(g_main_ctx.hwnd, WM_CLOSE, 0, 0);
}
} // namespace LuaCore::Global
