/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/modules/Win32Emu.hpp>

#include <string>
#include <string_view>

#include <sol/sol.hpp>
#include <WinDarkMode.h>

#include <Common.Views/Lua/Values.hpp>

#include "Main.hpp"
#include <lua/LuaThread.hpp>
#include <plugin/Plugin.hpp>

sol::object Win32Emu::get_pref(std::string_view pref, sol::this_state state)
{
    if (pref == "theme")
    {
        const auto theme = LuaThread::on_ui(WinDarkMode::effective_theme);
        return sol::make_object(state, theme == WinDarkMode::EffectiveTheme::Dark ? "dark" : "light");
    }
    if (pref == "accent_color")
    {
        DWORD color{};
        BOOL opaque{};
        COLORREF rgb;
        if (SUCCEEDED(DwmGetColorizationColor(&color, &opaque)))
            rgb = RGB((color >> 16) & 0xff, (color >> 8) & 0xff, color & 0xff);
        else
            rgb = GetSysColor(COLOR_HIGHLIGHT);

        sol::state_view lua(state);
        return lua.create_table_with(
            "r", GetRValue(rgb) / 255.0, "g", GetGValue(rgb) / 255.0, "b", GetBValue(rgb) / 255.0, "a", 1.0);
    }
    if (pref == "lang")
    {
        return sol::make_object(state, "en_US");
    }
    if (pref == "reduced_motion")
    {
        BOOL animations_enabled = TRUE;
        const auto success = SystemParametersInfo(SPI_GETCLIENTAREAANIMATION, 0, &animations_enabled, 0);
        return sol::make_object(state, success && !animations_enabled);
    }
    if (pref == "high_contrast")
    {
        HIGHCONTRAST high_contrast{};
        high_contrast.cbSize = sizeof(high_contrast);
        const auto success = SystemParametersInfo(SPI_GETHIGHCONTRAST, sizeof(high_contrast), &high_contrast, 0);
        return sol::make_object(state, success && (high_contrast.dwFlags & HCF_HIGHCONTRASTON));
    }
    if (pref == "caret_blink_time")
    {
        const auto blink_time = GetCaretBlinkTime();
        if (blink_time == INFINITE || blink_time == 0) return sol::make_object(state, false);
        return sol::make_object(state, static_cast<lua_Integer>(blink_time));
    }

    throw sol::error(std::string("Unknown preference '") + std::string(pref) + "'");
}

std::string Win32Emu::get_version(sol::object version_type)
{
    const int type = version_type.valid() ? version_type.as<double>() : 0;

    // 0 = name + version number
    // 1 = version number

    std::string version = get_mupen_name(true);

    if (type > 0)
    {
        version = version.substr(std::string("Mupen 64 ").size());
    }

    return version;
}

void Win32Emu::screenshot(sol::stack_object value)
{
    const auto *path = LuaCore::check_string(value);
    LuaThread::on_ui([&] { PluginUtil::screenshot(path); });
}

sol::object Win32Emu::play_sound(sol::stack_object value, sol::variadic_args args, sol::this_state state)
{
    const auto *path = LuaCore::check_string(value);
    PlaySound(path, NULL, SND_FILENAME | SND_ASYNC);
    if (args.size() == 0) return sol::make_object(state, path);
    return args[args.size() - 1];
}

bool Win32Emu::is_main_window_in_foreground()
{
    return LuaThread::on_ui(
        [] { return GetForegroundWindow() == g_main_ctx.hwnd || GetActiveWindow() == g_main_ctx.hwnd; });
}
