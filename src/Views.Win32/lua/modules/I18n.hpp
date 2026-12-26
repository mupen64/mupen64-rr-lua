/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common/I18n.hpp>
#include <Common.Views/ActionManager.hpp>
#include <Common.Views/Messages.hpp>
#include <Main.hpp>
#include <lua/LuaRealmManager.hpp>

#include <cstddef>
#include <fmt/args.h>
#include <fmt/format.h>
#include <lua.hpp>
#include <string>
#include <string_view>

namespace LuaCore::I18n
{
static std::string_view check_string(lua_State *L, int index)
{
    std::size_t length = 0;
    const char *value = luaL_checklstring(L, index, &length);
    return {value, length};
}

static int add(lua_State *L)
{
    const auto key = check_string(L, 1);
    if (key == "mupen64" || key.starts_with("mupen64."))
    {
        lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
        auto *environment = LuaRealmManager::instance().get_by_state(lua_tothread(L, -1));
        lua_pop(L, 1);
        if (!environment || !environment->trusted())
            return luaL_argerror(L, 1, "writing to mupen64.* requires Trusted Mode");
    }

    const auto value = check_string(L, 2);
    const auto locale = check_string(L, 3);
    ::I18n::get().add(std::string(key), std::string(value), std::string(locale));
    if (!key.contains('*'))
    {
        g_main_ctx.dispatcher->post([path = std::string(key)] {
            if (!ActionManager::get_actions_matching_filter(path).empty() ||
                !ActionManager::get_actions_matching_filter(path + ".*").empty())
                Messenger::broadcast<Messenger::Message::ActionDisplayNameChanged>({path});
        });
    }
    return 0;
}

static int get(lua_State *L)
{
    const auto key = check_string(L, 1);
    const auto value = lua_isnoneornil(L, 2) ? ::I18n::get().get(key) : ::I18n::get().get(key, check_string(L, 2));
    lua_pushlstring(L, value.data(), value.size());
    return 1;
}

static int has(lua_State *L)
{
    lua_pushboolean(L, ::I18n::get().has(check_string(L, 1)));
    return 1;
}

static bool push_formatted(lua_State *L, std::string_view translation)
{
    fmt::dynamic_format_arg_store<fmt::format_context> args;
    for (int i = 2; i <= lua_gettop(L); ++i)
    {
        switch (lua_type(L, i))
        {
        case LUA_TSTRING:
            args.push_back(std::string(check_string(L, i)));
            break;
        case LUA_TNUMBER:
            if (lua_isinteger(L, i))
                args.push_back(static_cast<long long>(lua_tointeger(L, i)));
            else
                args.push_back(static_cast<double>(lua_tonumber(L, i)));
            break;
        case LUA_TBOOLEAN:
            args.push_back(lua_toboolean(L, i) != 0);
            break;
        default:
            lua_pushfstring(L, "bad argument #%d to 'format' (expected a string, number, or boolean)", i);
            return false;
        }
    }
    try
    {
        const auto result = fmt::vformat(translation, args);
        lua_pushlstring(L, result.data(), result.size());
        return true;
    }
    catch (const fmt::format_error &error)
    {
        lua_pushstring(L, error.what());
        return false;
    }
}

static int format(lua_State *L)
{
    const auto key = check_string(L, 1);
    {
        const auto translation = ::I18n::get().get(key);
        if (translation == key)
        {
            lua_pushlstring(L, key.data(), key.size());
            return 1;
        }
        if (push_formatted(L, translation)) return 1;
    }
    return lua_error(L);
}

} // namespace LuaCore::I18n
