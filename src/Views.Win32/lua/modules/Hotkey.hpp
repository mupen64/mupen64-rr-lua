/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <lua.hpp>
#include <Common.Views/LuaHelpers.hpp>

#include <Common.Views/Hotkey.hpp>
#include <Common.Win32/WinUtils.hpp>

#include "Main.hpp"

#include <lua/LuaDialog.hpp>
#include <lua/LuaThread.hpp>
#include <lua/LuaRealmManager.hpp>
#include <HotkeyUtils.hpp>

namespace LuaCore::Hotkey
{
static void push_trigger(lua_State *L, const ::Hotkey::Trigger &trigger)
{
    lua_newtable(L);

    if (std::holds_alternative<std::monostate>(trigger))
    {
        lua_pushstring(L, "none");
    }
    else if (std::holds_alternative<::Hotkey::KeyCode>(trigger))
    {
        lua_pushstring(L, "keycode");
        lua_pushinteger(L, std::get<::Hotkey::KeyCode>(trigger).get());
        lua_setfield(L, -3, "value");
    }
    else
    {
        lua_pushstring(L, "mousebutton");
        lua_pushinteger(L, std::get<::Hotkey::MouseButton>(trigger).get());
        lua_setfield(L, -3, "value");
    }

    lua_setfield(L, -2, "type");
}

static void push_legacy_hotkey(lua_State *L, const ::Hotkey &hotkey)
{
    lua_newtable(L);

    const auto key = LuaThread::on_ui([&] { return HotkeyUtils::trigger_to_vk(hotkey.trigger).value_or(0); });
    lua_pushinteger(L, key);
    lua_setfield(L, -2, "key");

    lua_pushboolean(L, hotkey.ctrl);
    lua_setfield(L, -2, "ctrl");

    lua_pushboolean(L, hotkey.shift);
    lua_setfield(L, -2, "shift");

    lua_pushboolean(L, hotkey.alt);
    lua_setfield(L, -2, "alt");

    lua_pushlstring(L, hotkey.context.data(), hotkey.context.size());
    lua_setfield(L, -2, "context");
}

static void push_hotkey(lua_State *L, const ::Hotkey &hotkey)
{
    lua_newtable(L);

    push_trigger(L, hotkey.trigger);
    lua_setfield(L, -2, "trigger");

    lua_pushboolean(L, hotkey.ctrl);
    lua_setfield(L, -2, "ctrl");

    lua_pushboolean(L, hotkey.shift);
    lua_setfield(L, -2, "shift");

    lua_pushboolean(L, hotkey.alt);
    lua_setfield(L, -2, "alt");

    lua_pushlstring(L, hotkey.context.data(), hotkey.context.size());
    lua_setfield(L, -2, "context");
}

static ::Hotkey::Trigger check_trigger(lua_State *L, int i)
{
    luaL_checktype(L, i, LUA_TTABLE);

    lua_getfield(L, i, "type");
    const std::string type = luaL_checkstring(L, -1);
    lua_pop(L, 1);

    if (type == "none") return std::monostate{};
    if (type != "keycode" && type != "mousebutton")
    {
        luaL_error(L, "Unknown hotkey trigger type: %s", type.c_str());
        std::unreachable();
    }

    lua_getfield(L, i, "value");
    const auto value = luaL_checkinteger(L, -1);
    lua_pop(L, 1);

    if (type == "keycode") return ::Hotkey::KeyCode(static_cast<SDL_Keycode>(value));
    return ::Hotkey::MouseButton(static_cast<SDL_MouseButtonFlags>(value));
}

static ::Hotkey check_hotkey(lua_State *L, int i)
{
    luaL_checktype(L, i, LUA_TTABLE);

    lua_getfield(L, i, "trigger");
    const bool has_trigger = !lua_isnil(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, i, "key");
    const bool has_key = !lua_isnil(L, -1);
    lua_pop(L, 1);

    if (has_trigger == has_key)
    {
        luaL_error(L, "Expected exactly one of 'trigger' or deprecated 'key'");
    }

    ::Hotkey hotkey = ::Hotkey::make_empty();
    if (has_trigger)
    {
        lua_getfield(L, i, "trigger");
        hotkey.trigger = check_trigger(L, -1);
        lua_pop(L, 1);
    }
    else
    {
        lua_getfield(L, i, "key");
        const auto key = static_cast<uint32_t>(luaL_checkinteger(L, -1));
        const auto trigger = LuaThread::on_ui([&] { return HotkeyUtils::vk_to_trigger(key); });
        lua_pop(L, 1);

        if (!trigger.has_value())
        {
            luaL_error(L, "Unknown Windows virtual keycode: %u", key);
        }
        hotkey.trigger = *trigger;
    }

    lua_getfield(L, i, "ctrl");
    hotkey.ctrl = luaL_opt(L, lua_toboolean, -1, false);
    lua_pop(L, 1);

    lua_getfield(L, i, "shift");
    hotkey.shift = luaL_opt(L, lua_toboolean, -1, false);
    lua_pop(L, 1);

    lua_getfield(L, i, "alt");
    hotkey.alt = luaL_opt(L, lua_toboolean, -1, false);
    lua_pop(L, 1);

    lua_getfield(L, i, "context");
    hotkey.context = luaL_optstring(L, -1, "window.builtin.main");
    lua_pop(L, 1);

    return hotkey;
}

static int prompt(lua_State *L)
{
    const auto caption = luaL_checkstlstring(L, 1);

    ::Hotkey hotkey = ::Hotkey::make_empty();

    const bool confirmed = LuaThread::on_ui([&] {
        WindowDisabler disabler(LuaDialog::hwnd());
        return HotkeyUtils::show_prompt(g_main_ctx.hwnd, caption, hotkey);
    });

    if (!confirmed)
    {
        return 0;
    }

    push_legacy_hotkey(L, hotkey);
    push_hotkey(L, hotkey);
    return 2;
}
} // namespace LuaCore::Hotkey
