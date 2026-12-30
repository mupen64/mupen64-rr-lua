/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>
#include <lua/LuaValues.hpp>
#include <string>
#include <vector>

#include <Common.Views/Messenger.hpp>
#include <Common.Views/Messages.hpp>

#include "Main.hpp"
#include <ThreadPool.hpp>

namespace LuaCore::Movie
{
static lua_Integer play(sol::stack_object filename)
{
    // Preserve Lua's legacy string conversion for numeric arguments.
    const char *path = lua_tolstring(filename.lua_state(), filename.stack_index(), nullptr);
    if (!path) return static_cast<lua_Integer>(Core::CoreResult::VCR_BadFile);

    g_config.core.vcr_readonly = true;
    Messenger::broadcast<Messenger::Message::ReadonlyChanged>((bool)g_config.core.vcr_readonly);
    ThreadPool::submit_task([path = std::string(path)] { g_main_ctx.core_ctx->vcr_start_playback(path); });

    return static_cast<lua_Integer>(Core::CoreResult::Res_Ok);
}

static lua_Integer stop()
{
    return static_cast<lua_Integer>(g_main_ctx.core_ctx->vcr_stop_all());
}

static std::string GetMovieFilename()
{
    if (g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Idle)
    {
        throw sol::error("No movie is currently playing");
    }
    return g_main_ctx.core_ctx->vcr_get_path().string();
}

static bool GetVCRReadOnly()
{
    return g_config.core.vcr_readonly;
}

static void SetVCRReadOnly(sol::object value)
{
    g_config.core.vcr_readonly = LuaCore::truthy(value);
    Messenger::broadcast<Messenger::Message::ReadonlyChanged>((bool)g_config.core.vcr_readonly);
}

static lua_Integer begin_seek(sol::stack_object value, sol::object pause)
{
    const auto *target = check_string(value);
    const bool pause_at_end = truthy(pause);
    return static_cast<lua_Integer>(g_main_ctx.core_ctx->vcr_begin_seek(target, pause_at_end));
}

static void stop_seek()
{
    g_main_ctx.core_ctx->vcr_stop_seek();
}

static bool is_seeking()
{
    return g_main_ctx.core_ctx->vcr_is_seeking();
}

static sol::table get_seek_completion(sol::this_state state)
{
    const Core::CoreVCRSeekInfo info = g_main_ctx.core_ctx->vcr_get_seek_info();
    sol::state_view lua(state);
    // Without an active seek, the target is SIZE_MAX, which scripts see as -1.
    return lua.create_table_with(
        1, static_cast<lua_Integer>(info.current_sample), 2, static_cast<lua_Integer>(info.seek_target_sample));
}

/**
 * Begins a warp modify operation with a table of inputs, each of which is a table of buttons and stick axes.
 * Unspecified inputs default to zero.
 */
static lua_Integer begin_warp_modify(const sol::object &samples)
{
    std::vector<Core::CoreButtons> inputs;
    for (const auto &[key, sample] : check_table(samples))
    {
        const auto values = check_table(sample);
        const auto pressed = [&](const char *name) {
            const sol::object value = values.raw_get<sol::object>(name);
            return LuaCore::truthy(value);
        };
        Core::CoreButtons buttons{};
        buttons.dr = pressed("right");
        buttons.dl = pressed("left");
        buttons.dd = pressed("down");
        buttons.du = pressed("up");
        buttons.start = pressed("start");
        buttons.z = pressed("Z");
        buttons.b = pressed("B");
        buttons.a = pressed("A");
        buttons.cr = pressed("Cright");
        buttons.cl = pressed("Cleft");
        buttons.cd = pressed("Cdown");
        buttons.cu = pressed("Cup");
        buttons.r = pressed("R");
        buttons.l = pressed("L");
        // COMPAT: These are mismatched.
        buttons.y = values.raw_get<sol::optional<lua_Integer>>("X").value_or(0);
        buttons.x = values.raw_get<sol::optional<lua_Integer>>("Y").value_or(0);
        inputs.push_back(buttons);
    }

    return static_cast<lua_Integer>(g_main_ctx.core_ctx->vcr_begin_warp_modify(inputs));
}
} // namespace LuaCore::Movie
