/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#ifdef _DEBUG
#define VR_PROFILE (1)
#endif

#include <Memory/ISViewer.hpp>
#include <Memory/Summercart.hpp>
#include <Memory/TLB.hpp>
#include <R4300/Rom.hpp>
#include <Core/Types.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string_view>

struct precomp_instr;
struct precomp_block;

struct R4300State
{
    R4300State();

    // NOTE: These are kept together for cache locality!
    alignas(64) precomp_instr *PC{};
    int64_t local_rs{};
    int64_t local_rt{};
    uint64_t *rdword{};
    uint32_t last_addr{};
    uint32_t next_interrupt{};
    uint32_t skip_jump{};
    uint32_t address{};
    uint8_t delay_slot{};
    bool interpcore{};
    std::atomic<bool> stop{};
    bool beq_ignore_jmp{};

    alignas(64) int64_t reg[32]{};
    uint32_t reg_cop0[32]{};
    uint32_t reg_cop0_hi[32]{};
    int64_t hi{};
    int64_t lo{};
    int32_t local_rs32{};
    int32_t local_rt32{};
    uint32_t jump_target{};
    uint32_t jump_to_address{};
    precomp_block *actual{};
    uint32_t word{};
    unsigned char byte{};
    uint16_t hword{};
    uint64_t dword{};
    uint64_t read_temp{};
    uint64_t cop2_latch{};
    uint8_t dynacore{};
    bool llbit{};
    bool dynarec_interp{};
    bool fast_memory{};

    std::atomic<CoreSpeedMode> desired_speed_mode{CoreSpeedMode::Normal};
    std::atomic<CoreSpeedMode> effective_speed_mode{CoreSpeedMode::Normal};
    std::atomic<size_t> frame_advance_outstanding{0};
    /**
     * Whether a graphics task has already been counted as a frame since the last VI interrupt.
     * Games may submit several RSP graphics tasks per frame, but only the first one starts a new frame.
     */
    bool frame_counted{false};
    size_t rcp_counter{0};

    volatile bool emu_launched{};
    volatile bool emu_paused{};
    volatile bool core_executing{};
    size_t total_frames{};
    std::atomic<int32_t> wait_counter{0};
    CoreSystemType sys_type{};

    float *reg_cop1_simple[32]{};
    double *reg_cop1_double[32]{};
    int32_t reg_cop1_fgr_32[32]{};
    int64_t reg_cop1_fgr_64[32]{};
    int32_t FCR0{};
    int32_t FCR31{};
    int32_t rounding_mode;
    int32_t trunc_mode;
    int32_t round_mode;
    int32_t ceil_mode;
    int32_t floor_mode;
    tlb tlb_e[32]{};
    uint32_t tlb_lut_r[0x100000]{};
    uint32_t tlb_lut_w[0x100000]{};
    uint64_t debug_count{};

    struct InterruptEvent
    {
        uint16_t type;
        uint32_t count;
        InterruptEvent *next;
    };

    struct InterruptState
    {
        static constexpr size_t pool_size = 128;
        InterruptEvent *queue{};
        InterruptEvent pool[pool_size]{};
        uint32_t last_vi_origin{};
        uint8_t free_stack[pool_size]{};
        uint8_t free_head{};
        bool special_done{};
    } interrupts;

    uint32_t next_vi{};
    uint8_t CIC_Chip{};
    bool vi_field{};

    uint32_t vr_op{};
    char invalid_code[0x100000]{};
    precomp_block *blocks[0x100000]{};

    struct
    {
        uint8_t *data{};
        size_t size{};
        char md5[33]{};
        CoreROMHeader header{};
    } rom;

    SummerCartState summercart{};
    ISViewerState isviewer{};

    CoreRDRAMReg rdram_register{};
    CoreMIPSReg MI_register{};
    CorePIReg pi_register{};
    CoreSPReg sp_register{};
    CoreRSPReg rsp_register{};
    CoreSIReg si_register{};
    CoreVIReg vi_register{};
    CoreRIReg ri_register{};
    CoreAIReg ai_register{};
    CoreDPCReg dpc_register{};
    CoreDPSReg dps_register{};

    alignas(4096) uint32_t rdram[0x800000 / 4]{};
    uint8_t *rdramb = reinterpret_cast<uint8_t *>(rdram);
    uint8_t sram[0x8000]{};
    uint8_t flashram[0x20000]{};
    uint8_t eeprom[0x800]{};
    uint8_t mempack[4][0x8000]{};
    alignas(16) uint32_t SP_DMEM[0x1000 / 4 * 2]{};
    uint32_t *SP_IMEM = SP_DMEM + 0x1000 / 4;
    unsigned char *SP_DMEMb = reinterpret_cast<unsigned char *>(SP_DMEM);
    unsigned char *SP_IMEMb = reinterpret_cast<unsigned char *>(SP_IMEM);
    uint32_t PIF_RAM[0x40 / 4]{};
    unsigned char *PIF_RAMb = reinterpret_cast<unsigned char *>(PIF_RAM);

    void (*readmem[0x10000])(){};
    void (*readmemb[0x10000])(){};
    void (*readmemh[0x10000])(){};
    void (*readmemd[0x10000])(){};
    void (*writemem[0x10000])(){};
    void (*writememb[0x10000])(){};
    void (*writememh[0x10000])(){};
    void (*writememd[0x10000])(){};

    struct
    {
        // Register lookup tables for memory-mapped devices.
        uint32_t *readrdramreg[0x10000]{};
        uint32_t *readrspreg[0x10000]{};
        uint32_t *readrsp[0x10000]{};
        uint32_t *readmi[0x10000]{};
        uint32_t *readvi[0x10000]{};
        uint32_t *readai[0x10000]{};
        uint32_t *readpi[0x10000]{};
        uint32_t *readri[0x10000]{};
        uint32_t *readsi[0x10000]{};
        uint32_t *readdp[0x10000]{};
        uint32_t *readdps[0x10000]{};

        // Backing storage for unmapped register offsets.
        uint32_t unmapped_value{};
        CoreFBInfo framebuffer_infos[6]{};
        char framebuffer_read[0x800]{};
        bool first_framebuffer_setting{};
        uint32_t rom_last_write{};
    } memory;

    // Number of VIs since the last input poll.
    size_t lag_count{};
    uint8_t previous_controller_channel{UINT8_MAX};

    struct
    {
        uint64_t status{};
        uint32_t erase_offset{};
        uint32_t write_pointer{};
        int8_t use_flashram{};
        uint8_t mode{};
    } flashram_state;

    struct
    {
        // Legacy states may already have controller input in PIF RAM.
        bool legacy_input_pending{};
        bool skip_dma{};
    } savestate_resume;

    std::FILE *eeprom_file{};
    std::FILE *sram_file{};
    std::FILE *fram_file{};
    std::FILE *mpak_file{};

    std::recursive_mutex emu_mutex;
};

extern R4300State g_r4300;

void jump_to_func();
void update_count();
uint32_t peek_count();
void raise_cop_unusable(uint32_t cop);
void raise_cop1_unusable();
void raise_cop1_unimplemented();
void raise_reserved_instruction();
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
size_t vr_get_frame_advance();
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
bool vr_is_ceqs_effectively_accurate();

#define jump_to(a)                                                                                                     \
    {                                                                                                                  \
        g_r4300.jump_to_address = a;                                                                                   \
        jump_to_func();                                                                                                \
    }
