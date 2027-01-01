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

#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#endif

namespace Core::R4300
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using Dynarec::emit;
using Dynarec::state_mem;
#endif

void MFC0()
{
    if (g_state.PC->f.r.rt != g_state.reg)
    {
        const uint32_t nrd = g_state.PC->f.r.nrd;
        rrt32() = is_cop0_computed_reg(nrd) ? read_cop0_computed(nrd) : g_state.reg_cop0[nrd];
        sign_extended(rrt());
    }
    g_state.PC++;
}

void DMFC0()
{
    if (g_state.PC->f.r.rt != g_state.reg)
    {
        const uint32_t nrd = g_state.PC->f.r.nrd;
        rrt() = is_cop0_computed_reg(nrd) ? read_cop0_computed(nrd)
                : is_cop0_64bit_reg(nrd)  ? cop0_get_64(nrd)
                                          : static_cast<uint64_t>(g_state.reg_cop0[nrd]);
    }
    g_state.PC++;
}

static void rebase_count(uint32_t count)
{
    g_state.debug_count += Count();
    Interrupt::translate_event_queue(count);
    g_state.debug_count -= count;
}

static void schedule_compare(uint32_t compare)
{
    update_count();
    Interrupt::remove_event(Interrupt::COMPARE_INT);
    Interrupt::add_interrupt_event_count(Interrupt::COMPARE_INT, compare);
}

static constexpr uint32_t status_fr = 0x04000000;

static void update_fpr_mapping(uint32_t status)
{
    // Without FR, pairs of registers share the 64 bits of the even one.
    const bool fr = status & status_fr;
    for (int32_t i = 0; i < 32; ++i)
    {
        auto *const storage = &g_state.reg_cop1_fgr_64[fr ? i : i & ~1];
        g_state.reg_cop1_double[i] = reinterpret_cast<double *>(storage);
        g_state.reg_cop1_simple[i] = reinterpret_cast<float *>(storage) + (fr ? 0 : i & 1);
    }
}

void check_status_interrupts()
{
    Interrupt::check_interrupt();
    update_count();
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

bool write_cop0(uint32_t index, uint64_t value)
{
    g_state.cop0_latch = value;
    switch (index)
    {
    case 0: // Index
        Index() = value & 0x8000003F;
        break;
    case 2: // EntryLo0
        EntryLo0() = value & 0x3FFFFFFF;
        break;
    case 3: // EntryLo1
        EntryLo1() = value & 0x3FFFFFFF;
        break;
    case 4: // Context
        cop0_set_64(4, (value & 0xFFFFFFFFFF800000ULL) | (cop0_get_64(4) & 0x00000000007FFFF0ULL));
        break;
    case 5: // PageMask
        PageMask() = value & 0x01FFE000;
        break;
    case 6: // Wired
        Wired() = value & cop0_wired_write_mask;
        Random() = 31;
        break;
    case 9: // Count
        // NOTE: The cached interpreter used to read the register again after handling the interrupt, even if that moved
        // PC to another instruction. Only the boot code of SM64 and HackerSM64 writes to Count, with interrupts off.
        update_count();
        if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
        rebase_count(value);
        Count() = value;
        break;
    case 10: // EntryHi
        cop0_set_64(10, value & 0xC00000FFFFFFE0FFULL);
        break;
    case 11: // Compare
        schedule_compare(value);
        Compare() = value;
        Cause() = Cause() & 0xFFFF7FFF; // Timer interrupt is clear
        break;
    case 12: { // Status
        const uint32_t new_status = (Status() & cop0_status_preserve_mask) | (value & cop0_status_write_mask);
        if ((new_status ^ Status()) & status_fr) update_fpr_mapping(new_status);
        Status() = new_status;
        return true;
    }
    case 13: // Cause
        Cause() = (Cause() & ~cop0_cause_write_mask) | (value & cop0_cause_write_mask);
        return true;
    case 14: // EPC
        cop0_set_64(14, value);
        break;
    case 16: // Config
        Config_cop0() = (Config_cop0() & ~cop0_config_write_mask) | (value & cop0_config_write_mask);
        break;
    case 17: // LLAddr
        LLAddr() = value;
        break;
    case 18: // WatchLo
        WatchLo() = value;
        break;
    case 19: // WatchHi
        WatchHi() = value;
        break;
    case 20: // XContext (bits 63:33 are PTEBase R/W; lower 33 bits are R/BadVPN2/0, read-only)
        cop0_set_64(20, (value & 0xFFFFFFFE00000000ULL) | (cop0_get_64(20) & 0x00000001FFFFFFF0ULL));
        break;
    case 26: // PErr
        PErr() = value & cop0_perr_write_mask;
        break;
    case 28: // TagLo
        TagLo() = value & 0x0FFFFFC0;
        break;
    case 29: // TagHi
        TagHi() = 0;
        break;
    case 30: // ErrorEPC
        cop0_set_64(30, value);
        break;
    default: // The others are read-only or unused. Writes to them only affect the latch.
        break;
    }
    return false;
}

void MTC0()
{
    const bool check_interrupts = write_cop0(g_state.PC->f.r.nrd, rrt());
    g_state.PC++;
    if (check_interrupts) check_status_interrupts();
}

void DMTC0()
{
    MTC0();
}

} // namespace Core::R4300

#ifdef MUPEN64RR_ENABLE_DYNAREC
namespace Core::R4300
{
// These get called by the code for MTC0, which has already updated the latch.
static uint32_t written_cop0_value()
{
    return static_cast<uint32_t>(g_state.cop0_latch);
}

static uint32_t prepare_count_write()
{
    update_count();
    const bool interrupt_due = g_state.next_interrupt <= Count();
    if (interrupt_due) Interrupt::gen_interrupt();
    const uint32_t count = written_cop0_value();
    rebase_count(count);
    if (interrupt_due) Count() = count;
    return count;
}

static void prepare_compare_write()
{
    schedule_compare(written_cop0_value());
}

static void prepare_fr_write()
{
    update_fpr_mapping(written_cop0_value());
}

// `addr` is the program counter that the helper sees.
static void emit_cop0_call(uintptr_t helper, uint32_t addr)
{
    Dynarec::emit_set_pc(addr);
    Dynarec::mov_reg64_imm64(x86::rax, helper);
    Dynarec::call_reg64(x86::rax);
}

template <asmjit::InstId instruction> static auto emit_cop0_jump()
{
    const auto target = Dynarec::code_label();
    Dynarec::emit_short(instruction, target);
    return target;
}

} // namespace Core::R4300

namespace Core::Dynarec
{
namespace Inst = R4300::Inst;

void emit_mfc0(const R4300::precomp_instr &instr)
{
    if (instr.f.r.rt == R4300::g_state.reg) return;
    if (R4300::is_cop0_computed_reg(instr.f.r.nrd))
    {
        emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(R4300::MFC0), 0);
        return;
    }
    const auto rt = result_register(instr.f.r.rt);
    emit(Inst::kIdMovsxd, rt, state_mem(&R4300::g_state.reg_cop0[instr.f.r.nrd], 4));
}

void emit_dmfc0(const R4300::precomp_instr &instr)
{
    if (instr.f.r.rt == R4300::g_state.reg) return;
    const uint32_t nrd = instr.f.r.nrd;
    if (R4300::is_cop0_64bit_reg(nrd) || R4300::is_cop0_computed_reg(nrd))
    {
        emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(R4300::DMFC0), 0);
        return;
    }
    const auto rt = result_register(instr.f.r.rt);
    emit(Inst::kIdMov, rt.r32(), state_mem(&R4300::g_state.reg_cop0[nrd], 4));
}

static void emit_masked_cop0_write(
    const R4300::precomp_instr &instr, uint32_t *target, uint32_t mask, uint32_t preserve = 0)
{
    const auto value = R4300::x86::r8;
    mov_reg32_reg32(value, source_register(instr.f.r.rt));
    emit(Inst::kIdAnd, value.r32(), static_cast<int32_t>(mask));
    if (preserve)
    {
        emit(Inst::kIdAnd, state_mem(target, 4), static_cast<int32_t>(preserve));
        emit(Inst::kIdOr, state_mem(target, 4), value.r32());
    }
    else
    {
        emit(Inst::kIdMov, state_mem(target, 4), value.r32());
    }
}

void emit_mtc0(const R4300::precomp_instr &instr)
{
    auto *const rt = instr.f.r.rt;
    auto *const target = &R4300::g_state.reg_cop0[instr.f.r.nrd];
    const auto addr = static_cast<uint32_t>(instr.addr);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.cop0_latch, 8), source_register(rt));
    switch (instr.f.r.nrd)
    {
    case 0: // Index
        emit_masked_cop0_write(instr, target, 0x8000003F);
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
        emit_masked_cop0_write(instr, target, 0x3FFFFFFF);
        break;
    case 4:  // Context
    case 10: // EntryHi
    case 14: // EPC
    case 20: // XContext
    case 30: // ErrorEPC
        emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(R4300::MTC0), 0);
        break;
    case 5: // PageMask
        emit_masked_cop0_write(instr, target, 0x01FFE000);
        break;
    case 6: // Wired
        emit_masked_cop0_write(instr, target, R4300::cop0_wired_write_mask);
        emit(Inst::kIdMov, state_mem(&R4300::Random(), 4), 31);
        break;
    case 17: // LLAddr
    case 18: // WatchLo
    case 19: // WatchHi
    {
        const auto source = source_register(rt);
        emit(Inst::kIdMov, state_mem(target, 4), source.r32());
        break;
    }
    case 16: // Config
        emit_masked_cop0_write(instr, target, R4300::cop0_config_write_mask, ~R4300::cop0_config_write_mask);
        break;
    case 26: // PErr
        emit_masked_cop0_write(instr, target, R4300::cop0_perr_write_mask);
        break;
    case 9: // Count
        flush_registers();
        R4300::emit_cop0_call(reinterpret_cast<uintptr_t>(R4300::prepare_count_write), addr);
        emit(Inst::kIdMov, state_mem(target, 4), R4300::x86::eax);
        break;
    case 11: // Compare
        flush_registers();
        R4300::emit_cop0_call(reinterpret_cast<uintptr_t>(R4300::prepare_compare_write), addr);
        emit(Inst::kIdMov, R4300::x86::eax, state_mem(rt, 4));
        emit(Inst::kIdMov, state_mem(target, 4), R4300::x86::eax);
        emit(Inst::kIdAnd, state_mem(&R4300::Cause(), 4), static_cast<int32_t>(0xFFFF7FFF));
        break;
    case 12: { // Status
        flush_registers();
        emit(Inst::kIdMov, R4300::x86::eax, state_mem(rt, 4));
        emit(Inst::kIdXor, R4300::x86::eax, state_mem(target, 4));
        emit(Inst::kIdAnd, R4300::x86::eax, static_cast<int32_t>(R4300::status_fr));
        const auto unchanged = R4300::emit_cop0_jump<Inst::kIdJe>();
        R4300::emit_cop0_call(reinterpret_cast<uintptr_t>(R4300::prepare_fr_write), addr);
        bind(unchanged);
        emit(Inst::kIdMov, R4300::x86::eax, state_mem(rt, 4));
        emit(Inst::kIdAnd, R4300::x86::eax, static_cast<int32_t>(R4300::cop0_status_write_mask));
        emit(Inst::kIdAnd, state_mem(target, 4), static_cast<int32_t>(R4300::cop0_status_preserve_mask));
        emit(Inst::kIdOr, state_mem(target, 4), R4300::x86::eax);
        R4300::emit_cop0_call(reinterpret_cast<uintptr_t>(R4300::check_status_interrupts), addr + 4);
        break;
    }
    case 13: { // Cause (IP1:IP0 only)
        flush_registers();
        emit(Inst::kIdMov, R4300::x86::eax, state_mem(rt, 4));
        emit(Inst::kIdAnd, R4300::x86::eax, static_cast<int32_t>(R4300::cop0_cause_write_mask));
        emit(Inst::kIdAnd, state_mem(target, 4), static_cast<int32_t>(~R4300::cop0_cause_write_mask));
        emit(Inst::kIdOr, state_mem(target, 4), R4300::x86::eax);
        R4300::emit_cop0_call(reinterpret_cast<uintptr_t>(R4300::check_status_interrupts), addr + 4);
        break;
    }
    case 28: // TagLo
        emit_masked_cop0_write(instr, target, 0x0FFFFFC0);
        break;
    case 29: // TagHi
        emit(Inst::kIdMov, state_mem(target, 4), 0);
        break;
    default:
        emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(R4300::MTC0), 0);
        break;
    }
}

void emit_dmtc0(const R4300::precomp_instr &instr)
{
    emit_mtc0(instr);
}

} // namespace Core::Dynarec
#endif
