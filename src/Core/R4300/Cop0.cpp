/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/Interrupt.hpp>
#include <cstdint>
#include <format>

#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#if defined(_M_X64) || defined(__x86_64__)
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#else
#include <R4300/x86/Assemble.hpp>
#include <R4300/x86/RegCache.hpp>
#endif
#endif

#ifdef MUPEN64RR_ENABLE_DYNAREC
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using dynarec::emit;
using dynarec::state_mem;
using x86::gpd;
#if defined(_M_X64) || defined(__x86_64__)
using x86::gpq;
#endif
#endif

void MFC0()
{
    if (g_r4300.PC->f.r.rt != g_r4300.reg)
    {
        rrt32 = g_r4300.reg_cop0[g_r4300.PC->f.r.nrd];
        sign_extended(core_rrt);
    }
    g_r4300.PC++;
}

void DMFC0()
{
    if (g_r4300.PC->f.r.rt != g_r4300.reg)
    {
        const uint32_t nrd = g_r4300.PC->f.r.nrd;
        core_rrt = is_cop0_64bit_reg(nrd) ? cop0_get_64(nrd) : static_cast<uint64_t>(g_r4300.reg_cop0[nrd]);
    }
    g_r4300.PC++;
}

static uint32_t rebase_count()
{
    g_r4300.debug_count += core_Count;
    translate_event_queue(rrt32);
    const uint32_t count = rrt32;
    g_r4300.debug_count -= count;
    return count;
}

static void schedule_compare()
{
    update_count();
    remove_event(COMPARE_INT);
    add_interrupt_event_count(COMPARE_INT, rrt32);
}

static constexpr uint32_t status_fr = 0x04000000;

static void update_fpr_mapping()
{
    if (rrt32 & status_fr)
    {
        for (int32_t i = 0; i < 32; ++i)
        {
            g_r4300.reg_cop1_double[i] = reinterpret_cast<double *>(&g_r4300.reg_cop1_fgr_64[i]);
            g_r4300.reg_cop1_simple[i] = reinterpret_cast<float *>(&g_r4300.reg_cop1_fgr_64[i]);
        }
    }
    else
    {
        for (int32_t i = 0; i < 32; ++i)
        {
            if (!(i & 1)) g_r4300.reg_cop1_double[i] = reinterpret_cast<double *>(&g_r4300.reg_cop1_fgr_64[i >> 1]);
            g_r4300.reg_cop1_simple[i] = reinterpret_cast<float *>(&g_r4300.reg_cop1_fgr_64[i >> 1]) + (i & 1);
        }
    }
}

static void check_status_interrupts()
{
    check_interrupt();
    update_count();
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void MTC0()
{
    switch (g_r4300.PC->f.r.nrd)
    {
    case 0: // Index
        core_Index = core_rrt & 0x8000003F;
        break;
    case 1: // Random
        break;
    case 2: // EntryLo0
        core_EntryLo0 = core_rrt & 0x3FFFFFFF;
        break;
    case 3: // EntryLo1
        core_EntryLo1 = core_rrt & 0x3FFFFFFF;
        break;
    case 4: // Context
        cop0_set_64(4, (static_cast<uint64_t>(core_rrt) & 0xFFFFFFFFFF800000ULL) |
                           (cop0_get_64(4) & 0x00000000007FFFF0ULL));
        break;
    case 5: // PageMask
        core_PageMask = core_rrt & 0x01FFE000;
        break;
    case 6: // Wired
        core_Wired = core_rrt & cop0_wired_write_mask;
        core_Random = 31;
        break;
    case 8: // BadVAddr
        break;
    case 9: // Count
        update_count();
        if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
        core_Count = rebase_count();
        break;
    case 10: // EntryHi
        cop0_set_64(10, static_cast<uint64_t>(core_rrt) & 0xC00000FFFFFFE0FFULL);
        break;
    case 11: // Compare
        schedule_compare();
        core_Compare = core_rrt;
        core_Cause = core_Cause & 0xFFFF7FFF; // Timer interrupt is clear
        break;
    case 12: { // Status
        const uint32_t new_status = (core_Status & cop0_status_preserve_mask) | (rrt32 & cop0_status_write_mask);
        if ((new_status ^ core_Status) & status_fr) update_fpr_mapping();
        core_Status = new_status;
        g_r4300.PC++;
        check_status_interrupts();
        g_r4300.PC--;
        break;
    }
    case 13: // Cause
        core_Cause = (core_Cause & ~cop0_cause_write_mask) | (rrt32 & cop0_cause_write_mask);
        g_r4300.PC++;
        check_status_interrupts();
        g_r4300.PC--;
        break;
    case 14: // EPC
        cop0_set_64(14, static_cast<uint64_t>(core_rrt));
        break;
    case 15: // PRevID
        break;
    case 16: // Config
        core_Config_cop0 = (core_Config_cop0 & ~cop0_config_write_mask) | (rrt32 & cop0_config_write_mask);
        break;
    case 17: // LLAddr
        core_LLAddr = core_rrt;
        break;
    case 18: // WatchLo
        core_WatchLo = core_rrt & 0xFFFFFFFF;
        break;
    case 19: // WatchHi
        core_WatchHi = core_rrt & 0xFFFFFFFF;
        break;
    case 20: // XContext (bits 63:33 are PTEBase R/W; lower 33 bits are R/BadVPN2/0, read-only)
        cop0_set_64(20, (static_cast<uint64_t>(core_rrt) & 0xFFFFFFFE00000000ULL) |
                            (cop0_get_64(20) & 0x00000001FFFFFFF0ULL));
        break;
    case 26: // PErr
        core_PErr = rrt32 & cop0_perr_write_mask;
        break;
    case 27: // CacheErr
        break;
    case 28: // TagLo
        core_TagLo = core_rrt & 0x0FFFFFC0;
        break;
    case 29: // TagHi
        core_TagHi = 0;
        break;
    case 30: // ErrorEPC
        cop0_set_64(30, static_cast<uint64_t>(core_rrt));
        break;
    case 7: // Unused COP0 registers: writes are ignored on VR4300
    case 21:
    case 22:
    case 23:
    case 24:
    case 25:
    case 31:
        break;
    default:
        critical_stop(std::format("unknown mtc0 write : {}\n", g_r4300.PC->f.r.nrd));
        break;
    }
    g_r4300.PC++;
}

void DMTC0()
{
    MTC0();
}

#ifdef MUPEN64RR_ENABLE_DYNAREC

#if defined(_M_X64) || defined(__x86_64__)
using CacheAddress = int64_t *;
#else
using CacheAddress = uint32_t *;
#endif

static uint32_t prepare_count_write()
{
    update_count();
    const bool interrupt_due = g_r4300.next_interrupt <= core_Count;
    if (interrupt_due) gen_interrupt();
    const uint32_t count = rebase_count();
    if (interrupt_due) core_Count = count;
    ++g_r4300.PC;
    return count;
}

static void dynarec_emit_cop0_set_pc(precomp_instr *instr)
{
#if defined(_M_X64) || defined(__x86_64__)
    mov_m64_imm64(&g_r4300.PC, reinterpret_cast<uintptr_t>(instr));
#else
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), reinterpret_cast<uintptr_t>(instr));
#endif
}

static void dynarec_emit_cop0_call(void (*helper)())
{
#if defined(_M_X64) || defined(__x86_64__)
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(helper));
    call_reg64(EAX);
#else
    emit(Inst::kIdMov, x86::eax, reinterpret_cast<uintptr_t>(helper));
    emit(Inst::kIdCall, x86::eax);
#endif
}

template <asmjit::InstId instruction> static auto dynarec_emit_cop0_jump()
{
    const auto target = dynarec::code_label();
    dynarec::emit_short(instruction, target);
    return target;
}

using dynarec::bind;

void dynarec_emit_mfc0()
{
    if (g_recomp.dst->f.r.rt == g_r4300.reg) return;
    const int32_t rt = allocate_register_w(reinterpret_cast<CacheAddress>(g_recomp.dst->f.r.rt));
#if defined(_M_X64) || defined(__x86_64__)
    emit(Inst::kIdMovsxd, gpq(rt), state_mem(&g_r4300.reg_cop0[g_recomp.dst->f.r.nrd], 4));
#else
    emit(Inst::kIdMov, gpd(rt), state_mem(&g_r4300.reg_cop0[g_recomp.dst->f.r.nrd], 4));
#endif
}

void dynarec_emit_dmfc0()
{
    if (g_recomp.dst->f.r.rt == g_r4300.reg) return;
#if defined(_M_X64) || defined(__x86_64__)
    const uint32_t nrd = g_recomp.dst->f.r.nrd;
    if (is_cop0_64bit_reg(nrd))
    {
        dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(DMFC0), 0);
        return;
    }
    const int32_t rt = allocate_register_w(reinterpret_cast<CacheAddress>(g_recomp.dst->f.r.rt));
    emit(Inst::kIdMov, gpd(rt), state_mem(&g_r4300.reg_cop0[nrd], 4));
#else
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(DMFC0), 0);
#endif
}

static void dynarec_emit_masked_cop0_write(uint32_t *target, uint32_t mask, uint32_t preserve = 0)
{
    const int32_t rt = allocate_register(reinterpret_cast<CacheAddress>(g_recomp.dst->f.r.rt));
    const int32_t value = allocate_register(0);
    mov_reg32_reg32(value, rt);
    emit(Inst::kIdAnd, gpd(value), static_cast<int32_t>(mask));
    if (preserve)
    {
        emit(Inst::kIdAnd, state_mem(target, 4), static_cast<int32_t>(preserve));
        emit(Inst::kIdOr, state_mem(target, 4), gpd(value));
    }
    else
    {
        emit(Inst::kIdMov, state_mem(target, 4), gpd(value));
    }
    free_register(value);
}

void dynarec_emit_mtc0()
{
    auto *const rt = reinterpret_cast<uint32_t *>(g_recomp.dst->f.r.rt);
    auto *const target = &g_r4300.reg_cop0[g_recomp.dst->f.r.nrd];
    switch (g_recomp.dst->f.r.nrd)
    {
    case 0: // Index
        dynarec_emit_masked_cop0_write(target, 0x8000003F);
        break;
    case 1:  // Random
    case 7:  // Unused COP0 registers
    case 8:  // BadVAddr
    case 15: // PRevID
    case 21:
    case 22:
    case 23:
    case 24:
    case 25:
    case 27: // CacheErr
    case 31:
        break;
    case 2: // EntryLo0
    case 3: // EntryLo1
        dynarec_emit_masked_cop0_write(target, 0x3FFFFFFF);
        break;
    case 4:  // Context
    case 10: // EntryHi
    case 14: // EPC
    case 20: // XContext
    case 30: // ErrorEPC
        dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(MTC0), 0);
        break;
    case 5: // PageMask
        dynarec_emit_masked_cop0_write(target, 0x01FFE000);
        break;
    case 6: // Wired
        dynarec_emit_masked_cop0_write(target, cop0_wired_write_mask);
        emit(Inst::kIdMov, state_mem(&core_Random, 4), 31);
        break;
    case 17: // LLAddr
    case 18: // WatchLo
    case 19: // WatchHi
    {
        const int32_t source = allocate_register(reinterpret_cast<CacheAddress>(rt));
        emit(Inst::kIdMov, state_mem(target, 4), gpd(source));
        break;
    }
    case 16: // Config
        dynarec_emit_masked_cop0_write(target, cop0_config_write_mask, ~cop0_config_write_mask);
        break;
    case 26: // PErr
        dynarec_emit_masked_cop0_write(target, cop0_perr_write_mask);
        break;
    case 9: // Count
        dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(prepare_count_write), 0);
        emit(Inst::kIdMov, state_mem(target, 4), x86::eax);
        break;
    case 11: // Compare
        dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(schedule_compare), 0);
        emit(Inst::kIdMov, x86::eax, state_mem(rt, 4));
        emit(Inst::kIdMov, state_mem(target, 4), x86::eax);
        emit(Inst::kIdAnd, state_mem(&core_Cause, 4), static_cast<int32_t>(0xFFFF7FFF));
        break;
    case 12: { // Status
        free_all_registers();
        simplify_access();
        emit(Inst::kIdMov, x86::eax, state_mem(rt, 4));
        emit(Inst::kIdXor, x86::eax, state_mem(target, 4));
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(status_fr));
        const auto unchanged = dynarec_emit_cop0_jump<Inst::kIdJe>();
        dynarec_emit_cop0_set_pc(g_recomp.dst);
        dynarec_emit_cop0_call(update_fpr_mapping);
        bind(unchanged);
        emit(Inst::kIdMov, x86::eax, state_mem(rt, 4));
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(cop0_status_write_mask));
        emit(Inst::kIdAnd, state_mem(target, 4), static_cast<int32_t>(cop0_status_preserve_mask));
        emit(Inst::kIdOr, state_mem(target, 4), x86::eax);
        dynarec_emit_cop0_set_pc(g_recomp.dst + 1);
        dynarec_emit_cop0_call(check_status_interrupts);
        break;
    }
    case 13: { // Cause (IP1:IP0 only)
        free_all_registers();
        simplify_access();
        emit(Inst::kIdMov, x86::eax, state_mem(rt, 4));
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(cop0_cause_write_mask));
        emit(Inst::kIdAnd, state_mem(target, 4), static_cast<int32_t>(~cop0_cause_write_mask));
        emit(Inst::kIdOr, state_mem(target, 4), x86::eax);
        dynarec_emit_cop0_set_pc(g_recomp.dst + 1);
        dynarec_emit_cop0_call(check_status_interrupts);
        break;
    }
    case 28: // TagLo
        dynarec_emit_masked_cop0_write(target, 0x0FFFFFC0);
        break;
    case 29: // TagHi
        emit(Inst::kIdMov, state_mem(target, 4), 0);
        break;
    default:
        dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(MTC0), 0);
        break;
    }
}

void dynarec_emit_dmtc0()
{
    dynarec_emit_mtc0();
}

#endif
