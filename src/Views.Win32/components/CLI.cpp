/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>
#include <Common.Views/Messages.hpp>
#include <ThreadPool.hpp>
#include <argh.h>
#include <CaptureManager.hpp>
#include <components/CoreUtils.hpp>
#include <components/CLI.hpp>
#include <components/Dispatcher.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <lua/LuaDialog.hpp>
#include <lua/LuaThread.hpp>
#include <sstream>
#include <string>

struct CLIParams
{
    std::filesystem::path rom{};
    std::filesystem::path lua{};
    std::filesystem::path st{};
    std::filesystem::path m64{};
    std::filesystem::path avi{};
    bool close_on_movie_end{};
    bool wait_for_debugger{};
    bool parity_check{};
    int32_t parity_check_interval{10};
};

struct CLIState
{
    bool rom_is_movie{};
    bool is_movie_from_start{};
    size_t dacrate_change_count{};
    bool first_emu_launched = true;
};

static CLIParams cli_params{};
static CLIState cli_state{};

static bool has_lua_capture()
{
    return !cli_params.lua.empty() && !cli_params.avi.empty();
}

static void log_cli_params(const CLIParams &params)
{
    g_view_logger->trace("log_cli_params:");
    g_view_logger->trace("  rom: {}", params.rom.string());
    g_view_logger->trace("  lua: {}", params.lua.string());
    g_view_logger->trace("  st: {}", params.st.string());
    g_view_logger->trace("  m64: {}", params.m64.string());
    g_view_logger->trace("  avi: {}", params.avi.string());
    g_view_logger->trace("  close_on_movie_end: {}", params.close_on_movie_end);
    g_view_logger->trace("  wait_for_debugger: {}", params.wait_for_debugger);
    g_view_logger->trace("  parity_checker: {}", params.parity_check);
    g_view_logger->trace("  parity_check_interval: {}", params.parity_check_interval);
}

static void start_rom()
{
    if (cli_params.rom.empty())
    {
        return;
    }

    ThreadPool::submit_task([] {
        if (!cli_state.rom_is_movie || has_lua_capture())
        {
            const auto result = g_main_ctx.core_ctx->vr_start_rom(cli_params.rom);
            CoreUtils::show_error_dialog_for_result(result);
            return;
        }

        const auto result = g_main_ctx.core_ctx->vcr_start_playback(cli_params.rom);
        CoreUtils::show_error_dialog_for_result(result);
    });
}

static void play_movie()
{
    const bool rom_is_movie = cli_state.rom_is_movie && has_lua_capture();
    const auto &path = rom_is_movie ? cli_params.rom : cli_params.m64;
    if (path.empty()) return;

    if (!rom_is_movie) g_config.core.vcr_readonly = true;
    const auto result = g_main_ctx.core_ctx->vcr_start_playback(path);
    CoreUtils::show_error_dialog_for_result(result);

    if (cli_params.parity_check)
    {
        g_main_ctx.core_ctx->pc_start(cli_params.parity_check_interval);
    }
}

static void load_st()
{
    if (cli_params.st.empty())
    {
        return;
    }

    g_main_ctx.core_ctx->st_do_file(cli_params.st.c_str(), Core::CoreSTJob::Load, nullptr, false);
}

static void start_lua()
{
    if (cli_params.lua.empty())
    {
        return;
    }

    g_main_ctx.dispatcher->invoke([] {
        // To run multiple lua scripts, a semicolon-separated list is provided
        std::stringstream stream;
        std::string script;
        stream << cli_params.lua.string();
        while (std::getline(stream, script, ';'))
        {
            LuaDialog::start_and_add_if_needed(script);
        }
    });

    LuaThread::invoke([] {});
}

static void start_capture()
{
    if (cli_params.avi.empty())
    {
        return;
    }

    if (has_lua_capture())
    {
        CaptureManager::start_capture_sync(cli_params.avi, g_config.encoder_type, false);
        return;
    }

    CaptureManager::start_capture(cli_params.avi, g_config.encoder_type, false);
}

static void on_movie_playback_stop()
{
    if (!cli_params.close_on_movie_end)
    {
        return;
    }

    if (!cli_params.avi.empty())
    {
        CaptureManager::stop_capture([](auto result) {
            if (!result) return;
            PostMessage(g_main_ctx.hwnd, WM_CLOSE, 0, 0);
        });
        return;
    }

    if (cli_params.parity_check)
    {
        g_main_ctx.core_ctx->pc_stop();
        PostMessage(g_main_ctx.hwnd, WM_CLOSE, 0, 0);
    }
}

static void on_task_changed(Core::CoreVCRTask value)
{
    static auto previous_value = value;

    if (task_is_playback(previous_value) && !task_is_playback(value))
    {
        on_movie_playback_stop();
    }

    previous_value = value;
}

static void on_core_executing_changed(bool value)
{
    if (!value) return;

    if (!cli_state.first_emu_launched)
    {
        return;
    }

    cli_state.first_emu_launched = false;

    const auto startup = [] {
        g_view_logger->trace("[CLI] on_core_executing_changed -> load_st");
        load_st();

        g_view_logger->trace("[CLI] on_core_executing_changed -> play_movie");
        play_movie();

        g_view_logger->trace("[CLI] on_core_executing_changed -> start_lua");
        start_lua();
    };

    if (has_lua_capture())
    {
        startup();
        return;
    }

    ThreadPool::submit_task(startup);
}

static void on_app_ready()
{
    start_rom();
}

static void on_dacrate_changed(Core::CoreSystemType)
{
    ++cli_state.dacrate_change_count;

    g_view_logger->trace("[Cli] on_dacrate_changed {}x", cli_state.dacrate_change_count);

    if (cli_state.is_movie_from_start && cli_state.dacrate_change_count == 2)
    {
        start_capture();
    }

    if (!cli_state.is_movie_from_start && cli_state.dacrate_change_count == 1)
    {
        start_capture();
    }
}

void CLI::init()
{
    Messenger::subscribe<Messenger::Message::CoreExecutingChanged>(on_core_executing_changed);
    Messenger::subscribe<Messenger::Message::AppReady>(on_app_ready);
    Messenger::subscribe<Messenger::Message::TaskChanged>(on_task_changed);
    Messenger::subscribe<Messenger::Message::DacrateChanged>(on_dacrate_changed);

    argh::parser cmdl(__argc, __argv, argh::parser::PREFER_PARAM_FOR_UNREG_OPTION);

    cli_params.rom = cmdl({"--rom", "-g"}, "").str();
    cli_params.lua = cmdl({"--lua", "-lua"}, "").str();
    cli_params.st = cmdl({"--st", "-st"}, "").str();
    cli_params.m64 = cmdl({"--movie", "-m64"}, "").str();
    cli_params.avi = cmdl({"--avi", "-avi"}, "").str();
    cli_params.close_on_movie_end = cmdl["--close-on-movie-end"];
    cli_params.wait_for_debugger = cmdl["--wait-for-debugger"] || cmdl["--d"];
    cli_params.parity_check = cmdl["--parity-check"];
    cmdl({"--parity-check-interval"}, 10) >> cli_params.parity_check_interval;

    if (cli_params.parity_check)
    {
        cli_params.close_on_movie_end = true;
    }

    if (cli_params.wait_for_debugger)
    {
        do
        {
            g_view_logger->trace("[CLI] Waiting for debugger to attach...");
            Sleep(100);
        } while (!IsDebuggerPresent());
    }

    // handle "Open With...":
    if (cmdl.size() == 2 && cmdl.params().empty())
    {
        cli_params.rom = cmdl[1];
    }

    // COMPAT: Old mupen closes emu when movie ends and avi flag is specified.
    if (!cli_params.avi.empty())
    {
        cli_params.close_on_movie_end = true;
    }

    // If an st is specified, a movie mustn't be specified
    if (!cli_params.st.empty() && !cli_params.m64.empty())
    {
        DialogService::show_dialog(
            "Both -st and -m64 options specified in CLI parameters.\nThe -st option will be dropped.", "CLI",
            Core::CoreMessageTone::Error);
        cli_params.st.clear();
    }

    if (cli_params.close_on_movie_end && g_config.core.is_movie_loop_enabled)
    {
        DialogService::show_dialog(
            "Movie loop is not allowed when closing on movie end is enabled.\nThe movie loop option will be disabled.",
            "CLI", Core::CoreMessageTone::Warn);
        g_config.core.is_movie_loop_enabled = false;
    }

    cli_state.rom_is_movie =
        CompareStringOrdinal(cli_params.rom.extension().c_str(), -1, L".m64", -1, TRUE) == CSTR_EQUAL;
    const auto &movie_path = cli_state.rom_is_movie ? cli_params.rom : cli_params.m64;
    if (!movie_path.empty())
    {
        Core::CoreVCRMovieHeader hdr{};
        g_main_ctx.core_ctx->vcr_parse_header(movie_path, &hdr);
        cli_state.is_movie_from_start = hdr.start_flags & Core::MOVIE_START_FROM_NOTHING;
    }

    log_cli_params(cli_params);
}

Core::CoreSpeedMode CLI::desired_speed_mode()
{
    if (!cli_params.avi.empty()) return Core::CoreSpeedMode::FastForward;
    if (cli_params.parity_check) return Core::CoreSpeedMode::UltraFastForward;
    return Core::CoreSpeedMode::Normal;
}
