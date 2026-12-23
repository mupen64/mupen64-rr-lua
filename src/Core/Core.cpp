/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Core/API.hpp"
#include "Core/Types.hpp"
#include "R4300/Recomp.hpp"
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

CoreParams *g_core{};
CoreCtx g_ctx{};

#if defined(_WIN32)
#define CORE_EXPORT __declspec(dllexport)
#else
#define CORE_EXPORT
#endif

extern "C"
{
    CORE_EXPORT void *CORE_RDRAM = nullptr; // NOLINT
}

static void log_dummy(std::string_view)
{
}

CoreResult core_create(CoreParams *params, CoreCtx **ctx)
{
    g_core = params;

    // if (!g_core->io_service)
    // {
    //     return CoreResult::IN_MissingComponent;
    // }

    if (!g_core->log_trace)
    {
        g_core->log_trace = log_dummy;
    }
    if (!g_core->log_info)
    {
        g_core->log_info = log_dummy;
    }
    if (!g_core->log_warn)
    {
        g_core->log_warn = log_dummy;
    }
    if (!g_core->log_error)
    {
        g_core->log_error = log_dummy;
    }

    g_ctx.rdram = g_r4300.rdram;
    g_ctx.rdram_register = &g_r4300.rdram_register;
    g_ctx.pi_register = &g_r4300.pi_register;
    g_ctx.mi_register = &g_r4300.MI_register;
    g_ctx.sp_register = &g_r4300.sp_register;
    g_ctx.si_register = &g_r4300.si_register;
    g_ctx.vi_register = &g_r4300.vi_register;
    g_ctx.rsp_register = &g_r4300.rsp_register;
    g_ctx.ri_register = &g_r4300.ri_register;
    g_ctx.ai_register = &g_r4300.ai_register;
    g_ctx.dpc_register = &g_r4300.dpc_register;
    g_ctx.dps_register = &g_r4300.dps_register;
    g_ctx.sp_dmem = g_r4300.SP_DMEM;
    g_ctx.sp_imem = g_r4300.SP_IMEM;
    g_ctx.pif_ram = g_r4300.PIF_RAM;
    g_ctx.rcp_counter = &g_r4300.rcp_counter;
    CORE_RDRAM = g_r4300.rdram;

    g_ctx.vr_byteswap = rom_byteswap;
    g_ctx.vr_get_rom_path = vr_get_rom_path;
    g_ctx.vr_get_lag_count = [] { return g_r4300.lag_count; };
    g_ctx.vr_get_core_executing = vr_get_core_executing;
    g_ctx.vr_get_launched = vr_get_launched;
    g_ctx.vr_get_frame_advance = vr_get_frame_advance;
    g_ctx.vr_get_paused = vr_get_paused;
    g_ctx.vr_pause_emu = vr_pause_emu;
    g_ctx.vr_resume_emu = vr_resume_emu;
    g_ctx.vr_wait_increment = vr_wait_increment;
    g_ctx.vr_wait_decrement = vr_wait_decrement;
    g_ctx.vr_start_rom = vr_start_rom;
    g_ctx.vr_close_rom = vr_close_rom;
    g_ctx.vr_reset_rom = vr_reset_rom;
    g_ctx.vr_frame_advance = vr_frame_advance;
    g_ctx.vr_get_speed_mode = vr_get_speed_mode;
    g_ctx.vr_get_effective_speed_mode = vr_get_effective_speed_mode;
    g_ctx.vr_set_speed_mode = vr_set_speed_mode;
    g_ctx.vr_get_gs_button = vr_get_gs_button;
    g_ctx.vr_set_gs_button = vr_set_gs_button;
    g_ctx.vr_get_vis_per_second = rom_get_vis_per_second;
    g_ctx.vr_system_type_for_country_code = rom_system_type_for_country_code;
    g_ctx.vr_get_audio_sample_rate = rom_get_audio_sample_rate;
    g_ctx.vr_get_rom_header = rom_get_rom_header;
    g_ctx.vr_country_code_to_country_name = rom_country_code_to_country_name;
    g_ctx.vr_on_speed_modifier_changed = timer_on_speed_modifier_changed;
    g_ctx.vr_on_allow_ultra_fast_forward_changed = vr_update_effective_speed_mode;
    g_ctx.vr_recompile = vr_recompile;
    g_ctx.vr_get_timings = timer_get_timings;
    g_ctx.vcr_parse_header = vcr_parse_header;
    g_ctx.vcr_read_movie_inputs = vcr_read_movie_inputs;
    g_ctx.vcr_start_playback = vcr_start_playback;
    g_ctx.vcr_start_record = vcr_start_record;
    g_ctx.vcr_continue_recording = vcr_continue_recording;
    g_ctx.vcr_replace_author_info = vcr_replace_author_info;
    g_ctx.vcr_get_seek_info = vcr_get_seek_info;
    g_ctx.vcr_begin_seek = vcr_begin_seek;
    g_ctx.vcr_stop_seek = vcr_stop_seek;
    g_ctx.vcr_is_seeking = vcr_is_seeking;
    g_ctx.vcr_write_backup = vcr_write_backup;
    g_ctx.vcr_stop_all = vcr_stop_all;
    g_ctx.vcr_get_path = vcr_get_path;
    g_ctx.vcr_get_task = vcr_get_task;
    g_ctx.vcr_get_length_samples = vcr_get_length_samples;
    g_ctx.vcr_get_length_vis = vcr_get_length_vis;
    g_ctx.vcr_get_current_vi = vcr_get_current_vi;
    g_ctx.vcr_get_inputs = vcr_get_inputs;
    g_ctx.vcr_controller_index_for_sample = vcr_controller_index_for_sample;
    g_ctx.vcr_begin_warp_modify = vcr_begin_warp_modify;
    g_ctx.vcr_get_warp_modify_status = vcr_get_warp_modify_status;
    g_ctx.vcr_get_warp_modify_first_difference_frame = vcr_get_warp_modify_first_difference_frame;
    g_ctx.vcr_get_seek_savestate_frames = vcr_get_seek_savestate_frames;
    g_ctx.vcr_has_seek_savestate_at_frame = vcr_has_seek_savestate_at_frame;
    g_ctx.vcr_try_resolve_seek_str = vcr_try_resolve_seek_str;
    g_ctx.vcr_get_generated_file_info = vcr_get_generated_file_info;
    g_ctx.tl_active = tl_active;
    g_ctx.tl_start = tl_start;
    g_ctx.tl_stop = tl_stop;
    g_ctx.pc_start = ParityChecker::start;
    g_ctx.pc_stop = ParityChecker::stop;
    g_ctx.pc_active = ParityChecker::active;
    g_ctx.st_do_file = st_do_file;
    g_ctx.st_do_memory = st_do_memory;
    g_ctx.st_get_undo_savestate = st_get_undo_savestate;
    g_ctx.dbg_add_breakpoint = dbg_add_breakpoint;
    g_ctx.dbg_remove_breakpoint = dbg_remove_breakpoint;
    g_ctx.dbg_disassemble = dbg_disassemble;
    g_ctx.cht_compile = cht_compile;
    g_ctx.cht_get_override_stack = cht_get_override_stack;
    g_ctx.cht_get_list = cht_get_list;
    g_ctx.cht_has_active = cht_has_active;
    g_ctx.cht_has_override = cht_has_override;
    g_ctx.cht_read_from_file = cht_read_from_file;
    g_ctx.cht_serialize = cht_serialize;
    g_ctx.cht_set_list = cht_set_list;

    *ctx = &g_ctx;

    return CoreResult::Res_Ok;
}
