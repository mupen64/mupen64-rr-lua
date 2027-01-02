/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <array>
#include <filesystem>
#include <mutex>
#include <queue>
#include <string>
#include <vector>

#include <Core/API.hpp>
#include <R4300/R4300.hpp>

namespace Core::VCR
{
struct VCRState
{
    std::filesystem::path movie_path{};
    CoreVCRTask task = CoreVCRTask::Idle;

    // The settings that the current movie needs.
    std::optional<CoreVCRSyncParams> sync_config;
    // The movie settings that the running ROM has been started with, or nothing if it uses the user's settings.
    // Compiled code depends on them, so they only change while the ROM is starting or stopping.
    std::optional<CoreVCRSyncParams> active_sync_config;
    // Identifies the last requested restart, so that outdated ones can be told apart.
    size_t sync_restart_id{};
    // Whether the ROM is restarting to apply other sync settings, and hasn't returned to its previous state yet.
    bool sync_restarting{};
    bool owns_cheat_layer = false;

    bool reset_pending{};

    std::optional<size_t> seek_to_frame{};
    size_t seek_start_sample{};
    bool seek_pause_at_end{};
    bool seek_savestate_loading{};
    std::unordered_map<size_t, std::vector<uint8_t>> seek_savestates{};
    // The save files as of the seek savestate at sample 0
    R4300::SaveFiles start_save_files{};

    bool warp_modify_active{};
    size_t warp_modify_first_difference_frame{};

    CoreVCRMovieHeader hdr{};
    std::vector<CoreButtons> inputs{};

    int32_t current_sample = -1;
    int32_t current_vi = -1;

    bool reset_requested{};
    std::queue<std::function<void()>> post_controller_poll_callbacks{};
};

/**
 * \brief The movie freeze buffer, which is used to store the movie (with only essential data) associated with a
 * savestate inside the savestate.
 */
struct freeze_info
{
    uint32_t size{};
    uint32_t uid{};
    uint32_t current_sample{};
    uint32_t current_vi{};
    uint32_t length_samples{};
    std::vector<CoreButtons> input_buffer{};
};

struct SyncData
{
    std::optional<bool> wii_vc;
    std::optional<bool> c_eq_s_accurate;
    std::optional<bool> accurate_rdp_completion;
    std::optional<double> cpu_cf;
    std::optional<double> rcp_lag_factor;
};

extern VCRState g_state;
extern std::mutex g_mutex;

/**
 * \brief Notifies VCR engine about controller being polled
 * \param index The polled controller's index
 * \param input The controller's input data
 */
void on_controller_poll(int32_t index, CoreButtons *input);

/**
 * \brief Notifies VCR engine about a new VI
 */
void on_vi();

/**
 * HACK: The VCR engine can prevent the core from pausing. Gets whether the core should be allowed to pause.
 */
bool allows_core_pause();
bool allows_core_unpause();
void request_reset();
CoreResult read_movie_header(std::vector<uint8_t> buf, CoreVCRMovieHeader *header);
CoreResult parse_header(std::filesystem::path path, CoreVCRMovieHeader *header);
CoreResult read_movie_inputs(std::filesystem::path path, std::vector<CoreButtons> &inputs);
CoreResult start_playback(std::filesystem::path path);
CoreResult start_record(std::filesystem::path path, uint16_t flags, std::string author, std::string description);
CoreResult continue_recording();
std::filesystem::path get_branch_path(const std::filesystem::path &movie_path);
CoreResult branch_movie();
CoreResult replace_author_info(
    const std::filesystem::path &path, std::optional<std::string> author, std::optional<std::string> description);
CoreVCRSeekInfo get_seek_info();
CoreResult begin_seek(std::string str, bool pause_at_end);
void stop_seek();
bool is_seeking();
bool freeze(freeze_info &freeze);
CoreResult unfreeze(const freeze_info &freeze);
CoreResult write_backup();
CoreResult stop_all();
std::filesystem::path get_path();
CoreVCRTask get_task();
bool has_sync_override();
/** Picks the sync settings for a ROM that's starting. They stay the same until it stops. */
void apply_sync_config();
/** Goes back to the user's sync settings after a ROM has stopped. */
void clear_active_sync_config();
/** Whether the running ROM uses other sync settings than the current movie, or the user if there is no movie, wants. */
bool needs_sync_restart();
std::optional<CoreVCRSyncParams> get_sync_params();
uint32_t get_length_samples();
uint32_t get_length_vis();
int32_t get_current_vi();
std::vector<CoreButtons> get_inputs();
int32_t controller_index_for_sample(size_t sample);
CoreResult begin_warp_modify(const std::vector<CoreButtons> &inputs);
bool get_warp_modify_status();
size_t get_warp_modify_first_difference_frame();
void get_seek_savestate_frames(std::unordered_map<size_t, bool> &map);
bool has_seek_savestate_at_frame(size_t frame);
std::optional<size_t> try_resolve_seek_str(const std::string &str);
CoreVCRGeneratedFileInfo get_generated_file_info(const std::filesystem::path &movie_path, uint16_t flags);

std::optional<SyncData> get_sync_data_from_header(const CoreVCRMovieHeader &header);
CoreVCRSyncParams extract_sync_params(const CoreCfg &cfg);
bool has_sync_difference(const CoreVCRSyncParams &movie, const CoreCfg &chosen);
} // namespace Core::VCR
