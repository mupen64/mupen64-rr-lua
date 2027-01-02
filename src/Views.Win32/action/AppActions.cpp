/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Views/Config.hpp"
#include "Common.Views/Hotkey.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common/Assert.hpp"
#include "Common/IOUtils.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include <Common.Views/ActionManager.hpp>
#include <Common/I18n.hpp>
#include <Locales.hpp>
#include <Common.Views/IDialogService.hpp>
#include <Common.Views/Messages.hpp>
#include <Common.Views/SavestateSlots.hpp>
#include <ThreadPool.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <plugin/Plugin.hpp>
#include <CaptureManager.hpp>
#include <components/CoreUtils.hpp>
#include <action/AppActions.hpp>
#include <components/CLI.hpp>
#include <components/Cheats.hpp>
#include <components/CommandPalette.hpp>
#include <components/ConfigDialog.hpp>
#include <components/FilePicker.hpp>
#include <components/MovieDialog.hpp>
#include <components/PianoRoll.hpp>
#include <components/RecentItems.hpp>
#include <components/RomBrowser.hpp>
#include <components/Seeker.hpp>
#include <components/Statusbar.hpp>
#include <components/UpdateChecker.hpp>
#include <components/Validators.hpp>
#include <lua/LuaDialog.hpp>
#include <HotkeyUtils.hpp>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

static constexpr std::string_view app_locale = "en-us";

bool confirm_user_exit()
{
    BetterEmulationLock lock;

    if (g_config.silent_mode)
    {
        return true;
    }

    const std::tuple<bool, std::string_view> messages[] = {
        {g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Recording, "Recording"},
        {g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Playback, "Playback"},
        {CaptureManager::is_capturing(), "Capture"}, {g_main_ctx.core_ctx->tl_active(), "Trace logging"}};

    std::vector<std::string_view> active_messages;
    for (const auto &[is_active, msg] : messages)
    {
        if (!is_active)
        {
            continue;
        }

        active_messages.push_back(msg);
    }

    if (active_messages.empty())
    {
        return true;
    }

    std::string final_message;
    for (size_t i = 0; i < active_messages.size(); ++i)
    {
        final_message += active_messages[i];
        if (i < active_messages.size() - 1)
        {
            final_message += ", ";
        }
    }
    final_message += " is running. Are you sure you want to close the ROM?";

    const bool result = DialogService::show_ask_dialog(VIEW_DLG_CLOSE_ROM_WARNING, final_message, "Close ROM", true);

    return result;
}

void AppActions::update_core_fast_forward()
{
    Core::CoreSpeedMode effective_speed_mode = Core::CoreSpeedMode::Normal;

    if (g_main_ctx.fast_forward) effective_speed_mode = Core::CoreSpeedMode::FastForward;

    const auto cli_desired_speed_mode = CLI::desired_speed_mode();
    if (cli_desired_speed_mode != Core::CoreSpeedMode::Normal) effective_speed_mode = cli_desired_speed_mode;

    g_main_ctx.core_ctx->vr_set_speed_mode(effective_speed_mode);
}

void AppActions::load_rom_from_path(const std::filesystem::path &path)
{
    ThreadPool::submit_task([=] {
        const auto result = g_main_ctx.core_ctx->vr_start_rom(path);
        CoreUtils::show_error_dialog_for_result(result);
    });
}

#pragma region Action Callbacks

static void stub()
{
    DialogService::show_dialog("ActionManager::stub", "Stub", Core::CoreMessageTone::Error);
}

#pragma region File

static void load_rom_direct(const ActionManager::action_argument_map &params)
{
    const std::filesystem::path path = params.at("path");

    AppActions::load_rom_from_path(path);
}

static void load_rom()
{
    BetterEmulationLock lock;

    const auto path =
        FilePicker::show_open_dialog("o_rom", g_main_ctx.hwnd, "*.n64;*.z64;*.v64;*.rom;*.bin;*.zip;*.usa;*.eur;*.jap");

    if (path.empty())
    {
        return;
    }

    ActionManager::invoke(AppActions::LOAD_ROM_DIRECT, false, true, {{"path", path.string()}});
}

static void load_recent_rom(size_t i)
{
    if (g_config.recent_rom_paths.size() <= i)
    {
        return;
    }

    const auto path = g_config.recent_rom_paths[i].string();

    ActionManager::invoke(AppActions::LOAD_ROM_DIRECT, false, true, {{"path", path}});
}

static void close_rom()
{
    if (!confirm_user_exit()) return;

    ThreadPool::submit_task(
        [] {
            const auto result = g_main_ctx.core_ctx->vr_close_rom(true);
            CoreUtils::show_error_dialog_for_result(result);
        },
        ASYNC_KEY_CLOSE_ROM);
}

static void reset_rom()
{
    const bool reset_will_continue_recording =
        g_config.core.is_reset_recording_enabled && g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Recording;

    if (!reset_will_continue_recording && !confirm_user_exit()) return;

    ThreadPool::submit_task(
        [] {
            const auto result = g_main_ctx.core_ctx->vr_reset_rom(false, true);
            CoreUtils::show_error_dialog_for_result(result);
        },
        ASYNC_KEY_RESET_ROM);
}

static void refresh_rombrowser()
{
    if (!g_main_ctx.core_ctx->vr_get_launched())
    {
        RomBrowser::build();
    }
}

static void exit_app()
{
    PostMessage(g_main_ctx.hwnd, WM_CLOSE, 0, 0);
}

#pragma endregion

#pragma region Emulation

static void pause_emu()
{
    // FIXME: While this is a beautiful and clean solution, there has to be a better way to handle this
    if (g_main_ctx.in_menu_loop)
    {
        if (g_main_ctx.paused_before_menu)
        {
            g_main_ctx.core_ctx->vr_resume_emu();
            g_main_ctx.paused_before_menu = false;
            return;
        }
        g_main_ctx.paused_before_menu = true;
        g_main_ctx.core_ctx->vr_pause_emu();
    }
    else
    {
        if (g_main_ctx.core_ctx->vr_get_paused())
        {
            g_main_ctx.core_ctx->vr_resume_emu();
            return;
        }
        g_main_ctx.core_ctx->vr_pause_emu();
    }
}

static void set_speed_modifier(int value)
{
    g_config.core.fps_modifier = value;
    g_main_ctx.core_ctx->vr_on_speed_modifier_changed();
    Messenger::broadcast<Messenger::Message::SpeedModifierChanged>(g_config.core.fps_modifier);
    g_main_ctx.dispatcher->post(AppConfig::save);
}

static void increment_speed(const int value)
{
    set_speed_modifier(std::clamp(g_config.core.fps_modifier + value, 5, 1000));
}

static void speed_down()
{
    increment_speed(-5);
}

static void speed_up()
{
    increment_speed(5);
}

static void speed_reset()
{
    set_speed_modifier(100);
}

static void frame_advance()
{
    g_main_ctx.fast_forward = false;
    AppActions::update_core_fast_forward();

    g_main_ctx.core_ctx->vr_frame_advance(1);
    g_main_ctx.core_ctx->vr_resume_emu();
}

static void multi_frame_advance_direct(const ActionManager::action_argument_map &params)
{
    const int32_t count = std::stoi(params.at("count"));

    if (count > 0)
    {
        g_main_ctx.core_ctx->vr_frame_advance(count);
    }
    else
    {
        ThreadPool::submit_task([=] {
            const auto result = g_main_ctx.core_ctx->vcr_begin_seek(std::to_string(count), true);
            CoreUtils::show_error_dialog_for_result(result);
        });
    }
    g_main_ctx.core_ctx->vr_resume_emu();
}

static void multi_frame_advance()
{
    ActionManager::invoke(AppActions::MULTI_FRAME_ADVANCE_DIRECT, false, true,
        {{"count", std::to_string(g_config.multi_frame_advance_count)}});
}

static void fastforward_enable()
{
    g_main_ctx.fast_forward = true;
    Messenger::broadcast<Messenger::Message::FastForwardNeedsUpdate>();
}

static void fastforward_disable()
{
    g_main_ctx.fast_forward = false;
    Messenger::broadcast<Messenger::Message::FastForwardNeedsUpdate>();
}

static bool fastforward_active()
{
    return g_main_ctx.fast_forward;
}

static void gs_button_enable()
{
    g_main_ctx.core_ctx->vr_set_gs_button(true);
    ActionManager::notify_active_changed(AppActions::GS_BUTTON);
}

static void gs_button_disable()
{
    g_main_ctx.core_ctx->vr_set_gs_button(false);
    ActionManager::notify_active_changed(AppActions::GS_BUTTON);
}

static bool gs_button_active()
{
    if (!g_main_ctx.core_ctx->vr_get_core_executing())
    {
        return false;
    }
    return g_main_ctx.core_ctx->vr_get_gs_button();
}

static int savestate_row_offset()
{
    return g_config.st_slot / SavestateSlots::slots_per_row * SavestateSlots::slots_per_row;
}

static void set_save_slot(int slot)
{
    g_config.st_slot = slot;
    Messenger::broadcast<Messenger::Message::SlotChanged>(static_cast<size_t>(slot));
    g_main_ctx.dispatcher->post(AppConfig::save);
}

static void move_savestate_row(int direction)
{
    set_save_slot((g_config.st_slot + direction * SavestateSlots::slots_per_row + SavestateSlots::slot_count) %
                  SavestateSlots::slot_count);
    ActionManager::notify_display_name_changed(AppActions::APP + ".emulation.*");
}

static void queue_slot_job(int slot, Core::CoreSTJob job)
{
    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([=] {
        g_main_ctx.core_ctx->st_do_file(get_st_with_slot_path(slot), job, nullptr, false);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
}

static void save_slot()
{
    auto slot = g_config.st_slot;
    if (g_config.increment_slot)
    {
        slot = savestate_row_offset() + (slot + 1) % SavestateSlots::slots_per_row;
        set_save_slot(slot);
    }
    queue_slot_job(slot, Core::CoreSTJob::Save);
}

static void load_slot()
{
    queue_slot_job(g_config.st_slot, Core::CoreSTJob::Load);
}

static void save_state_as()
{
    BetterEmulationLock lock;

    const auto path = FilePicker::show_save_dialog("s_savestate", g_main_ctx.hwnd, "*.st;*.savestate");
    if (path.empty())
    {
        return;
    }

    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([=] {
        (void)g_main_ctx.core_ctx->st_do_file(path, Core::CoreSTJob::Save, nullptr, false);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
}

static void load_state_as()
{
    BetterEmulationLock lock;

    const auto path = FilePicker::show_open_dialog("o_state", g_main_ctx.hwnd, "*.st;*.savestate;*.st?;*.st??");
    if (path.empty())
    {
        return;
    }

    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([=] {
        (void)g_main_ctx.core_ctx->st_do_file(path, Core::CoreSTJob::Load, nullptr, false);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
}

static void undo_load_state()
{
    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([=] {
        std::vector<uint8_t> buf{};
        g_main_ctx.core_ctx->st_get_undo_savestate(buf);

        if (buf.empty())
        {
            g_main_ctx.core_ctx->vr_wait_decrement();
            DialogService::show_notification(ViewNotificationId::undo_load_unavailable, "No load to undo", std::nullopt,
                Core::CoreMessageTone::Warn);
            return;
        }

        (void)g_main_ctx.core_ctx->st_do_memory(
            buf, Core::CoreSTJob::Load,
            [](const Core::CoreSTCallbackInfo &info, auto) {
                if (info.result == Core::CoreResult::Res_Ok)
                {
                    return;
                }

                if (info.result == Core::CoreResult::Res_Cancelled)
                {
                    return;
                }

                DialogService::show_notification(ViewNotificationId::undo_load_failed, "Failed to undo load",
                    std::nullopt, Core::CoreMessageTone::Error);
            },
            false);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
}

static void multi_frame_advance_increment()
{
    g_config.multi_frame_advance_count++;
    if (g_config.multi_frame_advance_count == 0)
    {
        g_config.multi_frame_advance_count++;
    }
    Messenger::broadcast<Messenger::Message::MultiFrameAdvanceCountChanged>();
    g_main_ctx.dispatcher->post(AppConfig::save);
}

static void multi_frame_advance_decrement()
{
    g_config.multi_frame_advance_count--;
    if (g_config.multi_frame_advance_count == 0)
    {
        g_config.multi_frame_advance_count--;
    }
    Messenger::broadcast<Messenger::Message::MultiFrameAdvanceCountChanged>();
    g_main_ctx.dispatcher->post(AppConfig::save);
}

static void multi_frame_advance_reset()
{
    g_config.multi_frame_advance_count = AppConfig::default_config().multi_frame_advance_count;
    Messenger::broadcast<Messenger::Message::MultiFrameAdvanceCountChanged>();
    g_main_ctx.dispatcher->post(AppConfig::save);
}

#pragma endregion

#pragma region Options

static void show_plugin_settings_dialog(const std::unique_ptr<Plugin> &plugin)
{
    BetterEmulationLock lock;

    if (plugin != nullptr)
    {
        plugin->config(g_main_ctx.hwnd);
    }
}

static void show_video_plugin_settings()
{
    show_plugin_settings_dialog(Plugin::create(g_config.selected_video_plugin, Plugin::Type::Video).second);
}

static void show_audio_plugin_settings()
{
    show_plugin_settings_dialog(Plugin::create(g_config.selected_audio_plugin, Plugin::Type::Audio).second);
}

static void show_input_plugin_settings()
{
    show_plugin_settings_dialog(Plugin::create(g_config.selected_input_plugin, Plugin::Type::Input).second);
}

static void show_rsp_plugin_settings()
{
    show_plugin_settings_dialog(Plugin::create(g_config.selected_rsp_plugin, Plugin::Type::RSP).second);
}

static void toggle_statusbar()
{
    g_config.is_statusbar_enabled ^= true;
    Statusbar::set_visible(g_config.is_statusbar_enabled);
    g_main_ctx.dispatcher->post(AppConfig::save);
}

static void show_settings_dialog()
{
    BetterEmulationLock lock;
    ConfigDialog::show_app_settings();
}

#pragma endregion

#pragma region Movie

static void start_movie_recording_direct(const ActionManager::action_argument_map &params)
{
    const std::filesystem::path path = params.at("path");
    const uint16_t start_flag = static_cast<uint16_t>(std::stoul(params.at("start_flag")));
    const std::string author = params.at("author");
    const std::string description = params.at("description");

    if (path.empty())
    {
        return;
    }

    const auto file_info = g_main_ctx.core_ctx->vcr_get_generated_file_info(path, start_flag);
    const auto any_file_exists = std::filesystem::exists(file_info.movie_path) ||
                                 (!file_info.st_path.empty() && std::filesystem::exists(file_info.st_path)) ||
                                 (!file_info.cht_path.empty() && std::filesystem::exists(file_info.cht_path));
    if (any_file_exists)
    {
        const auto overwrite = DialogService::show_ask_dialog(VIEW_DLG_MOVIE_OVERWRITE_WARNING,
            "The specified movie file (or one of its accompanying files) already exists. Do you want to overwrite it?",
            "Overwrite Movie", true, g_main_ctx.hwnd);
        if (!overwrite) return;
    }

    g_main_ctx.core_ctx->vr_wait_increment();
    g_main_ctx.core.submit_task([=] {
        auto vcr_result = g_main_ctx.core_ctx->vcr_start_record(path, start_flag, author, description);
        g_main_ctx.core_ctx->vr_wait_decrement();
        if (!CoreUtils::show_error_dialog_for_result(vcr_result))
        {
            g_main_ctx.dispatcher->post([author] {
                if (g_config.last_movie_author == author) return;

                g_config.last_movie_author = author;
                AppConfig::save();
            });
        }
    });
}
static void start_movie_recording()
{
    BetterEmulationLock lock;

    auto movie_dialog_result = MovieDialog::show(false);

    if (movie_dialog_result.path.empty())
    {
        return;
    }

    ActionManager::invoke(AppActions::START_MOVIE_RECORDING_DIRECT, false, true,
        {
            {"path", movie_dialog_result.path.string()},
            {"start_flag", std::to_string(movie_dialog_result.start_flag)},
            {"author", movie_dialog_result.author},
            {"description", movie_dialog_result.description},
        });
}

static void continue_movie_recording()
{
    g_main_ctx.core_ctx->vr_wait_increment();
    g_main_ctx.core.submit_task([] {
        const auto result = g_main_ctx.core_ctx->vcr_continue_recording();
        g_main_ctx.core_ctx->vr_wait_decrement();
        CoreUtils::show_error_dialog_for_result(result);
    });
}

static void branch_movie()
{
    g_main_ctx.core_ctx->vr_wait_increment();
    g_main_ctx.core.submit_task([] {
        const auto result = g_main_ctx.core_ctx->vcr_branch_movie();
        g_main_ctx.core_ctx->vr_wait_decrement();
        CoreUtils::show_error_dialog_for_result(result);
    });
}

static void start_movie_playback_direct(const ActionManager::action_argument_map &params)
{
    const auto path = params.at("path");
    const auto author = params.at("author");
    const auto description = params.at("description");

    g_main_ctx.core_ctx->vcr_replace_author_info(path, author.empty() ? std::nullopt : std::optional(author),
        description.empty() ? std::nullopt : std::optional(description));

    ThreadPool::submit_task([=] {
        const auto result = g_main_ctx.core_ctx->vcr_start_playback(path);
        CoreUtils::show_error_dialog_for_result(result);
    });
}

static void start_movie_playback()
{
    BetterEmulationLock lock;

    auto result = MovieDialog::show(true);

    if (result.path.empty())
    {
        return;
    }

    g_main_ctx.core_ctx->vcr_replace_author_info(result.path, result.author, result.description);

    ActionManager::invoke(AppActions::START_MOVIE_PLAYBACK_DIRECT, false, true,
        {
            {"path", result.path.string()},
            {"author", ""},
            {"description", ""},
        });
}

static void stop_movie()
{
    g_main_ctx.core_ctx->vr_wait_increment();
    g_main_ctx.core.submit_task([] {
        g_main_ctx.core_ctx->vcr_stop_all();
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
}

static void create_movie_backup()
{
    const auto result = g_main_ctx.core_ctx->vcr_write_backup();
    CoreUtils::show_error_dialog_for_result(result);
}

static void load_recent_movie(size_t i)
{
    if (g_config.recent_movie_paths.size() <= i)
    {
        return;
    }

    const auto path = g_config.recent_movie_paths[i].string();

    AppActions::set_movie_readonly(true);

    ActionManager::invoke(AppActions::START_MOVIE_PLAYBACK_DIRECT, false, true,
        {
            {"path", path},
            {"author", ""},
            {"description", ""},
        });
}

static void toggle_movie_loop()
{
    g_config.core.is_movie_loop_enabled ^= true;
    Messenger::broadcast<Messenger::Message::MovieLoopChanged>((bool)g_config.core.is_movie_loop_enabled);
    g_main_ctx.dispatcher->post(AppConfig::save);
}

void AppActions::set_movie_readonly(bool readonly)
{
    if (g_config.core.vcr_readonly == readonly) return;

    g_config.core.vcr_readonly = readonly;
    Messenger::broadcast<Messenger::Message::ReadonlyChanged>(readonly);
    g_main_ctx.dispatcher->post(AppConfig::save);
}

static void toggle_readonly()
{
    AppActions::set_movie_readonly(!g_config.core.vcr_readonly);
}

static void toggle_wait_at_movie_end()
{
    g_config.core.wait_at_movie_end ^= true;
    ActionManager::notify_active_changed(AppActions::WAIT_AT_MOVIE_END);
    g_main_ctx.dispatcher->post(AppConfig::save);
}

static void toggle_overwrite_in_place()
{
    g_config.core.vcr_overwrite_in_place = !g_config.core.vcr_overwrite_in_place;
    ActionManager::notify_active_changed(AppActions::OVERWRITE_IN_PLACE);
    g_main_ctx.dispatcher->post(AppConfig::save);
}

#pragma endregion

#pragma region Utilities

static void show_ram_start()
{
    BetterEmulationLock lock;

    const auto ram_start_str = std::format("{:#018x}", reinterpret_cast<std::uintptr_t>(g_main_ctx.core_ctx->rdram));

    const auto str = std::format("The RAM start is {}.\r\nHow would you like to proceed?", ram_start_str);

    const auto result = DialogService::show_multiple_choice_dialog(
        VIEW_DLG_RAMSTART, {"Copy STROOP config line", "Close"}, str, "Core Information", Core::CoreMessageTone::Info);

    if (result == 0)
    {
        const auto exe_path = IOUtils::exe_path();
        const auto rdram = reinterpret_cast<std::uintptr_t>(g_main_ctx.core_ctx->rdram);
        const auto module_base = reinterpret_cast<std::uintptr_t>(GetModuleHandle(nullptr));
        const bool in_module = rdram >= module_base && rdram - module_base <= UINT32_MAX;

        const auto ram_start = in_module ? std::format("{:#010x}", rdram - module_base) : ram_start_str;
        const auto dll_attribute =
            in_module ? std::format(" offsetDll=\"{}\"", exe_path.filename().string()) : std::string();

        const auto stroop_line = std::format("<Emulator name=\"Mupen 5.0 RR\" processName=\"{}\" ramStart=\"{}\"{} "
                                             "endianness=\"little\" autoDetect=\"true\"/>",
            exe_path.stem().string(), ram_start, dll_attribute);
        copy_to_clipboard(g_main_ctx.hwnd, stroop_line, *g_view_logger);
    }
}

static void show_statistics()
{
    BetterEmulationLock lock;

    auto str = std::format("Total playtime: {}\r\nTotal rerecords: {}",
        format_duration(g_config.core.total_frames / 30), g_config.core.total_rerecords);

    MessageBox(g_main_ctx.hwnd, str.c_str(), "Statistics", MB_ICONINFORMATION);
}

static void stop_tracelog()
{
    if (g_main_ctx.core_ctx->tl_active())
    {
        g_main_ctx.core_ctx->tl_stop();
    }
}

static void start_tracelog()
{
    stop_tracelog();

    auto path = FilePicker::show_save_dialog("s_tracelog", g_main_ctx.hwnd, "*.log");

    if (path.empty())
    {
        return;
    }

    auto result = MessageBox(g_main_ctx.hwnd, "Should the trace log be generated in a binary format?", "Trace Logger",
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON1);

    g_main_ctx.core_ctx->tl_start(path, result == IDYES, false);
}

static void show_command_palette()
{
    BetterEmulationLock lock;
    CommandPalette::show();
}

static void show_cheat_dialog()
{
    BetterEmulationLock lock;
    Cheats::show();
}

static void seek_direct(const ActionManager::action_argument_map &params)
{
    const auto frame_str = params.at("frame");

    ThreadPool::submit_task([=] {
        const auto result = g_main_ctx.core_ctx->vcr_begin_seek(frame_str, true);
        CoreUtils::show_error_dialog_for_result(result);
    });
}

static void show_seek_dialog()
{
    BetterEmulationLock lock;
    Seeker::show();
}

static void show_piano_roll()
{
    PianoRoll::show();
}

static void screenshot()
{
    PluginUtil::screenshot(AppConfig::screenshot_directory());
}

static void start_capture_direct(const ActionManager::action_argument_map &params)
{
    const auto path = params.at("path");
    const auto ask_preset = params.at("ask_preset") == "1";

    CaptureManager::start_capture(path, g_config.encoder_type, ask_preset);
}

static void start_capture_normal()
{
    BetterEmulationLock lock;

    auto path = FilePicker::show_save_dialog("s_capture", g_main_ctx.hwnd, "*.avi;*.mp4");
    if (path.empty())
    {
        return;
    }

    ActionManager::invoke(AppActions::VIDEO_CAPTURE_START_DIRECT, false, true,
        {
            {"path", path.string()},
            {"ask_preset", "1"},
        });
}

static void start_capture_from_preset()
{
    BetterEmulationLock lock;

    auto path = FilePicker::show_save_dialog("s_capture", g_main_ctx.hwnd, "*.avi;*.mp4");
    if (path.empty())
    {
        return;
    }

    ActionManager::invoke(AppActions::VIDEO_CAPTURE_START_DIRECT, false, true,
        {
            {"path", path.string()},
            {"ask_preset", "0"},
        });
}

static void stop_capture()
{
    CaptureManager::stop_capture();
}

#pragma endregion

#pragma region Help

static void check_for_updates(const bool manual)
{
    ThreadPool::submit_task([=] { UpdateChecker::check(manual); });
}

static void check_for_updates_manual()
{
    check_for_updates(true);
}

static void show_about_dialog()
{
    BetterEmulationLock lock;
    const auto msg = "Mupen64 - Advanced N64 TASing emulator."
                     "\r\n"
                     "\r\n"
                     "Copyright ©️ 2027"
                     "\r\n"
                     "Mupen64 maintainers, contributors, and original authors (Hacktarux, ShadowPrince, linker).";
    const auto result = DialogService::show_multiple_choice_dialog(
        VIEW_DLG_ABOUT, {"Website", "OK"}, msg, "About", Core::CoreMessageTone::Info);

    if (result == 0)
    {
        ShellExecute(0, 0, "https://mupen64.com", 0, 0, SW_SHOW);
    }
}

#pragma endregion

#pragma region Lua Script

static void load_script_direct(const ActionManager::action_argument_map &params)
{
    const std::filesystem::path path = params.at("path");

    LuaDialog::start_and_add_if_needed(path);
}

static void show_lua_dialog()
{
    LuaDialog::show();
}

static void load_recent_script(size_t i)
{
    if (g_config.recent_lua_script_paths.size() <= i)
    {
        return;
    }

    const auto path = g_config.recent_lua_script_paths[i].string();

    ActionManager::invoke(AppActions::LOAD_SCRIPT_DIRECT, false, true, {{"path", path}});
}

static void stop_all_lua_scripts()
{
    LuaDialog::stop_all();
}

static void close_all_lua_scripts()
{
    LuaDialog::close_all();
}

#pragma endregion

#pragma endregion

#pragma region Enabled Getters

static bool enable_when_emu_launched()
{
    return g_main_ctx.core_ctx->vr_get_launched();
}

static bool disable_when_emu_launched()
{
    return !g_main_ctx.core_ctx->vr_get_launched();
}

static bool enable_when_emu_launched_and_vcr_active()
{
    return g_main_ctx.core_ctx->vr_get_launched() && g_main_ctx.core_ctx->vcr_get_task() != Core::CoreVCRTask::Idle;
}

static bool enable_during_playback()
{
    const auto task = g_main_ctx.core_ctx->vcr_get_task();
    return g_main_ctx.core_ctx->vr_get_launched() &&
           (task == Core::CoreVCRTask::Playback || task == Core::CoreVCRTask::StartPlaybackFromReset ||
               task == Core::CoreVCRTask::StartPlaybackFromSnapshot);
}

static bool enable_when_emu_launched_and_capturing()
{
    return g_main_ctx.core_ctx->vr_get_launched() && CaptureManager::is_capturing();
}

static bool enable_when_emu_launched_and_core_is_pure_interpreter()
{
    return g_main_ctx.core_ctx->vr_get_launched() && g_config.core.core_type == 2;
}

static bool enable_when_tracelog_active()
{
    return g_main_ctx.core_ctx->tl_active();
}

static bool always_enabled()
{
    return true;
}

#pragma endregion

static void associate_app_hotkey(const std::string &path, Hotkey hotkey)
{
    hotkey.context = "window.builtin.main|window.lua.*";

    for (auto *hotkeys : {&g_config.hotkeys, &g_config.inital_hotkeys})
    {
        auto &existing = hotkeys->at(path);
        if (existing.context == "window.builtin.main") existing.context = hotkey.context;
    }

    const bool success = ActionManager::associate_hotkey(path, hotkey, false);
    need(success, std::format("Failed to associate hotkey for path '{}'.", path));
}

static void add_action_with_up(const std::string &path, const Hotkey &default_hotkey,
    const std::function<void()> &on_press, const std::function<void()> &on_release,
    const std::function<bool()> &get_enabled = {}, const std::function<bool()> &get_active = {},
    const std::function<std::string()> &get_display_name = {}, bool has_separator = false, bool menu_hidden = false)
{
    bool success = ActionManager::add({
        .path = path,
        .on_press = [=](const auto &) { on_press(); },
        .on_release = on_release,
        .get_display_name = get_display_name,
        .get_enabled = get_enabled,
        .get_active = get_active,
        .presentation = {.has_separator = has_separator, .menu_hidden = menu_hidden},
    });
    need(success, std::format("Failed to add action for path '{}'.", path));

    associate_app_hotkey(path, default_hotkey);
}

static void add_action(const std::string &path, const Hotkey &default_hotkey, const std::function<void()> &callback,
    const std::function<bool()> &get_enabled = {}, const std::function<bool()> &get_active = {},
    const std::function<std::string()> &get_display_name = {}, bool has_separator = false, bool menu_hidden = false)
{
    add_action_with_up(
        path, default_hotkey, callback, nullptr, get_enabled, get_active, get_display_name, has_separator, menu_hidden);
}

static void add_action(const std::string &path,
    const std::function<void(const ActionManager::action_argument_map &)> &callback,
    const std::vector<ActionManager::ActionParam> &params, const std::function<bool()> &get_enabled = {},
    const std::function<bool()> &get_active = {}, const std::function<std::string()> &get_display_name = {},
    bool has_separator = false, bool menu_hidden = false)
{
    bool success = ActionManager::add({
        .path = path,
        .params = params,
        .on_press = callback,
        .get_display_name = get_display_name,
        .get_enabled = get_enabled,
        .get_active = get_active,
        .presentation = {.has_separator = has_separator, .menu_hidden = menu_hidden},
    });
    need(success, std::format("Failed to add action for path '{}'.", path));

    associate_app_hotkey(path, Hotkey::make_empty());
}

static void generate_path_recent_menu(const std::string &base_path, const Hotkey &load_first_hotkey,
    std::vector<std::filesystem::path> *paths, bool *frozen, const std::function<void(size_t)> &callback)
{
    const auto reset_action = std::format("{}.reset", base_path);
    const auto freeze_action = std::format("{}.freeze", base_path);

    I18n::get().add(reset_action, "Reset", std::string(app_locale));
    I18n::get().add(freeze_action, "Freeze", std::string(app_locale));

    const auto reset_list = [=] {
        paths->clear();
        ActionManager::notify_display_name_changed(std::format("{}.*", base_path));
        g_main_ctx.dispatcher->post(AppConfig::save);
    };

    const auto toggle_frozen = [=] {
        *frozen = !*frozen;
        ActionManager::notify_active_changed(freeze_action);
        g_main_ctx.dispatcher->post(AppConfig::save);
    };

    const auto get_frozen = [=] { return *frozen; };

    ActionManager::set_presentation_parameters(base_path, {.has_separator = true});
    add_action(reset_action, Hotkey::make_empty(), reset_list);
    add_action(freeze_action, Hotkey::make_empty(), toggle_frozen, always_enabled, get_frozen, {}, true);

    for (size_t i = 0; i < RecentMenu::MAX_RECENT_ITEMS; ++i)
    {
        const auto get_display_name = [=] -> std::string {
            if (paths->size() > i)
            {
                return paths->at(i).filename().string();
            }
            return "(nothing)";
        };

        const auto path = std::format("{}.load-recent-item-{}", base_path, i + 1);
        I18n::get().add(path, std::format("Load Recent Item {}", i + 1), std::string(app_locale));

        Hotkey hotkey = i == 0 ? load_first_hotkey : Hotkey::make_empty();

        add_action(path, hotkey, [=] { callback(i); }, {}, {}, get_display_name);
    }
}

void AppActions::init()
{
    Messenger::subscribe<Messenger::Message::EmuLaunchedChanged>(
        [=](const auto &) { g_main_ctx.dispatcher->post([] { ActionManager::notify_enabled_changed(APP + ".*"); }); });
    Messenger::subscribe<Messenger::Message::EmuPausedChanged>(
        [=](const auto &) { g_main_ctx.dispatcher->post([] { ActionManager::notify_active_changed(PAUSE); }); });
    Messenger::subscribe<Messenger::Message::FastForwardNeedsUpdate>(
        [=] { g_main_ctx.dispatcher->post([] { ActionManager::notify_active_changed(FAST_FORWARD); }); });
    Messenger::subscribe<Messenger::Message::CapturingChanged>([=](const auto &) {
        g_main_ctx.dispatcher->post([] { ActionManager::notify_enabled_changed(VIDEO_CAPTURE + ".*"); });
    });
    Messenger::subscribe<Messenger::Message::StatusbarVisibilityChanged>(
        [=](const auto &) { g_main_ctx.dispatcher->post([] { ActionManager::notify_active_changed(STATUSBAR); }); });
    Messenger::subscribe<Messenger::Message::MovieLoopChanged>([=](const auto &) {
        g_main_ctx.dispatcher->post([] { ActionManager::notify_active_changed(LOOP_MOVIE_PLAYBACK); });
    });
    Messenger::subscribe<Messenger::Message::ReadonlyChanged>(
        [=](const auto &) { g_main_ctx.dispatcher->post([] { ActionManager::notify_active_changed(READONLY); }); });
    Messenger::subscribe<Messenger::Message::TaskChanged>([=](const auto &) {
        g_main_ctx.dispatcher->post([] {
            ActionManager::notify_enabled_changed(STOP_MOVIE);
            ActionManager::notify_enabled_changed(CONTINUE_MOVIE_RECORDING);
            ActionManager::notify_enabled_changed(BRANCH_MOVIE);
            ActionManager::notify_enabled_changed(CREATE_MOVIE_BACKUP);
            ActionManager::notify_enabled_changed(SEEK_TO_DIRECT);
            ActionManager::notify_enabled_changed(SEEK_TO);
        });
    });
    Messenger::subscribe<Messenger::Message::SlotChanged>([=](const auto &) {
        g_main_ctx.dispatcher->post([] { ActionManager::notify_active_changed(SELECT_SLOT + ".*"); });
    });
}

void AppActions::add()
{
    Locales::register_app_actions();
    ActionManager::begin_batch_work();

    add_action(LOAD_ROM_DIRECT, load_rom_direct,
        std::vector<ActionManager::ActionParam>{
            {.key = "path", .name = "Path", .validator = Validators::rom_path},
        },
        {}, {}, {}, false, true);
    add_action(LOAD_ROM, Hotkey(*HotkeyUtils::vk_to_trigger('O'), true), load_rom);
    add_action(CLOSE_ROM, Hotkey(*HotkeyUtils::vk_to_trigger('W'), true), close_rom, enable_when_emu_launched);
    add_action(RESET_ROM, Hotkey(*HotkeyUtils::vk_to_trigger('R'), true), reset_rom, enable_when_emu_launched);
    add_action(
        REFRESH_ROM_LIST, Hotkey(*HotkeyUtils::vk_to_trigger(VK_F5), true), refresh_rombrowser, {}, {}, {}, true);
    generate_path_recent_menu(RECENT_ROMS, Hotkey(*HotkeyUtils::vk_to_trigger('O'), true, true),
        &g_config.recent_rom_paths, &g_config.is_recent_rom_paths_frozen, load_recent_rom);
    add_action(EXIT, Hotkey(*HotkeyUtils::vk_to_trigger(VK_F4), false, false, true), exit_app);

    add_action(PAUSE, Hotkey(*HotkeyUtils::vk_to_trigger(VK_PAUSE)), pause_emu, enable_when_emu_launched);
    add_action(SPEED_DOWN, Hotkey(*HotkeyUtils::vk_to_trigger(VK_OEM_MINUS)), speed_down, enable_when_emu_launched);
    add_action(SPEED_UP, Hotkey(*HotkeyUtils::vk_to_trigger(VK_OEM_PLUS)), speed_up, enable_when_emu_launched);
    add_action(
        SPEED_RESET, Hotkey(*HotkeyUtils::vk_to_trigger(VK_OEM_PLUS), true), speed_reset, enable_when_emu_launched);
    add_action_with_up(FAST_FORWARD, Hotkey(*HotkeyUtils::vk_to_trigger(VK_TAB)), fastforward_enable,
        fastforward_disable, enable_when_emu_launched, fastforward_active);
    add_action_with_up(GS_BUTTON, Hotkey(*HotkeyUtils::vk_to_trigger('G')), gs_button_enable, gs_button_disable,
        enable_when_emu_launched, gs_button_active, {}, true);
    add_action(FRAME_ADVANCE, Hotkey(*HotkeyUtils::vk_to_trigger(VK_OEM_5)), frame_advance, enable_when_emu_launched);
    add_action(MULTI_FRAME_ADVANCE_DIRECT, multi_frame_advance_direct,
        {{.key = "count", .name = "Frame Count", .validator = Validators::int32_t}}, enable_when_emu_launched, {}, {},
        false, true);
    add_action(MULTI_FRAME_ADVANCE, Hotkey(*HotkeyUtils::vk_to_trigger(VK_OEM_5), true), multi_frame_advance,
        enable_when_emu_launched);
    add_action(MULTI_FRAME_ADVANCE_DECREMENT, Hotkey(*HotkeyUtils::vk_to_trigger('Q'), true),
        multi_frame_advance_decrement, enable_when_emu_launched);
    add_action(MULTI_FRAME_ADVANCE_INCREMENT, Hotkey(*HotkeyUtils::vk_to_trigger('E'), true),
        multi_frame_advance_increment, enable_when_emu_launched);
    add_action(MULTI_FRAME_ADVANCE_RESET, Hotkey(*HotkeyUtils::vk_to_trigger('E'), true, true),
        multi_frame_advance_reset, enable_when_emu_launched, {}, {}, true);
    add_action(SAVE_CURRENT_SLOT, Hotkey(*HotkeyUtils::vk_to_trigger('I')), save_slot, enable_when_emu_launched);
    add_action(SAVE_STATE_FILE, Hotkey::make_empty(), save_state_as, enable_when_emu_launched, {}, {}, true);
    add_action(LOAD_CURRENT_SLOT, Hotkey(*HotkeyUtils::vk_to_trigger('P')), load_slot, enable_when_emu_launched);
    add_action(LOAD_STATE_FILE, Hotkey::make_empty(), load_state_as, enable_when_emu_launched, {}, {}, true);
    for (int i = 0; i < SavestateSlots::slots_per_row; ++i)
    {
        const int32_t save_key = i < 9 ? '1' + i : '0';
        const int32_t load_key = VK_F1 + i;

        const auto do_work = [=](const Core::CoreSTJob job) {
            const auto slot = savestate_row_offset() + i;
            set_save_slot(slot);
            queue_slot_job(slot, job);
        };

        const auto save = [=] { do_work(Core::CoreSTJob::Save); };

        const auto load = [=] { do_work(Core::CoreSTJob::Load); };

        auto visual_slot = i + 1;
        const auto save_path = std::vformat(SAVE_SLOT_X, std::make_format_args(visual_slot));
        const auto load_path = std::vformat(LOAD_SLOT_X, std::make_format_args(visual_slot));
        I18n::get().add(save_path, std::format("Save Slot {}", visual_slot), std::string(app_locale));
        I18n::get().add(load_path, std::format("Load Slot {}", visual_slot), std::string(app_locale));
        add_action(save_path, Hotkey(*HotkeyUtils::vk_to_trigger(save_key), false, true), save,
            enable_when_emu_launched, {},
            [=] { return std::format("Save Slot {}", savestate_row_offset() + visual_slot); });
        add_action(load_path, Hotkey(*HotkeyUtils::vk_to_trigger(load_key)), load, enable_when_emu_launched, {},
            [=] { return std::format("Load Slot {}", savestate_row_offset() + visual_slot); });
    }
    for (int i = 0; i < SavestateSlots::slots_per_row; ++i)
    {
        const int32_t key = i < 9 ? '1' + i : '0';

        const auto get_active = [=] { return g_config.st_slot % SavestateSlots::slots_per_row == i; };

        const auto set_slot = [=] { set_save_slot(savestate_row_offset() + i); };

        auto visual_slot = i + 1;
        const auto slot_path = std::vformat(SELECT_SLOT_X, std::make_format_args(visual_slot));
        I18n::get().add(slot_path, std::format("Slot {}", visual_slot), std::string(app_locale));
        add_action(slot_path, Hotkey(*HotkeyUtils::vk_to_trigger(key)), set_slot, enable_when_emu_launched, get_active,
            [=] { return std::format("Slot {}", savestate_row_offset() + visual_slot); });
    }
    add_action(
        SAVESTATE_ROW_DOWN, Hotkey(*HotkeyUtils::vk_to_trigger(VK_DOWN), false, true), [] { move_savestate_row(-1); },
        enable_when_emu_launched);
    add_action(
        SAVESTATE_ROW_UP, Hotkey(*HotkeyUtils::vk_to_trigger(VK_UP), false, true), [] { move_savestate_row(1); },
        enable_when_emu_launched);
    add_action(
        UNDO_LOAD_STATE, Hotkey(*HotkeyUtils::vk_to_trigger('Z'), true), undo_load_state, enable_when_emu_launched);
    add_action(VIDEO_SETTINGS, Hotkey::make_empty(), show_video_plugin_settings);
    add_action(AUDIO_SETTINGS, Hotkey::make_empty(), show_audio_plugin_settings);
    add_action(INPUT_SETTINGS, Hotkey::make_empty(), show_input_plugin_settings);
    add_action(RSP_SETTINGS, Hotkey::make_empty(), show_rsp_plugin_settings);
    ActionManager::set_presentation_parameters(APP + ".options.plugin-settings", {.has_separator = true});
    add_action(
        STATUSBAR, Hotkey(*HotkeyUtils::vk_to_trigger('S'), false, false, true), toggle_statusbar,
        disable_when_emu_launched, [] { return g_config.is_statusbar_enabled; }, {}, true);
    add_action(SETTINGS, Hotkey(*HotkeyUtils::vk_to_trigger('S'), true), show_settings_dialog);

    add_action(START_MOVIE_RECORDING_DIRECT, start_movie_recording_direct,
        std::vector<ActionManager::ActionParam>{
            {.key = "path", .name = "Path", .validator = Validators::nonempty},
            {.key = "start_flag", .name = "Start Flag", .validator = Validators::int32_t},
            {.key = "author", .name = "Author (optional)", .validator = Validators::none},
            {.key = "description", .name = "Description (optional)", .validator = Validators::none},
        },
        enable_when_emu_launched, {}, {}, false, true);
    add_action(START_MOVIE_RECORDING, Hotkey(*HotkeyUtils::vk_to_trigger('R'), true, true), start_movie_recording,
        enable_when_emu_launched);
    add_action(START_MOVIE_PLAYBACK_DIRECT, start_movie_playback_direct,
        std::vector<ActionManager::ActionParam>{
            {.key = "path", .name = "Path", .validator = Validators::existing_path},
            {.key = "author", .name = "Author (optional)", .validator = Validators::none},
            {.key = "description", .name = "Description (optional)", .validator = Validators::none},
        },
        {}, {}, {}, false, true);
    add_action(START_MOVIE_PLAYBACK, Hotkey(*HotkeyUtils::vk_to_trigger('P'), true, true), start_movie_playback);
    add_action(CONTINUE_MOVIE_RECORDING, Hotkey::make_empty(), continue_movie_recording, enable_during_playback);
    add_action(BRANCH_MOVIE, Hotkey::make_empty(), branch_movie, enable_when_emu_launched_and_vcr_active, {}, {}, true);
    add_action(STOP_MOVIE, Hotkey(*HotkeyUtils::vk_to_trigger('C'), true, true), stop_movie,
        enable_when_emu_launched_and_vcr_active);
    add_action(CREATE_MOVIE_BACKUP, Hotkey(*HotkeyUtils::vk_to_trigger('B'), true, true), create_movie_backup,
        enable_when_emu_launched_and_vcr_active, {}, {}, true);
    generate_path_recent_menu(RECENT_MOVIES, Hotkey(*HotkeyUtils::vk_to_trigger('T'), true, true),
        &g_config.recent_movie_paths, &g_config.is_recent_movie_paths_frozen, load_recent_movie);
    add_action(LOOP_MOVIE_PLAYBACK, Hotkey(*HotkeyUtils::vk_to_trigger('L'), false, true), toggle_movie_loop,
        always_enabled, [] { return g_config.core.is_movie_loop_enabled; });
    add_action(READONLY, Hotkey(*HotkeyUtils::vk_to_trigger('R'), false, true), toggle_readonly, always_enabled,
        [] { return g_config.core.vcr_readonly; });
    add_action(OVERWRITE_IN_PLACE, Hotkey::make_empty(), toggle_overwrite_in_place, always_enabled,
        [] { return g_config.core.vcr_overwrite_in_place; });
    add_action(WAIT_AT_MOVIE_END, Hotkey::make_empty(), toggle_wait_at_movie_end, always_enabled,
        [] { return g_config.core.wait_at_movie_end; });

    add_action(COMMAND_PALETTE, Hotkey(*HotkeyUtils::vk_to_trigger('P'), true), show_command_palette, {}, {}, {}, true);
    add_action(PIANO_ROLL, Hotkey::make_empty(), show_piano_roll, enable_when_emu_launched);
    add_action(CHEATS, Hotkey::make_empty(), show_cheat_dialog, enable_when_emu_launched);
    add_action(SEEK_TO_DIRECT, seek_direct,
        std::vector<ActionManager::ActionParam>{
            {.key = "frame", .name = "Frame", .validator = Validators::seek_str},
        },
        enable_when_emu_launched_and_vcr_active, {}, {}, false, true);
    add_action(SEEK_TO, Hotkey(*HotkeyUtils::vk_to_trigger('G'), true), show_seek_dialog,
        enable_when_emu_launched_and_vcr_active);
    add_action(USAGE_STATISTICS, Hotkey::make_empty(), show_statistics, {}, {}, {}, true);
    add_action(CORE_INFORMATION, Hotkey::make_empty(), show_ram_start);
    add_action(START_TRACE_LOGGER, Hotkey::make_empty(), start_tracelog,
        enable_when_emu_launched_and_core_is_pure_interpreter);
    add_action(STOP_TRACE_LOGGER, Hotkey::make_empty(), stop_tracelog, enable_when_tracelog_active, {}, {}, true);
    add_action(VIDEO_CAPTURE_START_DIRECT, start_capture_direct,
        std::vector<ActionManager::ActionParam>{
            {.key = "path", .name = "Path", .validator = Validators::nonempty},
            {.key = "ask_preset", .name = "Ask for preset?", .validator = Validators::boolean},
        },
        enable_when_emu_launched, {}, {}, false, true);
    add_action(VIDEO_CAPTURE_START, Hotkey::make_empty(), start_capture_normal, enable_when_emu_launched);
    add_action(VIDEO_CAPTURE_START_PRESET, Hotkey::make_empty(), start_capture_from_preset, enable_when_emu_launched,
        {}, {}, true);
    add_action(
        VIDEO_CAPTURE_STOP, Hotkey::make_empty(), stop_capture, enable_when_emu_launched_and_capturing, {}, {}, true);
    add_action(SCREENSHOT, Hotkey(*HotkeyUtils::vk_to_trigger(VK_F12)), screenshot, enable_when_emu_launched);

    add_action(CHECK_FOR_UPDATES, Hotkey::make_empty(), check_for_updates_manual);
    add_action(ABOUT, Hotkey::make_empty(), show_about_dialog);

    add_action(LOAD_SCRIPT_DIRECT, load_script_direct,
        std::vector<ActionManager::ActionParam>{
            {.key = "path", .name = "Path", .validator = Validators::existing_path},
        },
        {}, {}, {}, false, true);
    add_action(SHOW_INSTANCES, Hotkey(*HotkeyUtils::vk_to_trigger('N'), true), show_lua_dialog, {}, {}, {}, true);
    generate_path_recent_menu(RECENT_SCRIPTS, Hotkey(*HotkeyUtils::vk_to_trigger('K'), true, true),
        &g_config.recent_lua_script_paths, &g_config.is_recent_scripts_frozen, load_recent_script);
    add_action(STOP_ALL, Hotkey::make_empty(), stop_all_lua_scripts);
    add_action(CLOSE_ALL, Hotkey(*HotkeyUtils::vk_to_trigger('W'), true, true), close_all_lua_scripts);

    ActionManager::end_batch_work();

    check_for_updates(false);
}
