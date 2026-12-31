/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common/I18n.hpp>
#include <Core/API.hpp>
#include <action/AppActions.hpp>
#include <Locales.hpp>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace Locales
{
void register_app_actions()
{
    const auto add_name = [](std::string_view id, std::string_view name) {
        I18n::get().add(std::string(id), std::string(name), "en-us");
    };

    add_name(AppActions::APP, "Mupen64");
    add_name(AppActions::APP + ".file", "File");
    add_name(AppActions::LOAD_ROM_DIRECT, "Load ROM...");
    add_name(AppActions::LOAD_ROM, "Load ROM...");
    add_name(AppActions::CLOSE_ROM, "Close ROM");
    add_name(AppActions::RESET_ROM, "Reset ROM");
    add_name(AppActions::REFRESH_ROM_LIST, "Refresh ROM List");
    add_name(AppActions::RECENT_ROMS, "Recent ROMs");
    add_name(AppActions::EXIT, "Exit");

    add_name(AppActions::APP + ".emulation", "Emulation");
    add_name(AppActions::PAUSE, "Pause");
    add_name(AppActions::SPEED_DOWN, "Speed Down");
    add_name(AppActions::SPEED_UP, "Speed Up");
    add_name(AppActions::SPEED_RESET, "Reset Speed");
    add_name(AppActions::FAST_FORWARD, "Fast-Forward");
    add_name(AppActions::GS_BUTTON, "GS Button");
    add_name(AppActions::FRAME_ADVANCE, "Frame Advance");
    add_name(AppActions::MULTI_FRAME_ADVANCE_DIRECT, "Multi-Frame Advance...");
    add_name(AppActions::MULTI_FRAME_ADVANCE, "Multi-Frame Advance");
    add_name(AppActions::MULTI_FRAME_ADVANCE_INCREMENT, "Multi-Frame Advance +1");
    add_name(AppActions::MULTI_FRAME_ADVANCE_DECREMENT, "Multi-Frame Advance -1");
    add_name(AppActions::MULTI_FRAME_ADVANCE_RESET, "Multi-Frame Advance Reset");
    add_name(AppActions::APP + ".emulation.save-state", "Save State");
    add_name(AppActions::SAVE_CURRENT_SLOT, "Save Current Slot");
    add_name(AppActions::SAVE_STATE_FILE, "Save as File...");
    add_name(AppActions::APP + ".emulation.load-state", "Load State");
    add_name(AppActions::LOAD_CURRENT_SLOT, "Load Current Slot");
    add_name(AppActions::LOAD_STATE_FILE, "Load from File...");
    add_name(AppActions::UNDO_LOAD_STATE, "Undo Load State");
    add_name(AppActions::SELECT_SLOT, "Current State Slot");
    add_name(AppActions::SAVESTATE_ROW_DOWN, "Savestate Row Down");
    add_name(AppActions::SAVESTATE_ROW_UP, "Savestate Row Up");

    add_name(AppActions::APP + ".options", "Options");
    add_name(AppActions::APP + ".options.plugin-settings", "Plugin Settings");
    add_name(AppActions::VIDEO_SETTINGS, "Video Settings");
    add_name(AppActions::AUDIO_SETTINGS, "Audio Settings");
    add_name(AppActions::INPUT_SETTINGS, "Input Settings");
    add_name(AppActions::RSP_SETTINGS, "RSP Settings");
    add_name(AppActions::STATUSBAR, "Statusbar");
    add_name(AppActions::SETTINGS, "Settings");

    add_name(AppActions::APP + ".movie", "Movie");
    add_name(AppActions::START_MOVIE_RECORDING_DIRECT, "Start Movie Recording...");
    add_name(AppActions::START_MOVIE_RECORDING, "Start Movie Recording");
    add_name(AppActions::START_MOVIE_PLAYBACK_DIRECT, "Start Movie Playback...");
    add_name(AppActions::START_MOVIE_PLAYBACK, "Start Movie Playback");
    add_name(AppActions::CONTINUE_MOVIE_RECORDING, "Continue Movie Recording");
    add_name(AppActions::BRANCH_MOVIE, "Branch Movie");
    add_name(AppActions::STOP_MOVIE, "Stop Movie");
    add_name(AppActions::CREATE_MOVIE_BACKUP, "Create Movie Backup");
    add_name(AppActions::RECENT_MOVIES, "Recent Movies");
    add_name(AppActions::LOOP_MOVIE_PLAYBACK, "Loop Movie Playback");
    add_name(AppActions::READONLY, "Read-Only");
    add_name(AppActions::OVERWRITE_IN_PLACE, "Overwrite in-place");
    add_name(AppActions::WAIT_AT_MOVIE_END, "Wait at Movie End");

    add_name(AppActions::APP + ".utilities", "Utilities");
    add_name(AppActions::COMMAND_PALETTE, "Command Palette");
    add_name(AppActions::PIANO_ROLL, "Piano Roll");
    add_name(AppActions::CHEATS, "Cheats");
    add_name(AppActions::SEEK_TO_DIRECT, "Seek...");
    add_name(AppActions::SEEK_TO, "Seek...");
    add_name(AppActions::USAGE_STATISTICS, "Usage Statistics");
    add_name(AppActions::CORE_INFORMATION, "Core Information");
    add_name(AppActions::START_TRACE_LOGGER, "Start Trace Logger...");
    add_name(AppActions::STOP_TRACE_LOGGER, "Stop Trace Logger");
    add_name(AppActions::VIDEO_CAPTURE, "Video Capture");
    add_name(AppActions::VIDEO_CAPTURE_START_DIRECT, "Start Capture...");
    add_name(AppActions::VIDEO_CAPTURE_START, "Start Capture...");
    add_name(AppActions::VIDEO_CAPTURE_START_PRESET, "Start Capture from Preset...");
    add_name(AppActions::VIDEO_CAPTURE_STOP, "Stop Capture");
    add_name(AppActions::SCREENSHOT, "Take Screenshot");

    add_name(AppActions::APP + ".help", "Help");
    add_name(AppActions::CHECK_FOR_UPDATES, "Check for Updates");
    add_name(AppActions::ABOUT, "About");

    add_name(AppActions::APP + ".lua-script", "Lua Script");
    add_name(AppActions::LOAD_SCRIPT_DIRECT, "Load Script...");
    add_name(AppActions::SHOW_INSTANCES, "Show Instances");
    add_name(AppActions::RECENT_SCRIPTS, "Recent Scripts");
    add_name(AppActions::STOP_ALL, "Stop All");
    add_name(AppActions::CLOSE_ALL, "Close All");
}

void register_core()
{
    auto &i18n = I18n::get();
    const auto add_core = [&i18n](std::string_view key, std::string_view value) {
        i18n.add(std::string(key), std::string(value), "en-us");
    };

    add_core(Core::TextKey::title_core, "Core");

    add_core(Core::TextKey::rom_country, "Unknown ({})");
    const auto add_country = [&](uint8_t country_code, std::string_view name) {
        add_core(std::format("{}.{}", Core::TextKey::rom_country, country_code), name);
    };
    add_country(0x00, "Demo");
    add_country('7', "Beta");
    add_country('A', "USA/Japan");
    add_country('D', "Germany");
    add_country('E', "USA");
    add_country('F', "France");
    add_country('I', "Italy");
    add_country('J', "Japan");
    add_country('S', "Spain");
    for (const uint8_t country_code : {'U', 'Y'}) add_country(country_code, "Australia");
    for (const uint8_t country_code : {0x20, 0x21, 0x38, 0x50, 0x58, 0x70}) add_country(country_code, "Europe");

    add_core(Core::TextKey::title_critical_error, "Critical Error");
    add_core(Core::TextKey::title_savestate, "Savestate");
    add_core(Core::TextKey::title_vcr, "VCR");
    add_core(Core::TextKey::choice_cancel, "Cancel");
    add_core(Core::TextKey::choice_close_rom, "Close ROM");
    add_core(Core::TextKey::choice_continue, "Continue");

    add_core(Core::TextKey::float_exception,
        "A floating point exception has occurred in the core. This error is likely unrecoverable.\n\n{} (PC = {})"
        "\n\nHow would you like to proceed?");
    add_core(Core::TextKey::float_operation_denormal, "Operation on denormal or NaN");
    add_core(Core::TextKey::float_operation_denormal_arg, "Operation on denormal or NaN: {}");
    add_core(Core::TextKey::float_result_nan, "Float operation resulted in NaN");
    add_core(Core::TextKey::float_out_of_range_conversion, "Out-of-range float conversion");

    add_core(Core::TextKey::error_unknown, "Unknown error");
    add_core(Core::TextKey::error_critical_emulation,
        "A critical emulation error has occurred: {}.\n\nEmulation will now stop.");
    add_core(Core::TextKey::error_executed_ni, "Executed NI. See logs for more information");
    add_core(Core::TextKey::error_unknown_si_dma_pif_address, "Unknown SI DMA PIF address {}");
    add_core(Core::TextKey::error_read_sc_regd_not_supported, "Reading SC_REGD is not supported by the RCP");
    add_core(Core::TextKey::error_unknown_flashram_mode, "Unknown FlashRAM command with mode {}");
    add_core(Core::TextKey::error_unknown_flashram_dma_read, "Unknown FlashRAM DMA read mode {}");
    add_core(Core::TextKey::error_unknown_flashram_dma_write, "Unknown FlashRAM DMA write mode {}");
    add_core(Core::TextKey::error_interrupt_pool_exhausted, "Interrupt pool exhausted");
    add_core(Core::TextKey::error_delay_slot_tlb_refill, "Delay slot TLB refill exception");
    add_core(Core::TextKey::error_tlb_invalid, "TLB invalid exception");
    add_core(Core::TextKey::error_xtlb_refill, "XTLB refill exception");
    add_core(Core::TextKey::error_tlb_mod, "TLB modification exception");
    add_core(Core::TextKey::error_coprocessor_unusable, "Coprocessor unusable exception");
    add_core(Core::TextKey::error_prefetch_unmapped_memory, "Attempted to prefetch unmapped memory at {}");

    add_core(Core::TextKey::savestate_hash_mismatch,
        "The savestate was created on a ROM with hash {}, but is being loaded on another ROM.\nThe emulator may "
        "crash. Are you sure you want to continue?");
    add_core(Core::TextKey::savestate_movie_restore_warning,
        "Failed to restore movie: {} Loading the savestate might desynchronize the movie.\nAre you sure you want to "
        "continue?");
    add_core(Core::TextKey::savestate_movie_restore_not_from_movie, "The savestate is not from this movie.");
    add_core(
        Core::TextKey::savestate_movie_restore_invalid_frame, "The savestate frame is outside the movie's bounds.");
    add_core(Core::TextKey::savestate_movie_restore_invalid_format, "The savestate freeze buffer format is invalid.");
    add_core(Core::TextKey::savestate_movie_restore_unknown_error, "An unknown error occurred.");
    add_core(Core::TextKey::savestate_not_from_movie_warning,
        "The savestate is not from a movie. Loading it might desynchronize the movie.\nAre you sure you want to "
        "continue?");

    add_core(Core::TextKey::vcr_raw_input_warning,
        "Warning: An active controller in the input plugin is set to accept \"Raw Data\". This can cause issues when "
        "recording and playing movies.");
    add_core(Core::TextKey::vcr_seek_save_failed, "Failed to save seek savestate at frame {}.");
    add_core(Core::TextKey::vcr_record_reset_failed,
        "Failed to reset the ROM when starting recording from the beginning.\nRecording will be stopped.");
    add_core(Core::TextKey::vcr_playback_reset_failed,
        "Failed to reset the ROM when starting playback from the beginning.\nPlayback will be stopped.");
    add_core(Core::TextKey::vcr_user_reset_failed, "Failed to reset the ROM following a user-invoked reset.");
    add_core(Core::TextKey::vcr_movie_reset_failed,
        "Failed to reset the ROM following a movie-invoked reset.\nPlayback will be stopped.");
    add_core(Core::TextKey::vcr_seek_exceeded,
        "The seek passed its target frame without stopping. This incident was logged; "
        "please report it with the log file.");
    add_core(Core::TextKey::vcr_record_save_state_failed,
        "Failed to save a savestate while starting recording.\nRecording will be stopped.");
    add_core(Core::TextKey::vcr_playback_load_state_failed,
        "Failed to load a savestate while starting playback.\nPlayback will be stopped.");
    add_core(Core::TextKey::vcr_seek_load_state_failed, "Failed to load the seek savestate.");
    add_core(Core::TextKey::vcr_zero_seek_interval,
        "The seek savestate interval cannot be 0 when seeking backwards during recording.");
    add_core(Core::TextKey::vcr_controller_disabled_mismatch,
        "Controller {} is disabled by the input plugin but enabled in the movie. Playback cannot start.");
    add_core(Core::TextKey::vcr_controller_extra,
        "Controller {} is enabled by the input plugin but disabled in the movie. Playback might desynchronize.");
    add_core(Core::TextKey::vcr_controller_missing_mempak,
        "Controller {} has a Memory Pak in the movie. Playback might desynchronize.");
    add_core(Core::TextKey::vcr_controller_missing_rumblepak,
        "Controller {} has a Rumble Pak in the movie. Playback might desynchronize.");
    add_core(Core::TextKey::vcr_controller_extra_pak,
        "Controller {} has no Memory Pak or Rumble Pak in the movie. Playback might desynchronize.");
    add_core(Core::TextKey::vcr_newer_movie_format_warning,
        "The movie is from a newer version of Mupen64. Playback might desynchronize.");
    add_core(Core::TextKey::vcr_old_extended_data_warning,
        "The movie predates the extended format but contains data in an extended section. The movie may be corrupted. "
        "Are you sure you want to continue?");
    add_core(Core::TextKey::vcr_cheat_load_warning,
        "This movie has an associated cheat file that could not be loaded. Playback might desynchronize.");
    add_core(Core::TextKey::vcr_choice_switch_rom, "Switch ROM");
    add_core(Core::TextKey::vcr_choice_play_anyway, "Play Anyway");
    add_core(Core::TextKey::vcr_rom_name_mismatch,
        "The movie was recorded on ROM '{}', but is being played back on '{}'. "
        "Playback might desynchronize. How do you want to continue?");
    add_core(Core::TextKey::vcr_rom_country_mismatch,
        "The movie was recorded on a {} ROM, but is being played back on {}. "
        "Playback might desynchronize. How do you want to continue?");
    add_core(Core::TextKey::vcr_rom_crc_mismatch,
        "The movie was recorded with ROM CRC {}, but the current ROM has CRC {}. "
        "Playback might desynchronize. How do you want to continue?");
    add_core(Core::TextKey::vcr_sync_settings_mismatch_1,
        "The movie has different synchronization characteristics than expected:\n{}\nPlayback might desynchronize.");
    add_core(Core::TextKey::vcr_sync_settings_mismatch_2,
        "The movie has different synchronization characteristics than "
        "expected:\n{}\n{}\nPlayback might desynchronize.");
    add_core(Core::TextKey::vcr_sync_settings_mismatch_3,
        "The movie has different synchronization characteristics than "
        "expected:\n{}\n{}\n{}\nPlayback might desynchronize.");
    add_core(Core::TextKey::vcr_sync_settings_mismatch_4,
        "The movie has different synchronization characteristics than "
        "expected:\n{}\n{}\n{}\n{}\nPlayback might desynchronize.");
    add_core(Core::TextKey::vcr_sync_settings_mismatch_5,
        "The movie has different synchronization characteristics than "
        "expected:\n{}\n{}\n{}\n{}\n{}\nPlayback might desynchronize.");
    add_core(Core::TextKey::vcr_sync_bool_not_specified, "{} was not specified in the movie.");
    add_core(Core::TextKey::vcr_sync_bool_mismatch, "{} was {} in the movie, but {} in the emulator.");
    add_core(Core::TextKey::vcr_sync_value_not_specified, "{} was not specified in the movie.");
    add_core(Core::TextKey::vcr_sync_value_mismatch, "{} was {} in the movie, but {} in the emulator.");
    add_core(Core::TextKey::vcr_sync_enabled, "enabled");
    add_core(Core::TextKey::vcr_sync_disabled, "disabled");
    add_core(Core::TextKey::vcr_sync_wii_vc_mode, "WiiVC mode");
    add_core(Core::TextKey::vcr_sync_ceqs_correctness, "C.EQ.S correctness");
    add_core(Core::TextKey::vcr_sync_rdp_completion_accuracy, "RDP completion accuracy");
    add_core(Core::TextKey::vcr_sync_cpu_counter_factor, "CPU counter factor");
    add_core(Core::TextKey::vcr_sync_rcp_lag_factor, "RCP lag factor");

    add_core(Core::TextKey::summercart_seek_error_1, "Seek operation 1 failed.");
    add_core(Core::TextKey::summercart_seek_error_2, "Seek operation 2 failed.");
    add_core(Core::TextKey::summercart_read_error, "Read error.");
    add_core(Core::TextKey::summercart_invalid_vhd, "Invalid VHD file.");
    add_core(Core::TextKey::summercart_invalid_vhd_type, "Invalid VHD type: a fixed disk is required.");
    add_core(Core::TextKey::summercart_open_image_failed, "Could not open the SD image file.");
    add_core(Core::TextKey::summercart_open_state_failed, "Could not open the SD state file.");
    add_core(Core::TextKey::summercart_allocate_buffer_failed, "Could not allocate a buffer.");
    add_core(Core::TextKey::summercart_read_title, "SD read error");
    add_core(Core::TextKey::summercart_write_title, "SD write error");
    add_core(Core::TextKey::summercart_save_title, "Save error");
    add_core(Core::TextKey::summercart_load_title, "Load error");
}

static std::optional<std::string> find_text(std::string_view key)
{
    const auto &i18n = I18n::get();
    if (i18n.has(key)) return i18n.get(key);
    auto fallback = i18n.get(key, "en-us");
    if (fallback == key) return std::nullopt;
    return fallback;
}

std::string resolve_core_text(const Core::LocalizedText &text)
{
    if (text.key == Core::TextKey::rom_country && text.args.size() == 1)
    {
        if (auto name = find_text(std::format("{}.{}", text.key, text.args[0].value))) return *name;
    }

    auto result = find_text(text.key).value_or(text.key);
    size_t offset = 0;
    for (const auto &arg : text.args)
    {
        const auto value = arg.nested ? resolve_core_text(*arg.nested) : arg.value;
        const auto placeholder = result.find("{}", offset);
        if (placeholder == std::string::npos) break;
        result.replace(placeholder, 2, value);
        offset = placeholder + value.size();
    }
    return result;
}

std::string country_name(uint16_t country_code)
{
    return resolve_core_text({Core::TextKey::rom_country, {std::to_string(country_code & 0xFF)}});
}
} // namespace Locales
