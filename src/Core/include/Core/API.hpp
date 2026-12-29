/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/*
 * Describes the Mupen64 Core API.
 */

#pragma once

#include <Core/Types.hpp>
#include <bit>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <span>
#include <stack>
#include <string_view>
#include <utility>
#include <vector>

namespace Core
{
namespace TextKey
{
inline constexpr auto choice_cancel = "core.choice.cancel";
inline constexpr auto choice_close_rom = "core.choice.close-rom";
inline constexpr auto choice_continue = "core.choice.continue";

inline constexpr auto error_coprocessor_unusable = "core.error.coprocessor-unusable";
inline constexpr auto error_critical_emulation = "core.error.critical-emulation";
inline constexpr auto error_delay_slot_tlb_refill = "core.error.delay-slot-tlb-refill";
inline constexpr auto error_executed_ni = "core.error.executed-ni";
inline constexpr auto error_integer_overflow = "core.error.integer-overflow";
inline constexpr auto error_interrupt_pool_exhausted = "core.error.interrupt-pool-exhausted";
inline constexpr auto error_invalid_si_register_dma_read = "core.error.invalid-si-register-dma-read";
inline constexpr auto error_invalid_si_register_dma_write = "core.error.invalid-si-register-dma-write";
inline constexpr auto error_prefetch_unmapped_memory = "core.error.prefetch-unmapped-memory";
inline constexpr auto error_read_sc_regd_not_supported = "core.error.read-sc-regd-not-supported";
inline constexpr auto error_tlb_invalid = "core.error.tlb-invalid";
inline constexpr auto error_tlb_mod = "core.error.tlb-mod";
inline constexpr auto error_unknown = "core.error.unknown";
inline constexpr auto error_unknown_flashram_dma_read = "core.error.unknown-flashram-dma-read";
inline constexpr auto error_unknown_flashram_mode = "core.error.unknown-flashram-mode";
inline constexpr auto error_unknown_mtc0_write = "core.error.unknown-mtc0-write";
inline constexpr auto error_unknown_si_dma_pif_address = "core.error.unknown-si-dma-pif-address";
inline constexpr auto error_xtlb_refill = "core.error.xtlb-refill";

inline constexpr auto float_exception = "core.float.exception";
inline constexpr auto float_operation_denormal = "core.float.operation-denormal";
inline constexpr auto float_operation_denormal_arg = "core.float.operation-denormal-arg";
inline constexpr auto float_out_of_range_conversion = "core.float.out-of-range-conversion";
inline constexpr auto float_result_nan = "core.float.result-nan";

inline constexpr auto savestate_hash_mismatch = "core.savestate.hash-mismatch";
inline constexpr auto savestate_movie_restore_invalid_format = "core.savestate.movie-restore-invalid-format";
inline constexpr auto savestate_movie_restore_invalid_frame = "core.savestate.movie-restore-invalid-frame";
inline constexpr auto savestate_movie_restore_not_from_movie = "core.savestate.movie-restore-not-from-movie";
inline constexpr auto savestate_movie_restore_unknown_error = "core.savestate.movie-restore-unknown-error";
inline constexpr auto savestate_movie_restore_warning = "core.savestate.movie-restore-warning";
inline constexpr auto savestate_not_from_movie_warning = "core.savestate.not-from-movie-warning";

inline constexpr auto summercart_allocate_buffer_failed = "core.summercart.allocate-buffer-failed";
inline constexpr auto summercart_invalid_vhd = "core.summercart.invalid-vhd";
inline constexpr auto summercart_invalid_vhd_type = "core.summercart.invalid-vhd-type";
inline constexpr auto summercart_load_title = "core.summercart.load-title";
inline constexpr auto summercart_open_image_failed = "core.summercart.open-image-failed";
inline constexpr auto summercart_open_state_failed = "core.summercart.open-state-failed";
inline constexpr auto summercart_read_error = "core.summercart.read-error";
inline constexpr auto summercart_read_title = "core.summercart.read-title";
inline constexpr auto summercart_save_title = "core.summercart.save-title";
inline constexpr auto summercart_seek_error_1 = "core.summercart.seek-error-1";
inline constexpr auto summercart_seek_error_2 = "core.summercart.seek-error-2";
inline constexpr auto summercart_write_title = "core.summercart.write-title";

inline constexpr auto title_core = "core.title.core";
inline constexpr auto title_critical_error = "core.title.critical-error";
inline constexpr auto title_savestate = "core.title.savestate";
inline constexpr auto title_vcr = "core.title.vcr";

inline constexpr auto vcr_cheat_load_warning = "core.vcr.cheat-load-warning";
inline constexpr auto vcr_choice_play_anyway = "core.vcr.choice.play-anyway";
inline constexpr auto vcr_choice_switch_rom = "core.vcr.choice.switch-rom";
inline constexpr auto vcr_controller_disabled_mismatch = "core.vcr.controller-disabled-mismatch";
inline constexpr auto vcr_controller_extra = "core.vcr.controller-extra";
inline constexpr auto vcr_controller_extra_pak = "core.vcr.controller-extra-pak";
inline constexpr auto vcr_controller_missing_mempak = "core.vcr.controller-missing-mempak";
inline constexpr auto vcr_controller_missing_rumblepak = "core.vcr.controller-missing-rumblepak";
inline constexpr auto vcr_movie_reset_failed = "core.vcr.movie-reset-failed";
inline constexpr auto vcr_newer_movie_format_warning = "core.vcr.newer-movie-format-warning";
inline constexpr auto vcr_old_extended_data_warning = "core.vcr.old-extended-data-warning";
inline constexpr auto vcr_playback_load_state_failed = "core.vcr.playback-load-state-failed";
inline constexpr auto vcr_playback_reset_failed = "core.vcr.playback-reset-failed";
inline constexpr auto vcr_raw_input_warning = "core.vcr.raw-input-warning";
inline constexpr auto vcr_record_reset_failed = "core.vcr.record-reset-failed";
inline constexpr auto vcr_record_save_state_failed = "core.vcr.record-save-state-failed";
inline constexpr auto vcr_rom_country_mismatch = "core.vcr.rom-country-mismatch";
inline constexpr auto vcr_rom_crc_mismatch = "core.vcr.rom-crc-mismatch";
inline constexpr auto vcr_rom_name_mismatch = "core.vcr.rom-name-mismatch";
inline constexpr auto vcr_seek_exceeded = "core.vcr.seek-exceeded";
inline constexpr auto vcr_seek_load_state_failed = "core.vcr.seek-load-state-failed";
inline constexpr auto vcr_seek_save_failed = "core.vcr.seek-save-failed";
inline constexpr auto vcr_sync_settings_mismatch_1 = "core.vcr.sync-settings-mismatch.1";
inline constexpr auto vcr_sync_settings_mismatch_2 = "core.vcr.sync-settings-mismatch.2";
inline constexpr auto vcr_sync_settings_mismatch_3 = "core.vcr.sync-settings-mismatch.3";
inline constexpr auto vcr_sync_settings_mismatch_4 = "core.vcr.sync-settings-mismatch.4";
inline constexpr auto vcr_sync_settings_mismatch_5 = "core.vcr.sync-settings-mismatch.5";
inline constexpr auto vcr_sync_bool_mismatch = "core.vcr.sync.bool-mismatch";
inline constexpr auto vcr_sync_bool_not_specified = "core.vcr.sync.bool-not-specified";
inline constexpr auto vcr_sync_ceqs_correctness = "core.vcr.sync.ceqs-correctness";
inline constexpr auto vcr_sync_ceqs_mismatch_interpreter = "core.vcr.sync.ceqs-mismatch-interpreter";
inline constexpr auto vcr_sync_ceqs_not_specified_interpreter = "core.vcr.sync.ceqs-not-specified-interpreter";
inline constexpr auto vcr_sync_cpu_counter_factor = "core.vcr.sync.cpu-counter-factor";
inline constexpr auto vcr_sync_disabled = "core.vcr.sync.disabled";
inline constexpr auto vcr_sync_enabled = "core.vcr.sync.enabled";
inline constexpr auto vcr_sync_rcp_lag_factor = "core.vcr.sync.rcp-lag-factor";
inline constexpr auto vcr_sync_rdp_completion_accuracy = "core.vcr.sync.rdp-completion-accuracy";
inline constexpr auto vcr_sync_value_mismatch = "core.vcr.sync.value-mismatch";
inline constexpr auto vcr_sync_value_not_specified = "core.vcr.sync.value-not-specified";
inline constexpr auto vcr_sync_wii_vc_mode = "core.vcr.sync.wii-vc-mode";
inline constexpr auto vcr_user_reset_failed = "core.vcr.user-reset-failed";
inline constexpr auto vcr_zero_seek_interval = "core.vcr.zero-seek-interval";

inline constexpr auto rom_country_australia = "rom.country.australia";
inline constexpr auto rom_country_beta = "rom.country.beta";
inline constexpr auto rom_country_demo = "rom.country.demo";
inline constexpr auto rom_country_europe = "rom.country.europe";
inline constexpr auto rom_country_france = "rom.country.france";
inline constexpr auto rom_country_germany = "rom.country.germany";
inline constexpr auto rom_country_italy = "rom.country.italy";
inline constexpr auto rom_country_japan = "rom.country.japan";
inline constexpr auto rom_country_spain = "rom.country.spain";
inline constexpr auto rom_country_unknown = "rom.country.unknown";
inline constexpr auto rom_country_usa = "rom.country.usa";
inline constexpr auto rom_country_usa_japan = "rom.country.usa-japan";
} // namespace TextKey

struct LocalizedText;

struct LocalizedTextArg
{
    std::string value;
    std::shared_ptr<LocalizedText> nested;

    LocalizedTextArg(std::string value) : value(std::move(value)) {}
    LocalizedTextArg(const char *value) : value(value) {}
    LocalizedTextArg(LocalizedText text);
};

/** A translation key and values for its `{}` placeholders. */
struct LocalizedText
{
    std::string key;
    std::vector<LocalizedTextArg> args;

    LocalizedText(std::string_view key) : key(key) {}
    LocalizedText(std::string_view key, std::initializer_list<LocalizedTextArg> args) : key(key), args(args) {}
    LocalizedText(std::string_view key, std::vector<LocalizedTextArg> args) : key(key), args(std::move(args)) {}
};

inline LocalizedTextArg::LocalizedTextArg(LocalizedText text) : nested(std::make_shared<LocalizedText>(std::move(text)))
{
}

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * \brief Callbacks for the core to call into the host.
     */
    struct CoreCallbacks
    {
        std::function<void(bool new_present)> vi = [](const auto &...) {};
        std::function<void(CoreButtons *input, int index)> input = [](const auto &...) {};
        std::function<void()> frame = [](const auto &...) {};
        std::function<void()> interval = [](const auto &...) {};
        std::function<void()> ai_len_changed = [](const auto &...) {};
        std::function<void()> play_movie = [](const auto &...) {};
        std::function<void()> stop_movie = [](const auto &...) {};
        std::function<void()> loop_movie = [](const auto &...) {};
        std::function<void()> save_state = [](const auto &...) {};
        std::function<void()> load_state = [](const auto &...) {};
        std::function<void()> reset = [](const auto &...) {};
        std::function<void()> seek_completed = [](const auto &...) {};
        std::function<void()> frame_advance_completed = [] {};
        std::function<void(bool)> core_executing_changed = [](const auto &...) {};
        std::function<void(bool)> emu_paused_changed = [](const auto &...) {};
        std::function<void(bool)> emu_launched_changed = [](const auto &...) {};
        std::function<void(bool)> emu_starting_changed = [](const auto &...) {};
        std::function<void()> emu_starting = [](const auto &...) {};
        std::function<void()> emu_stopped = [](const auto &...) {};
        std::function<void()> emu_stopping = [](const auto &...) {};
        std::function<void()> reset_completed = [](const auto &...) {};
        std::function<void(int32_t)> speed_modifier_changed = [](const auto &...) {};
        std::function<void(bool)> warp_modify_status_changed = [](const auto &...) {};
        std::function<void(int32_t)> current_sample_changed = [](const auto &...) {};
        std::function<void(CoreVCRTask)> task_changed = [](const auto &...) {};
        std::function<void(uint64_t)> rerecords_changed = [](const auto &...) {};
        std::function<void()> unfreeze_completed = [](const auto &...) {};
        std::function<void(size_t)> seek_savestate_changed = [](const auto &...) {};
        std::function<void(bool)> readonly_changed = [](const auto &...) {};
        std::function<void(CoreSystemType)> dacrate_changed = [](const auto &...) {};
        std::function<void()> lag_limit_exceeded = [](const auto &...) {};
        std::function<void()> seek_status_changed = [](const auto &...) {};
        std::function<void(std::span<const int16_t> pcm, uint32_t sample_rate)> new_audio_available;
        std::function<void(std::string_view)> isviewer_output;
    };

#pragma region Dialog IDs

    inline constexpr char CORE_DLG_FLOAT_EXCEPTION[] = "CORE_DLG_FLOAT_EXCEPTION";
    inline constexpr char CORE_DLG_ST_HASH_MISMATCH[] = "CORE_DLG_ST_HASH_MISMATCH";
    inline constexpr char CORE_DLG_ST_UNFREEZE_WARNING[] = "CORE_DLG_ST_UNFREEZE_WARNING";
    inline constexpr char CORE_DLG_ST_NOT_FROM_MOVIE[] = "CORE_DLG_ST_NOT_FROM_MOVIE";
    inline constexpr char CORE_DLG_VCR_ROM_NAME_WARNING[] = "CORE_DLG_VCR_ROM_NAME_WARNING";
    inline constexpr char CORE_DLG_VCR_ROM_CCODE_WARNING[] = "CORE_DLG_VCR_ROM_CCODE_WARNING";
    inline constexpr char CORE_DLG_VCR_ROM_CRC_WARNING[] = "CORE_DLG_VCR_ROM_CRC_WARNING";

#pragma endregion

    /**
     * \brief Represents parameters passed to the core when creating it.
     */
    struct CoreParams
    {
        /**
         * \brief The core's configuration.
         */
        CoreCfg *cfg;

        /**
         * \brief The core's controller configuration. Can be written to by the host during `initiate_plugins`.
         */
        CoreController controls[4]{};

        /**
         * \brief Optional callbacks for the core to invoke during emulation.
         */
        CoreCallbacks callbacks;

        /**
         * \brief Logs the specified message at the trace level.
         */
        std::function<void(std::string_view)> log_trace = [](const auto &...) {};

        /**
         * \brief Logs the specified message at the info level.
         */
        std::function<void(std::string_view)> log_info = [](const auto &...) {};

        /**
         * \brief Logs the specified message at the warning level.
         */
        std::function<void(std::string_view)> log_warn = [](const auto &...) {};

        /**
         * \brief Logs the specified message at the error level.
         */
        std::function<void(std::string_view)> log_error = [](const auto &...) {};

        /**
         * \brief Loads plugins.
         * \return Whether the plugins were loaded successfully.
         */
        std::function<bool()> load_plugins = []() { return false; };

        /**
         * \brief Loads plugin functions (see `video_*`, `audio_*`, `input_*`, `rsp_*` functions in this struct). Called
         * after `load_plugins` on the emu thread.
         */
        std::function<void()> initiate_plugins = []() {};

        /**
         * \brief Executes a function asynchronously.
         * \param func The function to be executed.
         */
        std::function<void(const std::function<void()> &func)> submit_task = [](const auto &...) {};

        /**
         * \brief Gets the path to the savestate and persistent game save directory.
         */
        std::function<std::filesystem::path()> get_saves_directory = []() { return std::filesystem::path(); };

        /**
         * \brief Gets the path to the VCR backup directory.
         */
        std::function<std::filesystem::path()> get_backups_directory = []() { return std::filesystem::path(); };

        /**
         * \brief Gets the path to the summercart directory.
         */
        std::function<std::filesystem::path()> get_summercart_directory = []() { return std::filesystem::path(); };

        /**
         * \brief Gets the path to the summercart vhd.
         */
        std::function<std::filesystem::path()> get_summercart_path = []() { return std::filesystem::path(); };

        /**
         * Prompts the user to select from a provided collection of choices.
         * \param id The dialog's unique identifier. Used for correlating a user's choice with a dialog.
         * \param choices The collection of choices.
         * \param str The dialog content.
         * \param title The dialog title.
         * \return The index of the chosen choice. If the user has chosen to not use modals, this function will return
         * the index specified by the user's preferences in the view. If the user has chosen to not show the dialog
         * again, this function will return the last choice.
         */
        std::function<size_t(std::string_view id, const std::vector<LocalizedText> &choices, const LocalizedText &str,
            const LocalizedText &title, CoreMessageTone type)>
            show_multiple_choice_dialog;

        /**
         * \brief Asks the user a Yes/No question.
         * \param id The dialog's unique identifier. Used for correlating a user's choice with a dialog.
         * \param str The dialog content.
         * \param title The dialog title.
         * \param warning Whether the tone of the message is perceived as a warning.
         * \return Whether the user answered Yes. If the user has chosen to not use modals, this function will return
         * the value specified by the user's preferences in the view. If the user has chosen to not show the dialog
         * again, this function will return the last choice.
         */
        std::function<bool(std::string_view id, const LocalizedText &str, const LocalizedText &title, bool warning)>
            show_ask_dialog = [](const auto &...) { return true; };

        /**
         * \brief Shows the user a dialog.
         * \param str The dialog content.
         * \param title The dialog title.
         * \param type The dialog's tone.
         */
        std::function<void(const LocalizedText &str, const LocalizedText &title, CoreMessageTone type)> show_dialog =
            [](const auto &...) {};

        /**
         * \brief Shows a notification.
         * \param id The id for this kind of notification.
         * \param str The notification content.
         * \param title The notification title.
         * \param tone The notification's tone.
         */
        std::function<void(
            std::string_view id, const LocalizedText &str, const LocalizedText &title, CoreMessageTone tone)>
            show_notification = [](const auto &...) {};

        /**
         * \brief Writes the MGE compositor's current emulation front buffer into the destination buffer.
         * \param buffer The video buffer. Must be at least of size <c>width * height * 4</c>, as acquired by
         * <c>plugin_funcs.get_video_size</c>.
         */
        std::function<void(void *)> copy_video = [](const auto &...) {};

        /**
         * \brief Finds the first rom from the available ROM list which matches the predicate.
         * \param predicate A predicate which determines if the rom matches.
         * \return The rom's path, or an empty string if no rom was found.
         */
        std::function<std::filesystem::path(const std::function<bool(const CoreROMHeader &)> &predicate)>
            find_available_rom = [](const auto &...) { return std::filesystem::path(); };

        /**
         * \return Whether MGE functionality is currently available.
         */
        std::function<bool()> mge_available = []() { return false; };

        /**
         * \brief Fills the screen with the specified data.
         * The size of the buffer is determined by the resolution returned by the get_video_size (MGE) or readScreen
         * (Non-MGE) functions. Note that the buffer format is 32bpp BGRA.
         */
        std::function<void(void *data)> load_screen = [](const auto &...) {};

        /**
         * \brief Gets the plugin names.
         * \param video Pointer to the video plugin name buffer. Destination must be at least 64 bytes large. If null,
         * no data will be written. \param audio Pointer to the audio plugin name buffer. Destination must be at least
         * 64 bytes large. If null, no data will be written. \param input Pointer to the input plugin name buffer.
         * Destination must be at least 64 bytes large. If null, no data will be written. \param rsp Pointer to the RSP
         * plugin name buffer. Destination must be at least 64 bytes large. If null, no data will be written. \note Must
         * be called after loading plugins and their globals.
         */
        std::function<void(char *video, char *audio, char *input, char *rsp)> get_plugin_names = [](const auto &...) {};

        /**
         * \brief The savestate callback wrapper, which is invoked prior to individual savestate callbacks.
         * Can be used to display generic error information.
         */
        std::function<void(const CoreSTCallbackInfo &info, const std::vector<uint8_t> &buffer)> st_pre_callback =
            [](const CoreSTCallbackInfo &, const std::vector<uint8_t> &) {};

        /*
         * \brief Reports whether savestate operations are pending.
         */
        std::function<void(bool)> st_pending_changed = [](bool) {};

        std::function<void()> video_process_rdp_list;
        std::function<void()> video_show_cfb;
        std::function<void()> video_vi_status_changed;
        std::function<void()> video_vi_width_changed;
        std::function<void(int32_t *width, int32_t *height)> video_get_video_size;
        std::function<void(uint32_t)> video_fb_read;
        std::function<void(uint32_t addr, uint32_t size)> video_fb_write;
        std::function<void(CoreFBInfo[6])> video_fb_get_frame_buffer_info;

        std::function<void(CoreSystemType system_type)> audio_ai_dacrate_changed;
        std::function<void()> audio_ai_len_changed;
        std::function<uint32_t()> audio_ai_read_length;
        std::function<void()> audio_process_alist;

        std::function<void(int32_t controller, unsigned char *command)> input_controller_command;
        std::function<void(int32_t controller, CoreButtons *keys)> input_get_keys;
        std::function<void(int32_t controller, CoreButtons keys)> input_set_keys;
        std::function<void(int32_t controller, unsigned char *command)> input_read_controller;

        std::function<uint32_t(uint32_t)> rsp_do_rsp_cycles;
    };

    /**
     * \brief The context of a core instance.
     * There currently can't be multiple core instances running simultaneously.
     */
    struct CoreCtx
    {
        uint8_t *rom;
        uint32_t *rdram;
        CoreRDRAMReg *rdram_register;
        CorePIReg *pi_register;
        CoreMIPSReg *mi_register;
        CoreSPReg *sp_register;
        CoreSIReg *si_register;
        CoreVIReg *vi_register;
        CoreRSPReg *rsp_register;
        CoreRIReg *ri_register;
        CoreAIReg *ai_register;
        CoreDPCReg *dpc_register;
        CoreDPSReg *dps_register;
        uint32_t *sp_dmem;
        uint32_t *sp_imem;
        uint32_t *pif_ram;
        size_t *rcp_counter;

#pragma region Emulator

        /**
         * \brief Performs an in-place endianness correction on a rom's header.
         * \param rom The rom buffer, which must be at least 131 bytes large.
         */
        std::function<void(uint8_t *rom)> vr_byteswap;

        /**
         * \brief Gets the currently loaded rom's path. If no rom is loaded, the function returns an empty string.
         */
        std::function<std::filesystem::path()> vr_get_rom_path;

        /**
         * \brief Gets the number of lag frames.
         */
        std::function<size_t()> vr_get_lag_count;

        /**
         * \brief Gets whether the core is currently executing.
         */
        std::function<bool()> vr_get_core_executing;

        /**
         * \brief Gets whether the emu is launched.
         */
        std::function<bool()> vr_get_launched;

        /**
         * \brief Gets the number of frames left in the current frame advance, or 0 if the core isn't frame-advancing.
         */
        std::function<size_t()> vr_get_frame_advance;

        /**
         * \brief Gets whether the core is currently paused.
         */
        std::function<bool()> vr_get_paused;

        /**
         * \brief Pauses the emulator.
         */
        std::function<void()> vr_pause_emu;

        /**
         * \brief Resumes the emulator.
         */
        std::function<void()> vr_resume_emu;

        /**
         * \brief Increments the wait counter.
         * \remarks If the counter is greater than 0, the core will wait for the counter to be 0 before continuing to
         * the next frame. This function is thread-safe.
         */
        std::function<void()> vr_wait_increment;

        /**
         * \brief Decrements the wait counter.
         * \remarks If the counter is greater than 0, the core will wait for the counter to be 0 before continuing to
         * the next frame. This function is thread-safe.
         */
        std::function<void()> vr_wait_decrement;

        /**
         * \brief Starts the emulator.
         * \param path Path to a rom or corresponding movie file.
         * \return The operation result.
         * \remarks This function must be called from a thread that isn't interlocked with the emulator thread.
         */
        std::function<CoreResult(std::filesystem::path path)> vr_start_rom;

        /**
         * \brief Stops the emulator.
         * \param stop_vcr Whether all VCR operations will be stopped. When resetting the ROM due to an in-movie
         * restart, this needs to be false. \return The operation result. \remarks This function must be called from a
         * thread that isn't interlocked with the emulator thread.
         */
        std::function<CoreResult(bool stop_vcr)> vr_close_rom;

        /**
         * \brief Resets the emulator.
         * \param reset_save_data Whether save data (e.g.: EEPROM, SRAM, Mempak) will be reset.
         * \param stop_vcr Whether all VCR operations will be stopped. When resetting the ROM due to an in-movie
         * restart, this needs to be false. \return The operation result. \remarks This function must be called from a
         * thread that isn't interlocked with the emulator thread.
         */
        std::function<CoreResult(bool reset_save_data, bool stop_vcr)> vr_reset_rom;

        /**
         * \brief Starts frame advancing the specified amount of frames.
         */
        std::function<void(size_t)> vr_frame_advance;

        /**
         * \brief Gets the speed mode.
         * \return The current speed mode.
         */
        std::function<CoreSpeedMode()> vr_get_speed_mode;

        /**
         * \brief Gets the effective speed mode. It may be different from the speed mode set by `vr_set_speed_mode`.
         * \return The effective speed mode.
         */
        std::function<CoreSpeedMode()> vr_get_effective_speed_mode;

        /**
         * \brief Sets the speed mode.
         * \param mode The speed mode to set.
         */
        std::function<void(CoreSpeedMode mode)> vr_set_speed_mode;

        /**
         * \brief Gets the GS button state.
         */
        std::function<bool()> vr_get_gs_button;

        /**
         * \brief Sets the GS button state.
         */
        std::function<void(bool)> vr_set_gs_button;

        /**
         * \param country_code A rom's country code.
         * \return The maximum amount of VIs per second intended.
         */
        std::function<uint32_t(uint16_t country_code)> vr_get_vis_per_second;

        /**
         * \param country_code A rom's country code.
         * \return The rom's system type. Unknown country codes are treated as PAL.
         */
        std::function<CoreSystemType(uint16_t country_code)> vr_system_type_for_country_code;

        /**
         * \return The current audio sample rate, or zero if the DAC rate is uninitialized.
         */
        std::function<uint32_t()> vr_get_audio_sample_rate;

        /**
         * \breif Gets the rom header.
         */
        std::function<CoreROMHeader *()> vr_get_rom_header;

        /**
         * \param country_code A rom's country code.
         * \return The rom's country name.
         */
        std::function<std::string(uint16_t country_code)> vr_country_code_to_country_name;

        /**
         * \param country_code A ROM country code.
         * \return A localized country label for display.
         */
        std::function<LocalizedText(uint16_t country_code)> vr_country_code_to_country_text;

        /**
         * \brief Updates internal timings after the speed modifier changes.
         */
        std::function<void()> vr_on_speed_modifier_changed;

        /**
         * \brief Updates internal state after `cfg->allow_ultra_fast_forward` changes.
         * Must be called from a thread that's not coupled to the emulator thread (or the emulator thread itself).
         */
        std::function<void()> vr_on_allow_ultra_fast_forward_changed;

        /**
         * \brief Invalidates the dynarec code cache for the block containing the specified address.
         * \param addr The address. If UINT32_MAX, the entire cache is invalidated.
         */
        std::function<void(uint32_t addr)> vr_recompile;

        /**
         * \brief Returns the FPS and VI/s timings.
         * \remark This function is thread-safe.
         */
        std::function<void(float &, float &)> vr_get_timings;

#pragma endregion

#pragma region VCR

        /**
         * \brief Parses a movie's header
         * \param path The movie's path
         * \param header The header to fill
         * \return The operation result
         */
        std::function<CoreResult(std::filesystem::path path, CoreVCRMovieHeader *header)> vcr_parse_header;

        /**
         * \brief Reads the inputs from a movie
         * \param path The movie's path
         * \param inputs The button collection to fill
         * \return The operation result
         */
        std::function<CoreResult(std::filesystem::path path, std::vector<CoreButtons> &inputs)> vcr_read_movie_inputs;

        /**
         * \brief Starts playing back a movie
         * \param path The movie's path
         * \return The operation result
         */
        std::function<CoreResult(std::filesystem::path path)> vcr_start_playback;

        /**
         * \brief Starts recording a movie
         * \param path The movie's path
         * \param flags Start flags, see MOVIE_START_FROM_X
         * \param author The movie author's name
         * \param description The movie's description
         * \return The operation result
         */
        std::function<CoreResult(
            std::filesystem::path path, uint16_t flags, std::string author, std::string description)>
            vcr_start_record;

        /**
         * \brief Continues recording a movie.
         * \return The operation result
         */
        std::function<CoreResult()> vcr_continue_recording;

        /**
         * \brief Replaces the author and description information of a movie
         * \param path The movie's path
         * \param author The movie author's name
         * \param description The movie's description
         * \return The operation result
         */
        std::function<CoreResult(const std::filesystem::path &path, std::optional<std::string> author,
            std::optional<std::string> description)>
            vcr_replace_author_info;

        /**
         * \brief Gets information about the current seek operation.
         */
        std::function<CoreVCRSeekInfo()> vcr_get_seek_info;

        /**
         * \brief Begins seeking to a frame in the current movie.
         * \param str A seek format string
         * \param pause_at_end Whether the emu should be paused when the seek operation ends
         * \return The operation result
         * \remarks When the seek operation completes, the SeekCompleted message will be sent. The seek operation might
         * end before the target frame is reached.
         *
         * Seek string format possibilities:
         *	"n" - Frame
         *	"+n", "-n" - Relative to current sample
         *	"^n" - Sample n from the end
         *
         */
        std::function<CoreResult(std::string str, bool pause_at_end)> vcr_begin_seek;

        /**
         * \brief Stops the current seek operation
         */
        std::function<void()> vcr_stop_seek;

        /**
         * \brief Gets whether the VCR engine is currently performing a seek operation
         */
        std::function<bool()> vcr_is_seeking;

        /**
         * \brief Writes a backup of the current movie to the backup folder.
         * \return The operation result
         */
        std::function<CoreResult()> vcr_write_backup;

        /**
         * \brief Stops all running tasks
         * \return The operation result
         */
        std::function<CoreResult()> vcr_stop_all;

        /**
         * \brief Gets the current movie path. Only valid when task is not idle.
         */
        std::function<std::filesystem::path()> vcr_get_path;

        /**
         * \brief Gets the current task
         */
        std::function<CoreVCRTask()> vcr_get_task;

        /**
         * Gets the sample length of the current movie. If no movie is active, the function returns UINT32_MAX.
         */
        std::function<uint32_t()> vcr_get_length_samples;

        /**
         * Gets the VI length of the current movie. If no movie is active, the function returns UINT32_MAX.
         */
        std::function<uint32_t()> vcr_get_length_vis;

        /**
         * Gets the current VI in the current movie. If no movie is active, the function returns -1.
         */
        std::function<int32_t()> vcr_get_current_vi;

        /**
         * Gets a copy of the current input buffer.
         */
        std::function<std::vector<CoreButtons>()> vcr_get_inputs;

        /**
         * Gets the controller index associated with a sample in the current movie's input buffer.
         * The sample index can be outside the range of the input buffer.
         * This function assumes temporally consistent, sequential and ascending-order controller polling and therefore
         * only works for certain games (e.g. SM64). Returns -1 if idle or no controllers are attached.
         */
        std::function<int32_t(size_t sample)> vcr_controller_index_for_sample;

        /**
         * Begins a warp modification operation. A "warp modification operation" is the changing of sample data which is
         * temporally behind the current sample.
         *
         * The VCR engine will find the last common sample between the current input buffer and the provided one.
         * Then, the closest savestate prior to that sample will be loaded and recording will be resumed with the
         * modified inputs up to the sample the function was called at.
         *
         * This operation is long-running and status is reported via the WarpModifyStatusChanged message.
         * A successful warp modify operation can be detected by the status changing from warping to none with no errors
         * inbetween.
         *
         * If the provided buffer is identical to the current input buffer (in both content and size), the operation
         * will succeed with no seek.
         *
         * If the provided buffer is larger than the current input buffer and the first differing input is after the
         * current sample, the operation will succeed with no seek. The input buffer will be overwritten with the
         * provided buffer and when the modified frames are reached in the future, they will be "applied" like in
         * playback mode.
         *
         * If the provided buffer is smaller than the current input buffer, the VCR engine will seek to the last frame
         * and otherwise perform the warp modification as normal.
         *
         * An empty input buffer will cause the operation to fail.
         *
         * \param inputs The input buffer to use.
         * \return The operation result
         */
        std::function<CoreResult(const std::vector<CoreButtons> &inputs)> vcr_begin_warp_modify;

        /**
         * Gets the warp modify status
         */
        std::function<bool()> vcr_get_warp_modify_status;

        /**
         * Gets the first differing frame when performing a warp modify operation.
         * If no warp modify operation is active, the function returns SIZE_MAX.
         */
        std::function<size_t()> vcr_get_warp_modify_first_difference_frame;

        /**
         * Gets the current seek savestate frames.
         * Keys are frame numbers, values are unimportant and abscence of a seek savestate at a frame is marked by the
         * respective key not existing.
         */
        std::function<void(std::unordered_map<size_t, bool> &map)> vcr_get_seek_savestate_frames;

        /**
         * Gets whether a seek savestate exists at the specified frame.
         * The returned state changes when the <c>SeekSavestatesChanged</c> message is sent.
         */
        std::function<bool(size_t frame)> vcr_has_seek_savestate_at_frame;

        /**
         * Tries to resolve a seek string into a frame number.
         * Returns std::nullopt if the string is invalid.
         */
        std::function<std::optional<size_t>(const std::string &str)> vcr_try_resolve_seek_str;

        /**
         * Gets information about generated files for a movie.
         * \param movie_path The path to the movie.
         * \param flags The start flags.
         * \return Information about the generated files.
         */
        std::function<CoreVCRGeneratedFileInfo(const std::filesystem::path &movie_path, uint16_t flags)>
            vcr_get_generated_file_info;

#pragma endregion

#pragma region Tracelog

        /**
         * \brief Gets whether tracelogging is active.
         */
        std::function<bool()> tl_active;

        /**
         * \brief Starts trace logging to the specified file.
         * \param path The output path.
         * \param binary Whether log output is in a binary format.
         * \param append Whether log output will be appended to the file.
         */
        std::function<void(std::filesystem::path path, bool binary, bool append)> tl_start;

        /**
         * \brief Stops trace logging.
         */
        std::function<void()> tl_stop;

#pragma endregion

#pragma region Parity Checker

        /**
         * \brief Starts the parity checker with the specified sample interval.
         * While active, the core will log a combined hash of sync-determining emulator state (starting from the first
         * sample after the parity checker is started) every `interval` samples.
         * \param interval Sample interval between checkpoints in range `[1, INT32_MAX]`.
         */
        std::function<void(int32_t interval)> pc_start;

        /**
         * \brief Stops the parity checker and logs the final hash.
         */
        std::function<void()> pc_stop;

        /**
         * \brief Gets whether the parity checker is currently active.
         */
        std::function<bool()> pc_active;

#pragma endregion

#pragma region Savestates

        /**
         * \brief Executes a savestate operation to a path.
         * \param path The savestate's path.
         * \param job The job to set.
         * \param callback The callback to call when the operation is complete.
         * \param ignore_warnings Whether warnings, such as those about ROM compatibility, shouldn't be shown.
         * \warning The operation won't complete immediately. Must be called via AsyncExecutor unless calls are
         * originating from the emu thread. \return Whether the operation was enqueued.
         */
        std::function<bool(
            const std::filesystem::path &path, CoreSTJob job, const CoreSTCallback &callback, bool ignore_warnings)>
            st_do_file;

        /**
         * Executes a savestate operation in-memory.
         * \param buffer The buffer to use for the operation. If the <see cref="job"/> is <see cref="e_st_job::save"/>,
         * this parameter is ignored.
         * \param job The job to set. \param callback The callback to call when the operation
         * is complete. \param ignore_warnings Whether warnings, such as those about ROM compatibility, shouldn't be
         * shown. \warning The operation won't complete immediately. Must be called via AsyncExecutor unless calls are
         * originating from the emu thread. \return Whether the operation was enqueued.
         */
        std::function<bool(
            const std::vector<uint8_t> &buffer, CoreSTJob job, const CoreSTCallback &callback, bool ignore_warnings)>
            st_do_memory;

        /**
         * Gets the undo savestate buffer. Will be empty will no undo savestate is available.
         */
        std::function<void(std::vector<uint8_t> &buffer)> st_get_undo_savestate;

#pragma endregion

#pragma region Debugger

        /**
         * \brief Adds a breakpoint at the given address with the given callback.
         * \param address The address to break at.
         * \param callback The callback to call when the breakpoint is hit.
         * \return The ID of the breakpoint.
         */
        std::function<CoreBreakpointId(uintptr_t address, const CoreBreakpointCallback &callback)> dbg_add_breakpoint;

        /**
         * \brief Removes a breakpoint by its ID.
         * \param id The ID of the breakpoint to remove.
         */
        std::function<void(const CoreBreakpointId &id)> dbg_remove_breakpoint;

        /**
         * \brief Disassembles an instruction at a given address.
         * \param state The CPU state to disassemble.
         * \return The disassembled instruction as a string.
         */
        std::function<std::string(const CoreDbgCPUState &state)> dbg_disassemble;

#pragma endregion

#pragma region Cheats

        /**
         * \brief Compiles a cheat code from code.
         * \param code The cheat code. Must be in the GameShark format.
         * \param cheat The compiled cheat. If the compilation fails, the cheat won't be mutated.
         * \return Whether the compilation was successful.
         */
        std::function<bool(std::string_view code, CoreCheat &cheat)> cht_compile;

        /**
         * \brief Gets the cheat override stack.
         */
        std::function<void(std::stack<std::vector<CoreCheat>> &)> cht_get_override_stack;

        /**
         * \brief Gets the cheat list.
         * \remarks The returned cheat list may not be the one set via cht_set_list, as the core can apply cheat
         * overrides.
         */
        std::function<void(std::vector<CoreCheat> &)> cht_get_list;

        /**
         * \brief Gets whether the effective cheat list contains an active cheat.
         * \remarks This function is thread-safe.
         */
        std::function<bool()> cht_has_active;

        /**
         * \brief Gets whether the effective cheat list is managed by a core override.
         * \remarks This function is thread-safe.
         */
        std::function<bool()> cht_has_override;

        /**
         * \brief Reads the cheats specified in a file.
         * \param path The cheat collection file to read from.
         * \param cheats The cheat vector to write the cheats into.
         * \return Whether the operation succeeded.
         */
        std::function<bool(const std::filesystem::path &path, std::vector<CoreCheat> &cheats)> cht_read_from_file;

        /**
         * \brief Serializes cheats in the format read by cht_read_from_file.
         * \param include_core_cheats Whether to serialize the effective core override instead of the host collection.
         * \return The serialized cheats, or an empty string if the collection is empty.
         */
        std::function<std::string(bool include_core_cheats)> cht_serialize;

        /**
         * \brief Sets the cheat list.
         * \remarks If a core cheat override is active, cht_set_list will do nothing.
         */
        std::function<void(const std::vector<CoreCheat> &)> cht_set_list;

#pragma endregion
    };

#ifdef __cplusplus
}

#pragma region Helper Functions

constexpr uint32_t rdram_address_mask = 0x7FFFFF;
constexpr uint32_t rdram_size = 0x800000;

/**
 * \brief Converts an address for RDRAM operations with the specified size.
 * \param addr An address.
 * \param size The window size.
 * \return The converted address, or std::nullopt if the size is invalid.
 */
constexpr std::optional<uint32_t> to_addr(const uint32_t addr, const uint8_t size)
{
    constexpr auto s8 = 3;
    constexpr auto s16 = 2;

    switch (size)
    {
    case 1:
        return addr ^ 3;
    case 2:
        return addr ^ 2;
    case 4:
    case 8:
        return addr;
    default:
        return std::nullopt;
    }
}

/**
 * \brief Gets the value at the specified address from RDRAM.
 * \tparam T The value's type.
 * \tparam n64_order Assemble eight-byte values in N64 byte order.
 * \param addr The start address of the value.
 * \return The value at the address, or std::nullopt if the read would be out-of-bounds.
 */
template <typename T, bool n64_order = true> constexpr std::optional<T> rdram_load(uint8_t *rdram, const uint32_t addr)
{
    const auto addr_opt = to_addr(addr, sizeof(T));
    if (!addr_opt) return std::nullopt;

    const uint32_t addr_ = *addr_opt & rdram_address_mask;
    if (addr_ + sizeof(T) > rdram_size) return std::nullopt;
    if constexpr (sizeof(T) == 8 && n64_order)
    {
        uint64_t bits = 0;
        for (uint32_t i = 0; i < sizeof(bits); ++i)
        {
            bits = (bits << 8) | rdram[*to_addr(addr_ + i, 1)];
        }
        return std::bit_cast<T>(bits);
    }
    else if constexpr (sizeof(T) == 8)
    {
        T value;
        std::memcpy(&value, rdram + addr_, sizeof(value));
        return value;
    }
    else
    {
        return *(T *)(rdram + addr_);
    }
}

/**
 * \brief Sets the value at the specified address in RDRAM.
 * \tparam T The value's type.
 * \tparam n64_order Store eight-byte values in N64 byte order.
 * \param addr The start address of the value.
 * \param value The value to set.
 * \return Whether the write was successful (i.e. the address was within the RDRAM bounds).
 */
template <typename T, bool n64_order = true> bool rdram_store(uint8_t *rdram, const uint32_t addr, T value)
{
    const auto addr_opt = to_addr(addr, sizeof(T));
    if (!addr_opt) return false;

    const uint32_t addr_ = *addr_opt & rdram_address_mask;
    if (addr_ + sizeof(T) > rdram_size) return false;
    if constexpr (sizeof(T) == 8 && n64_order)
    {
        auto bits = std::bit_cast<uint64_t>(value);
        for (uint32_t i = sizeof(bits); i > 0; --i)
        {
            rdram[*to_addr(addr_ + i - 1, 1)] = static_cast<uint8_t>(bits);
            bits >>= 8;
        }
    }
    else if constexpr (sizeof(T) == 8)
    {
        std::memcpy(rdram + addr_, &value, sizeof(value));
    }
    else
    {
        *(T *)(rdram + addr_) = value;
    }
    return true;
}

#pragma endregion

/**
 * \brief Creates a core instance with the specified parameters.
 * \remark Only one core instance is currently supported.
 */
CoreResult create(CoreParams *params, CoreCtx **ctx);

#endif
} // namespace Core
