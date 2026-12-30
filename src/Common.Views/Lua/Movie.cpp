/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Movie.hpp>

#include <string>
#include <vector>

#include <sol/sol.hpp>

#include <Core/API.hpp>
#include <Core/Types.hpp>

#include <Common.Views/Config.hpp>
#include <Common.Views/Messages.hpp>
#include <Common.Views/Messenger.hpp>
#include <Common.Views/Lua/Values.hpp>

namespace LuaCore
{
void Movie::register_functions(sol::state_view lua)
{
    auto movie = lua.create_named_table("movie");
    movie.set_function("play", &Movie::play, this);
    movie.set_function("stop", &Movie::stop_movie, this);
    movie.set_function("get_filename", &Movie::get_filename, this);
    movie.set_function("get_readonly", &Movie::get_readonly, this);
    movie.set_function("set_readonly", &Movie::set_readonly, this);
    movie.set_function("begin_seek", &Movie::begin_seek, this);
    movie.set_function("stop_seek", &Movie::stop_seek, this);
    movie.set_function("is_seeking", &Movie::is_seeking, this);
    movie.set_function("get_seek_completion", &Movie::get_seek_completion, this);
    movie.set_function("begin_warp_modify", &Movie::begin_warp_modify, this);
}

lua_Integer Movie::play(sol::stack_object filename)
{
    // Preserve Lua's legacy string conversion for numeric arguments.
    const char *path = lua_tolstring(filename.lua_state(), filename.stack_index(), nullptr);
    if (!path) return static_cast<lua_Integer>(Core::CoreResult::VCR_BadFile);

    g_config.core.vcr_readonly = true;
    Messenger::broadcast<Messenger::Message::ReadonlyChanged>((bool)g_config.core.vcr_readonly);
    m_scheduler.submit_task([&core = m_core, path = std::string(path)] { core.vcr_start_playback(path); });

    return static_cast<lua_Integer>(Core::CoreResult::Res_Ok);
}

lua_Integer Movie::stop_movie()
{
    return static_cast<lua_Integer>(m_core.vcr_stop_all());
}

std::string Movie::get_filename()
{
    if (m_core.vcr_get_task() == Core::CoreVCRTask::Idle)
    {
        throw sol::error("No movie is currently playing");
    }
    return m_core.vcr_get_path().string();
}

bool Movie::get_readonly()
{
    return g_config.core.vcr_readonly;
}

void Movie::set_readonly(sol::object value)
{
    g_config.core.vcr_readonly = truthy(value);
    Messenger::broadcast<Messenger::Message::ReadonlyChanged>((bool)g_config.core.vcr_readonly);
}

lua_Integer Movie::begin_seek(sol::stack_object value, sol::object pause)
{
    const auto *target = check_string(value);
    const bool pause_at_end = truthy(pause);
    return static_cast<lua_Integer>(m_core.vcr_begin_seek(target, pause_at_end));
}

void Movie::stop_seek()
{
    m_core.vcr_stop_seek();
}

bool Movie::is_seeking()
{
    return m_core.vcr_is_seeking();
}

sol::table Movie::get_seek_completion(sol::this_state state)
{
    const Core::CoreVCRSeekInfo info = m_core.vcr_get_seek_info();
    sol::state_view lua(state);
    // Without an active seek, the target is SIZE_MAX, which scripts see as -1.
    return lua.create_table_with(
        1, static_cast<lua_Integer>(info.current_sample), 2, static_cast<lua_Integer>(info.seek_target_sample));
}

lua_Integer Movie::begin_warp_modify(const sol::object &samples)
{
    std::vector<Core::CoreButtons> inputs;
    for (const auto &[key, sample] : check_table(samples))
    {
        const auto values = check_table(sample);
        const auto pressed = [&](const char *name) {
            const sol::object value = values.raw_get<sol::object>(name);
            return truthy(value);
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

    return static_cast<lua_Integer>(m_core.vcr_begin_warp_modify(inputs));
}
} // namespace LuaCore
