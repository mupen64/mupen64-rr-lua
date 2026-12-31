/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "VCR.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <ios>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>
#include <utility>

#ifdef _WIN32
#include <cstring>
#else
#include <safeclib/safe_str_lib.h>
#endif

#include <Common/IOUtils.hpp>
#include <Common/StrUtils.hpp>

#include <Core/Types.hpp>
#include <Core.hpp>
#include <Cheats.hpp>
#include <Core/API.hpp>
#include <Memory/Savestates.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Rom.hpp>
#include <R4300/VCR.hpp>

namespace Core::VCR
{
using namespace std::string_view_literals;

static constexpr bool is_author_character(char value)
{
    return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') || value == '1';
}

constexpr auto movie_magic = 0x1a34364d;
constexpr auto latest_movie_version = 3;
constexpr auto st_extensions = {".st"sv, ".savestate"sv};
constexpr auto cht_extensions = {".cht"sv};

VCRState g_state{};
std::mutex g_mutex{};
static std::atomic_bool sync_override_needed{};
static std::mutex sync_params_mtx{};
static std::optional<CoreVCRSyncParams> cached_sync_params{};
static std::optional<CoreVCRSyncParams> last_movie_sync_params{};

class anti_lock
{
  public:
    anti_lock() { g_mutex.unlock(); }

    ~anti_lock() { g_mutex.lock(); }
};

bool is_task_recording(CoreVCRTask task);

static void publish_sync_params(const std::optional<CoreVCRSyncParams> &params)
{
    if (last_movie_sync_params == params) return;
    last_movie_sync_params = params;
    std::scoped_lock lock(sync_params_mtx);
    cached_sync_params = params;
}

static void refresh_sync_override_status()
{
    // The settings of a movie stay active after it has been stopped, until the ROM restarts.
    const auto &movie = g_state.sync_config ? g_state.sync_config : g_state.active_sync_config;
    if (!movie)
    {
        sync_override_needed.store(false, std::memory_order_relaxed);
        publish_sync_params(std::nullopt);
        return;
    }

    publish_sync_params(movie);
    sync_override_needed.store(has_sync_difference(*movie, *g_params->cfg), std::memory_order_relaxed);
}

static void set_sync_config(const CoreVCRSyncParams &params)
{
    g_state.sync_config = params;
    refresh_sync_override_status();
}

void apply_sync_config()
{
    std::unique_lock lock(g_mutex);
    if (g_params->cfg->vcr_adjust_settings_for_sync)
        g_state.active_sync_config = g_state.sync_config;
    else
        g_state.active_sync_config.reset();
    refresh_sync_override_status();
}

void clear_active_sync_config()
{
    std::unique_lock lock(g_mutex);
    g_state.active_sync_config.reset();
    refresh_sync_override_status();
}

bool needs_sync_restart()
{
    const bool adjust = g_state.sync_config && g_params->cfg->vcr_adjust_settings_for_sync;
    const auto wanted = adjust ? *g_state.sync_config : extract_sync_params(*g_params->cfg);
    return wanted != R4300::get_sync_config();
}

// Ends a restart unless a newer one has replaced it. Returns whether it was the current one.
static bool end_sync_restart(size_t id)
{
    if (g_state.sync_restart_id != id) return false;
    g_state.sync_restarting = false;
    return true;
}

// Restarts the ROM with the sync settings that are wanted now, and then loads a savestate with the given function.
// Polls are ignored until then, since they don't belong to the movie. Has to be called with the lock held, and only
// while a savestate that the movie can continue from exists.
static void restart_rom_for_sync(std::function<void(const CoreSTCallback &callback)> load, CoreSTCallback on_loaded)
{
    const auto id = ++g_state.sync_restart_id;
    g_state.sync_restarting = true;
    g_params->log_info("[VCR] Restarting the ROM to apply other sync settings...");

    g_params->submit_task([=] {
        CoreResult result;
        {
            std::lock_guard emu_lock(R4300::g_state.emu_mutex);
            {
                std::unique_lock lock(g_mutex);
                if (g_state.sync_restart_id != id) return;
            }
            const bool was_paused = R4300::get_paused();
            result = R4300::reset_rom_impl(false, false, true);
            // Pauses at the first poll, where the savestate gets loaded.
            if (result == CoreResult::Res_Ok && was_paused) R4300::pause_emu();
        }

        if (result != CoreResult::Res_Ok)
        {
            std::unique_lock lock(g_mutex);
            if (!end_sync_restart(id)) return;
            g_params->show_dialog("Failed to restart the ROM with the sync settings of the movie.\nThe movie will be "
                                  "stopped.",
                "VCR", CoreMessageTone::Error);
            anti_lock bypass;
            g_ctx.vcr_stop_all();
            return;
        }

        {
            std::unique_lock lock(g_mutex);
            // The state still gets restored if the movie has been stopped, but not if another one has started since.
            if (g_state.sync_restart_id != id && g_state.task != CoreVCRTask::Idle) return;
        }
        load([=](const CoreSTCallbackInfo &info, const std::vector<uint8_t> &buffer) {
            {
                std::unique_lock lock(g_mutex);
                if (!end_sync_restart(id)) return;
            }
            on_loaded(info, buffer);
        });
    });
}

// Applies the wanted sync settings to a movie that's already running, and continues from the same point.
static void request_sync_restart()
{
    if (!R4300::g_state.core_executing || !needs_sync_restart()) return;

    const auto id = ++g_state.sync_restart_id;
    const auto on_error = [] {
        g_params->show_dialog("Failed to apply the sync settings of the movie.\nRecording will be stopped.", "VCR",
            CoreMessageTone::Error);
        g_ctx.vcr_stop_all();
    };

    // NOTE: This can be called while a savestate is being loaded, so it has to happen on another thread.
    g_params->submit_task([=] {
        Savestates::do_memory_save_move({}, false, [=](const CoreResult result, std::vector<uint8_t> &&buffer) {
            std::unique_lock lock(g_mutex);
            if (g_state.sync_restart_id != id) return;
            if (result != CoreResult::Res_Ok)
            {
                anti_lock bypass;
                on_error();
                return;
            }

            const auto state = std::make_shared<std::vector<uint8_t>>(std::move(buffer));
            restart_rom_for_sync(
                [state](
                    const CoreSTCallback &callback) { g_ctx.st_do_memory(*state, CoreSTJob::Load, callback, true); },
                [on_error](const CoreSTCallbackInfo &info, auto &&...) {
                    if (info.result != CoreResult::Res_Ok) on_error();
                });
        });
    });
}

// Marks a movie as recorded with the user's sync settings. Returns false if its format is from a newer version. The
// settings have to be applied with apply_user_sync_settings() once the movie is the current one.
static bool upgrade_accuracy_format(CoreVCRMovieHeader &hdr)
{
    const auto current_version = CoreVCRMovieHeader{}.extended_version;
    if (hdr.extended_version > current_version) return false;

    hdr.extended_version = current_version;
    hdr.extended_flags.data = 0;
    hdr.extended_flags.modern = g_params->cfg->accuracy_mode != 0;
    std::fill(std::begin(hdr.extended_data.reserved), std::end(hdr.extended_data.reserved), 0);
    return true;
}

static void apply_user_sync_settings()
{
    set_sync_config(extract_sync_params(*g_params->cfg));
    request_sync_restart();
}

bool write_movie_impl(const CoreVCRMovieHeader *hdr, const std::vector<CoreButtons> &inputs, std::ofstream &out)
{
    CoreVCRMovieHeader hdr_copy = *hdr;

    if (!g_params->cfg->vcr_write_extended_format)
    {
        g_params->log_info("[VCR] vcr_write_extended_format disabled, replacing new sections with 0...");
        hdr_copy.extended_version = 0;
        memset(&hdr_copy.extended_flags, 0, sizeof(hdr_copy.extended_flags));
        memset(&hdr_copy.extended_data, 0, sizeof(hdr_copy.extended_data));
    }

    out.write(reinterpret_cast<const char *>(&hdr_copy), sizeof(CoreVCRMovieHeader));
    if (hdr_copy.length_samples != 0)
    {
        out.write(reinterpret_cast<const char *>(inputs.data()), sizeof(CoreButtons) * hdr_copy.length_samples);
    }
    out.close();
    return out.good();
}

// Writes the movie header + inputs to current movie_path
bool write_movie()
{
    if (!is_task_recording(g_state.task))
    {
        g_params->log_info("[VCR] Tried to flush current movie while not in recording task");
        return true;
    }

    g_params->log_info("[VCR] Flushing current movie...");

    std::ofstream out(g_state.movie_path, std::ios::binary);
    return out.is_open() && write_movie_impl(&g_state.hdr, g_state.inputs, out);
}

bool write_backup_impl()
{
    auto stem = g_params->get_backups_directory() / g_state.movie_path.stem();
    stem += std::format(".{}", static_cast<uint64_t>(time(nullptr)));
    auto path = stem;
    path += ".m64";

    bool created = IOUtils::create_new_file(path);
    std::error_code error;
    for (size_t suffix = 1; !created && std::filesystem::exists(std::filesystem::symlink_status(path, error)); ++suffix)
    {
        path = stem;
        path += std::format(".{}.m64", suffix);
        created = IOUtils::create_new_file(path);
    }

    if (created)
    {
        std::ofstream out(path, std::ios::binary);
        if (out.is_open() && write_movie_impl(&g_state.hdr, g_state.inputs, out)) return true;

        out.close();

        std::filesystem::remove(path, error);
    }

    g_params->log_error("[VCR] Failed to back up movie");
    return false;
}

bool is_task_playback(const CoreVCRTask task)
{
    return task == CoreVCRTask::StartPlaybackFromReset || task == CoreVCRTask::StartPlaybackFromSnapshot ||
           task == CoreVCRTask::Playback;
}

uint64_t get_rerecord_count()
{
    return static_cast<uint64_t>(g_state.hdr.extended_data.rerecord_count) << 32 | g_state.hdr.rerecord_count;
}

void set_rerecord_count(const uint64_t value)
{
    g_state.hdr.rerecord_count = static_cast<uint32_t>(value & 0xFFFFFFFF);
    g_state.hdr.extended_data.rerecord_count = static_cast<uint32_t>(value >> 32);
}

void execute_post_unlock_callbacks(std::queue<std::function<void()>> &callbacks)
{
    while (!callbacks.empty())
    {
        callbacks.front()();
        callbacks.pop();
    }
}

static std::filesystem::path find_accompanying_file_for_movie(
    std::filesystem::path path, std::span<const std::string_view> extensions)
{
    auto filename = path.filename().generic_string();

    // iterate over every period's position in the string
    std::string st_filename;
    size_t dot_pos = filename.find('.');
    do
    {
        // Standard case, no st sharing
        std::string_view matched = std::string_view(filename).substr(0, dot_pos);

        // try to match against every extension and see if the filename exists
        for (auto ext : extensions)
        {
            st_filename.clear();
            std::format_to(std::back_inserter(st_filename), "{}{}", matched, ext);

            std::filesystem::path st_path = path.replace_filename(st_filename);
            if (std::filesystem::exists(st_path))
            {
                // we have our match
                return st_path;
            }
        }

        dot_pos = filename.find('.', dot_pos + 1);
    } while (dot_pos != std::string::npos);

    // we've tried everything, return the empty path
    return std::filesystem::path();
}

static std::filesystem::path find_accompanying_file_for_movie(
    const std::filesystem::path &path, std::initializer_list<std::string_view> extensions = st_extensions)
{
    return find_accompanying_file_for_movie(
        path, std::span<const std::string_view>{extensions.begin(), extensions.size()});
}

static void set_rom_info(CoreVCRMovieHeader *header)
{
    header->vis_per_second = g_ctx.vr_get_vis_per_second(g_ctx.vr_get_rom_header()->Country_code);
    header->controller_flags = 0;
    header->num_controllers = 0;

    for (int32_t i = 0; i < 4; ++i)
    {
        if (g_params->controls[i].plugin == CoreControllerExtension::Mempak)
        {
            header->controller_flags |= controller_mempak_mask(i);
        }

        if (g_params->controls[i].plugin == CoreControllerExtension::Rumblepak)
        {
            header->controller_flags |= controller_rumble_mask(i);
        }

        if (!g_params->controls[i].present) continue;

        header->controller_flags |= controller_present_mask(i);
        header->num_controllers++;
    }

    std::memset(header->rom_name, 0, sizeof(header->rom_name));
    std::memcpy(header->rom_name, R4300::g_state.rom.header.nom, sizeof(R4300::g_state.rom.header.nom));
    header->rom_crc1 = R4300::g_state.rom.header.CRC1;
    header->rom_country = R4300::g_state.rom.header.Country_code;

    header->input_plugin_name[0] = '\0';
    header->video_plugin_name[0] = '\0';
    header->audio_plugin_name[0] = '\0';
    header->rsp_plugin_name[0] = '\0';

    g_params->get_plugin_names(
        header->video_plugin_name, header->audio_plugin_name, header->input_plugin_name, header->rsp_plugin_name);
}

CoreResult read_movie_header(std::vector<uint8_t> buf, CoreVCRMovieHeader *header)
{
    const CoreVCRMovieHeader default_hdr{};
    constexpr auto old_header_size = 512;

    if (buf.size() < old_header_size) return CoreResult::VCR_InvalidFormat;

    CoreVCRMovieHeader new_header = {};
    memcpy(&new_header, buf.data(), old_header_size);

    if (new_header.magic != movie_magic) return CoreResult::VCR_InvalidFormat;

    if (new_header.version <= 0 || new_header.version > latest_movie_version) return CoreResult::VCR_InvalidVersion;

    if (new_header.version == 1 || new_header.version == 2)
    {
        // attempt to recover screwed-up plugin data caused by
        // version mishandling and format problems of first versions

        int32_t i;
        for (i = 0; i < 56 + 64; i++)
            if (is_author_character(new_header.reserved_bytes[i]) &&
                is_author_character(new_header.reserved_bytes[i + 64]) &&
                is_author_character(new_header.reserved_bytes[i + 64 + 64]) &&
                is_author_character(new_header.reserved_bytes[i + 64 + 64 + 64]))
                break;
        if (i != 56 + 64)
        {
            memmove(new_header.video_plugin_name, new_header.reserved_bytes + i, 256);
        }
        else
        {
            for (i = 0; i < 56 + 64; i++)
                if (is_author_character(new_header.reserved_bytes[i]) &&
                    is_author_character(new_header.reserved_bytes[i + 64]) &&
                    is_author_character(new_header.reserved_bytes[i + 64 + 64]))
                    break;
            if (i != 56 + 64)
                memmove(new_header.audio_plugin_name, new_header.reserved_bytes + i, 256 - 64);
            else
            {
                for (i = 0; i < 56 + 64; i++)
                    if (is_author_character(new_header.reserved_bytes[i]) &&
                        is_author_character(new_header.reserved_bytes[i + 64]))
                        break;
                if (i != 56 + 64)
                    memmove(new_header.input_plugin_name, new_header.reserved_bytes + i, 256 - 64 - 64);
                else
                {
                    for (i = 0; i < 56 + 64; i++)
                        if (is_author_character(new_header.reserved_bytes[i])) break;
                    if (i != 56 + 64)
                        memmove(new_header.rsp_plugin_name, new_header.reserved_bytes + i, 256 - 64 - 64 - 64);
                    else
                        strncpy_s(new_header.rsp_plugin_name, sizeof(new_header.rsp_plugin_name), "(unknown)",
                            sizeof(new_header.rsp_plugin_name));

                    strncpy_s(new_header.input_plugin_name, sizeof(new_header.input_plugin_name), "(unknown)",
                        sizeof(new_header.input_plugin_name));
                }
                strncpy_s(new_header.audio_plugin_name, sizeof(new_header.audio_plugin_name), "(unknown)",
                    sizeof(new_header.audio_plugin_name));
            }
            strncpy_s(new_header.video_plugin_name, sizeof(new_header.video_plugin_name), "(unknown)",
                sizeof(new_header.video_plugin_name));
        }
        // attempt to convert old author and description to utf8
        std::memcpy(new_header.author, new_header.old_author_info, sizeof(new_header.old_author_info));
        std::memcpy(new_header.description, new_header.old_description, sizeof(new_header.old_description));
    }
    if (new_header.version == 3 && buf.size() < sizeof(CoreVCRMovieHeader))
    {
        return CoreResult::VCR_InvalidFormat;
    }
    if (new_header.version == 3)
    {
        memcpy(new_header.author, buf.data() + 0x222, 222);
        memcpy(new_header.description, buf.data() + 0x300, 256);

        // Some movies have a higher length_samples than the actual input buffer size, so we patch the length_samples up
        // and emit a warning
        const auto actual_sample_count = (buf.size() - sizeof(CoreVCRMovieHeader)) / sizeof(CoreButtons);

        if (new_header.length_samples > actual_sample_count)
        {
            g_params->log_warn(std::format("[VCR] Header has length_samples of {}, but the actual input buffer size is "
                                           "{}. Clamping length_samples...",
                new_header.length_samples, actual_sample_count));
            new_header.length_samples = actual_sample_count;
        }
    }

    *header = new_header;

    return CoreResult::Res_Ok;
}

CoreResult parse_header(std::filesystem::path path, CoreVCRMovieHeader *header)
{
    if (path.extension().compare(".m64") != 0)
    {
        return CoreResult::VCR_InvalidFormat;
    }

    CoreVCRMovieHeader new_header = {};
    new_header.rom_country = -1;
    std::snprintf(new_header.rom_name, sizeof(new_header.rom_name), "%s", "(no ROM)");

    auto buf = IOUtils::read_entire_file(path);
    if (buf.empty())
    {
        return CoreResult::VCR_BadFile;
    }

    const auto result = read_movie_header(buf, &new_header);
    *header = new_header;

    return result;
}

CoreResult read_movie_inputs(std::filesystem::path path, std::vector<CoreButtons> &inputs)
{
    CoreVCRMovieHeader header = {};
    const auto result = parse_header(path, &header);
    if (result != CoreResult::Res_Ok)
    {
        return result;
    }

    auto buf = IOUtils::read_entire_file(path);

    if (buf.size() < sizeof(CoreVCRMovieHeader) + sizeof(CoreButtons) * header.length_samples)
    {
        return CoreResult::VCR_InvalidFormat;
    }

    inputs.resize(header.length_samples);
    memcpy(inputs.data(), buf.data() + sizeof(CoreVCRMovieHeader), sizeof(CoreButtons) * header.length_samples);

    return CoreResult::Res_Ok;
}

void increment_rerecord_count()
{
    if (g_state.task != CoreVCRTask::Recording)
    {
        return;
    }

    set_rerecord_count(get_rerecord_count() + 1);
    g_params->cfg->total_rerecords++;
}

bool freeze(freeze_info &freeze)
{
    constexpr size_t freeze_max_size = (UINT32_MAX - 20) / 4;

    std::unique_lock lock(g_mutex);

    if (g_state.task == CoreVCRTask::Idle)
    {
        return false;
    }

    assert(g_state.inputs.size() >= g_state.hdr.length_samples);
    assert(g_state.hdr.length_samples <= freeze_max_size); // safety check

    freeze = {
        .size = static_cast<uint32_t>(sizeof(uint32_t) * 4 + sizeof(CoreButtons) * (g_state.hdr.length_samples + 1)),
        .uid = g_state.hdr.uid,
        .current_sample = (uint32_t)g_state.current_sample,
        .current_vi = (uint32_t)g_state.current_vi,
        .length_samples = g_state.hdr.length_samples,
    };

    // NOTE: The frozen input buffer is weird: its length is traditionally equal to length_samples + 1, which means the
    // last frame is garbage data
    freeze.input_buffer = {};
    freeze.input_buffer.resize(g_state.hdr.length_samples + 1);
    if (g_state.hdr.length_samples)
        memcpy(freeze.input_buffer.data(), g_state.inputs.data(), sizeof(CoreButtons) * g_state.hdr.length_samples);

    // Also probably a good time to flush the movie
    write_movie();

    return true;
}

CoreResult unfreeze(const freeze_info &freeze)
{
    std::unique_lock lock(g_mutex);

    // Unfreezing isn't valid during idle state
    if (g_state.task == CoreVCRTask::Idle)
    {
        return CoreResult::VCR_NeedsPlaybackOrRecording;
    }

    if (freeze.size < sizeof(g_state.hdr.uid) + sizeof(g_state.current_sample) + sizeof(g_state.current_vi) +
                          sizeof(g_state.hdr.length_samples))
    {
        return CoreResult::VCR_InvalidFormat;
    }

    const uint64_t space_needed = sizeof(CoreButtons) * (uint64_t{freeze.length_samples} + 1);

    if (freeze.uid != g_state.hdr.uid) return CoreResult::VCR_NotFromThisMovie;

    if (freeze.current_sample > freeze.length_samples && g_params->cfg->vcr_readonly)
        return CoreResult::VCR_InvalidFrame;

    if (space_needed > freeze.size || freeze.current_sample > freeze.length_samples ||
        freeze.current_sample > freeze.input_buffer.size() || freeze.current_vi > INT32_MAX)
        return CoreResult::VCR_InvalidFormat;

    g_state.current_sample = (int32_t)freeze.current_sample;
    g_state.current_vi = (int32_t)freeze.current_vi;

    const CoreVCRTask last_task = g_state.task;

    // When starting playback in RW mode, we don't want overwrite the movie savestate which we're currently unfreezing
    // from...
    const bool is_task_starting_playback =
        g_state.task == CoreVCRTask::StartPlaybackFromReset || g_state.task == CoreVCRTask::StartPlaybackFromSnapshot;

    // When unfreezing during a seek while recording, we don't want to overwrite the input buffer.
    // Instead, we'll just update the current sample.
    // The same goes for returning to a recording after the ROM has been restarted, which isn't a rerecord either.
    if ((g_state.task == CoreVCRTask::Recording && g_state.seek_to_frame.has_value()) ||
        (g_state.sync_restarting && is_task_recording(g_state.task)))
    {
        goto finish;
    }

    if (!g_params->cfg->vcr_readonly && !is_task_starting_playback)
    {
        // Back up the movie before changing the header or replacing inputs from the savestate.
        if (!g_state.warp_modify_active && g_params->cfg->vcr_backups)
        {
            write_backup_impl();
        }

        // here, we are going to take the input data from the savestate
        // and make it the input data for the current movie, then continue
        // writing new input data at the currentFrame pointer
        if (upgrade_accuracy_format(g_state.hdr)) apply_user_sync_settings();
        g_state.task = CoreVCRTask::Recording;

        // update header with new ROM info
        if (last_task == CoreVCRTask::Playback) set_rom_info(&g_state.hdr);

        increment_rerecord_count();

        if (!g_state.warp_modify_active)
        {
            g_state.hdr.length_samples = freeze.current_sample;
            g_state.inputs.resize(freeze.current_sample);
            if (freeze.current_sample)
                memcpy(g_state.inputs.data(), freeze.input_buffer.data(), sizeof(CoreButtons) * freeze.current_sample);

            write_movie();
        }
    }
    else
    {
        // here, we are going to keep the input data from the movie file
        // and simply rewind to the currentFrame pointer
        // this will cause a desync if the savestate is not in sync
        // with the on-disk recording data, but it's easily solved
        // by loading another savestate or playing the movie from the beginning
        write_movie();
        g_state.task = CoreVCRTask::Playback;
    }

finish:
    {
        anti_lock bypass;
        g_params->callbacks.task_changed(g_state.task);
        g_params->callbacks.current_sample_changed(g_state.current_sample);
        g_params->callbacks.rerecords_changed(get_rerecord_count());
        g_params->callbacks.frame();
        g_params->callbacks.unfreeze_completed();
    }
    return CoreResult::Res_Ok;
}

CoreResult write_backup()
{
    std::unique_lock lock(g_mutex);
    const auto result = write_backup_impl();
    return result ? CoreResult::Res_Ok : CoreResult::VCR_BadFile;
}

static void invalidate_seek_savestates(
    size_t first_invalid_sample, std::queue<std::function<void()>> &post_unlock_callbacks)
{
    for (auto it = g_state.seek_savestates.begin(); it != g_state.seek_savestates.end();)
    {
        const auto sample = it->first;
        if (sample < first_invalid_sample)
        {
            ++it;
            continue;
        }

        g_params->log_info(std::format("[VCR] Erasing now-invalidated seek savestate at frame {}...", sample));
        it = g_state.seek_savestates.erase(it);
        post_unlock_callbacks.emplace([=] { g_params->callbacks.seek_savestate_changed(sample); });
    }
}

void create_n_frame_savestate(size_t frame)
{
    assert(g_state.current_sample == frame);

    // OPTIMIZATION: When seeking, we can skip creating seek savestates until near the end where we know they wont be
    // purged
    if (g_state.seek_to_frame.has_value())
    {
        const auto frames_from_end_where_savestates_start_appearing =
            g_params->cfg->seek_savestate_interval * g_params->cfg->seek_savestate_max_count;

        if (g_state.seek_to_frame.value() - g_state.current_sample > frames_from_end_where_savestates_start_appearing)
        {
            g_params->log_info("[VCR] Omitting creation of seek savestate because distance to seek end is big enough");
            return;
        }
    }

    std::vector<uint8_t> recycled_buffer;
    // If our seek savestate map is getting too large, we'll start purging the oldest ones (but not the first one!!!)
    if (g_state.seek_savestates.size() > g_params->cfg->seek_savestate_max_count)
    {
        const size_t movie_end = g_state.hdr.length_samples;
        size_t oldest_sample = movie_end;
        for (const auto &[sample, _] : g_state.seek_savestates)
        {
            if (sample != 0 && sample < oldest_sample) oldest_sample = sample;
        }

        if (oldest_sample < movie_end)
        {
            g_params->log_info(
                std::format("[VCR] Map too large! Purging seek savestate at frame {}...", oldest_sample));
            if (auto it = g_state.seek_savestates.find(oldest_sample); it != g_state.seek_savestates.end())
            {
                recycled_buffer = std::move(it->second);
                g_state.seek_savestates.erase(it);
            }
            g_state.post_controller_poll_callbacks.emplace(
                [oldest_sample] { g_params->callbacks.seek_savestate_changed(oldest_sample); });
        }
    }

    g_params->log_info(std::format("[VCR] Creating seek savestate at frame {}...", frame));
    Savestates::do_memory_save_move(
        std::move(recycled_buffer), false, [frame](const CoreResult result, std::vector<uint8_t> &&buf) {
            std::unique_lock lock(g_mutex);

            if (result != CoreResult::Res_Ok)
            {
                g_params->show_notification(NotificationId::vcr_seek_savestate_failed,
                    std::format("Failed to save seek savestate at frame {}.", frame).c_str(), "VCR",
                    CoreMessageTone::Error);
                return;
            }

            g_params->log_info(std::format("[VCR] Seek savestate at frame {} of size {} completed", frame, buf.size()));
            g_state.seek_savestates[frame] = std::move(buf);

            {
                anti_lock bypass;
                g_params->callbacks.seek_savestate_changed(frame);
            }
        });
}

void handle_starting_tasks(int32_t index, CoreButtons *input)
{
    if (g_state.task == CoreVCRTask::StartRecordingFromReset)
    {
        bool clear_eeprom = !(g_state.hdr.start_flags & MOVIE_START_FROM_EEPROM);
        g_state.reset_pending = true;
        g_params->submit_task([clear_eeprom] {
            const auto result = R4300::reset_rom(clear_eeprom, false);

            std::unique_lock lock(g_mutex);
            g_state.reset_pending = false;

            if (result != CoreResult::Res_Ok)
            {
                g_params->show_dialog(
                    "Failed to reset the rom when initiating a from-start recording.\nRecording will be stopped.",
                    "VCR", CoreMessageTone::Error);
                {
                    anti_lock bypass;
                    g_ctx.vcr_stop_all();
                }
                return;
            }

            g_state.current_sample = 0;
            g_state.current_vi = 0;
            g_state.task = CoreVCRTask::Recording;

            {
                anti_lock bypass;
                g_params->callbacks.task_changed(g_state.task);
                g_params->callbacks.current_sample_changed(g_state.current_sample);
                g_params->callbacks.rerecords_changed(get_rerecord_count());
            }
        });
    }

    if (g_state.task == CoreVCRTask::StartPlaybackFromReset)
    {
        bool clear_eeprom = !(g_state.hdr.start_flags & MOVIE_START_FROM_EEPROM);
        g_state.reset_pending = true;
        g_params->submit_task([clear_eeprom] {
            const auto result = R4300::reset_rom(clear_eeprom, false);

            std::unique_lock lock(g_mutex);
            g_state.reset_pending = false;

            if (result != CoreResult::Res_Ok)
            {
                g_params->show_dialog(
                    "Failed to reset the rom when playing back a from-start movie.\nPlayback will be stopped.", "VCR",
                    CoreMessageTone::Error);
                {
                    anti_lock bypass;
                    g_ctx.vcr_stop_all();
                }
                return;
            }

            g_state.current_sample = 0;
            g_state.current_vi = 0;
            g_state.task = CoreVCRTask::Playback;

            {
                anti_lock bypass;
                g_params->callbacks.task_changed(g_state.task);
                g_params->callbacks.current_sample_changed(g_state.current_sample);
                g_params->callbacks.rerecords_changed(get_rerecord_count());
            }
        });
    }
}

void handle_recording(int32_t index, CoreButtons *input, bool was_seeking)
{
    if (g_state.task != CoreVCRTask::Recording)
    {
        return;
    }

    // The movie buffer advances once per controller poll, regardless of controller port.
    const auto sample = g_state.current_sample;
    const bool has_buffered_input = static_cast<size_t>(sample) < g_state.inputs.size();
    const bool overwrite = has_buffered_input && g_params->cfg->vcr_overwrite_in_place &&
                           !g_params->cfg->vcr_readonly && !was_seeking && !g_state.seek_to_frame &&
                           !g_state.warp_modify_active;
    const bool append = !has_buffered_input && !g_state.warp_modify_active;

    if (g_state.reset_requested)
    {
        *input = {
            .reserved_1 = 1,
            .reserved_2 = 1,
        };
    }
    else if (append || overwrite)
    {
        g_params->input_get_keys(index, input);

        anti_lock bypass;
        g_params->callbacks.input(input, index);
    }
    else
    {
        *input = has_buffered_input ? g_state.inputs[sample] : CoreButtons{};
        auto dummy_input = *input;

        anti_lock bypass;
        g_params->callbacks.input(&dummy_input, index);
    }

    // The input callback can stop recording or move the playhead while the mutex is unlocked.
    if (g_state.task != CoreVCRTask::Recording || g_state.current_sample != sample || g_state.seek_savestate_loading)
    {
        return;
    }

    if (overwrite && static_cast<size_t>(sample) < g_state.inputs.size() && !g_state.seek_to_frame &&
        !g_state.warp_modify_active && g_state.inputs[sample].value != input->value)
    {
        g_state.inputs[sample] = *input;
        invalidate_seek_savestates(sample, g_state.post_controller_poll_callbacks);
    }
    else if (append)
    {
        g_state.inputs.push_back(*input);
        g_state.hdr.length_samples++;
    }
    else if (has_buffered_input && static_cast<size_t>(sample) >= g_state.inputs.size())
    {
        // The movie was branched in the input callback. The game already gets this input, but it has been cut off.
        g_state.inputs.push_back(*input);
        g_state.hdr.length_samples = g_state.inputs.size();
    }

    g_state.current_sample++;

    if (g_state.reset_requested)
    {
        g_state.reset_requested = false;
        g_state.reset_pending = true;
        g_params->submit_task([] {
            CoreResult result;
            {
                std::lock_guard lock(R4300::g_state.emu_mutex);
                result = R4300::reset_rom_impl(false, false, true);
            }

            std::unique_lock lock(g_mutex);

            g_state.reset_pending = false;

            if (result != CoreResult::Res_Ok)
            {
                g_params->show_dialog(
                    "Failed to reset the rom following a user-invoked reset.", "VCR", CoreMessageTone::Error);
            }
        });
    }

    g_state.post_controller_poll_callbacks.emplace(
        [=] { g_params->callbacks.current_sample_changed(g_state.current_sample); });
}

void handle_playback(int32_t index, CoreButtons *input)
{
    if (g_state.task != CoreVCRTask::Playback)
    {
        return;
    }

    bool wait_at_end =
        g_params->cfg->wait_at_movie_end && g_state.current_sample == (int32_t)g_state.hdr.length_samples - 1;

    if (wait_at_end)
    {
        anti_lock bypass;
        g_ctx.vr_pause_emu();
    }

    // This if previously also checked for if the VI is over the amount specified in the header,
    // but that can cause movies to end playback early on laggy plugins.
    if (g_state.current_sample >= (int32_t)g_state.hdr.length_samples)
    {
        {
            anti_lock bypass;
            g_ctx.vcr_stop_all();
        }

        if (g_params->cfg->is_movie_loop_enabled)
        {
            {
                anti_lock bypass;
                g_ctx.vcr_start_playback(g_state.movie_path);
            }

            g_state.post_controller_poll_callbacks.emplace([=] { g_params->callbacks.loop_movie(); });
            return;
        }

        g_params->input_set_keys(index, {0});
        g_params->input_get_keys(index, input);
        {
            anti_lock bypass;
            g_params->callbacks.input(input, index);
        }
        return;
    }

    if (!(g_state.hdr.controller_flags & controller_present_mask(index)))
    {
        // disconnected controls are forced to have no input during playback
        *input = {0};
        return;
    }

    // Use inputs from movie, also notify input plugin of override via setKeys
    *input = g_state.inputs[g_state.current_sample];

    // no readable code because 120 star tas can't get this right >:(
    if (input->value == 0xC000)
    {
        g_state.reset_pending = true;
        g_params->log_info("[VCR] Resetting during playback...");
        g_params->submit_task([] {
            auto result = R4300::reset_rom(false, false);

            std::unique_lock lock(g_mutex);

            if (result != CoreResult::Res_Ok)
            {
                g_params->show_dialog(
                    "Failed to reset the rom following a movie-invoked reset.\nRecording will be stopped.", "VCR",
                    CoreMessageTone::Error);
                {
                    anti_lock bypass;
                    g_ctx.vcr_stop_all();
                }
                g_state.reset_pending = false;
                return;
            }

            g_state.reset_pending = false;
        });
    }

    g_params->input_set_keys(index, *input);

    const auto sample = g_state.current_sample;
    {
        anti_lock bypass;
        g_params->callbacks.input(input, index);
    }

    // Playback can be stopped or continued as a recording while the mutex is unlocked.
    if (g_state.current_sample != sample) return;
    if (g_state.task == CoreVCRTask::Recording)
    {
        // The game already gets this input, but it has been cut off.
        g_state.inputs.push_back(*input);
        g_state.hdr.length_samples = g_state.inputs.size();
    }
    else if (g_state.task != CoreVCRTask::Playback)
        return;

    g_state.current_sample++;
    g_state.post_controller_poll_callbacks.emplace(
        [=] { g_params->callbacks.current_sample_changed(g_state.current_sample); });
}

void stop_seek_if_needed()
{
    if (!g_state.seek_to_frame.has_value())
    {
        return;
    }

    assert(g_state.task != CoreVCRTask::Idle);

    if (g_state.current_sample >= g_state.seek_to_frame.value())
    {
        const auto target = g_state.seek_to_frame.value();
        const auto current_sample = g_state.current_sample;
        const auto pause_at_end = g_state.seek_pause_at_end;
        g_params->log_info(std::format("[VCR] Seek finished at frame {} (target: {})", current_sample, target));

        {
            anti_lock bypass;
            g_ctx.vcr_stop_seek();
            if (pause_at_end) g_ctx.vr_pause_emu();

            if (current_sample > target)
            {
                g_params->show_dialog(
                    "Seek frame exceeded without seek having been stopped!\nThis incident has been logged, "
                    "please report this issue along with the log file.",
                    "VCR", CoreMessageTone::Error);
            }
        }
    }
}

bool allows_core_pause()
{
    if (!g_state.seek_to_frame.has_value())
    {
        return true;
    }

    return g_state.seek_pause_at_end && g_state.current_sample == g_state.seek_to_frame.value() - 1;
}

bool allows_core_unpause()
{
    if (g_params->cfg->wait_at_movie_end && g_state.task == CoreVCRTask::Playback &&
        g_state.current_sample >= g_state.hdr.length_samples - 1)
    {
        return false;
    }
    return true;
}

void request_reset()
{
    g_params->log_trace("vr_reset_rom_impl Reset during recording, handing off to VCR");
    g_state.reset_requested = true;
}

void create_seek_savestates()
{
    if (g_state.task == CoreVCRTask::Idle || g_params->cfg->seek_savestate_interval == 0)
    {
        return;
    }

    if (g_state.current_sample % g_params->cfg->seek_savestate_interval == 0)
    {
        create_n_frame_savestate(g_state.current_sample);
    }
}

void on_controller_poll(int32_t index, CoreButtons *input)
{
    std::unique_lock lock(g_mutex);

    // The user's settings can also change while a movie is running.
    refresh_sync_override_status();

    // NOTE: When we call reset_rom from another thread, we only request a reset to happen in the future.
    // Until the reset, the emu thread keeps running and potentially generating many frames.
    // Those frames are invalid to us, because from the movie's perspective, it should be instantaneous.
    if (g_state.reset_pending)
    {
        g_params->log_info("[VCR] Skipping pre-reset frame");
        return;
    }

    // The same goes for frames until the savestate gets loaded after restarting the ROM.
    if (g_state.sync_restarting)
    {
        g_params->log_info("[VCR] Skipping frame before the restarted ROM returns to its previous state");
        return;
    }

    // Frames between seek savestate load request and actual load are invalid for the same reason as pre-reset frames.
    if (g_state.seek_savestate_loading)
    {
        g_params->log_info("[VCR] Skipping pre-seek savestate load frame");
        return;
    }

    if (g_state.task == CoreVCRTask::Idle)
    {
        g_params->input_get_keys(index, input);

        {
            anti_lock bypass;
            g_params->callbacks.input(input, index);
        }

        return;
    }

    // A seek can finish on this poll, which still needs the recorded input.
    const bool was_seeking = g_state.seek_to_frame.has_value();
    stop_seek_if_needed();

    // We need to handle start tasks first, as logic after it depends on the task being modified
    handle_starting_tasks(index, input);

    create_seek_savestates();

    handle_recording(index, input, was_seeking);

    handle_playback(index, input);

    // Since the callback might want to call VCR functions, we have to release the lock to avoid deadlocking in
    // situations with interlocked threads (e.g. UI and Emu) In addition, we have to be careful to only call this
    // function after we're done with VCR work as to avoid reentrancy issues.
    {
        anti_lock bypass;
        while (!g_state.post_controller_poll_callbacks.empty())
        {
            g_state.post_controller_poll_callbacks.front()();
            g_state.post_controller_poll_callbacks.pop();
        }
    }
}

// Generates a savestate path for a newly created movie.
// Consists of the movie path, but with the stem trimmed at the first dot and with the specified extension (must contain
// dot)
std::filesystem::path get_path_for_new_movie(std::filesystem::path path, std::string_view extension = ".st"sv)
{
    auto stem = path.stem().generic_string();
    auto stem_dot_pos = stem.find('.');

    // Standard case, no st shortcutting
    if (stem_dot_pos == std::string::npos)
    {
        path.replace_extension(extension);
        return path;
    }

    // Trim the stem to the first dot, edit the filename
    stem.resize(stem_dot_pos);
    path.replace_filename(std::format("{}{}", stem, extension));
    return path;
}

CoreResult start_record(std::filesystem::path path, uint16_t flags, std::string author, std::string description)
{
    std::unique_lock lock(g_mutex);

    if (flags != MOVIE_START_FROM_SNAPSHOT && flags != MOVIE_START_FROM_NOTHING && flags != MOVIE_START_FROM_EEPROM)
    {
        return CoreResult::VCR_InvalidStartType;
    }

    if (author.empty())
    {
        author = "(no author)";
    }

    if (description.empty())
    {
        description = "(no description)";
    }

    const auto file_info = g_ctx.vcr_get_generated_file_info(path, flags);

    const auto cheat_data = Cheats::serialize();
    if (!cheat_data.empty())
    {
        const auto cheat_path = file_info.cht_path;
        g_params->log_info(std::format("Writing movie cheat data to {}...", cheat_path.string()));

        std::ofstream file(cheat_path, std::ios::out);
        if (!file)
        {
            g_params->log_error("core_vcr_start_record cheat std::wofstream failed");
            return CoreResult::VCR_CheatWriteFailed;
        }
        file << cheat_data;
        if (file.fail())
        {
            g_params->log_error("core_vcr_start_record cheat write failed");
            return CoreResult::VCR_CheatWriteFailed;
        }
        file.close();
        if (file.bad())
        {
            g_params->log_error("core_vcr_start_record file bad");
            return CoreResult::VCR_CheatWriteFailed;
        }
    }

    {
        anti_lock bypass;
        g_ctx.vcr_stop_all();
    }
    g_state.movie_path = path;

    for (auto &[Present, RawData, Plugin] : g_params->controls)
    {
        if (Present && RawData)
        {
            g_params->show_notification(
                NotificationId::vcr_raw_input, rawdata_warning_message, "VCR", CoreMessageTone::Warn);
            break;
        }
    }

    // FIXME: Do we want to reset this every time?
    g_params->cfg->vcr_readonly = 0;

    const CoreVCRMovieHeader default_hdr{};
    memset(&g_state.hdr, 0, sizeof(CoreVCRMovieHeader));
    g_state.inputs = {};

    g_state.hdr.magic = movie_magic;
    g_state.hdr.version = latest_movie_version;

    g_state.hdr.extended_version = default_hdr.extended_version;
    // The ROM can still be using the settings of a previous movie, but will be restarted with the user's.
    g_state.hdr.extended_flags.modern = g_params->cfg->accuracy_mode != 0;
    g_state.hdr.extended_data = default_hdr.extended_data;

    g_state.hdr.uid = (uint32_t)time(nullptr);
    g_state.hdr.length_vis = 0;
    g_state.hdr.length_samples = 0;

    set_rerecord_count(0);
    g_state.hdr.start_flags = flags;

    if (flags & MOVIE_START_FROM_SNAPSHOT)
    {
        // save state
        g_params->log_info("[VCR] Saving state...");
        g_state.task = CoreVCRTask::StartRecordingFromSnapshot;
        g_ctx.st_do_file(
            file_info.st_path, CoreSTJob::Save,
            [st_path = file_info.st_path](const CoreSTCallbackInfo &info, auto &&...) {
                std::unique_lock lock(g_mutex);

                // The recording might have been stopped already.
                if (g_state.task != CoreVCRTask::StartRecordingFromSnapshot) return;

                if (info.result != CoreResult::Res_Ok)
                {
                    g_params->show_dialog(
                        "Failed to save savestate while starting recording.\nRecording will be stopped.", "VCR",
                        CoreMessageTone::Error);

                    {
                        anti_lock bypass;
                        g_ctx.vcr_stop_all();
                    }

                    return;
                }

                if (needs_sync_restart())
                {
                    restart_rom_for_sync(
                        [st_path](const CoreSTCallback &callback) {
                            g_ctx.st_do_file(st_path, CoreSTJob::Load, callback, true);
                        },
                        [](const CoreSTCallbackInfo &info, auto &&...) {
                            if (info.result != CoreResult::Res_Ok)
                            {
                                g_params->show_dialog("Failed to load savestate while starting recording.\nRecording "
                                                      "will be stopped.",
                                    "VCR", CoreMessageTone::Error);
                                g_ctx.vcr_stop_all();
                                return;
                            }

                            {
                                std::unique_lock lock(g_mutex);
                                g_params->log_info("[VCR] Starting recording from snapshot...");
                                g_state.task = CoreVCRTask::Recording;
                            }
                            g_params->callbacks.task_changed(CoreVCRTask::Recording);
                        });
                    return;
                }

                g_params->log_info("[VCR] Starting recording from snapshot...");
                g_state.task = CoreVCRTask::Recording;
                // FIXME: Doesn't this need a message broadcast?
                // TODO: Also, what about clearing the input on first frame
            },
            true);
    }
    else
    {
        g_state.task = CoreVCRTask::StartRecordingFromReset;
    }

    set_rom_info(&g_state.hdr);

    memset(g_state.hdr.author, 0, sizeof(CoreVCRMovieHeader::author));
    if (author.size() > sizeof(CoreVCRMovieHeader::author))
    {
        author.resize(sizeof(CoreVCRMovieHeader::author));
    }
    author.copy(g_state.hdr.author, sizeof(g_state.hdr.author));
    // strncpy_s(vcr.hdr.author, sizeof(vcr.hdr.author), author.data(), author.size());

    memset(g_state.hdr.description, 0, sizeof(CoreVCRMovieHeader::description));
    if (description.size() > sizeof(CoreVCRMovieHeader::description))
    {
        description.resize(sizeof(CoreVCRMovieHeader::description));
    }
    description.copy(g_state.hdr.description, sizeof(g_state.hdr.description));
    // strncpy_s(vcr.hdr.description, sizeof(vcr.hdr.description), description.data(), description.size());

    g_state.current_sample = 0;
    g_state.current_vi = 0;

    {
        anti_lock bypass;
        g_params->callbacks.task_changed(g_state.task);
        g_params->callbacks.current_sample_changed(g_state.current_sample);
        g_params->callbacks.rerecords_changed(get_rerecord_count());
        g_params->callbacks.readonly_changed((bool)g_params->cfg->vcr_readonly);
    }

    return CoreResult::Res_Ok;
}

CoreResult continue_recording()
{
    std::unique_lock lock(g_mutex);

    if (g_state.task != CoreVCRTask::Playback && g_state.task != CoreVCRTask::StartPlaybackFromReset &&
        g_state.task != CoreVCRTask::StartPlaybackFromSnapshot)
    {
        return CoreResult::VCR_NeedsPlayback;
    }

    // The ROM hasn't returned to the movie's state yet.
    if (g_state.sync_restarting) return CoreResult::VCR_NeedsPlayback;

    if (g_params->cfg->vcr_backups)
    {
        write_backup_impl();
    }

    if (upgrade_accuracy_format(g_state.hdr)) apply_user_sync_settings();
    g_state.task = CoreVCRTask::Recording;
    g_state.inputs.resize(g_state.current_sample);
    g_state.hdr.length_samples = g_state.inputs.size();
    g_state.hdr.length_vis = g_state.current_vi;
    set_rom_info(&g_state.hdr);
    write_movie();

    {
        anti_lock bypass;
        g_params->callbacks.task_changed(g_state.task);
    }

    return CoreResult::Res_Ok;
}

std::filesystem::path get_branch_path(const std::filesystem::path &movie_path)
{
    // NOTE: The native string is used because converting it to a narrow one can fail on Windows.
    auto stem = movie_path.stem().native();
    using Char = std::filesystem::path::value_type;

    const auto is_digit = [](const Char c) { return c >= Char('0') && c <= Char('9'); };
    const auto dot_pos = stem.rfind(Char('.'));
    const bool is_numbered = dot_pos != std::filesystem::path::string_type::npos && dot_pos + 1 < stem.size() &&
                             std::all_of(stem.begin() + dot_pos + 1, stem.end(), is_digit);

    if (!is_numbered)
    {
        stem += {Char('.'), Char('1')};
    }
    else
    {
        // Increment the digits directly, so that numbers of any length work.
        auto pos = stem.size() - 1;
        while (pos > dot_pos && stem[pos] == Char('9')) stem[pos--] = Char('0');
        if (pos == dot_pos)
            stem.insert(pos + 1, 1, Char('1'));
        else
            ++stem[pos];
    }

    auto result = movie_path;
    result.replace_filename(stem);
    result += movie_path.extension();
    return result;
}

/**
 * \brief Finds out how a branch gets a file that belongs to the original movie.
 * \param source The original movie's file, or an empty path if it has none
 * \param extensions The extensions the file can have
 * \param copy_path Set to the path the file has to be copied to, or an empty path if the branch already uses it
 * \return Whether the branch can use the file. If not, it would use one that belongs to another movie.
 */
static bool resolve_branch_file(const std::filesystem::path &branch_path, const std::filesystem::path &source,
    std::initializer_list<std::string_view> extensions, std::filesystem::path &copy_path)
{
    copy_path.clear();
    const auto existing = find_accompanying_file_for_movie(branch_path, extensions);
    if (!existing.empty()) return existing == source;
    if (!source.empty()) copy_path = std::filesystem::path(branch_path).replace_extension(source.extension());
    return true;
}

/**
 * \brief Creates a movie file for a branch of the current movie, along with the files it needs for playback.
 * \return The branch's path, or an empty path if it couldn't be created
 */
static std::filesystem::path create_branch_files(
    const CoreVCRMovieHeader &header, const std::vector<CoreButtons> &inputs)
{
    const bool needs_st = header.start_flags & MOVIE_START_FROM_SNAPSHOT;
    const auto st_path =
        needs_st ? find_accompanying_file_for_movie(g_state.movie_path, st_extensions) : std::filesystem::path{};
    const auto cht_path = find_accompanying_file_for_movie(g_state.movie_path, cht_extensions);

    std::error_code error;
    auto path = g_state.movie_path;
    std::filesystem::path st_copy_path, cht_copy_path;
    while (true)
    {
        path = get_branch_path(path);
        if (std::filesystem::exists(std::filesystem::symlink_status(path, error))) continue;
        if (needs_st && !resolve_branch_file(path, st_path, st_extensions, st_copy_path)) continue;
        if (!resolve_branch_file(path, cht_path, cht_extensions, cht_copy_path)) continue;
        if (IOUtils::create_new_file(path)) break;
        // Something else might have created it just now.
        if (std::filesystem::exists(std::filesystem::symlink_status(path, error))) continue;
        return {};
    }

    std::vector<std::filesystem::path> created_paths{path};
    const auto copy = [&](const std::filesystem::path &from, const std::filesystem::path &to) {
        if (to.empty()) return true;
        if (!std::filesystem::copy_file(from, to, error)) return false;
        created_paths.push_back(to);
        return true;
    };

    std::ofstream out(path, std::ios::binary);
    if (out.is_open() && write_movie_impl(&header, inputs, out) && copy(st_path, st_copy_path) &&
        copy(cht_path, cht_copy_path))
    {
        return path;
    }

    out.close();
    for (const auto &created_path : created_paths) std::filesystem::remove(created_path, error);
    return {};
}

CoreResult branch_movie()
{
    std::unique_lock lock(g_mutex);

    // There's no current sample to branch from while a movie is starting, a seek savestate is being loaded, or the ROM
    // is restarting to apply other sync settings.
    const auto can_branch = [] {
        return (g_state.task == CoreVCRTask::Playback || g_state.task == CoreVCRTask::Recording) &&
               !g_state.seek_savestate_loading && !g_state.sync_restarting;
    };

    if (!can_branch()) return CoreResult::VCR_NeedsPlaybackOrRecording;

    // The branch ends at the current sample, so there's nothing left to seek to.
    if (g_state.seek_to_frame.has_value())
    {
        {
            anti_lock bypass;
            g_ctx.vcr_stop_seek();
        }
        if (!can_branch()) return CoreResult::VCR_NeedsPlaybackOrRecording;
    }

    const bool was_recording = g_state.task == CoreVCRTask::Recording;

    auto inputs = g_state.inputs;
    inputs.resize(g_state.current_sample);
    auto header = g_state.hdr;
    header.length_samples = inputs.size();
    header.length_vis = g_state.current_vi;
    bool uses_user_settings = false;
    if (!was_recording)
    {
        set_rom_info(&header);
        uses_user_settings = upgrade_accuracy_format(header);
    }

    // The original keeps everything that has been recorded so far.
    if (was_recording && !write_movie())
    {
        g_params->log_error("[VCR] Failed to save the original movie before branching");
        return CoreResult::VCR_BadFile;
    }

    const auto path = create_branch_files(header, inputs);
    if (path.empty())
    {
        g_params->log_error("[VCR] Failed to create a branch of the movie");
        return CoreResult::VCR_BadFile;
    }

    g_params->log_info(std::format("[VCR] Branched movie at sample {}", g_state.current_sample));

    g_state.movie_path = path;
    g_state.inputs = std::move(inputs);
    g_state.hdr = header;
    g_state.task = CoreVCRTask::Recording;
    if (uses_user_settings) apply_user_sync_settings();

    std::queue<std::function<void()>> post_unlock_callbacks{};
    invalidate_seek_savestates(static_cast<size_t>(g_state.current_sample) + 1, post_unlock_callbacks);

    {
        anti_lock bypass;
        execute_post_unlock_callbacks(post_unlock_callbacks);
        g_params->callbacks.task_changed(g_state.task);
        g_params->callbacks.current_sample_changed(g_state.current_sample);
    }

    return CoreResult::Res_Ok;
}

CoreResult replace_author_info(
    const std::filesystem::path &path, std::optional<std::string> author, std::optional<std::string> description)
{
    if (!author && !description) return CoreResult::Res_Ok;

    // 0. validate lengths
    if ((author && author->size() > 222) || (description && description->size() > 256))
    {
        return CoreResult::VCR_InvalidFormat;
    }

    // 1. Read movie header
    const auto buf = IOUtils::read_entire_file(path);

    if (buf.empty())
    {
        return CoreResult::VCR_BadFile;
    }

    CoreVCRMovieHeader hdr{};
    auto result = read_movie_header(buf, &hdr);

    if (result != CoreResult::Res_Ok)
    {
        return result;
    }

    // 2. Compare author and description fields, and don't do any work if they remained identical
    const bool author_changed = author && *author != std::string_view(hdr.author);
    const bool description_changed = description && *description != std::string_view(hdr.description);

    if (!author_changed && !description_changed)
    {
        g_params->log_info("[VCR] Movie author or description didn't change, returning early...");
        return CoreResult::Res_Ok;
    }

    // 3. prepare padded buffers for output
    std::string author_out;
    author_out.reserve(222);
    author_out.assign(author.value_or(std::string(hdr.author)));
    author_out.resize(222, '\0');

    std::string description_out;
    description_out.reserve(256);
    description_out.assign(description.value_or(std::string(hdr.description)));
    description_out.resize(256, '\0');

    // 4. actually write the file
    {
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        if (!file.is_open())
        {
            return CoreResult::VCR_BadFile;
        }

        file.seekg(0x222, std::ios::beg);
        file.write(author_out.data(), author_out.size());

        file.seekg(0x300, std::ios::beg);
        file.write(description_out.data(), description_out.size());
    }

    return CoreResult::Res_Ok;
}

CoreVCRSeekInfo get_seek_info()
{
    std::unique_lock lock(g_mutex);

    CoreVCRSeekInfo info{};

    info.current_sample = g_state.current_sample;
    info.seek_start_sample = g_state.seek_to_frame.has_value() ? g_state.seek_start_sample : SIZE_MAX;
    info.seek_target_sample = g_state.seek_to_frame.value_or(SIZE_MAX);

    return info;
}

static bool check_controller_compatibility(const CoreVCRMovieHeader &header)
{
    for (const auto &controller : g_params->controls)
    {
        if (!controller.present || !controller.raw) continue;
        g_params->show_notification(
            NotificationId::vcr_raw_input, rawdata_warning_message, "VCR", CoreMessageTone::Warn);
        break;
    }

    for (int32_t i = 0; i < 4; ++i)
    {
        if (!g_params->controls[i].present && header.controller_flags & controller_present_mask(i))
        {
            g_params->show_dialog(
                std::format(controller_off_on_mismatch, i + 1).c_str(), "VCR", CoreMessageTone::Error);
            return false;
        }
        if (g_params->controls[i].present && !(header.controller_flags & controller_present_mask(i)))
        {
            g_params->show_notification(NotificationId::vcr_extra_controller,
                std::format(controller_on_off_mismatch, i + 1).c_str(), "VCR", CoreMessageTone::Warn);
        }
        else
        {
            if (g_params->controls[i].present && (g_params->controls[i].plugin != CoreControllerExtension::Mempak) &&
                header.controller_flags & controller_mempak_mask(i))
            {
                g_params->show_notification(NotificationId::vcr_missing_mempak,
                    std::format(controller_mempak_mismatch, i + 1).c_str(), "VCR", CoreMessageTone::Warn);
            }
            if (g_params->controls[i].present && (g_params->controls[i].plugin != CoreControllerExtension::Rumblepak) &&
                header.controller_flags & controller_rumble_mask(i))
            {
                g_params->show_notification(NotificationId::vcr_missing_rumblepak,
                    std::format(controller_rumblepak_mismatch, i + 1).c_str(), "VCR", CoreMessageTone::Warn);
            }
            if (g_params->controls[i].present && (g_params->controls[i].plugin != CoreControllerExtension::None) &&
                !(header.controller_flags & (controller_mempak_mask(i) | controller_rumble_mask(i))))
            {
                g_params->show_notification(NotificationId::vcr_extra_controller_pak,
                    std::format(controller_mempak_rumblepak_mismatch, i + 1).c_str(), "VCR", CoreMessageTone::Warn);
            }
        }
    }
    return true;
}

static void show_extended_format_warnings(const CoreVCRMovieHeader &header)
{
    const auto sync_data = get_sync_data_from_header(header);
    if (!sync_data)
    {
        g_params->show_notification(
            NotificationId::vcr_newer_movie_format, extended_format_from_future, "VCR", CoreMessageTone::Warn);
        return;
    }

    // Suspicious! Someone shoved data where it didn't belong...
    if (header.extended_version == 0 && header.extended_flags.data != 0)
    {
        g_params->show_notification(NotificationId::vcr_unexpected_extended_flags,
            old_movie_extended_section_nonzero_message, "VCR", CoreMessageTone::Warn);
    }
}

static std::optional<CoreResult> show_rom_warnings(const CoreVCRMovieHeader &header, const std::filesystem::path &path)
{
    const auto ask_user_rom_conflict = [&](std::string_view id,
                                           const std::string &message) -> std::optional<CoreResult> {
        const auto choice = g_params->show_multiple_choice_dialog(
            id, {"Switch ROM", "Play Anyway", "Cancel"}, message.c_str(), "VCR", CoreMessageTone::Warn);

        if (choice == 0)
        {
            g_params->submit_task([=] {
                const auto result = g_ctx.vr_start_rom(path);
                if (result != CoreResult::Res_Ok)
                {
                    g_params->log_error("vr_start_rom failed while switching ROM for movie playback");
                    return;
                }
                g_ctx.vcr_start_playback(path);
            });
            return CoreResult::Res_Cancelled;
        }
        if (choice == 2) return CoreResult::Res_Cancelled;

        return std::nullopt;
    };

    if (StrUtils::c_icmp(header.rom_name, (const char *)R4300::g_state.rom.header.nom) != 0)
    {
        const auto ask_message =
            std::format(rom_name_warning_message, header.rom_name, (char *)R4300::g_state.rom.header.nom);
        return ask_user_rom_conflict(CORE_DLG_VCR_ROM_NAME_WARNING, ask_message);
    }
    if (header.rom_country != R4300::g_state.rom.header.Country_code)
    {
        const auto source_country_name = g_ctx.vr_country_code_to_country_name(header.rom_country);
        const auto current_country_name = g_ctx.vr_country_code_to_country_name(R4300::g_state.rom.header.Country_code);
        const auto ask_message = std::format(rom_country_warning_message, source_country_name, current_country_name);
        return ask_user_rom_conflict(CORE_DLG_VCR_ROM_CCODE_WARNING, ask_message);
    }
    if (header.rom_crc1 != R4300::g_state.rom.header.CRC1)
    {
        const auto ask_message = std::format(rom_crc_warning_message, header.rom_crc1, R4300::g_state.rom.header.CRC1);
        return ask_user_rom_conflict(CORE_DLG_VCR_ROM_CRC_WARNING, ask_message);
    }

    return std::nullopt;
}

std::optional<SyncData> get_sync_data_from_header(const CoreVCRMovieHeader &header)
{
    switch (header.extended_version)
    {
    case 0:
        return SyncData{
            .wii_vc = false,
            // NOTE: We technically don't know c_eq_s_accurate, but we assume it's false because most movies were
            // recorded with dynarec (where this is false), and keeping std::nullopt would annoy users when playing old
            // movies.
            .c_eq_s_accurate = false,
            .accurate_rdp_completion = false,
            .cpu_cf = 1.0,
            .rcp_lag_factor = 0.0,
        };
    case 1:
        return SyncData{
            .wii_vc = static_cast<bool>(header.extended_flags.data & 0x01),
            .c_eq_s_accurate = false,
            .accurate_rdp_completion = false,
            .cpu_cf = 1.0,
            .rcp_lag_factor = 0.0,
        };
    case 2:
        return SyncData{
            .wii_vc = static_cast<bool>(header.extended_flags.data & 0x01),
            .c_eq_s_accurate = static_cast<bool>(header.extended_flags.data & 0x02),
            .accurate_rdp_completion = false,
            .cpu_cf = 1.0,
            .rcp_lag_factor = 0.0,
        };
    case 3:
        return SyncData{
            .wii_vc = static_cast<bool>(header.extended_flags.data & 0x01),
            .c_eq_s_accurate = static_cast<bool>(header.extended_flags.data & 0x02),
            .accurate_rdp_completion = static_cast<bool>(header.extended_flags.data & 0x04),
            .cpu_cf = 1.0,
            .rcp_lag_factor = 0.0,
        };
    case 4: {
        // Version 4 stored doubles at absolute header offsets 0x030 and 0x038.
        double cpu_cf;
        double rcp_lag_factor;
        std::memcpy(&cpu_cf, header.extended_data.reserved, sizeof(cpu_cf));
        std::memcpy(&rcp_lag_factor, header.extended_data.reserved + sizeof(cpu_cf), sizeof(rcp_lag_factor));
        // Factors that no recording can have would freeze the game.
        const bool valid =
            std::isfinite(cpu_cf) && cpu_cf > 0.0 && std::isfinite(rcp_lag_factor) && rcp_lag_factor >= 0.0;
        return SyncData{
            .wii_vc = static_cast<bool>(header.extended_flags.data & 0x01),
            .c_eq_s_accurate = static_cast<bool>(header.extended_flags.data & 0x02),
            .accurate_rdp_completion = static_cast<bool>(header.extended_flags.data & 0x04),
            .cpu_cf = valid ? cpu_cf : 1.0,
            .rcp_lag_factor = valid ? rcp_lag_factor : 0.0,
        };
    }
    case 5:
        return SyncData{
            .c_eq_s_accurate = static_cast<bool>(header.extended_flags.modern),
            .accurate_rdp_completion = static_cast<bool>(header.extended_flags.modern),
        };
    default:
        return std::nullopt;
    }
}

CoreVCRSyncParams extract_sync_params(const CoreCfg &cfg)
{
    return {
        .wii_vc_emulation = cfg.wii_vc_emulation != 0,
        .c_eq_s_nan_accurate = cfg.accuracy_mode != 0,
        .accurate_rdp_completion = cfg.accuracy_mode != 0,
        .cpu_cf = cfg.cpu_cf,
        .rcp_lag_factor = cfg.rcp_lag_emulation ? cfg.rcp_lag_factor : 0.0,
    };
}

bool has_sync_difference(const CoreVCRSyncParams &movie, const CoreCfg &chosen)
{
    return movie != extract_sync_params(chosen);
}

CoreResult start_playback(std::filesystem::path path)
{
    std::unique_lock lock(g_mutex);

    auto movie_buf = IOUtils::read_entire_file(path);

    if (movie_buf.empty())
    {
        return CoreResult::VCR_BadFile;
    }

    if (!R4300::g_state.core_executing)
    {
        // NOTE: We need to unlock the VCR mutex during the vr_start_rom call, as it needs the core to continue
        // execution in order to exit. If we kept the lock, the core would become permanently stuck waiting for it to be
        // released in on_controller_poll.
        {
            anti_lock bypass;
            const auto result = g_ctx.vr_start_rom(path);

            if (result != CoreResult::Res_Ok)
            {
                return result;
            }
        }
    }

    CoreVCRMovieHeader header{};
    const auto result = read_movie_header(movie_buf, &header);
    if (result != CoreResult::Res_Ok)
    {
        return result;
    }

    std::vector<CoreButtons> movie_inputs{};
    movie_inputs.resize(header.length_samples);
    if (!movie_inputs.empty())
        memcpy(movie_inputs.data(), movie_buf.data() + sizeof(CoreVCRMovieHeader),
            sizeof(CoreButtons) * header.length_samples);

    if (!check_controller_compatibility(header))
    {
        return CoreResult::VCR_InvalidControllers;
    }

    g_params->log_info(std::format("[VCR] Movie has extended version {}", header.extended_version));

    const auto rom_warnings_result = show_rom_warnings(header, path);
    if (rom_warnings_result.has_value()) return rom_warnings_result.value();

    const auto st_path = (header.start_flags & MOVIE_START_FROM_SNAPSHOT) ? find_accompanying_file_for_movie(path)
                                                                          : std::filesystem::path{};
    if ((header.start_flags & MOVIE_START_FROM_SNAPSHOT) && st_path.empty()) return CoreResult::VCR_InvalidSavestate;

    // This removes the cheats of the previous movie, so it has to happen before adding the new ones.
    {
        anti_lock bypass;
        g_ctx.vcr_stop_all();
    }

    const auto cht_path = find_accompanying_file_for_movie(path, cht_extensions);

    if (!cht_path.empty())
    {
        std::vector<CoreCheat> cheats;
        if (Cheats::read_from_file(cht_path, cheats))
        {
            Cheats::layer_push(cheats);
            g_state.owns_cheat_layer = true;
        }
        else
        {
            g_params->show_notification(
                NotificationId::vcr_cheat_load_failed, cheat_error_ask_message, "VCR", CoreMessageTone::Warn);
        }
    }
    else
    {
        // Push a fake empty layer to ensure that the potentially active cheats are overriden by nothing
        Cheats::layer_push({});
        g_state.owns_cheat_layer = true;
    }

    if (const auto sync = get_sync_data_from_header(header))
    {
        auto params = extract_sync_params(*g_params->cfg);
        params.wii_vc_emulation = sync->wii_vc.value_or(params.wii_vc_emulation);
        params.c_eq_s_nan_accurate = sync->c_eq_s_accurate.value_or(params.c_eq_s_nan_accurate);
        params.accurate_rdp_completion = sync->accurate_rdp_completion.value_or(params.accurate_rdp_completion);
        params.cpu_cf = sync->cpu_cf.value_or(params.cpu_cf);
        params.rcp_lag_factor = sync->rcp_lag_factor.value_or(params.rcp_lag_factor);
        set_sync_config(params);
    }
    show_extended_format_warnings(header);

    g_state.current_sample = 0;
    g_state.current_vi = 0;
    g_state.movie_path = path;
    g_state.inputs = movie_inputs;
    g_state.hdr = header;

    if (header.start_flags & MOVIE_START_FROM_SNAPSHOT)
    {
        g_params->log_info("[VCR] Loading state...");

        g_state.task = CoreVCRTask::StartPlaybackFromSnapshot;

        const auto load = [st_path](const CoreSTCallback &callback) {
            g_ctx.st_do_file(st_path, CoreSTJob::Load, callback, true);
        };
        const auto on_loaded = [](const CoreSTCallbackInfo &info, auto &&...) {
            std::unique_lock lock(g_mutex);

            if (info.result != CoreResult::Res_Ok)
            {
                g_params->show_dialog("Failed to load savestate while starting playback.\nRecording will be stopped.",
                    "VCR", CoreMessageTone::Error);

                {
                    anti_lock bypass;
                    g_ctx.vcr_stop_all();
                }

                return;
            }

            g_params->log_info("[VCR] Starting playback from snapshot...");
            g_state.task = CoreVCRTask::Playback;

            {
                anti_lock bypass;
                g_params->callbacks.task_changed(g_state.task);
                g_params->callbacks.current_sample_changed(g_state.current_sample);
                g_params->callbacks.rerecords_changed(get_rerecord_count());
            }
        };

        // Starting from reset restarts the ROM anyway.
        if (needs_sync_restart())
            restart_rom_for_sync(load, on_loaded);
        else
            g_params->submit_task([=] { load(on_loaded); });
    }
    else
    {
        g_state.task = CoreVCRTask::StartPlaybackFromReset;
    }

    {
        anti_lock bypass;
        g_params->callbacks.task_changed(g_state.task);
        g_params->callbacks.current_sample_changed(g_state.current_sample);
        g_params->callbacks.rerecords_changed(get_rerecord_count());
        g_params->callbacks.play_movie();
    }

    return CoreResult::Res_Ok;
}

static bool can_seek_to(size_t frame)
{
    return frame <= g_state.hdr.length_samples && frame > 0;
}

static std::optional<size_t> try_resolve_seek_str_impl(const std::string &str)
{
    try
    {
        if (str[0] == '-' || str[0] == '+')
        {
            int32_t current_sample = g_state.seek_to_frame.value_or(g_state.current_sample);
            return current_sample + std::stoi(str);
        }

        if (str[0] == '^')
        {
            return g_state.hdr.length_samples - std::stoi(str.substr(1));
        }

        return std::make_optional(std::stoi(str));
    }
    catch (...)
    {
        return std::nullopt;
    }
}

std::optional<size_t> try_resolve_seek_str(const std::string &str)
{
    std::unique_lock lock(g_mutex);
    return try_resolve_seek_str_impl(str);
}

CoreVCRGeneratedFileInfo get_generated_file_info(const std::filesystem::path &movie_path, const uint16_t flags)
{
    CoreVCRGeneratedFileInfo info{};

    info.movie_path = movie_path;

    if (flags & MOVIE_START_FROM_SNAPSHOT) info.st_path = get_path_for_new_movie(movie_path);

    const auto cheats = Cheats::serialize();
    if (!cheats.empty()) info.cht_path = get_path_for_new_movie(movie_path, {".cht"});

    return info;
}

size_t find_closest_savestate_before_frame(size_t frame)
{
    int32_t lowest_distance = INT32_MAX;
    size_t lowest_distance_frame = 0;
    for (const auto &[slot_frame, _] : g_state.seek_savestates)
    {
        // Current and future sts are invalid for rewinding
        if (slot_frame >= frame)
        {
            continue;
        }

        auto distance = frame - slot_frame;

        if (distance < lowest_distance)
        {
            lowest_distance = distance;
            lowest_distance_frame = slot_frame;
        }
    }

    return lowest_distance_frame;
}

static CoreResult begin_seek_impl(std::string str, bool pause_at_end, bool resume, bool warp_modify)
{
    // Queue of functions to call at the end of the function after the lock is released
    std::queue<std::function<void()>> post_unlock_callbacks{};

    if (g_state.task == CoreVCRTask::Idle)
    {
        return CoreResult::VCR_Idle;
    }

    const auto resolved_frame = try_resolve_seek_str_impl(str);

    if (!resolved_frame.has_value()) return CoreResult::VCR_SeekStringMalformed;
    if (!can_seek_to(resolved_frame.value())) return CoreResult::VCR_InvalidFrame;

    auto frame = resolved_frame.value();

    // We need to adjust the end frame if we're pausing at the end... lol
    if (pause_at_end)
    {
        frame--;

        if (!can_seek_to(frame))
        {
            return CoreResult::VCR_InvalidFrame;
        }
    }

    // If we're already seeking, end the ongoing operation
    if (g_state.seek_to_frame.has_value())
    {
        anti_lock bypass;
        g_ctx.vcr_stop_seek();
    }

    g_state.seek_to_frame = std::make_optional(frame);
    g_state.seek_pause_at_end = pause_at_end;

    if (!warp_modify && pause_at_end && g_state.current_sample == frame + 1)
    {
        g_params->log_trace(std::format("[VCR] Early-stopping seek: already at frame {}.", frame));

        {
            anti_lock bypass;
            g_ctx.vcr_stop_seek();
        }

        return CoreResult::Res_Ok;
    }

    if (resume)
    {
        g_ctx.vr_resume_emu();
    }

    // Fast path: No backtracking required, just continue ahead
    if (g_state.current_sample <= frame)
    {
        g_state.seek_start_sample = g_state.current_sample;
        goto finish;
    }

    if (g_state.task == CoreVCRTask::Playback)
    {
        // Fast path: use seek savestates
        // FIXME: Duplicated code, a bit ugly
        if (g_params->cfg->seek_savestate_interval != 0)
        {
            g_params->log_trace("[VCR] vcr_begin_seek_impl: playback, fast path");

            // FIXME: Might be better to have read-only as an individual flag for each savestate, cause as it is now,
            // we're overwriting global state for  this...
            g_params->cfg->vcr_readonly = true;

            const auto closest_key = find_closest_savestate_before_frame(frame);

            g_state.seek_start_sample = closest_key;

            g_params->log_info(std::format(
                "[VCR] Seeking during playback to frame {}, loading closest savestate at {}...", frame, closest_key));
            g_state.seek_savestate_loading = true;

            // NOTE: This needs to go through AsyncExecutor (despite us already being on a worker thread) or it will
            // cause a deadlock.
            g_params->submit_task([=] {
                g_ctx.st_do_memory(
                    g_state.seek_savestates[closest_key], CoreSTJob::Load,
                    [=](const CoreSTCallbackInfo &info, auto &&...) {
                        if (info.result != CoreResult::Res_Ok)
                        {
                            g_params->show_dialog(
                                "Failed to load seek savestate for seek operation.", "VCR", CoreMessageTone::Error);
                            g_state.seek_savestate_loading = false;

                            {
                                anti_lock bypass;
                                g_ctx.vcr_stop_seek();
                            }
                        }

                        g_params->log_info(std::format("[VCR] Seek savestate at frame {} loaded!", closest_key));
                        g_state.seek_savestate_loading = false;
                    },
                    false);
            });

            goto finish;
        }

        g_state.seek_start_sample = 0;

        g_params->log_trace("[VCR] vcr_begin_seek_impl: playback, slow path");

        CoreResult result;
        {
            anti_lock bypass;
            result = g_ctx.vcr_start_playback(g_state.movie_path);
        }

        if (result != CoreResult::Res_Ok)
        {
            g_params->log_error(
                std::format("[VCR] vcr_begin_seek_impl: core_vcr_start_playback failed with error code {}",
                    static_cast<int32_t>(result)));
            g_state.seek_to_frame.reset();

            {
                anti_lock bypass;
                g_params->callbacks.seek_status_changed();
            }

            return result;
        }

        goto finish;
    }

    if (g_state.task == CoreVCRTask::Recording)
    {
        if (g_params->cfg->seek_savestate_interval == 0)
        {
            // TODO: We can't backtrack using savestates, so we'd have to restart into recording mode while restoring
            // the buffer, leave it for the next release...
            g_params->show_dialog("The seek savestate interval can't be 0 when seeking backwards during recording.",
                "VCR", CoreMessageTone::Error);
            return CoreResult::VCR_SeekSavestateIntervalZero;
        }

        const auto target_sample = warp_modify ? g_state.warp_modify_first_difference_frame : frame;

        // All seek savestates after the target frame need to be purged, as the user will invalidate them by overwriting
        // inputs prior to them
        if (!g_params->cfg->vcr_readonly)
        {
            invalidate_seek_savestates(target_sample, post_unlock_callbacks);
        }

        const auto closest_key = find_closest_savestate_before_frame(target_sample);

        g_state.seek_start_sample = closest_key;

        g_params->log_info(
            std::format("[VCR] Seeking backwards during recording to frame {}, loading closest savestate at {}...",
                target_sample, closest_key));
        g_state.seek_savestate_loading = true;

        // NOTE: This needs to go through AsyncExecutor (despite us already being on a worker thread) or it will cause a
        // deadlock.
        g_params->submit_task([=] {
            g_ctx.st_do_memory(
                g_state.seek_savestates[closest_key], CoreSTJob::Load,
                [=](const CoreSTCallbackInfo &info, auto &&...) {
                    if (info.result != CoreResult::Res_Ok)
                    {
                        g_params->show_dialog(
                            "Failed to load seek savestate for seek operation.", "VCR", CoreMessageTone::Error);
                        g_state.seek_savestate_loading = false;

                        {
                            anti_lock bypass;
                            g_ctx.vcr_stop_seek();
                        }
                    }

                    g_params->log_info(std::format("[VCR] Seek savestate at frame {} loaded!", closest_key));
                    g_state.seek_savestate_loading = false;
                },
                false);
        });
    }

finish:
    {
        anti_lock bypass;
        while (!post_unlock_callbacks.empty())
        {
            post_unlock_callbacks.front()();
            post_unlock_callbacks.pop();
        }

        R4300::update_effective_speed_mode();
        g_params->callbacks.readonly_changed((bool)g_params->cfg->vcr_readonly);
        g_params->callbacks.seek_status_changed();
    }
    return CoreResult::Res_Ok;
}

CoreResult begin_seek(std::string str, bool pause_at_end)
{
    std::unique_lock lock(g_mutex);
    return begin_seek_impl(str, pause_at_end, true, false);
}

void stop_seek()
{
    // We need to acquire the mutex here, as this function is also called during input poll
    // and having two of these running at the same time is bad for obvious reasons
    std::unique_lock lock(g_mutex);

    if (!g_state.seek_to_frame.has_value())
    {
        g_params->log_info("[VCR] Tried to call stop_seek with no seek operation running");
        return;
    }

    g_state.seek_to_frame.reset();

    if (g_state.warp_modify_active)
    {
        g_state.warp_modify_active = false;
    }

    {
        anti_lock bypass;
        R4300::update_effective_speed_mode();
        g_params->callbacks.seek_status_changed();
        g_params->callbacks.seek_completed();
        g_params->callbacks.warp_modify_status_changed(g_state.warp_modify_active);
    }
}

bool is_seeking()
{
    std::unique_lock lock(g_mutex);
    return g_state.seek_to_frame.has_value();
}

bool is_task_recording(CoreVCRTask task)
{
    return task == CoreVCRTask::Recording || task == CoreVCRTask::StartRecordingFromReset ||
           task == CoreVCRTask::StartRecordingFromSnapshot;
}

static void clear_seek_savestates(std::queue<std::function<void()>> &post_unlock_callbacks)
{
    g_params->log_info("[VCR] Clearing seek savestates...");

    std::vector<size_t> prev_seek_savestate_keys;
    prev_seek_savestate_keys.reserve(g_state.seek_savestates.size());
    for (const auto &[key, _] : g_state.seek_savestates)
    {
        prev_seek_savestate_keys.push_back(key);
    }

    g_state.seek_savestates.clear();

    for (const auto frame : prev_seek_savestate_keys)
    {
        post_unlock_callbacks.emplace([=] { g_params->callbacks.seek_savestate_changed(frame); });
    }
}

CoreResult stop_all()
{
    std::unique_lock lock(g_mutex);
    std::queue<std::function<void()>> post_unlock_callbacks{};

    // Closing the ROM drops its savestate jobs, so nothing else would end the restart.
    ++g_state.sync_restart_id;
    g_state.sync_restarting = false;

    const bool is_recording = g_state.task == CoreVCRTask::StartRecordingFromReset ||
                              g_state.task == CoreVCRTask::StartRecordingFromSnapshot ||
                              g_state.task == CoreVCRTask::Recording;
    const bool is_playback = g_state.task == CoreVCRTask::StartPlaybackFromReset ||
                             g_state.task == CoreVCRTask::StartPlaybackFromSnapshot ||
                             g_state.task == CoreVCRTask::Playback;

    if (!is_recording && !is_playback)
    {
        return CoreResult::Res_Ok;
    }

    // Recordings can have a cheat layer too if they were continued from playback.
    if (std::exchange(g_state.owns_cheat_layer, false)) Cheats::layer_pop();

    if (g_state.sync_config)
    {
        g_state.sync_config.reset();
        refresh_sync_override_status();
    }

    clear_seek_savestates(post_unlock_callbacks);

    if (is_recording || is_playback)
    {
        for (int i = 0; i < 4; i++)
        {
            g_params->input_set_keys(i, {.value = 0});
        }
    }

    if (is_recording)
    {
        if (g_state.task == CoreVCRTask::StartRecordingFromReset)
        {
            g_state.task = CoreVCRTask::Idle;
            g_params->log_info("[VCR] Removing files (nothing recorded)");

            auto current_path = std::filesystem::path(g_state.movie_path);

            current_path.replace_extension(".m64");
            std::filesystem::remove(current_path);

            current_path.replace_extension(".st");
            std::filesystem::remove(current_path);
        }

        // Nothing has been written besides the savestate.
        if (g_state.task == CoreVCRTask::StartRecordingFromSnapshot) g_state.task = CoreVCRTask::Idle;

        if (g_state.task == CoreVCRTask::Recording)
        {
            write_movie();

            g_state.task = CoreVCRTask::Idle;

            g_params->log_info(
                std::format("[VCR] Recording stopped. Recorded %ld input samples", g_state.hdr.length_samples));
        }

        {
            anti_lock bypass;
            execute_post_unlock_callbacks(post_unlock_callbacks);
            g_params->callbacks.task_changed(g_state.task);
        }

        return CoreResult::Res_Ok;
    }

    if (is_playback)
    {
        g_state.task = CoreVCRTask::Idle;

        {
            anti_lock bypass;
            execute_post_unlock_callbacks(post_unlock_callbacks);
            g_params->callbacks.task_changed(g_state.task);
            g_params->callbacks.stop_movie();
        }

        return CoreResult::Res_Ok;
    }

    return CoreResult::Res_Ok;
}

std::filesystem::path get_path()
{
    std::unique_lock lock(g_mutex);
    return g_state.movie_path;
}

CoreVCRTask get_task()
{
    return g_state.task;
}

bool has_sync_override()
{
    return sync_override_needed.load(std::memory_order_relaxed);
}

std::optional<CoreVCRSyncParams> get_sync_params()
{
    std::scoped_lock lock(sync_params_mtx);
    return cached_sync_params;
}

uint32_t get_length_samples()
{
    std::unique_lock lock(g_mutex);
    return g_state.task == CoreVCRTask::Idle ? UINT32_MAX : g_state.hdr.length_samples;
}

uint32_t get_length_vis()
{
    std::unique_lock lock(g_mutex);
    return g_state.task == CoreVCRTask::Idle ? UINT32_MAX : g_state.hdr.length_vis;
}

int32_t get_current_vi()
{
    std::unique_lock lock(g_mutex);
    return g_state.task == CoreVCRTask::Idle ? -1 : g_state.current_vi;
}

std::vector<CoreButtons> get_inputs()
{
    std::unique_lock lock(g_mutex);
    return g_state.inputs;
}

int32_t controller_index_for_sample(size_t sample)
{
    std::unique_lock lock(g_mutex);

    if (g_state.task == CoreVCRTask::Idle) return -1;

    size_t active_controller_count = 0;
    for (int32_t controller = 0; controller < 4; controller++)
    {
        if (g_state.hdr.controller_flags & controller_present_mask(controller))
        {
            active_controller_count++;
        }
    }

    if (active_controller_count == 0) return -1;

    size_t controller_in_sample = sample % active_controller_count;
    for (int32_t controller = 0; controller < 4; controller++)
    {
        if (g_state.hdr.controller_flags & controller_present_mask(controller))
        {
            if (controller_in_sample == 0)
            {
                return controller;
            }
            controller_in_sample--;
        }
    }

    return -1;
}

/// Finds the first input difference between two input vectors. Returns SIZE_MAX if they are identical.
size_t find_first_input_difference(const std::vector<CoreButtons> &first, const std::vector<CoreButtons> &second)
{
    if (first.size() != second.size())
    {
        const auto min_size = std::min(first.size(), second.size());
        for (int32_t i = 0; i < min_size; ++i)
        {
            if (first[i].value != second[i].value)
            {
                return i;
            }
        }
        return std::max(0, (int32_t)min_size - 1);
    }

    for (int32_t i = 0; i < first.size(); ++i)
    {
        if (first[i].value != second[i].value)
        {
            return i;
        }
    }
    return SIZE_MAX;
}

CoreResult begin_warp_modify(const std::vector<CoreButtons> &inputs)
{
    std::unique_lock lock(g_mutex);

    if (g_state.warp_modify_active)
    {
        return CoreResult::VCR_WarpModifyAlreadyRunning;
    }

    if (g_state.task != CoreVCRTask::Recording)
    {
        return CoreResult::VCR_WarpModifyNeedsRecordingTask;
    }

    if (inputs.empty())
    {
        return CoreResult::VCR_WarpModifyEmptyInputBuffer;
    }

    g_state.warp_modify_first_difference_frame = find_first_input_difference(g_state.inputs, inputs);

    if (g_state.warp_modify_first_difference_frame == SIZE_MAX)
    {
        g_params->log_info("[VCR] Warp modify inputs are identical to current input buffer, doing nothing...");

        g_state.warp_modify_active = false;

        {
            anti_lock bypass;
            g_params->callbacks.warp_modify_status_changed(g_state.warp_modify_active);
        }

        return CoreResult::Res_Ok;
    }

    if (g_state.warp_modify_first_difference_frame > g_state.current_sample)
    {
        g_params->log_info(std::format("[VCR] First different frame is in the future (current sample: {}, first "
                                       "differenece: {}), copying inputs with no seek...",
            g_state.current_sample, g_state.warp_modify_first_difference_frame));

        g_state.inputs = inputs;
        g_state.hdr.length_samples = g_state.inputs.size();

        g_state.warp_modify_active = false;
        increment_rerecord_count();

        {
            anti_lock bypass;
            g_params->callbacks.warp_modify_status_changed(g_state.warp_modify_active);
            g_params->callbacks.rerecords_changed(get_rerecord_count());
        }

        return CoreResult::Res_Ok;
    }

    const auto target_sample = std::min(inputs.size(), (size_t)g_state.current_sample);

    const auto result = begin_seek_impl(std::to_string(target_sample),
        R4300::g_state.emu_paused || R4300::g_state.frame_advance_outstanding != 0, false, true);

    if (result != CoreResult::Res_Ok)
    {
        return result;
    }

    g_params->log_info(std::format("[VCR] Warp modify started at frame {}", g_state.current_sample));

    increment_rerecord_count();

    g_state.inputs = inputs;
    g_state.hdr.length_samples = g_state.inputs.size();
    g_state.warp_modify_active = true;
    g_ctx.vr_resume_emu();

    {
        anti_lock bypass;
        g_params->callbacks.warp_modify_status_changed(g_state.warp_modify_active);
        g_params->callbacks.rerecords_changed(get_rerecord_count());
    }

    return CoreResult::Res_Ok;
}

bool get_warp_modify_status()
{
    std::unique_lock lock(g_mutex);

    return g_state.warp_modify_active;
}

size_t get_warp_modify_first_difference_frame()
{
    std::unique_lock lock(g_mutex);

    return get_warp_modify_status() == g_state.warp_modify_active ? g_state.warp_modify_first_difference_frame
                                                                  : SIZE_MAX;
}

void get_seek_savestate_frames(std::unordered_map<size_t, bool> &map)
{
    std::unique_lock lock(g_mutex);

    map.clear();

    for (const auto &[key, _] : g_state.seek_savestates)
    {
        map[key] = true;
    }
}

bool has_seek_savestate_at_frame(const size_t frame)
{
    std::unique_lock lock(g_mutex);
    return g_state.seek_savestates.contains(frame);
}

void on_vi()
{
    std::unique_lock lock(g_mutex);

    if (g_state.current_vi < INT32_MAX) g_state.current_vi++;

    if (g_state.task == CoreVCRTask::Recording && !g_state.warp_modify_active)
        g_state.hdr.length_vis = g_state.current_vi;
}
} // namespace Core::VCR
