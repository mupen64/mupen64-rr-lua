/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Interpreter/CachedInterp.hpp"
#include "Interpreter/PureInterp.hpp"
#include "R4300.hpp"
#include <R4300/Precomp.hpp>
#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#endif

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <mutex>
#include <stop_token>
#include <string_view>
#include <thread>

#include <Common/IOUtils.hpp>
#include <Common/MiscHelpers.hpp>
#include <Common/StrUtils.hpp>

#include "Core/Types.hpp"
#include "Memory/TLB.hpp"
#include "Rom.hpp"
#include <Core.hpp>

#include <Memory/Memory.hpp>
#include <Memory/Savestates.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/Exception.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/BlockCache.hpp>
#include <R4300/VCR.hpp>

#ifdef _BIG_ENDIAN
#error "Big Endian builds aren't supported"
#endif

R4300State::R4300State()
    : rounding_mode(MUP_ROUND_NEAREST), trunc_mode(MUP_ROUND_TRUNC), round_mode(MUP_ROUND_NEAREST),
      ceil_mode(MUP_ROUND_CEIL), floor_mode(MUP_ROUND_FLOOR)
{
}

R4300State g_r4300;

namespace
{
struct R4300Internal
{
    std::filesystem::path rom_path;
    volatile bool emu_resetting{};
    bool gs_button{};

    std::mutex emu_thread_mutex;
    std::condition_variable_any emu_thread_cv;
    std::condition_variable emu_thread_stopped_cv;
    bool emu_thread_start_requested{};
    bool emu_session_stopped = true;

    // This is last to ensure it's stopped before any of the
    // mutexes/condition variables.
    std::jthread emu_thread_handle;
};

R4300Internal g_r4300i;
} // namespace

#ifdef MUPEN64RR_ENABLE_DYNAREC
#define check_memory()                                                                                                 \
    if (!g_r4300.invalid_code[g_r4300.address >> 12])                                                                  \
        if (g_r4300.blocks[g_r4300.address >> 12]->block[(g_r4300.address & 0xFFF) / 4].ops != NOTCOMPILED)            \
        {                                                                                                              \
            g_r4300.invalid_code[g_r4300.address >> 12] = 1;                                                           \
            dynarec_invalidate_rdram_page(g_r4300.address);                                                            \
        }
#else
#define check_memory()                                                                                                 \
    if (!g_r4300.invalid_code[g_r4300.address >> 12])                                                                  \
        if (g_r4300.blocks[g_r4300.address >> 12]->block[(g_r4300.address & 0xFFF) / 4].ops != NOTCOMPILED)            \
            g_r4300.invalid_code[g_r4300.address >> 12] = 1;
#endif

bool vr_is_ceqs_effectively_accurate()
{
    if (g_core->cfg->core_type != 1) return true;
    return g_core->cfg->c_eq_s_nan_accurate;
}

static std::filesystem::path get_save_path(const std::string_view extension)
{
    auto filename = IOUtils::rom_name_to_path_component((const char *)g_r4300.rom.header.nom);
    filename += std::format(" {}{}", g_ctx.vr_country_code_to_country_name(g_r4300.rom.header.Country_code), extension);

    return g_core->get_saves_directory() / filename;
}

std::filesystem::path get_sram_path()
{
    return get_save_path(".sra");
}

std::filesystem::path get_eeprom_path()
{
    return get_save_path(".eep");
}

std::filesystem::path get_flashram_path()
{
    return get_save_path(".fla");
}

std::filesystem::path get_mempak_path()
{
    return get_save_path(".mpk");
}

void vr_resume_emu_impl(bool force)
{
    if (!force && !vcr_allows_core_unpause())
    {
        return;
    }

    if (g_r4300.emu_launched)
    {
        g_r4300.emu_paused = 0;
    }

    g_core->callbacks.emu_paused_changed(g_r4300.emu_paused);
}

void vr_wait_increment()
{
    ++g_r4300.wait_counter;
}

void vr_wait_decrement()
{
    --g_r4300.wait_counter;
}

void vr_resume_emu()
{
    vr_resume_emu_impl(false);
}

void vr_pause_emu()
{
    if (!vcr_allows_core_pause())
    {
        return;
    }

    if (g_r4300.emu_launched)
    {
        g_r4300.emu_paused = 1;
    }

    g_core->callbacks.emu_paused_changed(g_r4300.emu_paused);
}

void vr_frame_advance(size_t count)
{
    if (!vcr_allows_core_unpause())
    {
        return;
    }

    g_r4300.frame_advance_outstanding = count;
    vr_update_effective_speed_mode();
    vr_resume_emu();
}

bool vr_get_paused()
{
    return g_r4300.emu_paused;
}

size_t vr_get_frame_advance()
{
    return g_r4300.frame_advance_outstanding;
}

void critical_stop(std::string_view message)
{
    const auto formatted =
        std::format("A critical emulation error has occured: {}.\n\nEmulation will now stop.", message);
    g_core->show_dialog(formatted.c_str(), "Critical Error", CoreMessageTone::Error);
    g_core->submit_task([] { (void)g_ctx.vr_close_rom(true); });
}

void vr_update_effective_speed_mode()
{
    const auto max_ff =
        g_core->cfg->allow_ultra_fast_forward ? CoreSpeedMode::UltraFastForward : CoreSpeedMode::FastForward;

    if (g_r4300.frame_advance_outstanding > 1)
    {
        g_r4300.effective_speed_mode = max_ff;
        return;
    }

    {
        std::unique_lock lock(vcr_mtx);
        if (vcr.seek_to_frame.has_value())
        {
            g_r4300.effective_speed_mode = max_ff;
            return;
        }
    }

    if (g_r4300.desired_speed_mode != CoreSpeedMode::Normal)
    {
        auto desired = g_r4300.desired_speed_mode.load();
        if (desired == CoreSpeedMode::UltraFastForward && !g_core->cfg->allow_ultra_fast_forward)
            desired = CoreSpeedMode::FastForward;

        g_r4300.effective_speed_mode.store(desired);
        return;
    }

    g_r4300.effective_speed_mode = CoreSpeedMode::Normal;
}

bool vr_get_core_executing()
{
    return g_r4300.core_executing;
}

bool vr_get_launched()
{
    return g_r4300.emu_launched;
}

std::filesystem::path vr_get_rom_path()
{
    return g_r4300i.rom_path;
}

void NI()
{
    g_core->log_error(std::format("NI() @ {:#06x}\n", (int32_t)g_r4300.PC->addr));
    g_core->log_error("opcode not implemented : ");
    if (g_r4300.PC->addr >= 0xa4000000 && g_r4300.PC->addr < 0xa4001000)
        g_core->log_info(std::format("{:#06x}:{:#06x}", (int32_t)g_r4300.PC->addr,
            (int32_t)g_r4300.SP_DMEM[(g_r4300.PC->addr - 0xa4000000) / 4]));
    else
        g_core->log_info(std::format(
            "{:#06x}:{:#06x}", (int32_t)g_r4300.PC->addr, (int32_t)g_r4300.rdram[(g_r4300.PC->addr - 0x80000000) / 4]));
    critical_stop("Executed NI. See logs for more info");
}

void RESERVED()
{
    raise_reserved_instruction();
}

void FIN_BLOCK()
{
    if (!g_r4300.delay_slot)
    {
        jump_to((g_r4300.PC - 1)->addr + 4);
        g_r4300.PC->ops();
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) dynarec_jump();
#endif
    }
    else
    {
        precomp_block *blk = g_r4300.actual;
        precomp_instr *inst = g_r4300.PC;
        jump_to((g_r4300.PC - 1)->addr + 4);

        if (!g_r4300.skip_jump)
        {
            g_r4300.PC->ops();
            g_r4300.actual = blk;
            g_r4300.PC = inst + 1;
        }
        else
            g_r4300.PC->ops();

#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) dynarec_jump();
#endif
    }
}

void J()
{
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump)
        g_r4300.PC = g_r4300.actual->block +
                     (((((g_r4300.PC - 2)->f.j.inst_index << 2) | ((g_r4300.PC - 1)->addr & 0xF0000000)) -
                          g_r4300.actual->start) >>
                         2);
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void J_OUT()
{
    g_r4300.jump_target = (g_r4300.PC->addr & 0xF0000000) | (g_r4300.PC->f.j.inst_index << 2);
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump) jump_to(g_r4300.jump_target);
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void J_IDLE()
{
    int32_t skip;
    update_count();
    skip = g_r4300.next_interrupt - core_Count;
    if (skip > 3)
        core_Count += (skip & 0xFFFFFFFC);
    else
        J();
}

void JAL()
{
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump)
    {
        g_r4300.reg[31] = g_r4300.PC->addr;
        sign_extended(g_r4300.reg[31]);

        g_r4300.PC = g_r4300.actual->block +
                     (((((g_r4300.PC - 2)->f.j.inst_index << 2) | ((g_r4300.PC - 1)->addr & 0xF0000000)) -
                          g_r4300.actual->start) >>
                         2);
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void JAL_OUT()
{
    g_r4300.jump_target = (g_r4300.PC->addr & 0xF0000000) | (g_r4300.PC->f.j.inst_index << 2);
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump)
    {
        g_r4300.reg[31] = g_r4300.PC->addr;
        sign_extended(g_r4300.reg[31]);

        jump_to(g_r4300.jump_target);
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void JAL_IDLE()
{
    int32_t skip;
    update_count();
    skip = g_r4300.next_interrupt - core_Count;
    if (skip > 3)
        core_Count += (skip & 0xFFFFFFFC);
    else
        JAL();
}

void BEQ()
{
    g_r4300.local_rs = core_irs;
    g_r4300.local_rt = core_irt;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs == g_r4300.local_rt && !g_r4300.skip_jump && !g_r4300.beq_ignore_jmp)
        g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BEQ_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.local_rt = core_irt;
    g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump && g_r4300.local_rs == g_r4300.local_rt)
        jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BEQ_IDLE()
{
    int32_t skip;
    if (core_irs == core_irt)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BEQ();
    }
    else
        BEQ();
}

void BNE()
{
    g_r4300.local_rs = core_irs;
    g_r4300.local_rt = core_irt;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs != g_r4300.local_rt && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BNE_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.local_rt = core_irt;
    g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump && g_r4300.local_rs != g_r4300.local_rt)
        jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BNE_IDLE()
{
    int32_t skip;
    if (core_irs != core_irt)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BNE();
    }
    else
        BNE();
}

void BLEZ()
{
    g_r4300.local_rs = core_irs;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs <= 0 && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLEZ_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump && g_r4300.local_rs <= 0) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLEZ_IDLE()
{
    int32_t skip;
    if (core_irs <= core_irt)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BLEZ();
    }
    else
        BLEZ();
}

void BGTZ()
{
    g_r4300.local_rs = core_irs;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs > 0 && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGTZ_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump && g_r4300.local_rs > 0) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGTZ_IDLE()
{
    int32_t skip;
    if (core_irs > core_irt)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BGTZ();
    }
    else
        BGTZ();
}

void ADDI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg)
    {
        irt32 = irs32 + core_iimmediate;
        sign_extended(core_irt);
    }
    g_r4300.PC++;
}

void ADDIU()
{
    irt32 = irs32 + core_iimmediate;
    sign_extended(core_irt);
    g_r4300.PC++;
}

void SLTI()
{
    if (core_irs < core_iimmediate)
        core_irt = 1;
    else
        core_irt = 0;
    g_r4300.PC++;
}

void SLTIU()
{
    if ((uint64_t)core_irs < (uint64_t)((int64_t)core_iimmediate))
        core_irt = 1;
    else
        core_irt = 0;
    g_r4300.PC++;
}

void ANDI()
{
    core_irt = core_irs & (uint16_t)core_iimmediate;
    g_r4300.PC++;
}

void ORI()
{
    core_irt = core_irs | (uint16_t)core_iimmediate;
    g_r4300.PC++;
}

void XORI()
{
    core_irt = core_irs ^ (uint16_t)core_iimmediate;
    g_r4300.PC++;
}

void LUI()
{
    irt32 = core_iimmediate << 16;
    sign_extended(core_irt);
    g_r4300.PC++;
}

void BEQL()
{
    if (core_irs == core_irt)
    {
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    }
    else
    {
        g_r4300.PC += 2;
        update_count();
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BEQL_OUT()
{
    if (core_irs == core_irt)
    {
        g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    }
    else
    {
        g_r4300.PC += 2;
        update_count();
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BEQL_IDLE()
{
    int32_t skip;
    if (core_irs == core_irt)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BEQL();
    }
    else
        BEQL();
}

void BNEL()
{
    if (core_irs != core_irt)
    {
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    }
    else
    {
        g_r4300.PC += 2;
        update_count();
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BNEL_OUT()
{
    if (core_irs != core_irt)
    {
        g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    }
    else
    {
        g_r4300.PC += 2;
        update_count();
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BNEL_IDLE()
{
    int32_t skip;
    if (core_irs != core_irt)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BNEL();
    }
    else
        BNEL();
}

void BLEZL()
{
    if (core_irs <= 0)
    {
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    }
    else
    {
        g_r4300.PC += 2;
        update_count();
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLEZL_OUT()
{
    if (core_irs <= 0)
    {
        g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    }
    else
    {
        g_r4300.PC += 2;
        update_count();
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLEZL_IDLE()
{
    int32_t skip;
    if (core_irs <= core_irt)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BLEZL();
    }
    else
        BLEZL();
}

void BGTZL()
{
    if (core_irs > 0)
    {
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    }
    else
    {
        g_r4300.PC += 2;
        update_count();
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGTZL_OUT()
{
    if (core_irs > 0)
    {
        g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    }
    else
    {
        g_r4300.PC += 2;
        update_count();
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGTZL_IDLE()
{
    int32_t skip;
    if (core_irs > core_irt)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BGTZL();
    }
    else
        BGTZL();
}

void DADDI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg) core_irt = core_irs + core_iimmediate;
    g_r4300.PC++;
}

void DADDIU()
{
    core_irt = core_irs + core_iimmediate;
    g_r4300.PC++;
}

static uint64_t *load_target(int64_t *rt, uint64_t &sink)
{
    return rt == g_r4300.reg ? &sink : reinterpret_cast<uint64_t *>(rt);
}

void LDL()
{
    uint64_t word = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_r4300.reg;
    switch ((core_lsaddr) & 7)
    {
    case 0:
        g_r4300.address = core_lsaddr;
        g_r4300.rdword = load_target(rt, word);
        read_dword_in_memory();
        break;
    case 1:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFF) | (word << 8);
        break;
    case 2:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFF) | (word << 16);
        break;
    case 3:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFF) | (word << 24);
        break;
    case 4:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFF) | (word << 32);
        break;
    case 5:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFFLL) | (word << 40);
        break;
    case 6:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFFFFLL) | (word << 48);
        break;
    case 7:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFFFFFFLL) | (word << 56);
        break;
    }
}

void LDR()
{
    uint64_t word = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_r4300.reg;
    switch ((core_lsaddr) & 7)
    {
    case 0:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFFFFFF00LL) | (word >> 56);
        break;
    case 1:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFFFF0000LL) | (word >> 48);
        break;
    case 2:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFF000000LL) | (word >> 40);
        break;
    case 3:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFF00000000LL) | (word >> 32);
        break;
    case 4:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFF0000000000LL) | (word >> 24);
        break;
    case 5:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFF000000000000LL) | (word >> 16);
        break;
    case 6:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFF00000000000000LL) | (word >> 8);
        break;
    case 7:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = load_target(rt, word);
        read_dword_in_memory();
        break;
    }
}

void LB()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    g_r4300.address = core_lsaddr;
    g_r4300.rdword = load_target(rt, sink);
    read_byte_in_memory();
    if (g_r4300.address && rt != g_r4300.reg) sign_extendedb(core_lsrt);
}

void LH()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const uint32_t addr = core_lsaddr;
    if (addr & 1u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_hword_in_memory();
    if (g_r4300.address && rt != g_r4300.reg) sign_extendedh(core_lsrt);
}

void LWL()
{
    uint64_t word = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_r4300.reg;
    switch ((core_lsaddr) & 3)
    {
    case 0:
        g_r4300.address = core_lsaddr;
        g_r4300.rdword = load_target(rt, word);
        read_word_in_memory();
        break;
    case 1:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFF) | (word << 8);
        break;
    case 2:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFF) | (word << 16);
        break;
    case 3:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFF) | (word << 24);
        break;
    }
    if (g_r4300.address && write_rt) sign_extended(core_lsrt);
}

void LW()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const uint32_t addr = core_lsaddr;
    if (addr & 3u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_word_in_memory();
    if (g_r4300.address && rt != g_r4300.reg) sign_extended(core_lsrt);
}

void LBU()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    g_r4300.address = core_lsaddr;
    g_r4300.rdword = load_target(rt, sink);
    read_byte_in_memory();
}

void LHU()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const uint32_t addr = core_lsaddr;
    if (addr & 1u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_hword_in_memory();
}

void LWR()
{
    uint64_t word = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_r4300.reg;
    switch ((core_lsaddr) & 3)
    {
    case 0:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFFFFFF00LL) | ((word >> 24) & 0xFF);
        break;
    case 1:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFFFF0000LL) | ((word >> 16) & 0xFFFF);
        break;
    case 2:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (g_r4300.address && write_rt) core_lsrt = (core_lsrt & 0xFFFFFFFFFF000000LL) | ((word >> 8) & 0XFFFFFF);
        break;
    case 3:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = load_target(rt, word);
        read_word_in_memory();
        if (g_r4300.address && write_rt) sign_extended(core_lsrt);
    }
}

void LWU()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const uint32_t addr = core_lsaddr;
    if (addr & 3u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_word_in_memory();
}

void SB()
{
    g_r4300.PC++;
    g_r4300.address = core_lsaddr;
    g_r4300.byte = (unsigned char)(core_lsrt & 0xFF);
    write_byte_in_memory();
    check_memory();
}

void SH()
{
    g_r4300.PC++;
    const uint32_t addr = core_lsaddr;
    if (addr & 1u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 1);
        return;
    }
    g_r4300.address = addr;
    g_r4300.hword = (uint16_t)(core_lsrt & 0xFFFF);
    write_hword_in_memory();
    check_memory();
}

void SWL()
{
    uint64_t old_word = 0;
    g_r4300.PC++;
    switch ((core_lsaddr) & 3)
    {
    case 0:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.word = (uint32_t)core_lsrt;
        write_word_in_memory();
        check_memory();
        break;
    case 1:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        if (g_r4300.address)
        {
            g_r4300.word = ((uint32_t)core_lsrt >> 8) | (old_word & 0xFF000000);
            write_word_in_memory();
            check_memory();
        }
        break;
    case 2:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        if (g_r4300.address)
        {
            g_r4300.word = ((uint32_t)core_lsrt >> 16) | (old_word & 0xFFFF0000);
            write_word_in_memory();
            check_memory();
        }
        break;
    case 3:
        g_r4300.address = core_lsaddr;
        g_r4300.byte = (unsigned char)(core_lsrt >> 24);
        write_byte_in_memory();
        check_memory();
        break;
    }
}

void SW()
{
    g_r4300.PC++;
    const uint32_t addr = core_lsaddr;
    if (addr & 3u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 1);
        return;
    }
    g_r4300.address = addr;
    g_r4300.word = (uint32_t)(core_lsrt & 0xFFFFFFFF);
    write_word_in_memory();
    check_memory();
}

void SDL()
{
    uint64_t old_word = 0;
    g_r4300.PC++;
    switch ((core_lsaddr) & 7)
    {
    case 0:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.dword = core_lsrt;
        write_dword_in_memory();
        check_memory();
        break;
    case 1:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = ((uint64_t)core_lsrt >> 8) | (old_word & 0xFF00000000000000LL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 2:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = ((uint64_t)core_lsrt >> 16) | (old_word & 0xFFFF000000000000LL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 3:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = ((uint64_t)core_lsrt >> 24) | (old_word & 0xFFFFFF0000000000LL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 4:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = ((uint64_t)core_lsrt >> 32) | (old_word & 0xFFFFFFFF00000000LL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 5:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = ((uint64_t)core_lsrt >> 40) | (old_word & 0xFFFFFFFFFF000000LL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 6:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = ((uint64_t)core_lsrt >> 48) | (old_word & 0xFFFFFFFFFFFF0000LL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 7:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = ((uint64_t)core_lsrt >> 56) | (old_word & 0xFFFFFFFFFFFFFF00LL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    }
}

void SDR()
{
    uint64_t old_word = 0;
    g_r4300.PC++;
    switch ((core_lsaddr) & 7)
    {
    case 0:
        g_r4300.address = core_lsaddr;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = (core_lsrt << 56) | (old_word & 0x00FFFFFFFFFFFFFFLL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 1:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = (core_lsrt << 48) | (old_word & 0x0000FFFFFFFFFFFFLL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 2:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = (core_lsrt << 40) | (old_word & 0x000000FFFFFFFFFFLL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 3:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = (core_lsrt << 32) | (old_word & 0x00000000FFFFFFFFLL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 4:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = (core_lsrt << 24) | (old_word & 0x0000000000FFFFFFLL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 5:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = (core_lsrt << 16) | (old_word & 0x000000000000FFFFLL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 6:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.dword = (core_lsrt << 8) | (old_word & 0x00000000000000FFLL);
            write_dword_in_memory();
            check_memory();
        }
        break;
    case 7:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFF8;
        g_r4300.dword = core_lsrt;
        write_dword_in_memory();
        check_memory();
        break;
    }
}

void SWR()
{
    uint64_t old_word = 0;
    g_r4300.PC++;
    switch ((core_lsaddr) & 3)
    {
    case 0:
        g_r4300.address = core_lsaddr;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        if (g_r4300.address)
        {
            g_r4300.word = ((uint32_t)core_lsrt << 24) | (old_word & 0x00FFFFFF);
            write_word_in_memory();
            check_memory();
        }
        break;
    case 1:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        if (g_r4300.address)
        {
            g_r4300.word = ((uint32_t)core_lsrt << 16) | (old_word & 0x0000FFFF);
            write_word_in_memory();
            check_memory();
        }
        break;
    case 2:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        if (g_r4300.address)
        {
            g_r4300.word = ((uint32_t)core_lsrt << 8) | (old_word & 0x000000FF);
            write_word_in_memory();
            check_memory();
        }
        break;
    case 3:
        g_r4300.address = (core_lsaddr) & 0xFFFFFFFC;
        g_r4300.word = (uint32_t)core_lsrt;
        write_word_in_memory();
        check_memory();
        break;
    }
}

void CACHE()
{
    g_r4300.PC++;
}

void LL()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const uint32_t addr = core_lsaddr;
    if (addr & 3u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_word_in_memory();
    if (g_r4300.address)
    {
        const uint32_t paddr = ((addr < 0x80000000u || addr >= 0xC0000000u) ? g_r4300.address : addr) & 0x1FFFFFFFu;
        core_LLAddr = paddr >> 4;
        if (rt != g_r4300.reg) sign_extended(core_lsrt);
        g_r4300.llbit = 1;
    }
}

void LLD()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const uint32_t addr = core_lsaddr;
    if (addr & 7u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_dword_in_memory();
    if (g_r4300.address)
    {
        const uint32_t paddr = ((addr < 0x80000000u || addr >= 0xC0000000u) ? g_r4300.address : addr) & 0x1FFFFFFFu;
        core_LLAddr = paddr >> 4;
        g_r4300.llbit = 1;
    }
}

void LWC1()
{
    uint64_t temp;
    if (check_cop1_unusable()) return;
    g_r4300.PC++;
    const uint32_t addr = core_lslfaddr;
    if (addr & 3u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = &temp;
    read_word_in_memory();
    if (g_r4300.address) *((int32_t *)g_r4300.reg_cop1_simple[core_lslfft]) = *g_r4300.rdword;
}

void LDC1()
{
    if (check_cop1_unusable()) return;
    g_r4300.PC++;
    const uint32_t addr = core_lslfaddr;
    if (addr & 7u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = (uint64_t *)g_r4300.reg_cop1_double[core_lslfft];
    read_dword_in_memory();
}

void LD()
{
    uint64_t sink = 0;
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    const uint32_t addr = core_lsaddr;
    if (addr & 7u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_dword_in_memory();
}

void SC()
{
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    if (g_r4300.llbit)
    {
        const uint32_t addr = core_lsaddr;
        if (addr & 3u)
        {
            g_r4300.PC--;
            address_error_exception(addr, 1);
            return;
        }
        g_r4300.address = addr;
        g_r4300.word = (uint32_t)(core_lsrt & 0xFFFFFFFF);
        write_word_in_memory();
        check_memory();
        if (g_r4300.address)
        {
            g_r4300.llbit = 0;
            if (rt != g_r4300.reg) core_lsrt = 1;
        }
    }
    else
    {
        if (rt != g_r4300.reg) core_lsrt = 0;
    }
}

void SCD()
{
    g_r4300.PC++;
    auto *const rt = (g_r4300.PC - 1)->f.i.rt;
    if (g_r4300.llbit)
    {
        const uint32_t addr = core_lsaddr;
        if (addr & 7u)
        {
            g_r4300.PC--;
            address_error_exception(addr, 1);
            return;
        }
        g_r4300.address = addr;
        g_r4300.dword = core_lsrt;
        write_dword_in_memory();
        check_memory();
        if (g_r4300.address)
        {
            g_r4300.llbit = 0;
            if (rt != g_r4300.reg) core_lsrt = 1;
        }
    }
    else
    {
        if (rt != g_r4300.reg) core_lsrt = 0;
    }
}

void SWC1()
{
    if (check_cop1_unusable()) return;
    g_r4300.PC++;
    const uint32_t addr = core_lslfaddr;
    if (addr & 3u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 1);
        return;
    }
    g_r4300.address = addr;
    g_r4300.word = *((int32_t *)g_r4300.reg_cop1_simple[core_lslfft]);
    write_word_in_memory();
    check_memory();
}

void SDC1()
{
    if (check_cop1_unusable()) return;
    g_r4300.PC++;
    const uint32_t addr = core_lslfaddr;
    if (addr & 7u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 1);
        return;
    }
    g_r4300.address = addr;
    g_r4300.dword = *((uint64_t *)g_r4300.reg_cop1_double[core_lslfft]);
    write_dword_in_memory();
    check_memory();
}

void SD()
{
    g_r4300.PC++;
    const uint32_t addr = core_lsaddr;
    if (addr & 7u)
    {
        g_r4300.PC--;
        address_error_exception(addr, 1);
        return;
    }
    g_r4300.address = addr;
    g_r4300.dword = core_lsrt;
    write_dword_in_memory();
    check_memory();
}

void NOTCOMPILED()
{
    if ((g_r4300.PC->addr >> 16) == 0xa400)
        prepare_block((int32_t *)g_r4300.SP_DMEM, g_r4300.blocks[0xa4000000 >> 12], g_r4300.PC->addr);
    else
    {
        uint32_t paddr = 0;
        if (g_r4300.PC->addr >= 0x80000000 && g_r4300.PC->addr < 0xc0000000) paddr = g_r4300.PC->addr;
        else
            paddr = virtual_to_physical_address(g_r4300.PC->addr, 2);
        if (paddr)
        {
            if ((paddr & 0x1FFFFFFF) >= 0x10000000)
            {
                prepare_block(
                    (int32_t *)g_r4300.rom.data +
                        ((((paddr - (g_r4300.PC->addr - g_r4300.blocks[g_r4300.PC->addr >> 12]->start)) & 0x1FFFFFFF) -
                             0x10000000) >>
                            2),
                    g_r4300.blocks[g_r4300.PC->addr >> 12], g_r4300.PC->addr);
            }
            else
                prepare_block(
                    (int32_t *)(g_r4300.rdram +
                                (((paddr - (g_r4300.PC->addr - g_r4300.blocks[g_r4300.PC->addr >> 12]->start)) &
                                     0x1FFFFFFF) >>
                                    2)),
                    g_r4300.blocks[g_r4300.PC->addr >> 12], g_r4300.PC->addr);
        }
        else
            g_core->log_info("not compiled exception");
    }
    g_r4300.PC->ops();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        g_r4300.dynarec_interp = 0;
        dynarec_jump();
    }
#endif
}

void NOTCOMPILED2()
{
    NOTCOMPILED();
}

static uint32_t update_invalid_addr(uint32_t addr)
{
    if (addr >= 0x80000000 && addr < 0xa0000000)
    {
        if (g_r4300.invalid_code[addr >> 12]) g_r4300.invalid_code[(addr + 0x20000000) >> 12] = 1;
        if (g_r4300.invalid_code[(addr + 0x20000000) >> 12]) g_r4300.invalid_code[addr >> 12] = 1;
        return addr;
    }
    else if (addr >= 0xa0000000 && addr < 0xc0000000)
    {
        if (g_r4300.invalid_code[addr >> 12]) g_r4300.invalid_code[(addr - 0x20000000) >> 12] = 1;
        if (g_r4300.invalid_code[(addr - 0x20000000) >> 12]) g_r4300.invalid_code[addr >> 12] = 1;
        return addr;
    }
    else
    {
        uint32_t paddr = virtual_to_physical_address(addr, 2);
        if (paddr)
        {
            uint32_t beg_paddr = paddr - (addr - (addr & ~0xFFF));
            update_invalid_addr(paddr);
            if (g_r4300.invalid_code[(beg_paddr + 0x000) >> 12]) g_r4300.invalid_code[addr >> 12] = 1;
            if (g_r4300.invalid_code[(beg_paddr + 0xFFC) >> 12]) g_r4300.invalid_code[addr >> 12] = 1;
            if (g_r4300.invalid_code[addr >> 12]) g_r4300.invalid_code[(beg_paddr + 0x000) >> 12] = 1;
            if (g_r4300.invalid_code[addr >> 12]) g_r4300.invalid_code[(beg_paddr + 0xFFC) >> 12] = 1;
        }
        return paddr;
    }
}

void jump_to_func()
{
    const auto &addr = g_r4300.jump_to_address;
    // #ifdef _DEBUG
    //	g_core->log_info("dyna jump: {:#08x}", addr);
    // #endif
    uint32_t paddr;
    if (g_r4300.skip_jump) return;
    paddr = update_invalid_addr(addr);
    if (!paddr) return;
    g_r4300.actual = g_r4300.blocks[addr >> 12];
    if (g_r4300.invalid_code[addr >> 12])
    {
        if (!g_r4300.blocks[addr >> 12])
        {
            g_r4300.blocks[addr >> 12] = (precomp_block *)malloc(sizeof(precomp_block));
            g_r4300.actual = g_r4300.blocks[addr >> 12];
            g_r4300.blocks[addr >> 12]->code = NULL;
            g_r4300.blocks[addr >> 12]->block = NULL;
            g_r4300.blocks[addr >> 12]->jumps_table = NULL;
        }
        g_r4300.blocks[addr >> 12]->start = addr & ~0xFFF;
        g_r4300.blocks[addr >> 12]->end = (addr & ~0xFFF) + 0x1000;
        init_block(*g_r4300.actual);
    }
    g_r4300.PC = g_r4300.actual->block + ((addr - g_r4300.actual->start) >> 2);

#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        g_r4300.dynarec_interp = 0;
        dynarec_jump();
    }
#endif
}

void raise_cop_unusable(uint32_t cop)
{
    core_Cause = (core_Cause & 0x8000FF00u) | (11u << 2) | (cop << 28);
    exception_general();
}

void raise_cop1_unusable()
{
    raise_cop_unusable(1);
}

void raise_cop1_unimplemented()
{
    g_r4300.FCR31 = (g_r4300.FCR31 & ~(0x3Fu << 12)) | (1u << 17); // Cause.E = 1
    core_Cause = (core_Cause & 0x8000FF00u) | (15u << 2);          // ExcCode = FPE
    exception_general();
}

void COP1_UNIMP()
{
    if (check_cop1_unusable()) return;
    raise_cop1_unimplemented();
}

void raise_reserved_instruction()
{
    core_Cause = (core_Cause & 0x8000FF00u) | (10u << 2);
    exception_general();
}

void COP2_LS()
{
    if (!(core_Status & (1u << 30)))
    {
        raise_cop_unusable(2);
        return;
    }
    core_Cause = (core_Cause & 0x8000FF00u) | (2u << 28) | (10u << 2);
    exception_general();
}

void COP2()
{
    if (!(core_Status & (1u << 30)))
    {
        raise_cop_unusable(2);
        return;
    }
    const auto sub = static_cast<uint32_t>(g_r4300.PC->f.r.rs - g_r4300.reg);
    auto *const rt = g_r4300.PC->f.r.rt;
    switch (sub)
    {
    case 0: // MFC2
    case 2: // CFC2
        if (rt != g_r4300.reg) *rt = static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(g_r4300.cop2_latch)));
        g_r4300.PC++;
        return;
    case 1: // DMFC2
        if (rt != g_r4300.reg) *rt = static_cast<int64_t>(g_r4300.cop2_latch);
        g_r4300.PC++;
        return;
    case 4: // MTC2
    case 5: // DMTC2
    case 6: // CTC2
        g_r4300.cop2_latch = static_cast<uint64_t>(*rt);
        g_r4300.PC++;
        return;
    default:
        core_Cause = (core_Cause & 0x8000FF00u) | (2u << 28) | (10u << 2);
        exception_general();
        return;
    }
}

void COP3()
{
    if (!(core_Status & (1u << 31)))
    {
        raise_cop_unusable(3);
        return;
    }
    raise_reserved_instruction();
}

uint32_t peek_count()
{
    const auto addr = g_r4300.interpcore ? g_pure_interpreter.address : g_r4300.PC->addr;
    return core_Count + (addr - g_r4300.last_addr) / 2;
}

void update_count()
{
    if (!g_r4300.interpcore && g_r4300.PC->addr < g_r4300.last_addr)
    {
        g_core->log_info("PC->addr < last_addr");
    }
    core_Count = peek_count();
    g_r4300.last_addr = g_r4300.interpcore ? g_pure_interpreter.address : g_r4300.PC->addr;
}

void print_stop_debug()
{
    g_core->log_info(
        std::format("PC={:#08x}:{:#08x}", g_r4300.PC->addr, g_r4300.rdram[(g_r4300.PC->addr & 0xFFFFFF) / 4]));
    for (int32_t j = 0; j < 16; j++)
        g_core->log_info(std::format("reg[{}]:{:#08x}{:#08x}        reg[{}]:{:#08x}{:#08x}", j,
            (uint32_t)(g_r4300.reg[j] >> 32), (uint32_t)g_r4300.reg[j], j + 16, (uint32_t)(g_r4300.reg[j + 16] >> 32),
            (uint32_t)g_r4300.reg[j + 16]));
    g_core->log_info(std::format("hi:{:#08x}{:#08x}        lo:{:#08x}{:#08x}", (uint32_t)(g_r4300.hi >> 32),
        (uint32_t)g_r4300.hi, (uint32_t)(g_r4300.lo >> 32), (uint32_t)g_r4300.lo));
    g_core->log_info(std::format("Executed {} ({:#08x}) instructions", g_r4300.debug_count, g_r4300.debug_count));
}

void core_start()
{
    int64_t CRC = 0;
    uint32_t j;

    j = 0;
    g_r4300.debug_count = 0;
    g_core->log_info("starting r4300 core");
    memcpy((char *)g_r4300.SP_DMEM + 0x40, g_r4300.rom.data + 0x40, 0xFBC);
    g_r4300.delay_slot = 0;
    g_r4300.stop = 0;
    for (uint32_t i = 0; i < 32; i++)
    {
        g_r4300.reg[i] = 0;
        g_r4300.reg_cop0[i] = 0;
        g_r4300.reg_cop1_fgr_32[i] = 0;
        g_r4300.reg_cop1_fgr_64[i] = 0;

        g_r4300.reg_cop1_double[i] = (double *)&g_r4300.reg_cop1_fgr_64[i];
        g_r4300.reg_cop1_simple[i] = (float *)&g_r4300.reg_cop1_fgr_64[i];

        // --------------tlb------------------------
        g_r4300.tlb_e[i].mask = 0;
        g_r4300.tlb_e[i].vpn2 = 0;
        g_r4300.tlb_e[i].g = 0;
        g_r4300.tlb_e[i].asid = 0;
        g_r4300.tlb_e[i].pfn_even = 0;
        g_r4300.tlb_e[i].c_even = 0;
        g_r4300.tlb_e[i].d_even = 0;
        g_r4300.tlb_e[i].v_even = 0;
        g_r4300.tlb_e[i].pfn_odd = 0;
        g_r4300.tlb_e[i].c_odd = 0;
        g_r4300.tlb_e[i].d_odd = 0;
        g_r4300.tlb_e[i].v_odd = 0;
        g_r4300.tlb_e[i].r = 0;
        // tlb_e[i].check_parity_mask=0x1000;

        g_r4300.tlb_e[i].start_even = 0;
        g_r4300.tlb_e[i].end_even = 0;
        g_r4300.tlb_e[i].phys_even = 0;
        g_r4300.tlb_e[i].start_odd = 0;
        g_r4300.tlb_e[i].end_odd = 0;
        g_r4300.tlb_e[i].phys_odd = 0;
    }
    memset(g_r4300.tlb_lut_r, 0, sizeof(g_r4300.tlb_lut_r));
    memset(g_r4300.tlb_lut_w, 0, sizeof(g_r4300.tlb_lut_w));
    memset(g_r4300.reg_cop0_hi, 0, sizeof(g_r4300.reg_cop0_hi));
    g_r4300.llbit = 0;
    g_r4300.hi = 0;
    g_r4300.lo = 0;
    g_r4300.FCR0 = 0xA00;
    g_r4300.FCR31 = 0;

    //--------
    /*reg[20]=1;
    reg[22]=0x3F;
    reg[29]=0xFFFFFFFFA0400000LL;
    Random=31;
    Status=0x70400004;
    Config=0x66463;
    PRevID=0xb00;*/
    //--------

    // the following values are extracted from the pj64 source code
    // thanks to Zilmar and Jabo

    g_r4300.reg[6] = 0xFFFFFFFFA4001F0CLL;
    g_r4300.reg[7] = 0xFFFFFFFFA4001F08LL;
    g_r4300.reg[8] = 0x00000000000000C0LL;
    g_r4300.reg[10] = 0x0000000000000040LL;
    g_r4300.reg[11] = 0xFFFFFFFFA4000040LL;
    g_r4300.reg[29] = 0xFFFFFFFFA4001FF0LL;

    core_Random = 31;
    core_Status = 0x34000000;
    core_Config_cop0 = 0x7006e463;
    core_PRevID = 0xb00;
    core_Count = 0x5000;
    core_Cause = 0x5C;
    core_Context = 0x7FFFF0;
    core_EPC = 0xFFFFFFFF;
    core_BadVAddr = 0xFFFFFFFF;
    core_ErrorEPC = 0xFFFFFFFF;

    for (uint32_t i = 0x40 / 4; i < (0x1000 / 4); i++) CRC += g_r4300.SP_DMEM[i];
    switch (CRC)
    {
    case 0x000000D0027FDF31LL:
    case 0x000000CFFB631223LL:
        g_r4300.CIC_Chip = 1;
        break;
    case 0x000000D057C85244LL:
        g_r4300.CIC_Chip = 2;
        break;
    case 0x000000D6497E414BLL:
        g_r4300.CIC_Chip = 3;
        break;
    case 0x0000011A49F60E96LL:
        g_r4300.CIC_Chip = 5;
        break;
    case 0x000000D6D5BE5580LL:
        g_r4300.CIC_Chip = 6;
        break;
    default:
        g_r4300.CIC_Chip = 2;
    }

    switch (g_r4300.rom.header.Country_code & 0xFF)
    {
    case 0x44:
    case 0x46:
    case 0x49:
    case 0x50:
    case 0x53:
    case 0x55:
    case 0x58:
    case 0x59:
        switch (g_r4300.CIC_Chip)
        {
        case 2:
            g_r4300.reg[5] = 0xFFFFFFFFC0F1D859LL;
            g_r4300.reg[14] = 0x000000002DE108EALL;
            break;
        case 3:
            g_r4300.reg[5] = 0xFFFFFFFFD4646273LL;
            g_r4300.reg[14] = 0x000000001AF99984LL;
            break;
        case 5:
            g_r4300.SP_IMEM[1] = 0xBDA807FC;
            g_r4300.reg[5] = 0xFFFFFFFFDECAAAD1LL;
            g_r4300.reg[14] = 0x000000000CF85C13LL;
            g_r4300.reg[24] = 0x0000000000000002LL;
            break;
        case 6:
            g_r4300.reg[5] = 0xFFFFFFFFB04DC903LL;
            g_r4300.reg[14] = 0x000000001AF99984LL;
            g_r4300.reg[24] = 0x0000000000000002LL;
            break;
        }
        g_r4300.reg[23] = 0x0000000000000006LL;
        g_r4300.reg[31] = 0xFFFFFFFFA4001554LL;
        break;
    case 0x37:
    case 0x41:
    case 0x45:
    case 0x4A:
    default:
        switch (g_r4300.CIC_Chip)
        {
        case 2:
            g_r4300.reg[5] = 0xFFFFFFFFC95973D5LL;
            g_r4300.reg[14] = 0x000000002449A366LL;
            break;
        case 3:
            g_r4300.reg[5] = 0xFFFFFFFF95315A28LL;
            g_r4300.reg[14] = 0x000000005BACA1DFLL;
            break;
        case 5:
            g_r4300.SP_IMEM[1] = 0x8DA807FC;
            g_r4300.reg[5] = 0x000000005493FB9ALL;
            g_r4300.reg[14] = 0xFFFFFFFFC2C20384LL;
            break;
        case 6:
            g_r4300.reg[5] = 0xFFFFFFFFE067221FLL;
            g_r4300.reg[14] = 0x000000005CD2B70FLL;
            break;
        }
        g_r4300.reg[20] = 0x0000000000000001LL;
        g_r4300.reg[24] = 0x0000000000000003LL;
        g_r4300.reg[31] = 0xFFFFFFFFA4001550LL;
    }
    switch (g_r4300.CIC_Chip)
    {
    case 1:
        g_r4300.reg[22] = 0x000000000000003FLL;
        break;
    case 2:
        g_r4300.reg[1] = 0x0000000000000001LL;
        g_r4300.reg[2] = 0x000000000EBDA536LL;
        g_r4300.reg[3] = 0x000000000EBDA536LL;
        g_r4300.reg[4] = 0x000000000000A536LL;
        g_r4300.reg[12] = 0xFFFFFFFFED10D0B3LL;
        g_r4300.reg[13] = 0x000000001402A4CCLL;
        g_r4300.reg[15] = 0x000000003103E121LL;
        g_r4300.reg[22] = 0x000000000000003FLL;
        g_r4300.reg[25] = 0xFFFFFFFF9DEBB54FLL;
        break;
    case 3:
        g_r4300.reg[1] = 0x0000000000000001LL;
        g_r4300.reg[2] = 0x0000000049A5EE96LL;
        g_r4300.reg[3] = 0x0000000049A5EE96LL;
        g_r4300.reg[4] = 0x000000000000EE96LL;
        g_r4300.reg[12] = 0xFFFFFFFFCE9DFBF7LL;
        g_r4300.reg[13] = 0xFFFFFFFFCE9DFBF7LL;
        g_r4300.reg[15] = 0x0000000018B63D28LL;
        g_r4300.reg[22] = 0x0000000000000078LL;
        g_r4300.reg[25] = 0xFFFFFFFF825B21C9LL;
        break;
    case 5:
        g_r4300.SP_IMEM[0] = 0x3C0DBFC0;
        g_r4300.SP_IMEM[2] = 0x25AD07C0;
        g_r4300.SP_IMEM[3] = 0x31080080;
        g_r4300.SP_IMEM[4] = 0x5500FFFC;
        g_r4300.SP_IMEM[5] = 0x3C0DBFC0;
        g_r4300.SP_IMEM[6] = 0x8DA80024;
        g_r4300.SP_IMEM[7] = 0x3C0BB000;
        g_r4300.reg[2] = 0xFFFFFFFFF58B0FBFLL;
        g_r4300.reg[3] = 0xFFFFFFFFF58B0FBFLL;
        g_r4300.reg[4] = 0x0000000000000FBFLL;
        g_r4300.reg[12] = 0xFFFFFFFF9651F81ELL;
        g_r4300.reg[13] = 0x000000002D42AAC5LL;
        g_r4300.reg[15] = 0x0000000056584D60LL;
        g_r4300.reg[22] = 0x0000000000000091LL;
        g_r4300.reg[25] = 0xFFFFFFFFCDCE565FLL;
        break;
    case 6:
        g_r4300.reg[2] = 0xFFFFFFFFA95930A4LL;
        g_r4300.reg[3] = 0xFFFFFFFFA95930A4LL;
        g_r4300.reg[4] = 0x00000000000030A4LL;
        g_r4300.reg[12] = 0xFFFFFFFFBCB59510LL;
        g_r4300.reg[13] = 0xFFFFFFFFBCB59510LL;
        g_r4300.reg[15] = 0x000000007A3C07F4LL;
        g_r4300.reg[22] = 0x0000000000000085LL;
        g_r4300.reg[25] = 0x00000000465E3F72LL;
        break;
    }

    g_r4300.rounding_mode = MUP_ROUND_NEAREST;
    set_rounding();

    g_r4300.last_addr = 0xa4000040;
    // next_interrupt = 624999; //this is later overwritten with different value so what's the point...
    init_interrupt();
    g_r4300.interpcore = 0;

    switch (g_r4300.dynacore)
    {
#if !defined(MUPEN64RR_ENABLE_DYNAREC)
    case 1:
        g_core->log_info("dynarec is disabled, switching to cached interpreter");
#endif
    case 0:
        cached_interpreter();
        break;
#if defined(MUPEN64RR_ENABLE_DYNAREC)
    case 1: {
        // dynamic recompiler
        g_core->log_info("dynamic recompiler");
        init_blocks();
        dynarec_start();
    }
    break;
#endif
    case 2: {
        // pure interpreter
        g_r4300.dynacore = 0;
        g_r4300.interpcore = 1;
        pure_interpreter();
    }
    break;
    default:
        g_core->log_error("this should not happen (dynarec > 2).");
        abort();
    }

    g_r4300.debug_count += core_Count;
    // print_stop_debug();
    free_blocks();

    g_r4300.core_executing = false;
    g_core->callbacks.core_executing_changed(g_r4300.core_executing);
}

bool open_core_file_stream(const std::filesystem::path &path, FILE **file)
{
    g_core->log_info(std::format("[Core] Opening core stream from {}...", path.string()));

    if (!exists(path))
    {
        FILE *f = nullptr;
        if (IOUtils::path_fopen_s(f, path, "w"))
        {
            return false;
        }
        fflush(f);
        fclose(f);
    }
    *file = IOUtils::path_fopen_shared(path, "rb+");
    return *file != nullptr;
}

void clear_save_data()
{
    // TODO: this assumes the files open.
    if (!open_core_file_stream(get_eeprom_path(), &g_r4300.eeprom_file)) abort();
    if (!open_core_file_stream(get_sram_path(), &g_r4300.sram_file)) abort();
    if (!open_core_file_stream(get_flashram_path(), &g_r4300.fram_file)) abort();
    if (!open_core_file_stream(get_mempak_path(), &g_r4300.mpak_file)) abort();

    {
        memset(g_r4300.sram, 0, sizeof(g_r4300.sram));
        fseek(g_r4300.sram_file, 0, SEEK_SET);
        fwrite(g_r4300.sram, 1, 0x8000, g_r4300.sram_file);
    }
    {
        memset(g_r4300.eeprom, 0, sizeof(g_r4300.eeprom));
        fseek(g_r4300.eeprom_file, 0, SEEK_SET);
        fwrite(g_r4300.eeprom, 1, 0x800, g_r4300.eeprom_file);
    }
    {
        fseek(g_r4300.mpak_file, 0, SEEK_SET);
        for (auto buf : g_r4300.mempack)
        {
            memset(buf, 0, sizeof(g_r4300.mempack) / 4);
            fwrite(buf, 1, 0x800, g_r4300.mpak_file);
        }
    }

    fclose(g_r4300.eeprom_file);
    fclose(g_r4300.sram_file);
    fclose(g_r4300.fram_file);
    fclose(g_r4300.mpak_file);
}

void emu_thread(std::stop_token stop_token)
{
    while (true)
    {
        {
            std::unique_lock lock(g_r4300i.emu_thread_mutex);
            g_r4300i.emu_thread_cv.wait(lock, stop_token, [] { return g_r4300i.emu_thread_start_requested; });
            if (stop_token.stop_requested())
            {
                return;
            }
            g_r4300i.emu_thread_start_requested = false;
        }

        const auto start_time = std::chrono::high_resolution_clock::now();

        g_core->initiate_plugins();
        init_memory();
        g_core->callbacks.emu_starting();

        const uint32_t core_type = g_core->cfg->core_type;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        constexpr uint8_t default_core_type = 1;
#else
        constexpr uint8_t default_core_type = 0;
#endif
        g_r4300.dynacore = core_type <= 2 ? static_cast<uint8_t>(core_type) : default_core_type;

        g_core->callbacks.emu_launched_changed(true);
        g_core->callbacks.emu_starting_changed(false);
        g_core->callbacks.reset();

        g_core->log_info(std::format("[Core] Emu thread entry took {}ms",
            static_cast<int32_t>((std::chrono::high_resolution_clock::now() - start_time).count() / 1'000'000)));
        core_start();

        st_on_core_stop();
        g_core->callbacks.emu_stopped();

        g_r4300.emu_paused = true;
        g_r4300.emu_launched = false;

        if (!g_r4300i.emu_resetting)
        {
            g_core->callbacks.emu_launched_changed(false);
        }
        {
            std::lock_guard lock(g_r4300i.emu_thread_mutex);
            g_r4300i.emu_session_stopped = true;
        }
        g_r4300i.emu_thread_stopped_cv.notify_all();
    }
}

CoreResult vr_close_rom_impl(bool stop_vcr)
{
    if (!g_r4300.emu_launched)
    {
        return CoreResult::VR_NotRunning;
    }

    if (stop_vcr)
    {
        g_ctx.vcr_stop_all();
    }

    g_core->callbacks.emu_stopping();

    g_core->log_info("[Core] Stopping emulation thread...");

    g_r4300.stop = 1;

    {
        std::unique_lock lock(g_r4300i.emu_thread_mutex);
        g_r4300i.emu_thread_stopped_cv.wait(lock, [] { return g_r4300i.emu_session_stopped; });
    }

    fflush(g_r4300.eeprom_file);
    fflush(g_r4300.sram_file);
    fflush(g_r4300.fram_file);
    fflush(g_r4300.mpak_file);
    fclose(g_r4300.eeprom_file);
    fclose(g_r4300.sram_file);
    fclose(g_r4300.fram_file);
    fclose(g_r4300.mpak_file);

    return CoreResult::Res_Ok;
}

CoreResult vr_start_rom_impl(std::filesystem::path path)
{
    auto start_time = std::chrono::high_resolution_clock::now();

    // If we get a movie instead of a rom, we try to search the available rom lists to find one matching the movie
    if (path.extension().compare(".m64") == 0)
    {
        CoreVCRMovieHeader movie_header{};
        const auto result = g_ctx.vcr_parse_header(path, &movie_header);
        if (result != CoreResult::Res_Ok)
        {
            return result;
        }

        const auto matching_rom = g_core->find_available_rom([&](auto header) {
            MiscHelpers::strtrim((char *)header.nom, sizeof(header.nom));
            return movie_header.rom_crc1 == header.CRC1 &&
                   !StrUtils::c_nicmp((const char *)header.nom, movie_header.rom_name, 20);
        });

        if (matching_rom.empty())
        {
            return CoreResult::VR_NoMatchingRom;
        }

        path = matching_rom;
    }

    // We can't overwrite core. Emu needs to stop first, but that might fail...
    if (g_r4300.emu_launched)
    {
        auto result = vr_close_rom_impl(true);
        if (result != CoreResult::Res_Ok)
        {
            g_core->log_info("[Core] Failed to close rom before starting rom.");
            return result;
        }
    }

    g_core->callbacks.emu_starting_changed(true);
    g_r4300i.rom_path = path;

    if (!g_core->load_plugins())
    {
        g_core->callbacks.emu_starting_changed(false);
        return CoreResult::VR_PluginError;
    }

    if (!rom_load(path.string().c_str()))
    {
        g_core->callbacks.emu_starting_changed(false);
        return CoreResult::VR_RomInvalid;
    }

    // Open all the save file streams
    if (!open_core_file_stream(get_eeprom_path(), &g_r4300.eeprom_file) ||
        !open_core_file_stream(get_sram_path(), &g_r4300.sram_file) ||
        !open_core_file_stream(get_flashram_path(), &g_r4300.fram_file) ||
        !open_core_file_stream(get_mempak_path(), &g_r4300.mpak_file))
    {
        g_core->callbacks.emu_starting_changed(false);
        return CoreResult::VR_FileOpenFailed;
    }

    g_ctx.vr_on_speed_modifier_changed();

    g_core->log_info(std::format("[Core] vr_start_rom entry took {}ms",
        static_cast<int32_t>((std::chrono::high_resolution_clock::now() - start_time).count() / 1'000'000)));

    g_r4300.emu_paused = false;
    g_r4300.emu_launched = true;
    {
        std::lock_guard lock(g_r4300i.emu_thread_mutex);
        g_r4300i.emu_session_stopped = false;
    }
    if (!g_r4300i.emu_thread_handle.joinable())
    {
        g_r4300i.emu_thread_handle = std::jthread(emu_thread);
    }
    {
        std::lock_guard lock(g_r4300i.emu_thread_mutex);
        g_r4300i.emu_thread_start_requested = true;
    }
    g_r4300i.emu_thread_cv.notify_one();

    // We need to wait until the core is actually done and running before we can continue, because we release the lock
    // If we return too early (before core is ready to also be killed), then another start or close might come in during
    // the core initialization (catastrophe)
    while (!g_r4300.core_executing);

    return CoreResult::Res_Ok;
}

CoreResult vr_start_rom(std::filesystem::path path)
{
    std::lock_guard lock(g_r4300.emu_mutex);
    return vr_start_rom_impl(path);
}

CoreResult vr_close_rom(bool stop_vcr)
{
    std::lock_guard lock(g_r4300.emu_mutex);
    return vr_close_rom_impl(stop_vcr);
}

CoreResult vr_reset_rom_impl(bool reset_save_data, bool stop_vcr, bool skip_reset_recording_check)
{
    if (!g_r4300.emu_launched) return CoreResult::VR_NotRunning;

    // Special case:
    // If we're recording a movie and have reset recording enabled, we don't reset immediately, but let the VCR
    // handle the reset instead. This is to ensure that the movie file is properly closed and saved.
    const auto task = g_ctx.vcr_get_task();
    if (g_core->cfg->is_reset_recording_enabled && !skip_reset_recording_check && task == CoreVCRTask::Recording)
    {
        vcr_request_reset();
        return CoreResult::Res_Ok;
    }

    // why is it so damned difficult to reset the game?
    // right now it's hacked to exit to the GUI then re-load the ROM,
    // but it should be possible to reset the game while it's still running
    // simply by clearing out some memory and maybe notifying the plugins...
    g_r4300.frame_advance_outstanding = 0;
    g_r4300i.emu_resetting = true;
    vr_update_effective_speed_mode();

    CoreResult result = g_ctx.vr_close_rom(stop_vcr);
    if (result != CoreResult::Res_Ok)
    {
        g_r4300i.emu_resetting = false;
        g_core->callbacks.reset_completed();
        return result;
    }

    if (reset_save_data)
    {
        clear_save_data();
    }

    result = g_ctx.vr_start_rom(g_r4300i.rom_path);
    if (result != CoreResult::Res_Ok)
    {
        g_r4300i.emu_resetting = false;
        g_core->callbacks.reset_completed();
        return result;
    }

    g_r4300i.emu_resetting = false;
    g_core->callbacks.reset_completed();
    return CoreResult::Res_Ok;
}

CoreResult vr_reset_rom(bool reset_save_data, bool stop_vcr)
{
    std::lock_guard lock(g_r4300.emu_mutex);
    return vr_reset_rom_impl(reset_save_data, stop_vcr);
}

CoreSpeedMode vr_get_speed_mode()
{
    return g_r4300.desired_speed_mode;
}

CoreSpeedMode vr_get_effective_speed_mode()
{
    return g_r4300.effective_speed_mode;
}

void vr_set_speed_mode(CoreSpeedMode mode)
{
    g_r4300.desired_speed_mode = mode;
    vr_update_effective_speed_mode();
}

bool vr_get_gs_button()
{
    return g_r4300i.gs_button;
}

void vr_set_gs_button(bool value)
{
    g_r4300i.gs_button = value;
}
