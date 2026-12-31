/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>
#include <lua/LuaValues.hpp>
#include <string>

#include <Common.Views/Hotkey.hpp>
#include <Common.Win32/WinUtils.hpp>

#include "Main.hpp"

#include <lua/LuaDialog.hpp>
#include <lua/LuaThread.hpp>
#include <lua/LuaRealmManager.hpp>
#include <HotkeyUtils.hpp>

namespace LuaCore::Hotkey
{
static sol::table make_trigger(sol::state_view lua, const ::Hotkey::Trigger &trigger)
{
    if (std::holds_alternative<std::monostate>(trigger)) return lua.create_table_with("type", "none");
    if (const auto *keycode = std::get_if<::Hotkey::KeyCode>(&trigger))
        return lua.create_table_with("type", "keycode", "value", keycode->get());
    return lua.create_table_with("type", "mousebutton", "value", std::get<::Hotkey::MouseButton>(trigger).get());
}

static sol::table make_hotkey(sol::state_view lua, const ::Hotkey &hotkey)
{
    return lua.create_table_with("trigger", make_trigger(lua, hotkey.trigger), "ctrl", hotkey.ctrl, "shift",
        hotkey.shift, "alt", hotkey.alt, "context", hotkey.context);
}

static ::Hotkey::Trigger check_trigger(const sol::table &trigger)
{
    const std::string type = trigger["type"];
    if (type == "none") return std::monostate{};
    if (type != "keycode" && type != "mousebutton") throw sol::error("Unknown hotkey trigger type: " + type);

    const lua_Integer value = trigger["value"];
    if (type == "keycode") return ::Hotkey::KeyCode(static_cast<SDL_Keycode>(value));
    return ::Hotkey::MouseButton(static_cast<SDL_MouseButtonFlags>(value));
}

static ::Hotkey check_hotkey(const sol::table &options)
{
    const sol::object trigger_value = options["trigger"];
    const sol::object key_value = options["key"];
    const bool has_trigger = trigger_value.get_type() != sol::type::lua_nil;
    const bool has_key = key_value.get_type() != sol::type::lua_nil;
    if (has_trigger == has_key) throw sol::error("Expected exactly one of 'trigger' or deprecated 'key'");

    ::Hotkey hotkey = ::Hotkey::make_empty();
    if (has_trigger)
    {
        hotkey.trigger = check_trigger(trigger_value.as<sol::table>());
    }
    else
    {
        const auto key = static_cast<uint32_t>(key_value.as<lua_Integer>());
        const auto trigger = LuaThread::on_ui([&] { return HotkeyUtils::vk_to_trigger(key); });
        if (!trigger) throw sol::error("Unknown Windows virtual keycode: " + std::to_string(key));
        hotkey.trigger = *trigger;
    }

    hotkey.ctrl = truthy(options["ctrl"]);
    hotkey.shift = truthy(options["shift"]);
    hotkey.alt = truthy(options["alt"]);
    const sol::object context = options["context"];
    hotkey.context = context.valid() ? check_string(context) : "window.builtin.main";
    return hotkey;
}

static sol::variadic_results prompt(sol::this_state state, sol::stack_object value)
{
    const std::string caption = check_string(value);
    ::Hotkey hotkey = ::Hotkey::make_empty();

    const bool confirmed = LuaThread::on_ui([&] {
        WindowDisabler disabler(LuaDialog::hwnd());
        return HotkeyUtils::show_prompt(g_main_ctx.hwnd, caption, hotkey);
    });

    if (!confirmed) return {};

    sol::state_view lua(state);
    const auto key = LuaThread::on_ui([&] { return HotkeyUtils::trigger_to_vk(hotkey.trigger).value_or(0); });
    sol::variadic_results results;
    results.emplace_back(lua.create_table_with(
        "key", key, "ctrl", hotkey.ctrl, "shift", hotkey.shift, "alt", hotkey.alt, "context", hotkey.context));
    results.emplace_back(make_hotkey(lua, hotkey));
    return results;
}
} // namespace LuaCore::Hotkey
