/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#ifdef _DEBUG
#define VR_PROFILE (1)
#endif

#include <R4300/Recomp.hpp>
#include <Memory/TLB.hpp>
#include <R4300/Rom.hpp>
#include <Core/Types.hpp>

#include <atomic>
#include <mutex>

struct r4300
{
    std::atomic<CoreSpeedMode> desired_speed_mode{CoreSpeedMode::Normal};
    std::atomic<CoreSpeedMode> effective_speed_mode{CoreSpeedMode::Normal};
    std::atomic<bool> screen_invalidated_vi{true};
    std::atomic<bool> screen_invalidated_frame{true};
    std::atomic<size_t> frame_advance_outstanding{0};
    bool frame_skipped{false};
    /**
     * Whether a graphics task has already been counted as a frame since the last VI interrupt.
     * Games may submit several RSP graphics tasks per frame, but only the first one starts a new frame.
     */
    bool frame_counted{false};
    size_t rcp_counter{0};
};

extern std::recursive_mutex g_emu_cs;

extern precomp_instr *PC;
extern uint32_t vr_op;

extern precomp_block *blocks[0x100000], *actual;
extern void (*interp_ops[64])(void);
extern int32_t fast_memory;
extern bool g_vr_beq_ignore_jmp;
extern volatile bool emu_launched;
extern volatile bool emu_paused;
extern volatile bool core_executing;
extern size_t g_total_frames;
extern int32_t stop, llbit;
extern int64_t reg[32], hi, lo;
extern int64_t local_rs, local_rt;
extern uint32_t reg_cop0[32];
extern int32_t local_rs32, local_rt32;
extern uint32_t jump_target;
extern double *reg_cop1_double[32];
extern float *reg_cop1_simple[32];
extern int32_t reg_cop1_fgr_32[32];
extern int64_t reg_cop1_fgr_64[32];
extern int32_t FCR0, FCR31;
extern tlb tlb_e[32];
extern uint32_t delay_slot, skip_jump, dyna_interp;
extern uint64_t debug_count;
extern uint32_t dynacore;
extern uint32_t interpcore;
extern uint32_t next_interrupt, CIC_Chip;
extern int32_t rounding_mode, trunc_mode, round_mode, ceil_mode, floor_mode;
extern uint32_t last_addr, interp_addr;
extern char invalid_code[0x100000];
extern uint32_t jump_to_address;
extern int32_t vi_field;
extern uint32_t next_vi;
extern CoreSystemType g_sys_type;
extern r4300 g_r4300;

extern FILE *g_eeprom_file;
extern FILE *g_sram_file;
extern FILE *g_fram_file;
extern FILE *g_mpak_file;

extern bool g_vr_benchmark_enabled;

void pure_interpreter();
extern void jump_to_func();
void update_count();
uint32_t peek_count();
int32_t check_cop1_unusable();
void critical_stop(std::string_view message = "Unknown error");

CoreResult vr_reset_rom_impl(bool reset_save_data, bool stop_vcr, bool skip_reset_recording_check = false);

std::filesystem::path vr_get_rom_path();
void vr_update_effective_speed_mode();
bool vr_get_core_executing();
bool vr_get_launched();
void vr_frame_advance(size_t count);
void vr_pause_emu();
void vr_resume_emu();
bool vr_get_paused();
bool vr_get_frame_advance();
void vr_wait_increment();
void vr_wait_decrement();
CoreResult vr_start_rom(std::filesystem::path path);
CoreResult vr_close_rom(bool stop_vcr);
CoreResult vr_reset_rom(bool reset_save_data, bool stop_vcr);
CoreSpeedMode vr_get_speed_mode();
CoreSpeedMode vr_get_effective_speed_mode();
void vr_set_speed_mode(CoreSpeedMode mode);
bool vr_get_gs_button();
void vr_set_gs_button(bool value);
void vr_invalidate_visuals();
bool vr_get_frame_skipped();
bool vr_is_ceqs_effectively_accurate();

#define jump_to(a)                                                                                                     \
    {                                                                                                                  \
        jump_to_address = a;                                                                                           \
        jump_to_func();                                                                                                \
    }
