/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/modules/Win32Hotkey.hpp>

#include <cstdint>
#include <optional>
#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Hotkey.hpp>
#include <Common.Views/Lua/Values.hpp>
#include <Common.Win32/WinUtils.hpp>

#include "Main.hpp"
#include <HotkeyUtils.hpp>
#include <lua/LuaDialog.hpp>
#include <lua/LuaThread.hpp>

sol::variadic_results Win32Hotkey::prompt(sol::this_state state, sol::stack_object value)
{
    const std::string caption = LuaCore::check_string(value);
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

std::optional<::Hotkey::Trigger> Win32Hotkey::vk_to_trigger(uint32_t vk)
{
    return LuaThread::on_ui([&] { return HotkeyUtils::vk_to_trigger(vk); });
}
