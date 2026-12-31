/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Core/API.hpp"
#include "Core/Types.hpp"
#include "R4300/BlockCache.hpp"
#include <Core.hpp>

#include <Memory/Memory.hpp>
#include <Memory/Pif.hpp>
#include <Memory/Savestates.hpp>
#include <Memory/ParityChecker.hpp>
#include <R4300/Debug.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Rom.hpp>
#include <R4300/Timers.hpp>
#include <R4300/Tracelog.hpp>
#include <R4300/VCR.hpp>
#include <Cheats.hpp>
#include <string_view>

namespace Core
{
CoreParams *g_params{};
CoreCtx g_ctx{};

extern "C"
{
#if defined(_WIN32)
    __declspec(dllexport)
#endif
    void *CORE_RDRAM = nullptr; // NOLINT
}

static void log_dummy(std::string_view)
{
}

CoreResult create(CoreParams *params, CoreCtx **ctx)
{
    g_params = params;

    if (!g_params->log_trace)
    {
        g_params->log_trace = log_dummy;
    }
    if (!g_params->log_info)
    {
        g_params->log_info = log_dummy;
    }
    if (!g_params->log_warn)
    {
        g_params->log_warn = log_dummy;
    }
    if (!g_params->log_error)
    {
        g_params->log_error = log_dummy;
    }

    g_ctx.rdram = R4300::g_state.rdram;
    g_ctx.rdram_register = &R4300::g_state.rdram_register;
    g_ctx.pi_register = &R4300::g_state.pi_register;
    g_ctx.mi_register = &R4300::g_state.MI_register;
    g_ctx.sp_register = &R4300::g_state.sp_register;
    g_ctx.si_register = &R4300::g_state.si_register;
    g_ctx.vi_register = &R4300::g_state.vi_register;
    g_ctx.rsp_register = &R4300::g_state.rsp_register;
    g_ctx.ri_register = &R4300::g_state.ri_register;
    g_ctx.ai_register = &R4300::g_state.ai_register;
    g_ctx.dpc_register = &R4300::g_state.dpc_register;
    g_ctx.dps_register = &R4300::g_state.dps_register;
    g_ctx.sp_dmem = R4300::g_state.SP_DMEM;
    g_ctx.sp_imem = R4300::g_state.SP_IMEM;
    g_ctx.pif_ram = R4300::g_state.PIF_RAM;
    g_ctx.rcp_counter = &R4300::g_state.rcp_counter;
    CORE_RDRAM = R4300::g_state.rdram;

    g_ctx.vr_byteswap = Rom::byteswap;
    g_ctx.vr_get_rom_path = R4300::get_rom_path;
    g_ctx.vr_get_lag_count = [] { return R4300::g_state.lag_count; };
    g_ctx.vr_get_core_executing = R4300::get_core_executing;
    g_ctx.vr_get_launched = R4300::get_launched;
    g_ctx.vr_get_frame_advance = R4300::get_frame_advance;
    g_ctx.vr_get_paused = R4300::get_paused;
    g_ctx.vr_pause_emu = R4300::pause_emu;
    g_ctx.vr_resume_emu = R4300::resume_emu;
    g_ctx.vr_wait_increment = R4300::wait_increment;
    g_ctx.vr_wait_decrement = R4300::wait_decrement;
    g_ctx.vr_start_rom = R4300::start_rom;
    g_ctx.vr_close_rom = R4300::close_rom;
    g_ctx.vr_reset_rom = R4300::reset_rom;
    g_ctx.vr_frame_advance = R4300::frame_advance;
    g_ctx.vr_get_speed_mode = R4300::get_speed_mode;
    g_ctx.vr_get_effective_speed_mode = R4300::get_effective_speed_mode;
    g_ctx.vr_set_speed_mode = R4300::set_speed_mode;
    g_ctx.vr_get_gs_button = R4300::get_gs_button;
    g_ctx.vr_set_gs_button = R4300::set_gs_button;
    g_ctx.vr_get_vis_per_second = Rom::get_vis_per_second;
    g_ctx.vr_system_type_for_country_code = Rom::system_type_for_country_code;
    g_ctx.vr_get_audio_sample_rate = Rom::get_audio_sample_rate;
    g_ctx.vr_get_rom_header = Rom::get_rom_header;
    g_ctx.vr_country_code_to_country_name = Rom::country_code_to_country_name;
    g_ctx.vr_on_speed_modifier_changed = Timers::on_speed_modifier_changed;
    g_ctx.vr_on_allow_ultra_fast_forward_changed = R4300::update_effective_speed_mode;
    g_ctx.vr_recompile = R4300::recompile;
    g_ctx.vr_get_timings = Timers::get_timings;
    g_ctx.vcr_parse_header = VCR::parse_header;
    g_ctx.vcr_read_movie_inputs = VCR::read_movie_inputs;
    g_ctx.vcr_start_playback = VCR::start_playback;
    g_ctx.vcr_start_record = VCR::start_record;
    g_ctx.vcr_continue_recording = VCR::continue_recording;
    g_ctx.vcr_branch_movie = VCR::branch_movie;
    g_ctx.vcr_replace_author_info = VCR::replace_author_info;
    g_ctx.vcr_get_seek_info = VCR::get_seek_info;
    g_ctx.vcr_begin_seek = VCR::begin_seek;
    g_ctx.vcr_stop_seek = VCR::stop_seek;
    g_ctx.vcr_is_seeking = VCR::is_seeking;
    g_ctx.vcr_write_backup = VCR::write_backup;
    g_ctx.vcr_stop_all = VCR::stop_all;
    g_ctx.vcr_get_path = VCR::get_path;
    g_ctx.vcr_get_task = VCR::get_task;
    g_ctx.vcr_has_sync_override = VCR::has_sync_override;
    g_ctx.vcr_get_sync_params = VCR::get_sync_params;
    g_ctx.vcr_get_length_samples = VCR::get_length_samples;
    g_ctx.vcr_get_length_vis = VCR::get_length_vis;
    g_ctx.vcr_get_current_vi = VCR::get_current_vi;
    g_ctx.vcr_get_inputs = VCR::get_inputs;
    g_ctx.vcr_controller_index_for_sample = VCR::controller_index_for_sample;
    g_ctx.vcr_begin_warp_modify = VCR::begin_warp_modify;
    g_ctx.vcr_get_warp_modify_status = VCR::get_warp_modify_status;
    g_ctx.vcr_get_warp_modify_first_difference_frame = VCR::get_warp_modify_first_difference_frame;
    g_ctx.vcr_get_seek_savestate_frames = VCR::get_seek_savestate_frames;
    g_ctx.vcr_has_seek_savestate_at_frame = VCR::has_seek_savestate_at_frame;
    g_ctx.vcr_try_resolve_seek_str = VCR::try_resolve_seek_str;
    g_ctx.vcr_get_generated_file_info = VCR::get_generated_file_info;
    g_ctx.tl_active = Tracelog::active;
    g_ctx.tl_start = Tracelog::start;
    g_ctx.tl_stop = Tracelog::stop;
    g_ctx.pc_start = ParityChecker::start;
    g_ctx.pc_stop = ParityChecker::stop;
    g_ctx.pc_active = ParityChecker::active;
    g_ctx.st_do_file = Savestates::do_file;
    g_ctx.st_do_memory = Savestates::do_memory;
    g_ctx.st_get_undo_savestate = Savestates::get_undo_savestate;
    g_ctx.dbg_add_breakpoint = Debug::add_breakpoint;
    g_ctx.dbg_remove_breakpoint = Debug::remove_breakpoint;
    g_ctx.dbg_disassemble = Debug::disassemble;
    g_ctx.cht_compile = Cheats::compile;
    g_ctx.cht_get_override_stack = Cheats::get_override_stack;
    g_ctx.cht_get_list = Cheats::get_list;
    g_ctx.cht_has_active = Cheats::has_active;
    g_ctx.cht_has_override = Cheats::has_override;
    g_ctx.cht_read_from_file = Cheats::read_from_file;
    g_ctx.cht_serialize = Cheats::serialize;
    g_ctx.cht_set_list = Cheats::set_list;

    *ctx = &g_ctx;

    return CoreResult::Res_Ok;
}
} // namespace Core
