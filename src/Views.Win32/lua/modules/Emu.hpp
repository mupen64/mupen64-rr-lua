/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>
#include <lua/LuaValues.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <WinDarkMode.h>

#include <Common.Views/IDialogService.hpp>
#include <Common.Views/Messages.hpp>

#include "Main.hpp"
#include <plugin/Plugin.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>

namespace LuaCore::Emu
{
static std::string get_hint(const char *hint, sol::this_state state)
{
    auto *env = LuaRealmManager::instance().get_by_state(state);

    if (!LUA_HINTS.contains(hint)) throw sol::error(std::string("Unknown hint '") + hint + "'");

    return env->query_hint(hint);
}

static void set_hint(const char *hint, sol::stack_object value, sol::this_state state)
{
    auto *env = LuaRealmManager::instance().get_by_state(state);
    const auto result = env->try_set_hint(hint, check_string(value));
    if (!result) throw sol::error(result.error());
}

static sol::object get_pref(std::string_view pref, sol::this_state state)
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

static lua_Integer GetVICount()
{
    return g_main_ctx.core_ctx->vcr_get_current_vi();
}

static lua_Integer GetSampleCount()
{
    return g_main_ctx.core_ctx->vcr_get_seek_info().current_sample;
}

static lua_Integer GetInputCount()
{
    return LuaRealmManager::instance().input_count;
}

template <LuaRealmManager::callback_key key>
static void subscribe(sol::main_protected_function callback, sol::object remove, sol::this_state state)
{
    const bool unregister = truthy(remove);

    // COMPAT: Registering nil has always been silently ignored, so scripts may rely on it not raising an error.
    // sol accepts nil for function parameters, and calling it later would stop the script.
    if (!unregister && !callback.valid()) return;

    auto *env = LuaRealmManager::instance().get_by_state(state);
    env->register_or_unregister_function(static_cast<uint8_t>(key), std::move(callback), unregister);
}

static void Screenshot(sol::stack_object value)
{
    const auto *path = check_string(value);
    LuaThread::on_ui([&] { PluginUtil::screenshot(path); });
}

static bool IsMainWindowInForeground()
{
    return LuaThread::on_ui(
        [] { return GetForegroundWindow() == g_main_ctx.hwnd || GetActiveWindow() == g_main_ctx.hwnd; });
}

static sol::object LuaPlaySound(sol::stack_object value, sol::variadic_args args, sol::this_state state)
{
    const auto *path = check_string(value);
    PlaySound(path, NULL, SND_FILENAME | SND_ASYNC);
    if (args.size() == 0) return sol::make_object(state, path);
    return args[args.size() - 1];
}

static void EmuPause(sol::object value)
{
    // COMPAT: Inverted for compatibility with older scripts
    const auto pause = !truthy(value);

    if (pause)
    {
        g_main_ctx.core_ctx->vr_pause_emu();
    }
    else
    {
        g_main_ctx.core_ctx->vr_resume_emu();
    }
}

static bool GetEmuPause()
{
    return g_main_ctx.core_ctx->vr_get_paused();
}

static lua_Integer GetSpeed()
{
    return LuaThread::on_ui([] { return g_config.core.fps_modifier; });
}

static void SetSpeed(lua_Integer speed)
{
    LuaThread::on_ui([&] {
        g_config.core.fps_modifier = speed;
        g_main_ctx.core_ctx->vr_on_speed_modifier_changed();
    });
}

static lua_Integer get_speed_mode()
{
    return static_cast<lua_Integer>(g_main_ctx.core_ctx->vr_get_speed_mode());
}

static void set_speed_mode(lua_Integer mode)
{
    g_main_ctx.core_ctx->vr_set_speed_mode(static_cast<Core::CoreSpeedMode>(mode));
}

static void SetSpeedMode(std::string_view mode)
{
    LuaThread::on_ui([&] { g_config.core.fps_modifier = mode == "normal" ? 100 : 10000; });
}

static lua_Integer GetAddress(sol::stack_object name)
{
    struct NameAndVariable
    {
        const char *name;
        void *pointer;
    };
#define A(x, n) {x, &n}
#define B(x, n)                                                                                                        \
    {                                                                                                                  \
        x, n                                                                                                           \
    }
    const NameAndVariable list[] = {A("rdram", g_main_ctx.core_ctx->rdram),
        A("rdram_register", g_main_ctx.core_ctx->rdram_register), A("MI_register", g_main_ctx.core_ctx->mi_register),
        A("pi_register", g_main_ctx.core_ctx->pi_register), A("sp_register", g_main_ctx.core_ctx->sp_register),
        A("rsp_register", g_main_ctx.core_ctx->rsp_register), A("si_register", g_main_ctx.core_ctx->si_register),
        A("vi_register", g_main_ctx.core_ctx->vi_register), A("ri_register", g_main_ctx.core_ctx->ri_register),
        A("ai_register", g_main_ctx.core_ctx->ai_register), A("dpc_register", g_main_ctx.core_ctx->dpc_register),
        A("dps_register", g_main_ctx.core_ctx->dps_register), B("SP_DMEM", g_main_ctx.core_ctx->sp_dmem),
        B("PIF_RAM", g_main_ctx.core_ctx->pif_ram), {NULL, NULL}};
#undef A
#undef B
    // Preserve Lua's legacy string conversion for numeric arguments.
    const char *s = lua_tolstring(name.lua_state(), name.stack_index(), nullptr);
    for (const NameAndVariable *p = list; p->name; p++)
    {
        if (s && lstrcmpiA(p->name, s) == 0)
        {
            return reinterpret_cast<lua_Integer>(p->pointer);
        }
    }
    throw sol::error(std::string("Invalid variable name. (") + (s ? s : "(null)") + ")");
}

static std::string GetMupenVersion(sol::object version_type)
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

// emu
static void ConsoleWriteLua(sol::stack_object str, sol::this_state state)
{
    auto lua = LuaRealmManager::instance().get_by_state(state);

    lua->print(lua, std::string(check_string(str)) + "\r\n");
}

static void StatusbarWrite(sol::stack_object value)
{
    const std::string text = check_string(value);
    LuaThread::on_ui([&] {
        DialogService::show_notification(
            ViewNotificationId::lua_statusbar_message, text, std::nullopt, Core::CoreMessageTone::Info);
    });
}
} // namespace LuaCore::Emu
