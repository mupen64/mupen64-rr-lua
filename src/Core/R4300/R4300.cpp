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

namespace Core::R4300
{
#ifdef _BIG_ENDIAN
#error "Big Endian builds aren't supported"
#endif

R4300State::R4300State()
    : rounding_mode(MUP_ROUND_NEAREST), trunc_mode(MUP_ROUND_TRUNC), round_mode(MUP_ROUND_NEAREST),
      ceil_mode(MUP_ROUND_CEIL), floor_mode(MUP_ROUND_FLOOR)
{
}

R4300State g_state;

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

static inline void check_memory()
{
    // The code might have been compiled for the other one of the cached and uncached addresses.
    constexpr uint32_t alias_bit = 0x20000000;
    for (const uint32_t address : {g_state.address, g_state.address ^ alias_bit})
    {
        const auto page = address >> 12;
        if (g_state.invalid_code[page] || g_state.blocks[page]->block[(address & 0xFFF) / 4].ops == NOTCOMPILED)
            continue;

        g_state.invalid_code[page] = 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        Dynarec::invalidate_rdram_page(address);
#endif
    }
}

bool is_ceqs_effectively_accurate()
{
    if (g_params->cfg->core_type != 1) return true;
    return g_params->cfg->c_eq_s_nan_accurate;
}

static std::filesystem::path get_save_path(const std::string_view extension)
{
    auto filename = IOUtils::rom_name_to_path_component((const char *)g_state.rom.header.nom);
    filename += std::format(" {}{}", g_ctx.vr_country_code_to_country_name(g_state.rom.header.Country_code), extension);

    return g_params->get_saves_directory() / filename;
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

void resume_emu_impl(bool force)
{
    if (!force && !VCR::allows_core_unpause())
    {
        return;
    }

    if (g_state.emu_launched)
    {
        g_state.emu_paused = 0;
    }

    g_params->callbacks.emu_paused_changed(g_state.emu_paused);
}

void wait_increment()
{
    ++g_state.wait_counter;
}

void wait_decrement()
{
    --g_state.wait_counter;
}

void resume_emu()
{
    resume_emu_impl(false);
}

void pause_emu()
{
    if (!VCR::allows_core_pause())
    {
        return;
    }

    if (g_state.emu_launched)
    {
        g_state.emu_paused = 1;
    }

    g_params->callbacks.emu_paused_changed(g_state.emu_paused);
}

void frame_advance(size_t count)
{
    if (!VCR::allows_core_unpause())
    {
        return;
    }

    g_state.frame_advance_outstanding = count;
    update_effective_speed_mode();
    resume_emu();
}

bool get_paused()
{
    return g_state.emu_paused;
}

size_t get_frame_advance()
{
    return g_state.frame_advance_outstanding;
}

void critical_stop(std::string_view message)
{
    const auto formatted =
        std::format("A critical emulation error has occured: {}.\n\nEmulation will now stop.", message);
    g_params->show_dialog(formatted.c_str(), "Critical Error", CoreMessageTone::Error);
    g_params->submit_task([] { (void)g_ctx.vr_close_rom(true); });
}

void update_effective_speed_mode()
{
    const auto max_ff =
        g_params->cfg->allow_ultra_fast_forward ? CoreSpeedMode::UltraFastForward : CoreSpeedMode::FastForward;

    if (g_state.frame_advance_outstanding > 1)
    {
        g_state.effective_speed_mode = max_ff;
        return;
    }

    {
        std::unique_lock lock(VCR::g_mutex);
        if (VCR::g_state.seek_to_frame.has_value())
        {
            g_state.effective_speed_mode = max_ff;
            return;
        }
    }

    if (g_state.desired_speed_mode != CoreSpeedMode::Normal)
    {
        auto desired = g_state.desired_speed_mode.load();
        if (desired == CoreSpeedMode::UltraFastForward && !g_params->cfg->allow_ultra_fast_forward)
            desired = CoreSpeedMode::FastForward;

        g_state.effective_speed_mode.store(desired);
        return;
    }

    g_state.effective_speed_mode = CoreSpeedMode::Normal;
}

bool get_core_executing()
{
    return g_state.core_executing;
}

bool get_launched()
{
    return g_state.emu_launched;
}

std::filesystem::path get_rom_path()
{
    return g_r4300i.rom_path;
}

void NI()
{
    g_params->log_error(std::format("NI() @ {:#06x}\n", (int32_t)g_state.PC->addr));
    g_params->log_error("opcode not implemented : ");
    if (g_state.PC->addr >= 0xa4000000 && g_state.PC->addr < 0xa4001000)
        g_params->log_info(std::format("{:#06x}:{:#06x}", (int32_t)g_state.PC->addr,
            (int32_t)g_state.SP_DMEM[(g_state.PC->addr - 0xa4000000) / 4]));
    else
        g_params->log_info(std::format(
            "{:#06x}:{:#06x}", (int32_t)g_state.PC->addr, (int32_t)g_state.rdram[(g_state.PC->addr - 0x80000000) / 4]));
    critical_stop("Executed NI. See logs for more info");
}

void RESERVED()
{
    raise_reserved_instruction();
}

void FIN_BLOCK()
{
    if (!g_state.delay_slot)
    {
        jump_to((g_state.PC - 1)->addr + 4);
        g_state.PC->ops();
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_state.dynacore) Dynarec::jump();
#endif
    }
    else
    {
        precomp_block *blk = g_state.actual;
        precomp_instr *inst = g_state.PC;
        const auto dynarec_interp = g_state.dynarec_interp;
        jump_to((g_state.PC - 1)->addr + 4);

        if (!g_state.skip_jump)
        {
            // jump_to clears this, but exceptions in the delay slot still have to know that the branch is interpreted.
            g_state.dynarec_interp = dynarec_interp;
            g_state.PC->ops();
            g_state.actual = blk;
            g_state.PC = inst + 1;
        }
        else
            g_state.PC->ops();

#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_state.dynacore) Dynarec::jump();
#endif
    }
}

void J()
{
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump)
        g_state.PC = g_state.actual->block +
                     (((((g_state.PC - 2)->f.j.inst_index << 2) | ((g_state.PC - 1)->addr & 0xF0000000)) -
                          g_state.actual->start) >>
                         2);
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void J_OUT()
{
    g_state.jump_target = (g_state.PC->addr & 0xF0000000) | (g_state.PC->f.j.inst_index << 2);
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump) jump_to(g_state.jump_target);
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void J_IDLE()
{
    int32_t skip;
    update_count();
    skip = g_state.next_interrupt - Count();
    if (skip > 3)
        Count() += (skip & 0xFFFFFFFC);
    else
        J();
}

void JAL()
{
    // The delay slot already sees the new link register.
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump)
        g_state.PC = g_state.actual->block +
                     (((((g_state.PC - 2)->f.j.inst_index << 2) | ((g_state.PC - 1)->addr & 0xF0000000)) -
                          g_state.actual->start) >>
                         2);
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void JAL_OUT()
{
    // The delay slot already sees the new link register.
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    g_state.jump_target = (g_state.PC->addr & 0xF0000000) | (g_state.PC->f.j.inst_index << 2);
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump) jump_to(g_state.jump_target);
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void JAL_IDLE()
{
    int32_t skip;
    update_count();
    skip = g_state.next_interrupt - Count();
    if (skip > 3)
        Count() += (skip & 0xFFFFFFFC);
    else
        JAL();
}

void BEQ()
{
    g_state.local_rs = irs();
    g_state.local_rt = irt();
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (g_state.local_rs == g_state.local_rt && !g_state.skip_jump && !g_state.beq_ignore_jmp)
        g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BEQ_OUT()
{
    g_state.local_rs = irs();
    g_state.local_rt = irt();
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && g_state.local_rs == g_state.local_rt)
        jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BEQ_IDLE()
{
    int32_t skip;
    if (irs() == irt())
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BEQ();
    }
    else
        BEQ();
}

void BNE()
{
    g_state.local_rs = irs();
    g_state.local_rt = irt();
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (g_state.local_rs != g_state.local_rt && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BNE_OUT()
{
    g_state.local_rs = irs();
    g_state.local_rt = irt();
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && g_state.local_rs != g_state.local_rt)
        jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BNE_IDLE()
{
    int32_t skip;
    if (irs() != irt())
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BNE();
    }
    else
        BNE();
}

void BLEZ()
{
    g_state.local_rs = irs();
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (g_state.local_rs <= 0 && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BLEZ_OUT()
{
    g_state.local_rs = irs();
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && g_state.local_rs <= 0) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BLEZ_IDLE()
{
    int32_t skip;
    if (irs() <= irt())
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BLEZ();
    }
    else
        BLEZ();
}

void BGTZ()
{
    g_state.local_rs = irs();
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (g_state.local_rs > 0 && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BGTZ_OUT()
{
    g_state.local_rs = irs();
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && g_state.local_rs > 0) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BGTZ_IDLE()
{
    int32_t skip;
    if (irs() > irt())
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BGTZ();
    }
    else
        BGTZ();
}

void ADDI()
{
    int64_t result;
    if (add_overflows(irs32(), static_cast<int32_t>(iimmediate()), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (g_state.PC->f.i.rt != g_state.reg) irt() = result;
    g_state.PC++;
}

void ADDIU()
{
    irt32() = irs32() + iimmediate();
    sign_extended(irt());
    g_state.PC++;
}

void SLTI()
{
    if (irs() < iimmediate())
        irt() = 1;
    else
        irt() = 0;
    g_state.PC++;
}

void SLTIU()
{
    if ((uint64_t)irs() < (uint64_t)((int64_t)iimmediate()))
        irt() = 1;
    else
        irt() = 0;
    g_state.PC++;
}

void ANDI()
{
    irt() = irs() & (uint16_t)iimmediate();
    g_state.PC++;
}

void ORI()
{
    irt() = irs() | (uint16_t)iimmediate();
    g_state.PC++;
}

void XORI()
{
    irt() = irs() ^ (uint16_t)iimmediate();
    g_state.PC++;
}

void LUI()
{
    irt32() = iimmediate() << 16;
    sign_extended(irt());
    g_state.PC++;
}

void BEQL()
{
    if (irs() == irt())
    {
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    }
    else
    {
        g_state.PC += 2;
        update_count();
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BEQL_OUT()
{
    if (irs() == irt())
    {
        g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    }
    else
    {
        g_state.PC += 2;
        update_count();
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BEQL_IDLE()
{
    int32_t skip;
    if (irs() == irt())
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BEQL();
    }
    else
        BEQL();
}

void BNEL()
{
    if (irs() != irt())
    {
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    }
    else
    {
        g_state.PC += 2;
        update_count();
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BNEL_OUT()
{
    if (irs() != irt())
    {
        g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    }
    else
    {
        g_state.PC += 2;
        update_count();
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BNEL_IDLE()
{
    int32_t skip;
    if (irs() != irt())
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BNEL();
    }
    else
        BNEL();
}

void BLEZL()
{
    if (irs() <= 0)
    {
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    }
    else
    {
        g_state.PC += 2;
        update_count();
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BLEZL_OUT()
{
    if (irs() <= 0)
    {
        g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    }
    else
    {
        g_state.PC += 2;
        update_count();
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BLEZL_IDLE()
{
    int32_t skip;
    if (irs() <= irt())
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BLEZL();
    }
    else
        BLEZL();
}

void BGTZL()
{
    if (irs() > 0)
    {
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    }
    else
    {
        g_state.PC += 2;
        update_count();
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BGTZL_OUT()
{
    if (irs() > 0)
    {
        g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    }
    else
    {
        g_state.PC += 2;
        update_count();
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BGTZL_IDLE()
{
    int32_t skip;
    if (irs() > irt())
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BGTZL();
    }
    else
        BGTZL();
}

void DADDI()
{
    int64_t result;
    if (add_overflows(irs(), static_cast<int64_t>(iimmediate()), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (g_state.PC->f.i.rt != g_state.reg) irt() = result;
    g_state.PC++;
}

void DADDIU()
{
    irt() = irs() + iimmediate();
    g_state.PC++;
}

static uint64_t *load_target(int64_t *rt, uint64_t &sink)
{
    return rt == g_state.reg ? &sink : reinterpret_cast<uint64_t *>(rt);
}

void LDL()
{
    uint64_t word = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_state.reg;
    switch ((lsaddr()) & 7)
    {
    case 0:
        g_state.address = lsaddr();
        g_state.rdword = load_target(rt, word);
        Memory::read_dword_in_memory();
        break;
    case 1:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFF) | (word << 8);
        break;
    case 2:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFF) | (word << 16);
        break;
    case 3:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFF) | (word << 24);
        break;
    case 4:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFF) | (word << 32);
        break;
    case 5:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFFLL) | (word << 40);
        break;
    case 6:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFFFFLL) | (word << 48);
        break;
    case 7:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFFFFFFLL) | (word << 56);
        break;
    }
}

void LDR()
{
    uint64_t word = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_state.reg;
    switch ((lsaddr()) & 7)
    {
    case 0:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFFFFFF00LL) | (word >> 56);
        break;
    case 1:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFFFF0000LL) | (word >> 48);
        break;
    case 2:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFF000000LL) | (word >> 40);
        break;
    case 3:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFF00000000LL) | (word >> 32);
        break;
    case 4:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFF0000000000LL) | (word >> 24);
        break;
    case 5:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFF000000000000LL) | (word >> 16);
        break;
    case 6:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFF00000000000000LL) | (word >> 8);
        break;
    case 7:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = load_target(rt, word);
        Memory::read_dword_in_memory();
        break;
    }
}

void LB()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    g_state.address = lsaddr();
    g_state.rdword = load_target(rt, sink);
    Memory::read_byte_in_memory();
    if (g_state.address && rt != g_state.reg) sign_extendedb(lsrt());
}

void LH()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t addr = lsaddr();
    if (addr & 1u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = load_target(rt, sink);
    Memory::read_hword_in_memory();
    if (g_state.address && rt != g_state.reg) sign_extendedh(lsrt());
}

void LWL()
{
    uint64_t word = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_state.reg;
    switch ((lsaddr()) & 3)
    {
    case 0:
        g_state.address = lsaddr();
        g_state.rdword = load_target(rt, word);
        Memory::read_word_in_memory();
        break;
    case 1:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFF) | (word << 8);
        break;
    case 2:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFF) | (word << 16);
        break;
    case 3:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFF) | (word << 24);
        break;
    }
    if (g_state.address && write_rt) sign_extended(lsrt());
}

void LW()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t addr = lsaddr();
    if (addr & 3u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = load_target(rt, sink);
    Memory::read_word_in_memory();
    if (g_state.address && rt != g_state.reg) sign_extended(lsrt());
}

void LBU()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    g_state.address = lsaddr();
    g_state.rdword = load_target(rt, sink);
    Memory::read_byte_in_memory();
}

void LHU()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t addr = lsaddr();
    if (addr & 1u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = load_target(rt, sink);
    Memory::read_hword_in_memory();
}

void LWR()
{
    uint64_t word = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const bool write_rt = rt != g_state.reg;
    switch ((lsaddr()) & 3)
    {
    case 0:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFFFFFF00LL) | ((word >> 24) & 0xFF);
        break;
    case 1:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFFFF0000LL) | ((word >> 16) & 0xFFFF);
        break;
    case 2:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (g_state.address && write_rt) lsrt() = (lsrt() & 0xFFFFFFFFFF000000LL) | ((word >> 8) & 0XFFFFFF);
        break;
    case 3:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = load_target(rt, word);
        Memory::read_word_in_memory();
        if (g_state.address && write_rt) sign_extended(lsrt());
    }
}

void LWU()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t addr = lsaddr();
    if (addr & 3u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = load_target(rt, sink);
    Memory::read_word_in_memory();
}

void SB()
{
    g_state.PC++;
    g_state.address = lsaddr();
    g_state.byte = (unsigned char)(lsrt() & 0xFF);
    g_state.word = (uint32_t)lsrt();
    Memory::write_byte_in_memory();
    check_memory();
}

void SH()
{
    g_state.PC++;
    const uint32_t addr = lsaddr();
    if (addr & 1u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address = addr;
    g_state.hword = (uint16_t)(lsrt() & 0xFFFF);
    g_state.word = (uint32_t)lsrt();
    Memory::write_hword_in_memory();
    check_memory();
}

void SWL()
{
    uint64_t old_word = 0;
    g_state.PC++;
    if (!TLB::check_store(lsaddr())) return;
    switch ((lsaddr()) & 3)
    {
    case 0:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.word = (uint32_t)lsrt();
        Memory::write_word_in_memory();
        check_memory();
        break;
    case 1:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        if (g_state.address)
        {
            g_state.word = ((uint32_t)lsrt() >> 8) | (old_word & 0xFF000000);
            Memory::write_word_in_memory();
            check_memory();
        }
        break;
    case 2:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        if (g_state.address)
        {
            g_state.word = ((uint32_t)lsrt() >> 16) | (old_word & 0xFFFF0000);
            Memory::write_word_in_memory();
            check_memory();
        }
        break;
    case 3:
        g_state.address = lsaddr();
        g_state.byte = (unsigned char)(lsrt() >> 24);
        g_state.word = g_state.byte;
        Memory::write_byte_in_memory();
        check_memory();
        break;
    }
}

void SW()
{
    g_state.PC++;
    const uint32_t addr = lsaddr();
    if (addr & 3u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address = addr;
    g_state.word = (uint32_t)(lsrt() & 0xFFFFFFFF);
    Memory::write_word_in_memory();
    check_memory();
}

void SDL()
{
    uint64_t old_word = 0;
    g_state.PC++;
    if (!TLB::check_store(lsaddr())) return;
    switch ((lsaddr()) & 7)
    {
    case 0:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.dword = lsrt();
        Memory::write_dword_in_memory();
        check_memory();
        break;
    case 1:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = ((uint64_t)lsrt() >> 8) | (old_word & 0xFF00000000000000LL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 2:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = ((uint64_t)lsrt() >> 16) | (old_word & 0xFFFF000000000000LL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 3:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = ((uint64_t)lsrt() >> 24) | (old_word & 0xFFFFFF0000000000LL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 4:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = ((uint64_t)lsrt() >> 32) | (old_word & 0xFFFFFFFF00000000LL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 5:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = ((uint64_t)lsrt() >> 40) | (old_word & 0xFFFFFFFFFF000000LL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 6:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = ((uint64_t)lsrt() >> 48) | (old_word & 0xFFFFFFFFFFFF0000LL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 7:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = ((uint64_t)lsrt() >> 56) | (old_word & 0xFFFFFFFFFFFFFF00LL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    }
}

void SDR()
{
    uint64_t old_word = 0;
    g_state.PC++;
    if (!TLB::check_store(lsaddr())) return;
    switch ((lsaddr()) & 7)
    {
    case 0:
        g_state.address = lsaddr();
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = (lsrt() << 56) | (old_word & 0x00FFFFFFFFFFFFFFLL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 1:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = (lsrt() << 48) | (old_word & 0x0000FFFFFFFFFFFFLL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 2:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = (lsrt() << 40) | (old_word & 0x000000FFFFFFFFFFLL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 3:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = (lsrt() << 32) | (old_word & 0x00000000FFFFFFFFLL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 4:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = (lsrt() << 24) | (old_word & 0x0000000000FFFFFFLL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 5:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = (lsrt() << 16) | (old_word & 0x000000000000FFFFLL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 6:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        if (g_state.address)
        {
            g_state.dword = (lsrt() << 8) | (old_word & 0x00000000000000FFLL);
            Memory::write_dword_in_memory();
            check_memory();
        }
        break;
    case 7:
        g_state.address = (lsaddr()) & 0xFFFFFFF8;
        g_state.dword = lsrt();
        Memory::write_dword_in_memory();
        check_memory();
        break;
    }
}

void SWR()
{
    uint64_t old_word = 0;
    g_state.PC++;
    if (!TLB::check_store(lsaddr())) return;
    switch ((lsaddr()) & 3)
    {
    case 0:
        g_state.address = lsaddr();
        g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        if (g_state.address)
        {
            g_state.word = ((uint32_t)lsrt() << 24) | (old_word & 0x00FFFFFF);
            Memory::write_word_in_memory();
            check_memory();
        }
        break;
    case 1:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        if (g_state.address)
        {
            g_state.word = ((uint32_t)lsrt() << 16) | (old_word & 0x0000FFFF);
            Memory::write_word_in_memory();
            check_memory();
        }
        break;
    case 2:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        if (g_state.address)
        {
            g_state.word = ((uint32_t)lsrt() << 8) | (old_word & 0x000000FF);
            Memory::write_word_in_memory();
            check_memory();
        }
        break;
    case 3:
        g_state.address = (lsaddr()) & 0xFFFFFFFC;
        g_state.word = (uint32_t)lsrt();
        Memory::write_word_in_memory();
        check_memory();
        break;
    }
}

void CACHE()
{
    g_state.PC++;
}

void LL()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t addr = lsaddr();
    if (addr & 3u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = load_target(rt, sink);
    Memory::read_word_in_memory();
    if (g_state.address)
    {
        const uint32_t paddr = ((addr < 0x80000000u || addr >= 0xC0000000u) ? g_state.address : addr) & 0x1FFFFFFFu;
        LLAddr() = paddr >> 4;
        if (rt != g_state.reg) sign_extended(lsrt());
        g_state.llbit = 1;
    }
}

void LLD()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t addr = lsaddr();
    if (addr & 7u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = load_target(rt, sink);
    Memory::read_dword_in_memory();
    if (g_state.address)
    {
        const uint32_t paddr = ((addr < 0x80000000u || addr >= 0xC0000000u) ? g_state.address : addr) & 0x1FFFFFFFu;
        LLAddr() = paddr >> 4;
        g_state.llbit = 1;
    }
}

void LWC1()
{
    uint64_t temp;
    if (check_cop1_unusable()) return;
    g_state.PC++;
    const uint32_t addr = lslfaddr();
    if (addr & 3u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = &temp;
    Memory::read_word_in_memory();
    if (g_state.address) *((int32_t *)g_state.reg_cop1_simple[lslfft()]) = *g_state.rdword;
}

void LDC1()
{
    if (check_cop1_unusable()) return;
    g_state.PC++;
    const uint32_t addr = lslfaddr();
    if (addr & 7u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = (uint64_t *)g_state.reg_cop1_double[lslfft()];
    Memory::read_dword_in_memory();
}

void LD()
{
    uint64_t sink = 0;
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    const uint32_t addr = lsaddr();
    if (addr & 7u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address = addr;
    g_state.rdword = load_target(rt, sink);
    Memory::read_dword_in_memory();
}

void SC()
{
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    if (g_state.llbit)
    {
        const uint32_t addr = lsaddr();
        if (addr & 3u)
        {
            g_state.PC--;
            Exception::address_error_exception(addr, 1);
            return;
        }
        g_state.address = addr;
        g_state.word = (uint32_t)(lsrt() & 0xFFFFFFFF);
        Memory::write_word_in_memory();
        check_memory();
        if (g_state.address)
        {
            g_state.llbit = 0;
            if (rt != g_state.reg) lsrt() = 1;
        }
    }
    else
    {
        if (rt != g_state.reg) lsrt() = 0;
    }
}

void SCD()
{
    g_state.PC++;
    auto *const rt = (g_state.PC - 1)->f.i.rt;
    if (g_state.llbit)
    {
        const uint32_t addr = lsaddr();
        if (addr & 7u)
        {
            g_state.PC--;
            Exception::address_error_exception(addr, 1);
            return;
        }
        g_state.address = addr;
        g_state.dword = lsrt();
        Memory::write_dword_in_memory();
        check_memory();
        if (g_state.address)
        {
            g_state.llbit = 0;
            if (rt != g_state.reg) lsrt() = 1;
        }
    }
    else
    {
        if (rt != g_state.reg) lsrt() = 0;
    }
}

void SWC1()
{
    if (check_cop1_unusable()) return;
    g_state.PC++;
    const uint32_t addr = lslfaddr();
    if (addr & 3u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address = addr;
    g_state.word = *((int32_t *)g_state.reg_cop1_simple[lslfft()]);
    Memory::write_word_in_memory();
    check_memory();
}

void SDC1()
{
    if (check_cop1_unusable()) return;
    g_state.PC++;
    const uint32_t addr = lslfaddr();
    if (addr & 7u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address = addr;
    g_state.dword = *((uint64_t *)g_state.reg_cop1_double[lslfft()]);
    Memory::write_dword_in_memory();
    check_memory();
}

void SD()
{
    g_state.PC++;
    const uint32_t addr = lsaddr();
    if (addr & 7u)
    {
        g_state.PC--;
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address = addr;
    g_state.dword = lsrt();
    Memory::write_dword_in_memory();
    check_memory();
}

void NOTCOMPILED()
{
    if ((g_state.PC->addr >> 16) == 0xa400)
        prepare_block((int32_t *)g_state.SP_DMEM, g_state.blocks[0xa4000000 >> 12], g_state.PC->addr);
    else
    {
        uint32_t paddr = 0;
        if (g_state.PC->addr >= 0x80000000 && g_state.PC->addr < 0xc0000000)
            paddr = g_state.PC->addr;
        else
            paddr = TLB::virtual_to_physical_address(g_state.PC->addr, 2);
        if (paddr)
        {
            if ((paddr & 0x1FFFFFFF) >= 0x10000000)
            {
                prepare_block(
                    (int32_t *)g_state.rom.data +
                        ((((paddr - (g_state.PC->addr - g_state.blocks[g_state.PC->addr >> 12]->start)) & 0x1FFFFFFF) -
                             0x10000000) >>
                            2),
                    g_state.blocks[g_state.PC->addr >> 12], g_state.PC->addr);
            }
            else
                prepare_block(
                    (int32_t *)(g_state.rdram +
                                (((paddr - (g_state.PC->addr - g_state.blocks[g_state.PC->addr >> 12]->start)) &
                                     0x1FFFFFFF) >>
                                    2)),
                    g_state.blocks[g_state.PC->addr >> 12], g_state.PC->addr);
        }
        else
            g_params->log_info("not compiled exception");
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    // The first run of the instruction is interpreted, which matters if it's a branch and its delay slot raises an
    // exception.
    if (g_state.dynacore) g_state.dynarec_interp = 1;
#endif
    g_state.PC->ops();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore)
    {
        g_state.dynarec_interp = 0;
        Dynarec::jump();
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
        if (g_state.invalid_code[addr >> 12]) g_state.invalid_code[(addr + 0x20000000) >> 12] = 1;
        if (g_state.invalid_code[(addr + 0x20000000) >> 12]) g_state.invalid_code[addr >> 12] = 1;
        return addr;
    }
    else if (addr >= 0xa0000000 && addr < 0xc0000000)
    {
        if (g_state.invalid_code[addr >> 12]) g_state.invalid_code[(addr - 0x20000000) >> 12] = 1;
        if (g_state.invalid_code[(addr - 0x20000000) >> 12]) g_state.invalid_code[addr >> 12] = 1;
        return addr;
    }
    else
    {
        uint32_t paddr = TLB::virtual_to_physical_address(addr, 2);
        if (paddr)
        {
            uint32_t beg_paddr = paddr - (addr - (addr & ~0xFFF));
            update_invalid_addr(paddr);
            if (g_state.invalid_code[(beg_paddr + 0x000) >> 12]) g_state.invalid_code[addr >> 12] = 1;
            if (g_state.invalid_code[(beg_paddr + 0xFFC) >> 12]) g_state.invalid_code[addr >> 12] = 1;
            if (g_state.invalid_code[addr >> 12]) g_state.invalid_code[(beg_paddr + 0x000) >> 12] = 1;
            if (g_state.invalid_code[addr >> 12]) g_state.invalid_code[(beg_paddr + 0xFFC) >> 12] = 1;
        }
        return paddr;
    }
}

void jump_to_func()
{
    const auto &addr = g_state.jump_to_address;
    // #ifdef _DEBUG
    //	g_core->log_info("dyna jump: {:#08x}", addr);
    // #endif
    uint32_t paddr;
    if (g_state.skip_jump) return;
    paddr = update_invalid_addr(addr);
    if (!paddr) return;
    g_state.actual = g_state.blocks[addr >> 12];
    if (g_state.invalid_code[addr >> 12])
    {
        if (!g_state.blocks[addr >> 12])
        {
            g_state.blocks[addr >> 12] = (precomp_block *)malloc(sizeof(precomp_block));
            g_state.actual = g_state.blocks[addr >> 12];
            g_state.blocks[addr >> 12]->code = NULL;
            g_state.blocks[addr >> 12]->block = NULL;
            g_state.blocks[addr >> 12]->jumps_table = NULL;
        }
        g_state.blocks[addr >> 12]->start = addr & ~0xFFF;
        g_state.blocks[addr >> 12]->end = (addr & ~0xFFF) + 0x1000;
        init_block(*g_state.actual);
    }
    g_state.PC = g_state.actual->block + ((addr - g_state.actual->start) >> 2);

#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore)
    {
        g_state.dynarec_interp = 0;
        Dynarec::jump();
    }
#endif
}

void raise_cop_unusable(uint32_t cop)
{
    Cause() = (Cause() & 0x8000FF00u) | (11u << 2) | (cop << 28);
    Exception::exception_general();
}

void raise_cop1_unusable()
{
    raise_cop_unusable(1);
}

void raise_cop1_unimplemented()
{
    g_state.FCR31 = (g_state.FCR31 & ~(0x3Fu << 12)) | (1u << 17); // Cause.E = 1
    Cause() = (Cause() & 0x8000FF00u) | (15u << 2);                // ExcCode = FPE
    Exception::exception_general();
}

// NOTE: SM64 and its decomp hacks never write cause bits themselves, except when restoring a thread that has already
// crashed, so this can't affect them.
bool check_fcr31_exception()
{
    constexpr uint32_t unimplemented = 1u << 5; // always enabled
    const uint32_t cause = (g_state.FCR31 & fcr31_cause_mask) >> 12;
    const uint32_t enabled = ((g_state.FCR31 >> 7) & 0x1Fu) | unimplemented;
    if (!(cause & enabled)) return false;
    Cause() = (Cause() & 0x8000FF00u) | (15u << 2); // ExcCode = FPE
    Exception::exception_general();
    return true;
}

void COP1_UNIMP()
{
    if (check_cop1_unusable()) return;
    raise_cop1_unimplemented();
}

void raise_reserved_instruction()
{
    Cause() = (Cause() & 0x8000FF00u) | (10u << 2);
    Exception::exception_general();
}

void COP2_LS()
{
    if (!(Status() & (1u << 30)))
    {
        raise_cop_unusable(2);
        return;
    }
    Cause() = (Cause() & 0x8000FF00u) | (2u << 28) | (10u << 2);
    Exception::exception_general();
}

void COP2()
{
    if (!(Status() & (1u << 30)))
    {
        raise_cop_unusable(2);
        return;
    }
    const auto sub = static_cast<uint32_t>(g_state.PC->f.r.rs - g_state.reg);
    auto *const rt = g_state.PC->f.r.rt;
    switch (sub)
    {
    case 0: // MFC2
    case 2: // CFC2
        if (rt != g_state.reg)
            *rt = static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(g_state.cop2_latch)));
        g_state.PC++;
        return;
    case 1: // DMFC2
        if (rt != g_state.reg) *rt = static_cast<int64_t>(g_state.cop2_latch);
        g_state.PC++;
        return;
    case 4: // MTC2
    case 5: // DMTC2
    case 6: // CTC2
        g_state.cop2_latch = static_cast<uint64_t>(*rt);
        g_state.PC++;
        return;
    default:
        Cause() = (Cause() & 0x8000FF00u) | (2u << 28) | (10u << 2);
        Exception::exception_general();
        return;
    }
}

void COP3()
{
    raise_reserved_instruction();
}

uint32_t peek_count()
{
    const auto addr = g_state.interpcore ? PureInterp::g_state.address : g_state.PC->addr;
    return Count() + (addr - g_state.last_addr) / 2;
}

void update_count()
{
    const bool interp = g_state.interpcore;
    const uint32_t addr = interp ? PureInterp::g_state.address : g_state.PC->addr;
    // PC can be behind if an exception or a branch in a delay slot has already updated Count. Counting that as progress
    // would make Count jump by up to 2^31.
    if (addr >= g_state.last_addr) [[likely]]
        Count() += (addr - g_state.last_addr) / 2;
    g_state.last_addr = addr;
}

void print_stop_debug()
{
    g_params->log_info(
        std::format("PC={:#08x}:{:#08x}", g_state.PC->addr, g_state.rdram[(g_state.PC->addr & 0xFFFFFF) / 4]));
    for (int32_t j = 0; j < 16; j++)
        g_params->log_info(std::format("reg[{}]:{:#08x}{:#08x}        reg[{}]:{:#08x}{:#08x}", j,
            (uint32_t)(g_state.reg[j] >> 32), (uint32_t)g_state.reg[j], j + 16, (uint32_t)(g_state.reg[j + 16] >> 32),
            (uint32_t)g_state.reg[j + 16]));
    g_params->log_info(std::format("hi:{:#08x}{:#08x}        lo:{:#08x}{:#08x}", (uint32_t)(g_state.hi >> 32),
        (uint32_t)g_state.hi, (uint32_t)(g_state.lo >> 32), (uint32_t)g_state.lo));
    g_params->log_info(std::format("Executed {} ({:#08x}) instructions", g_state.debug_count, g_state.debug_count));
}

void core_start()
{
    int64_t CRC = 0;
    uint32_t j;

    j = 0;
    g_state.debug_count = 0;
    g_params->log_info("starting r4300 core");
    memcpy((char *)g_state.SP_DMEM + 0x40, g_state.rom.data + 0x40, 0xFBC);
    g_state.delay_slot = 0;
    g_state.stop = 0;
    for (uint32_t i = 0; i < 32; i++)
    {
        g_state.reg[i] = 0;
        g_state.reg_cop0[i] = 0;
        g_state.reg_cop1_fgr_32[i] = 0;
        g_state.reg_cop1_fgr_64[i] = 0;

        g_state.reg_cop1_double[i] = (double *)&g_state.reg_cop1_fgr_64[i];
        g_state.reg_cop1_simple[i] = (float *)&g_state.reg_cop1_fgr_64[i];

        // --------------tlb------------------------
        g_state.tlb_e[i].mask = 0;
        g_state.tlb_e[i].vpn2 = 0;
        g_state.tlb_e[i].g = 0;
        g_state.tlb_e[i].asid = 0;
        g_state.tlb_e[i].pfn_even = 0;
        g_state.tlb_e[i].c_even = 0;
        g_state.tlb_e[i].d_even = 0;
        g_state.tlb_e[i].v_even = 0;
        g_state.tlb_e[i].pfn_odd = 0;
        g_state.tlb_e[i].c_odd = 0;
        g_state.tlb_e[i].d_odd = 0;
        g_state.tlb_e[i].v_odd = 0;
        g_state.tlb_e[i].r = 0;
        // tlb_e[i].check_parity_mask=0x1000;

        g_state.tlb_e[i].start_even = 0;
        g_state.tlb_e[i].end_even = 0;
        g_state.tlb_e[i].phys_even = 0;
        g_state.tlb_e[i].start_odd = 0;
        g_state.tlb_e[i].end_odd = 0;
        g_state.tlb_e[i].phys_odd = 0;
    }
    memset(g_state.tlb_lut_r, 0, sizeof(g_state.tlb_lut_r));
    memset(g_state.tlb_lut_w, 0, sizeof(g_state.tlb_lut_w));
    memset(g_state.reg_cop0_hi, 0, sizeof(g_state.reg_cop0_hi));
    g_state.llbit = 0;
    g_state.hi = 0;
    g_state.lo = 0;
    g_state.FCR0 = 0xA00;
    g_state.FCR31 = 0;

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

    g_state.reg[6] = 0xFFFFFFFFA4001F0CLL;
    g_state.reg[7] = 0xFFFFFFFFA4001F08LL;
    g_state.reg[8] = 0x00000000000000C0LL;
    g_state.reg[10] = 0x0000000000000040LL;
    g_state.reg[11] = 0xFFFFFFFFA4000040LL;
    g_state.reg[29] = 0xFFFFFFFFA4001FF0LL;

    Random() = 31;
    Status() = 0x34000000;
    Config_cop0() = 0x7006e463;
    PRevID() = 0xb22;
    Count() = 0x5000;
    Cause() = 0x5C;
    Context() = 0x7FFFF0;
    EPC() = 0xFFFFFFFF;
    BadVAddr() = 0xFFFFFFFF;
    ErrorEPC() = 0xFFFFFFFF;

    for (uint32_t i = 0x40 / 4; i < (0x1000 / 4); i++) CRC += g_state.SP_DMEM[i];
    switch (CRC)
    {
    case 0x000000D0027FDF31LL:
    case 0x000000CFFB631223LL:
        g_state.CIC_Chip = 1;
        break;
    case 0x000000D057C85244LL:
        g_state.CIC_Chip = 2;
        break;
    case 0x000000D6497E414BLL:
        g_state.CIC_Chip = 3;
        break;
    case 0x0000011A49F60E96LL:
        g_state.CIC_Chip = 5;
        break;
    case 0x000000D6D5BE5580LL:
        g_state.CIC_Chip = 6;
        break;
    default:
        g_state.CIC_Chip = 2;
    }

    switch (g_state.rom.header.Country_code & 0xFF)
    {
    case 0x44:
    case 0x46:
    case 0x49:
    case 0x50:
    case 0x53:
    case 0x55:
    case 0x58:
    case 0x59:
        switch (g_state.CIC_Chip)
        {
        case 2:
            g_state.reg[5] = 0xFFFFFFFFC0F1D859LL;
            g_state.reg[14] = 0x000000002DE108EALL;
            break;
        case 3:
            g_state.reg[5] = 0xFFFFFFFFD4646273LL;
            g_state.reg[14] = 0x000000001AF99984LL;
            break;
        case 5:
            g_state.SP_IMEM[1] = 0xBDA807FC;
            g_state.reg[5] = 0xFFFFFFFFDECAAAD1LL;
            g_state.reg[14] = 0x000000000CF85C13LL;
            g_state.reg[24] = 0x0000000000000002LL;
            break;
        case 6:
            g_state.reg[5] = 0xFFFFFFFFB04DC903LL;
            g_state.reg[14] = 0x000000001AF99984LL;
            g_state.reg[24] = 0x0000000000000002LL;
            break;
        }
        g_state.reg[23] = 0x0000000000000006LL;
        g_state.reg[31] = 0xFFFFFFFFA4001554LL;
        break;
    case 0x37:
    case 0x41:
    case 0x45:
    case 0x4A:
    default:
        switch (g_state.CIC_Chip)
        {
        case 2:
            g_state.reg[5] = 0xFFFFFFFFC95973D5LL;
            g_state.reg[14] = 0x000000002449A366LL;
            break;
        case 3:
            g_state.reg[5] = 0xFFFFFFFF95315A28LL;
            g_state.reg[14] = 0x000000005BACA1DFLL;
            break;
        case 5:
            g_state.SP_IMEM[1] = 0x8DA807FC;
            g_state.reg[5] = 0x000000005493FB9ALL;
            g_state.reg[14] = 0xFFFFFFFFC2C20384LL;
            break;
        case 6:
            g_state.reg[5] = 0xFFFFFFFFE067221FLL;
            g_state.reg[14] = 0x000000005CD2B70FLL;
            break;
        }
        g_state.reg[20] = 0x0000000000000001LL;
        g_state.reg[24] = 0x0000000000000003LL;
        g_state.reg[31] = 0xFFFFFFFFA4001550LL;
    }
    switch (g_state.CIC_Chip)
    {
    case 1:
        g_state.reg[22] = 0x000000000000003FLL;
        break;
    case 2:
        g_state.reg[1] = 0x0000000000000001LL;
        g_state.reg[2] = 0x000000000EBDA536LL;
        g_state.reg[3] = 0x000000000EBDA536LL;
        g_state.reg[4] = 0x000000000000A536LL;
        g_state.reg[12] = 0xFFFFFFFFED10D0B3LL;
        g_state.reg[13] = 0x000000001402A4CCLL;
        g_state.reg[15] = 0x000000003103E121LL;
        g_state.reg[22] = 0x000000000000003FLL;
        g_state.reg[25] = 0xFFFFFFFF9DEBB54FLL;
        break;
    case 3:
        g_state.reg[1] = 0x0000000000000001LL;
        g_state.reg[2] = 0x0000000049A5EE96LL;
        g_state.reg[3] = 0x0000000049A5EE96LL;
        g_state.reg[4] = 0x000000000000EE96LL;
        g_state.reg[12] = 0xFFFFFFFFCE9DFBF7LL;
        g_state.reg[13] = 0xFFFFFFFFCE9DFBF7LL;
        g_state.reg[15] = 0x0000000018B63D28LL;
        g_state.reg[22] = 0x0000000000000078LL;
        g_state.reg[25] = 0xFFFFFFFF825B21C9LL;
        break;
    case 5:
        g_state.SP_IMEM[0] = 0x3C0DBFC0;
        g_state.SP_IMEM[2] = 0x25AD07C0;
        g_state.SP_IMEM[3] = 0x31080080;
        g_state.SP_IMEM[4] = 0x5500FFFC;
        g_state.SP_IMEM[5] = 0x3C0DBFC0;
        g_state.SP_IMEM[6] = 0x8DA80024;
        g_state.SP_IMEM[7] = 0x3C0BB000;
        g_state.reg[2] = 0xFFFFFFFFF58B0FBFLL;
        g_state.reg[3] = 0xFFFFFFFFF58B0FBFLL;
        g_state.reg[4] = 0x0000000000000FBFLL;
        g_state.reg[12] = 0xFFFFFFFF9651F81ELL;
        g_state.reg[13] = 0x000000002D42AAC5LL;
        g_state.reg[15] = 0x0000000056584D60LL;
        g_state.reg[22] = 0x0000000000000091LL;
        g_state.reg[25] = 0xFFFFFFFFCDCE565FLL;
        break;
    case 6:
        g_state.reg[2] = 0xFFFFFFFFA95930A4LL;
        g_state.reg[3] = 0xFFFFFFFFA95930A4LL;
        g_state.reg[4] = 0x00000000000030A4LL;
        g_state.reg[12] = 0xFFFFFFFFBCB59510LL;
        g_state.reg[13] = 0xFFFFFFFFBCB59510LL;
        g_state.reg[15] = 0x000000007A3C07F4LL;
        g_state.reg[22] = 0x0000000000000085LL;
        g_state.reg[25] = 0x00000000465E3F72LL;
        break;
    }

    g_state.rounding_mode = MUP_ROUND_NEAREST;
    set_rounding();

    g_state.last_addr = 0xa4000040;
    // next_interrupt = 624999; //this is later overwritten with different value so what's the point...
    Interrupt::init();
    g_state.interpcore = 0;

    switch (g_state.dynacore)
    {
#if !defined(MUPEN64RR_ENABLE_DYNAREC)
    case 1:
        g_params->log_info("dynarec is disabled, switching to cached interpreter");
#endif
    case 0:
        CachedInterp::run();
        break;
#if defined(MUPEN64RR_ENABLE_DYNAREC)
    case 1: {
        // dynamic recompiler
        g_params->log_info("dynamic recompiler");
        init_blocks();
        Dynarec::start();
    }
    break;
#endif
    case 2: {
        // pure interpreter
        g_state.dynacore = 0;
        g_state.interpcore = 1;
        PureInterp::run();
    }
    break;
    default:
        g_params->log_error("this should not happen (dynarec > 2).");
        abort();
    }

    g_state.debug_count += Count();
    // print_stop_debug();
    free_blocks();

    g_state.core_executing = false;
    g_params->callbacks.core_executing_changed(g_state.core_executing);
}

bool open_core_file_stream(const std::filesystem::path &path, FILE **file)
{
    g_params->log_info(std::format("[Core] Opening core stream from {}...", path.string()));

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
    if (!open_core_file_stream(get_eeprom_path(), &g_state.eeprom_file)) abort();
    if (!open_core_file_stream(get_sram_path(), &g_state.sram_file)) abort();
    if (!open_core_file_stream(get_flashram_path(), &g_state.fram_file)) abort();
    if (!open_core_file_stream(get_mempak_path(), &g_state.mpak_file)) abort();

    {
        memset(g_state.sram, 0, sizeof(g_state.sram));
        fseek(g_state.sram_file, 0, SEEK_SET);
        fwrite(g_state.sram, 1, 0x8000, g_state.sram_file);
    }
    {
        memset(g_state.eeprom, 0, sizeof(g_state.eeprom));
        fseek(g_state.eeprom_file, 0, SEEK_SET);
        fwrite(g_state.eeprom, 1, 0x800, g_state.eeprom_file);
    }
    {
        fseek(g_state.mpak_file, 0, SEEK_SET);
        for (auto buf : g_state.mempack)
        {
            memset(buf, 0, sizeof(g_state.mempack) / 4);
            fwrite(buf, 1, 0x800, g_state.mpak_file);
        }
    }

    fclose(g_state.eeprom_file);
    fclose(g_state.sram_file);
    fclose(g_state.fram_file);
    fclose(g_state.mpak_file);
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

        g_params->initiate_plugins();
        Memory::init();
        g_params->callbacks.emu_starting();

        const uint32_t core_type = g_params->cfg->core_type;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        constexpr uint8_t default_core_type = 1;
#else
        constexpr uint8_t default_core_type = 0;
#endif
        g_state.dynacore = core_type <= 2 ? static_cast<uint8_t>(core_type) : default_core_type;

        g_params->callbacks.emu_launched_changed(true);
        g_params->callbacks.emu_starting_changed(false);
        g_params->callbacks.reset();

        g_params->log_info(std::format("[Core] Emu thread entry took {}ms",
            static_cast<int32_t>((std::chrono::high_resolution_clock::now() - start_time).count() / 1'000'000)));
        core_start();

        Savestates::on_core_stop();
        g_params->callbacks.emu_stopped();

        g_state.emu_paused = true;
        g_state.emu_launched = false;

        if (!g_r4300i.emu_resetting)
        {
            g_params->callbacks.emu_launched_changed(false);
        }
        {
            std::lock_guard lock(g_r4300i.emu_thread_mutex);
            g_r4300i.emu_session_stopped = true;
        }
        g_r4300i.emu_thread_stopped_cv.notify_all();
    }
}

CoreResult close_rom_impl(bool stop_vcr)
{
    if (!g_state.emu_launched)
    {
        return CoreResult::VR_NotRunning;
    }

    if (stop_vcr)
    {
        g_ctx.vcr_stop_all();
    }

    g_params->callbacks.emu_stopping();

    g_params->log_info("[Core] Stopping emulation thread...");

    g_state.stop = 1;

    {
        std::unique_lock lock(g_r4300i.emu_thread_mutex);
        g_r4300i.emu_thread_stopped_cv.wait(lock, [] { return g_r4300i.emu_session_stopped; });
    }

    fflush(g_state.eeprom_file);
    fflush(g_state.sram_file);
    fflush(g_state.fram_file);
    fflush(g_state.mpak_file);
    fclose(g_state.eeprom_file);
    fclose(g_state.sram_file);
    fclose(g_state.fram_file);
    fclose(g_state.mpak_file);

    return CoreResult::Res_Ok;
}

CoreResult start_rom_impl(std::filesystem::path path)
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

        const auto matching_rom = g_params->find_available_rom([&](auto header) {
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
    if (g_state.emu_launched)
    {
        auto result = close_rom_impl(true);
        if (result != CoreResult::Res_Ok)
        {
            g_params->log_info("[Core] Failed to close rom before starting rom.");
            return result;
        }
    }

    g_params->callbacks.emu_starting_changed(true);
    g_r4300i.rom_path = path;

    if (!g_params->load_plugins())
    {
        g_params->callbacks.emu_starting_changed(false);
        return CoreResult::VR_PluginError;
    }

    if (!Rom::load(path.string().c_str()))
    {
        g_params->callbacks.emu_starting_changed(false);
        return CoreResult::VR_RomInvalid;
    }

    // Open all the save file streams
    if (!open_core_file_stream(get_eeprom_path(), &g_state.eeprom_file) ||
        !open_core_file_stream(get_sram_path(), &g_state.sram_file) ||
        !open_core_file_stream(get_flashram_path(), &g_state.fram_file) ||
        !open_core_file_stream(get_mempak_path(), &g_state.mpak_file))
    {
        g_params->callbacks.emu_starting_changed(false);
        return CoreResult::VR_FileOpenFailed;
    }

    g_ctx.vr_on_speed_modifier_changed();

    g_params->log_info(std::format("[Core] vr_start_rom entry took {}ms",
        static_cast<int32_t>((std::chrono::high_resolution_clock::now() - start_time).count() / 1'000'000)));

    g_state.emu_paused = false;
    g_state.emu_launched = true;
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
    while (!g_state.core_executing);

    return CoreResult::Res_Ok;
}

CoreResult start_rom(std::filesystem::path path)
{
    std::lock_guard lock(g_state.emu_mutex);
    return start_rom_impl(path);
}

CoreResult close_rom(bool stop_vcr)
{
    std::lock_guard lock(g_state.emu_mutex);
    return close_rom_impl(stop_vcr);
}

CoreResult reset_rom_impl(bool reset_save_data, bool stop_vcr, bool skip_reset_recording_check)
{
    if (!g_state.emu_launched) return CoreResult::VR_NotRunning;

    // Special case:
    // If we're recording a movie and have reset recording enabled, we don't reset immediately, but let the VCR
    // handle the reset instead. This is to ensure that the movie file is properly closed and saved.
    const auto task = g_ctx.vcr_get_task();
    if (g_params->cfg->is_reset_recording_enabled && !skip_reset_recording_check && task == CoreVCRTask::Recording)
    {
        VCR::request_reset();
        return CoreResult::Res_Ok;
    }

    // why is it so damned difficult to reset the game?
    // right now it's hacked to exit to the GUI then re-load the ROM,
    // but it should be possible to reset the game while it's still running
    // simply by clearing out some memory and maybe notifying the plugins...
    g_state.frame_advance_outstanding = 0;
    g_r4300i.emu_resetting = true;
    update_effective_speed_mode();

    CoreResult result = g_ctx.vr_close_rom(stop_vcr);
    if (result != CoreResult::Res_Ok)
    {
        g_r4300i.emu_resetting = false;
        g_params->callbacks.reset_completed();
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
        g_params->callbacks.reset_completed();
        return result;
    }

    g_r4300i.emu_resetting = false;
    g_params->callbacks.reset_completed();
    return CoreResult::Res_Ok;
}

CoreResult reset_rom(bool reset_save_data, bool stop_vcr)
{
    std::lock_guard lock(g_state.emu_mutex);
    return reset_rom_impl(reset_save_data, stop_vcr);
}

CoreSpeedMode get_speed_mode()
{
    return g_state.desired_speed_mode;
}

CoreSpeedMode get_effective_speed_mode()
{
    return g_state.effective_speed_mode;
}

void set_speed_mode(CoreSpeedMode mode)
{
    g_state.desired_speed_mode = mode;
    update_effective_speed_mode();
}

bool get_gs_button()
{
    return g_r4300i.gs_button;
}

void set_gs_button(bool value)
{
    g_r4300i.gs_button = value;
}
} // namespace Core::R4300
