/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/Hotkey.hpp"
#include "ini.h"
#include <Common.Views/App.hpp>

#include <Common/IOUtils.hpp>
#include <Common/StrUtils.hpp>

#include <Common.Views/Config.hpp>
#include <Common.Views/ConfigLegacy.hpp>
#include <Common.Views/IDialogService.hpp>
#include <Common.Views/Messages.hpp>
#include <Common.Views/SavestateSlots.hpp>
#include <Core/API.hpp>
#include <Common.Views/ActionManager.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <nlohmann/json.hpp>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

using nlohmann::json;

Config g_config;

#define CONFIG_FILE_NAME "config.json"

static std::unordered_map<std::string, size_t> get_merged_silent_mode_dialog_choices()
{
    const std::unordered_map<std::string, size_t> BASE_CHOICES = {
        {Core::CORE_DLG_FLOAT_EXCEPTION, 0},
        {Core::CORE_DLG_ST_HASH_MISMATCH, 0},
        {Core::CORE_DLG_ST_UNFREEZE_WARNING, 0},
        {Core::CORE_DLG_ST_NOT_FROM_MOVIE, 0},
        {Core::CORE_DLG_VCR_ROM_NAME_WARNING, 0},
        {Core::CORE_DLG_VCR_ROM_CCODE_WARNING, 0},
        {Core::CORE_DLG_VCR_ROM_CRC_WARNING, 0},
    };

    std::unordered_map<std::string, size_t> choices;
    for (const auto &pair : BASE_CHOICES) choices.insert(pair);
    for (const auto &pair : get_silent_mode_dialog_choices()) choices.insert(pair);
    return choices;
}

bool AppConfig::is_persistent_dialog_choice(std::string_view id)
{
    constexpr std::array<std::string_view, 1> allowed_ids = {DialogService::movie_association_id};
    return std::ranges::find(allowed_ids, id) != allowed_ids.end();
}

static void remove_session_dialog_choices(decltype(Config::dont_ask_again_dialog_choices) &choices)
{
    std::erase_if(choices, [](const auto &choice) { return !AppConfig::is_persistent_dialog_choice(choice.first); });
}

#pragma region JSON file parsing

// READING
// ==================

/**
 * @brief Ensures that the JSON matches the format expected by read/write functions.
 */
static void json_ensure_format(json &j)
{
    if (!j.is_object()) j = json::object();

    // setup key namespaces
    if (!j["core"].is_object()) j["core"] = json::object();
    if (!j["frontend"].is_object()) j["frontend"] = json::object();
}

template <class T> static json convert_to_json(const T &value)
{
    return json(value);
}

static json convert_to_json(const std::map<std::string, Hotkey> &value)
{
    return value | std::views::transform([](const std::pair<const std::string, Hotkey> &mapping) {
        const auto &hotkey = mapping.second;
        return std::pair(
            mapping.first, json::object({{"trigger", hotkey.trigger}, {"ctrl", hotkey.ctrl}, {"shift", hotkey.shift},
                               {"alt", hotkey.alt}, {"context", hotkey.context}}));
    }) | std::ranges::to<json::object_t>();
}

template <class T> static bool convert_from_json(const json &j, T &value)
{
    if (j.is_null()) return false;
    value = j.get<T>();
    return true;
}

static bool convert_from_json(const json &j, bool &value)
{
    if (j.is_null()) return false;
    // Older configs stored frontend flags as integers.
    value = j.is_number() ? j.get<int32_t>() != 0 : j.get<bool>();
    return true;
}

static bool convert_from_json(const json &j, std::map<std::string, Hotkey> &value)
{
    if (!j.is_object()) return false;

    value = j.get_ref<const json::object_t &>() |
            std::views::transform([](const std::pair<const std::string, json> &str_pair) {
                auto name = str_pair.first;
                const auto &hotkey_json = str_pair.second;
                auto hotkey = Hotkey{};

                // TODO: Remove in 1.6.0, this is just temporary
                const auto view_converted = app_json_to_hotkey(hotkey_json);
                if (view_converted)
                    hotkey = *view_converted;
                else
                    hotkey.trigger = hotkey_json["trigger"];

                hotkey.ctrl = hotkey_json["ctrl"];
                hotkey.shift = hotkey_json["shift"];
                hotkey.alt = hotkey_json["alt"];
                hotkey.context = hotkey_json.value("context", std::string("window.builtin.main"));

                return std::pair(std::move(name), hotkey);
            }) |
            std::ranges::to<std::map>();

    return true;
}

static void json_read_file(json &j)
{
    g_config = AppConfig::default_config();

#define CORE_VALUE(name) convert_from_json(j["core"][#name], g_config.core.name);
#define FRONTEND_VALUE(name) convert_from_json(j["frontend"][#name], g_config.name);

    CORE_VALUE(total_rerecords)
    CORE_VALUE(total_frames)
    CORE_VALUE(core_type)
    CORE_VALUE(fps_modifier)
    CORE_VALUE(rom_cache_size)
    CORE_VALUE(st_screenshot)
    CORE_VALUE(st_lz4)
    CORE_VALUE(is_movie_loop_enabled)
    CORE_VALUE(is_reset_recording_enabled)
    CORE_VALUE(seek_savestate_interval)
    CORE_VALUE(seek_savestate_max_count)
    CORE_VALUE(st_undo_load)
    CORE_VALUE(use_summercart)
    CORE_VALUE(wii_vc_emulation)
    CORE_VALUE(rcp_lag_emulation)
    CORE_VALUE(cpu_cf)
    CORE_VALUE(rcp_lag_factor)
    CORE_VALUE(float_exception_emulation)
    CORE_VALUE(accuracy_mode)
    CORE_VALUE(is_audio_delay_enabled)
    CORE_VALUE(is_compiled_jump_enabled)
    CORE_VALUE(vcr_readonly)
    CORE_VALUE(vcr_overwrite_in_place)
    CORE_VALUE(vcr_backups)
    CORE_VALUE(vcr_adjust_settings_for_sync)
    CORE_VALUE(vcr_write_extended_format)
    CORE_VALUE(wait_at_movie_end)
    CORE_VALUE(max_lag)

    FRONTEND_VALUE(ignored_version)
    FRONTEND_VALUE(theme)
    FRONTEND_VALUE(st_slot)
    FRONTEND_VALUE(is_unfocused_pause_enabled)
    FRONTEND_VALUE(is_statusbar_enabled)
    FRONTEND_VALUE(statusbar_scale_down)
    FRONTEND_VALUE(statusbar_scale_up)
    FRONTEND_VALUE(use_legacy_statusbar)
    FRONTEND_VALUE(statusbar_show_movie_vis)
    FRONTEND_VALUE(rom_directory)
    FRONTEND_VALUE(plugins_directory)
    FRONTEND_VALUE(saves_directory)
    FRONTEND_VALUE(screenshots_directory)
    FRONTEND_VALUE(backups_directory)
    FRONTEND_VALUE(recent_rom_paths)
    FRONTEND_VALUE(is_recent_rom_paths_frozen)
    FRONTEND_VALUE(recent_movie_paths)
    FRONTEND_VALUE(is_recent_movie_paths_frozen)
    FRONTEND_VALUE(is_rombrowser_recursion_enabled)
    FRONTEND_VALUE(capture_mode)
    FRONTEND_VALUE(stop_capture_at_movie_end)
    FRONTEND_VALUE(encoder_type)
    FRONTEND_VALUE(capture_delay)
    FRONTEND_VALUE(ffmpeg_options)
    FRONTEND_VALUE(ffmpeg_path)
    FRONTEND_VALUE(keep_default_working_directory)
    FRONTEND_VALUE(lua_script_path)
    FRONTEND_VALUE(recent_lua_script_paths)
    FRONTEND_VALUE(is_recent_scripts_frozen)
    FRONTEND_VALUE(piano_roll_constrain_edit_to_column)
    FRONTEND_VALUE(piano_roll_undo_stack_size)
    FRONTEND_VALUE(piano_roll_keep_selection_visible)
    FRONTEND_VALUE(piano_roll_keep_playhead_visible)
    FRONTEND_VALUE(selected_video_plugin)
    FRONTEND_VALUE(selected_audio_plugin)
    FRONTEND_VALUE(selected_input_plugin)
    FRONTEND_VALUE(selected_rsp_plugin)
    FRONTEND_VALUE(last_movie_type)
    FRONTEND_VALUE(last_movie_author)
    FRONTEND_VALUE(window_x)
    FRONTEND_VALUE(window_y)
    FRONTEND_VALUE(window_width)
    FRONTEND_VALUE(window_height)
    FRONTEND_VALUE(toast_mode)
    FRONTEND_VALUE(rombrowser_column_widths)
    FRONTEND_VALUE(rombrowser_sort_ascending)
    FRONTEND_VALUE(rombrowser_sorted_column)
    FRONTEND_VALUE(persistent_folder_paths)
    FRONTEND_VALUE(settings_tab)
    FRONTEND_VALUE(vcr_0_index)
    FRONTEND_VALUE(increment_slot)
    FRONTEND_VALUE(automatic_update_checking)
    FRONTEND_VALUE(silent_mode)
    FRONTEND_VALUE(seeker_value)
    FRONTEND_VALUE(multi_frame_advance_count)
    FRONTEND_VALUE(silent_mode_dialog_choices)
    FRONTEND_VALUE(dont_ask_again_dialog_choices)
    FRONTEND_VALUE(silenced_notifications)
    remove_session_dialog_choices(g_config.dont_ask_again_dialog_choices);
    FRONTEND_VALUE(trusted_lua_paths)
    FRONTEND_VALUE(lua_paths)
    FRONTEND_VALUE(hotkeys)
    FRONTEND_VALUE(inital_hotkeys)

#undef CORE_VALUE
#undef FRONTEND_VALUE

    // Older configs had separate options instead of the accuracy mode.
    if (j["core"]["accuracy_mode"].is_null())
    {
        int32_t c_eq_s_nan_accurate{}, accurate_rdp_completion{};
        convert_from_json(j["core"]["c_eq_s_nan_accurate"], c_eq_s_nan_accurate);
        convert_from_json(j["core"]["accurate_rdp_completion"], accurate_rdp_completion);
        if (c_eq_s_nan_accurate || accurate_rdp_completion) g_config.core.accuracy_mode = 1;
    }
}

static void json_write_file(json &j)
{
#define CORE_VALUE(name) j["core"][#name] = convert_to_json(g_config.core.name);
#define FRONTEND_VALUE(name) j["frontend"][#name] = convert_to_json(g_config.name);

    CORE_VALUE(total_rerecords)
    CORE_VALUE(total_frames)
    CORE_VALUE(core_type)
    CORE_VALUE(fps_modifier)
    CORE_VALUE(rom_cache_size)
    CORE_VALUE(st_screenshot)
    CORE_VALUE(st_lz4)
    CORE_VALUE(is_movie_loop_enabled)
    CORE_VALUE(is_reset_recording_enabled)
    CORE_VALUE(seek_savestate_interval)
    CORE_VALUE(seek_savestate_max_count)
    CORE_VALUE(st_undo_load)
    CORE_VALUE(use_summercart)
    CORE_VALUE(wii_vc_emulation)
    CORE_VALUE(rcp_lag_emulation)
    CORE_VALUE(cpu_cf)
    CORE_VALUE(rcp_lag_factor)
    CORE_VALUE(float_exception_emulation)
    CORE_VALUE(accuracy_mode)
    CORE_VALUE(is_audio_delay_enabled)
    CORE_VALUE(is_compiled_jump_enabled)
    CORE_VALUE(vcr_readonly)
    CORE_VALUE(vcr_overwrite_in_place)
    CORE_VALUE(vcr_backups)
    CORE_VALUE(vcr_adjust_settings_for_sync)
    CORE_VALUE(vcr_write_extended_format)
    CORE_VALUE(wait_at_movie_end)
    CORE_VALUE(max_lag)

    FRONTEND_VALUE(ignored_version)
    FRONTEND_VALUE(theme)
    FRONTEND_VALUE(st_slot)
    FRONTEND_VALUE(is_unfocused_pause_enabled)
    FRONTEND_VALUE(is_statusbar_enabled)
    FRONTEND_VALUE(statusbar_scale_down)
    FRONTEND_VALUE(statusbar_scale_up)
    FRONTEND_VALUE(use_legacy_statusbar)
    FRONTEND_VALUE(statusbar_show_movie_vis)
    FRONTEND_VALUE(rom_directory)
    FRONTEND_VALUE(plugins_directory)
    FRONTEND_VALUE(saves_directory)
    FRONTEND_VALUE(screenshots_directory)
    FRONTEND_VALUE(backups_directory)
    FRONTEND_VALUE(recent_rom_paths)
    FRONTEND_VALUE(is_recent_rom_paths_frozen)
    FRONTEND_VALUE(recent_movie_paths)
    FRONTEND_VALUE(is_recent_movie_paths_frozen)
    FRONTEND_VALUE(is_rombrowser_recursion_enabled)
    FRONTEND_VALUE(capture_mode)
    FRONTEND_VALUE(stop_capture_at_movie_end)
    FRONTEND_VALUE(encoder_type)
    FRONTEND_VALUE(capture_delay)
    FRONTEND_VALUE(ffmpeg_options)
    FRONTEND_VALUE(ffmpeg_path)
    FRONTEND_VALUE(keep_default_working_directory)
    FRONTEND_VALUE(lua_script_path)
    FRONTEND_VALUE(recent_lua_script_paths)
    FRONTEND_VALUE(is_recent_scripts_frozen)
    FRONTEND_VALUE(piano_roll_constrain_edit_to_column)
    FRONTEND_VALUE(piano_roll_undo_stack_size)
    FRONTEND_VALUE(piano_roll_keep_selection_visible)
    FRONTEND_VALUE(piano_roll_keep_playhead_visible)
    FRONTEND_VALUE(selected_video_plugin)
    FRONTEND_VALUE(selected_audio_plugin)
    FRONTEND_VALUE(selected_input_plugin)
    FRONTEND_VALUE(selected_rsp_plugin)
    FRONTEND_VALUE(last_movie_type)
    FRONTEND_VALUE(last_movie_author)
    FRONTEND_VALUE(window_x)
    FRONTEND_VALUE(window_y)
    FRONTEND_VALUE(window_width)
    FRONTEND_VALUE(window_height)
    FRONTEND_VALUE(toast_mode)
    FRONTEND_VALUE(rombrowser_column_widths)
    FRONTEND_VALUE(rombrowser_sort_ascending)
    FRONTEND_VALUE(rombrowser_sorted_column)
    FRONTEND_VALUE(persistent_folder_paths)
    FRONTEND_VALUE(settings_tab)
    FRONTEND_VALUE(vcr_0_index)
    FRONTEND_VALUE(increment_slot)
    FRONTEND_VALUE(automatic_update_checking)
    FRONTEND_VALUE(silent_mode)
    FRONTEND_VALUE(seeker_value)
    FRONTEND_VALUE(multi_frame_advance_count)
    FRONTEND_VALUE(silent_mode_dialog_choices)
    FRONTEND_VALUE(silenced_notifications)
    FRONTEND_VALUE(trusted_lua_paths)
    FRONTEND_VALUE(lua_paths)
    FRONTEND_VALUE(hotkeys)
    FRONTEND_VALUE(inital_hotkeys)

    auto persistent_choices = g_config.dont_ask_again_dialog_choices;
    remove_session_dialog_choices(persistent_choices);
    j["frontend"]["dont_ask_again_dialog_choices"] = convert_to_json(persistent_choices);

#undef CORE_VALUE
#undef FRONTEND_VALUE
}

#pragma endregion

static std::filesystem::path get_config_path()
{
    return IOUtils::config_path() / CONFIG_FILE_NAME;
}

/**
 * \brief Modifies the config to apply value limits and other constraints.
 */
static void config_patch(Config &cfg)
{
    if (cfg.st_slot < 0 || cfg.st_slot >= SavestateSlots::slot_count) cfg.st_slot = AppConfig::default_config().st_slot;

    if (cfg.toast_mode != Config::ToastMode::Window && cfg.toast_mode != Config::ToastMode::Dialog)
        cfg.toast_mode = AppConfig::default_config().toast_mode;

#ifdef _WIN32
    if (!MonitorFromPoint({cfg.window_x, cfg.window_y}, MONITOR_DEFAULTTONULL))
    {
        cfg.window_x = AppConfig::default_config().window_x;
        cfg.window_y = AppConfig::default_config().window_y;
    }
#endif

    if (cfg.rombrowser_column_widths.size() < 4)
    {
        // something's malformed, fuck off and use default values
        cfg.rombrowser_column_widths = AppConfig::default_config().rombrowser_column_widths;
    }

#ifndef MUPEN64RR_ENABLE_DYNAREC
    // The config can come from a build that has the dynamic recompiler.
    if (cfg.core.core_type == 1) cfg.core.core_type = 0;
#endif

    // Causes too many issues
    if (cfg.core.seek_savestate_interval == 1)
    {
        cfg.core.seek_savestate_interval = 2;
    }

    cfg.settings_tab = std::min(std::max(cfg.settings_tab, 0), 2);

    for (const auto &pair : get_merged_silent_mode_dialog_choices())
    {
        const auto key = pair.first;
        if (!cfg.silent_mode_dialog_choices.contains(key))
        {
            cfg.silent_mode_dialog_choices[key] = std::to_string(pair.second);
        }
    }

    cfg.core.cpu_cf = std::isfinite(cfg.core.cpu_cf) ? std::max(cfg.core.cpu_cf, 0.0) : 0.0;
    cfg.core.rcp_lag_factor = std::isfinite(cfg.core.rcp_lag_factor) ? std::max(cfg.core.rcp_lag_factor, 0.0) : 0.0;
}

void AppConfig::init()
{
}

void AppConfig::save()
{
    Messenger::broadcast<Messenger::Message::ConfigSaving>();

    config_patch(g_config);

    json j{};
    json_ensure_format(j);
    json_write_file(j);

    std::ofstream ofs_file(get_config_path());
    ofs_file << std::setw(2) << j;
}

void AppConfig::apply_and_save()
{
    ActionManager::begin_batch_work();
    for (const auto &[action, hotkey] : g_config.hotkeys)
    {
        ActionManager::associate_hotkey(action, hotkey, true);
    }
    ActionManager::end_batch_work();

    save();
}

static void migrate_hotkey_ids(Config &cfg)
{
    const auto to_id = [](std::string_view path) {
        std::string id;
        std::string_view last_label;
        for (auto label : StrUtils::split_string(path, ">"))
        {
            std::string segment;
            bool needs_hyphen = false;
            for (const unsigned char ch : label)
            {
                if (ch < 128 && std::isalnum(ch))
                {
                    if (needs_hyphen) segment += '-';
                    segment += static_cast<char>(std::tolower(ch));
                    needs_hyphen = false;
                }
                else
                {
                    needs_hyphen = !segment.empty();
                }
            }
            if (segment.empty()) continue;
            if (!id.empty()) id += '.';
            id += segment;
            last_label = StrUtils::ctrim_string(label);
        }

        if (id.starts_with("sm64-lua-redux.")) id.replace(0, std::string_view("sm64-lua-redux").size(), "sm64luaredux");
        if (id == "mupen64.emulation.multi-frame-advance-1")
        {
            id.resize(id.size() - 2);
            id += last_label.contains('+') ? "-increment" : "-decrement";
        }

        constexpr std::array<std::string_view, 7> direct_ids = {
            "mupen64.file.load-rom",
            "mupen64.emulation.multi-frame-advance",
            "mupen64.movie.start-movie-recording",
            "mupen64.movie.start-movie-playback",
            "mupen64.utilities.seek",
            "mupen64.utilities.video-capture.start-capture",
            "mupen64.lua-script.load-script",
        };
        if (last_label.starts_with('#') && std::ranges::find(direct_ids, id) != direct_ids.end()) id += "-direct";
        return id;
    };

    for (auto *hotkeys : {&cfg.hotkeys, &cfg.inital_hotkeys})
    {
        for (auto it = hotkeys->begin(); it != hotkeys->end();)
        {
            if (!it->first.contains('>'))
            {
                ++it;
                continue;
            }

            auto id = to_id(it->first);
            if (!id.contains('.'))
            {
                ++it;
                continue;
            }

            auto old = hotkeys->extract(it++);
            old.key() = std::move(id);
            hotkeys->insert(std::move(old));
        }
    }
}

void AppConfig::load()
{
    const auto new_config_path = get_config_path();
    const auto legacy_config_path = IOUtils::exe_path().parent_path() / "config.ini";

    if (std::filesystem::exists(legacy_config_path))
    {
        // Updating from 1.4.0-x ini config...
        // TODO: Remove legacy config support with version 1.6.0
        if (std::filesystem::exists(new_config_path))
        {
            g_view_logger->info("[CONFIG] Both config.json and legacy config.ini exist; using legacy config.ini.");
        }

        mINI::INIFile file(legacy_config_path.string());
        mINI::INIStructure ini;
        file.read(ini);

        AppConfig::Legacy::handle_config_ini(ini);
        AppConfig::Legacy::migrate_config_ini(g_config, ini);
        migrate_hotkey_ids(g_config);

        save();

        // Change extension from `.ini` to `.ini.bak` to avoid it being read back
        std::filesystem::path legacy_config_backup_path = legacy_config_path;
        legacy_config_backup_path.replace_extension(legacy_config_path.extension().string() + ".bak");
        std::filesystem::rename(legacy_config_path, legacy_config_backup_path);
    }
    else if (std::filesystem::exists(new_config_path))
    {
        json j;
        try
        {
            std::ifstream ifs_file(new_config_path);
            ifs_file >> j;
            json_ensure_format(j);
            json_read_file(j);
            migrate_hotkey_ids(g_config);
        }
        catch (const std::exception &e)
        {
            g_view_logger->info("[CONFIG] Failed to load config, using defaults...");
            g_config = AppConfig::default_config();
            save();
        }
    }
    else
    {
        g_view_logger->info("[CONFIG] Default config file does not exist. Generating...");
        g_config = AppConfig::default_config();
        save();
    }

    config_patch(g_config);

    Messenger::broadcast<Messenger::Message::ConfigLoaded>();
}

const Config &AppConfig::default_config()
{
    static const Config default_config = [] {
        Config cfg;
        for (const auto &pair : get_merged_silent_mode_dialog_choices())
        {
            cfg.silent_mode_dialog_choices[pair.first] = std::to_string(pair.second);
        }
        return cfg;
    }();

    return default_config;
}

std::filesystem::path AppConfig::rom_directory()
{
    return IOUtils::exe_path().parent_path() / g_config.rom_directory;
}

std::filesystem::path AppConfig::plugin_directory()
{
    return IOUtils::exe_path().parent_path() / g_config.plugins_directory;
}

std::filesystem::path AppConfig::save_directory()
{
    return IOUtils::exe_path().parent_path() / g_config.saves_directory;
}

std::filesystem::path AppConfig::screenshot_directory()
{
    return IOUtils::exe_path().parent_path() / g_config.screenshots_directory;
}

std::filesystem::path AppConfig::backup_directory()
{
    return IOUtils::exe_path().parent_path() / g_config.backups_directory;
}

std::filesystem::path AppConfig::logs_directory()
{
    return IOUtils::exe_path().parent_path() / "logs";
}
