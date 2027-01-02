/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Emitters.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

namespace Core::Dynarec
{
// The flag is only visible to helpers. Most instructions just call them in slow paths, which can set it themselves.
static void emit_flagged_delay_slot(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    const bool pending = is_loop_fast_safe_opcode(delay_slot_opcode(instr));
    if (!pending) a.mov(state_mem(&R4300::g_state.delay_slot, 1), 1);
    g_codegeni.delay_slot_flag_pending = pending;
    compile_delay_slot(instr);
    g_codegeni.delay_slot_flag_pending = false;
    if (!pending) a.mov(state_mem(&R4300::g_state.delay_slot, 1), 0);
}

void emit_delay_slot(const R4300::precomp_instr &instr)
{
    emit_flagged_delay_slot(instr);
    flush_registers();
    if (!g_codegeni.active_run) emit_update_count(instr.addr + 8);
}

void emit_check_interrupt(uint32_t addr)
{
    auto &a = assembler();
    a.mov(x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    a.cmp(x86::eax, state_mem(&R4300::Count(), 4));
    const auto slow = code_label();
    a.jbe(slow);
    const SlowPath path{slow};
    emit_set_pc(addr);
    mov_reg64_imm64(x86::rax, (uintptr_t)Interrupt::gen_interrupt);
    call_reg64(x86::rax);
}

static void emit_check_interrupt_out(uint32_t addr)
{
    auto &a = assembler();
    // Callers run dynarec_emit_update_count right before this, leaving Count() in EAX.
    a.mov(state_mem(&R4300::g_state.last_addr, 4), addr);
    a.cmp(x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto slow = code_label();
    a.jae(slow);
    const SlowPath path{slow};
    emit_set_pc(addr);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(x86::rax);
}

static void emit_jump_out_to(const R4300::precomp_instr &instr, uint32_t target)
{
    auto &a = assembler();
    constexpr uint32_t alias_bit = 0x20000000;
    const uint32_t rdram_offset = (target & ~alias_bit) - 0x80000000u;
    const bool fast_rdram_target = (target & 3) == 0 && rdram_offset < sizeof(R4300::g_state.rdram);

    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();

    if (!fast_rdram_target || !dispatcher->link_out || !dispatcher->fallback)
    {
        a.mov(x86::ebx, target);
        a.xor_(x86::r8d, x86::r8d);
        emit_dispatch_jump(instr, true);
        return;
    }

    emit_check_interrupt_out(target);

    // Every invalidation of a fast-RDRAM page (write, DMA, block free/init, savestate load) calls
    // invalidate_jump_table(), which unpatches all direct links back to `call link`.
    const auto link = code_label();
    a.call(link);

    // Unlinked site: resolve and patch the 5-byte call to a direct jmp.
    const SlowPath path{link};
    a.pop(x86::r13);
    a.mov(x86::ebx, target);
    a.mov(x86::r14d, static_cast<uint32_t>(instr.addr) + 8);
    a.jmp(state_mem(&dispatcher->link_out, 8));
}

void emit_check_interrupt_reg() // addr is in EAX
{
    auto &a = assembler();
    a.mov(x86::ebx, state_mem(&R4300::g_state.next_interrupt, 4));
    a.cmp(x86::ebx, state_mem(&R4300::Count(), 4));
    const auto skip = code_label();
    a.short_().ja(skip);
    emit_set_pc(x86::eax);
    mov_reg64_imm64(x86::rax, (uintptr_t)Interrupt::gen_interrupt);
    call_reg64(x86::rax);
    bind(skip);
}

void emit_j(const R4300::precomp_instr &instr)
{
    uint32_t naddr;

    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, (uintptr_t)R4300::J, 1);
        return;
    }

    emit_delay_slot(instr);
    naddr = (instr.f.j.inst_index << 2) | ((instr.addr + 4) & 0xF0000000);

    emit_check_interrupt_out(naddr);
    jmp(naddr);
}

void emit_j_out(const R4300::precomp_instr &instr)
{
    uint32_t naddr;

    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, (uintptr_t)R4300::J_OUT, 1);
        return;
    }

    emit_delay_slot(instr);
    naddr = (instr.f.j.inst_index << 2) | ((instr.addr + 4) & 0xF0000000);

    emit_jump_out_to(instr, naddr);
}

static void emit_idle_count_advance()
{
    auto &a = assembler();
    // Use scratch R10 so any dirty guest GPR cached in EAX survives until register flush.
    a.mov(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.sub(x86::r10d, state_mem(&R4300::Count(), 4));
    a.cmp(x86::r10d, 3);
    const auto j = code_label();
    a.short_().jbe(j);

    a.and_(x86::r10d, static_cast<int32_t>(0xFFFFFFFC));
    a.add(state_mem(&R4300::Count(), 4), x86::r10d);
    bind(j);
}

void emit_j_idle(const R4300::precomp_instr &instr)
{
    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, (uintptr_t)R4300::J_IDLE, 1);
        return;
    }

    emit_idle_count_advance();
    emit_j(instr);
}

void emit_jal(const R4300::precomp_instr &instr)
{
    uint32_t naddr;

    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, (uintptr_t)R4300::JAL, 1);
        return;
    }

    emit_branchlink(instr);
    emit_delay_slot(instr);

    const uint32_t return_pc = instr.addr + 8;

    naddr = (instr.f.j.inst_index << 2) | ((instr.addr + 4) & 0xF0000000);

    emit_check_interrupt_out(naddr);
    const auto stub = emit_shadow_push(return_pc);
    jmp(naddr);
    if (stub)
    {
        bind(*stub);
        emit_fallthrough(return_pc);
    }
}

void emit_jal_out(const R4300::precomp_instr &instr)
{
    uint32_t naddr;

    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, (uintptr_t)R4300::JAL_OUT, 1);
        return;
    }

    emit_branchlink(instr);
    emit_delay_slot(instr);

    const uint32_t return_pc = instr.addr + 8;

    naddr = (instr.f.j.inst_index << 2) | ((instr.addr + 4) & 0xF0000000);

    const auto stub = emit_shadow_push(return_pc);
    emit_jump_out_to(instr, naddr);
    if (stub)
    {
        // The jump itself never continues here.
        bind(*stub);
        emit_fallthrough(return_pc);
    }
}

void emit_jal_idle(const R4300::precomp_instr &instr)
{
    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, (uintptr_t)R4300::JAL_IDLE, 1);
        return;
    }

    emit_idle_count_advance();
    emit_jal(instr);
}

static void emit_equality_flags(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    auto *rs = instr.f.i.rs;
    auto *rt = instr.f.i.rt;
    if (rs == rt)
    {
        a.cmp(x86::eax, x86::eax);
    }
    else if (rs == R4300::g_state.reg || rt == R4300::g_state.reg)
    {
        const auto host = source_register(rs == R4300::g_state.reg ? rt : rs);
        a.test(host, host);
    }
    else
    {
        const auto lhs = source_register(rs);
        const auto rhs = source_register(rt);
        a.cmp(lhs, rhs);
    }
}

void emit_compare_destination(uint32_t taken, uint32_t fallthrough)
{
    auto &a = assembler();
    if (static_cast<uint8_t>(taken) != static_cast<uint8_t>(fallthrough))
        a.cmp(x86::r12b, static_cast<uint8_t>(taken));
    else
        a.cmp(x86::r12d, taken);
}

// Handles interrupts after a branch to a PC.
static void emit_branch_interrupt_check(const auto &pc, const x86::Gp &count)
{
    auto &a = assembler();
    a.mov(state_mem(&R4300::g_state.last_addr, 4), pc);
    a.cmp(count, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto slow = code_label();
    a.jae(slow);
    const SlowPath path{slow};
    write_back_registers_for_call();
    emit_set_pc(pc);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(x86::rax);
    reload_registers_after_call();
}

// Continues at the address in R12.
static void emit_selected_exit(uint32_t taken, uint32_t fallthrough, const x86::Gp &count, bool is_loop = false)
{
    emit_branch_interrupt_check(x86::r12d, count);
    if (taken != fallthrough)
    {
        emit_compare_destination(taken, fallthrough);
        je_with_registers(taken, is_loop);
    }
    emit_fallthrough(fallthrough);
}

static void emit_coalesced_exit(
    const R4300::precomp_instr &instr, uint32_t taken_addr, uint32_t fallthrough_addr, x86::CondCode skip_taken)
{
    auto &a = assembler();
    const auto &run = *g_codegeni.active_run;
    const uint32_t delta = (fallthrough_addr - run.start_addr) >> 1;
    const auto not_taken = code_label();
    a.short_().j(skip_taken, not_taken);
    a.add(state_mem(&R4300::Count(), 4), static_cast<int32_t>(delta));
    a.mov(state_mem(&R4300::g_state.last_addr, 4), taken_addr);
    jmp_with_registers(taken_addr);

    bind(not_taken);
    if (instr.addr + 4 == run.last_branch_delay_addr)
    {
        a.add(state_mem(&R4300::Count(), 4), static_cast<int32_t>(delta));
        a.mov(state_mem(&R4300::g_state.last_addr, 4), fallthrough_addr);
    }
    // NOTE: This can't jump to the address, since instructions inside of the run get entered through the interpreter.
    emit_fallthrough(fallthrough_addr);
}

// Sets the flags for a branch, and returns the condition for taking it.
x86::CondCode emit_local_branch_flags(const R4300::precomp_instr &instr, LocalBranchKind kind)
{
    auto &a = assembler();
    using enum LocalBranchKind;
    switch (kind)
    {
    case Eq:
        emit_equality_flags(instr);
        return x86::CondCode::kEqual;
    case Ne:
        emit_equality_flags(instr);
        return x86::CondCode::kNotEqual;
    case LtZero:
    case GeZero:
    case LeZero:
    case GtZero: {
        auto *rs = instr.f.i.rs;
        if (rs == R4300::g_state.reg)
        {
            a.cmp(x86::eax, x86::eax); // ZF=1, SF=0, OF=0
        }
        else
        {
            const auto host = source_register(rs);
            a.test(host, host);
        }
        if (kind == LtZero) return x86::CondCode::kSignedLT;
        if (kind == GeZero) return x86::CondCode::kSignedGE;
        if (kind == LeZero) return x86::CondCode::kSignedLE;
        return x86::CondCode::kSignedGT;
    }
    case Bc1f:
        emit_check_cop1_unusable(instr);
        a.test(state_mem(&R4300::g_state.FCR31, 4), 0x800000);
        return x86::CondCode::kEqual;
    case Bc1t:
        emit_check_cop1_unusable(instr);
        a.test(state_mem(&R4300::g_state.FCR31, 4), 0x800000);
        return x86::CondCode::kNotEqual;
    }
    std::unreachable();
}

void emit_branch_condition(const R4300::precomp_instr &instr, LocalBranchKind kind)
{
    assembler().set(emit_local_branch_flags(instr, kind), branch_result_reg.r8());
}

void emit_local_branch(const R4300::precomp_instr &instr, LocalBranchKind kind, bool likely)
{
    auto &a = assembler();
    const uint32_t taken = instr.addr + 4 + instr.f.i.immediate * 4;
    const uint32_t fallthrough = instr.addr + 8;
    const bool nop = delay_slot_opcode(instr) == R4300::InstructionOpcode::NOP;
    const bool annul = likely && !nop;
    const auto branch_index = g_fragment.index_of(instr);
    const auto &slot_plan = g_fragment.plan(branch_index + 1);
    // `b` is a BEQ that compares a register with itself, so there's no target to select.
    if (kind == LocalBranchKind::Eq && instr.f.i.rs == instr.f.i.rt && !g_codegeni.active_run && !slot_plan.loop_linked)
    {
        const auto before_slot = current_registers();
        emit_flagged_delay_slot(instr);
        a.mov(x86::r8d, fallthrough);
        emit_count_from(x86::r8d);
        emit_branch_interrupt_check(taken, x86::r8d);
        jmp_with_registers(taken, slot_plan.loop >= 0);
        // The code behind a likely branch expects the registers of an annulled delay slot.
        if (annul) set_current_registers(before_slot);
        return;
    }
    const auto taken_cond = emit_local_branch_flags(instr, kind);
    if (g_codegeni.active_run)
    {
        if (nop)
        {
            emit_flagged_delay_slot(instr);
            emit_coalesced_exit(instr, taken, fallthrough, negate(taken_cond));
        }
        else
        {
            a.set(taken_cond, branch_result_reg.r8());
            emit_flagged_delay_slot(instr);
            emit_branch_test(instr);
        }
        return;
    }

    if (annul && !slot_plan.loop_linked)
    {
        const auto annulled = code_label();
        a.j(negate(taken_cond), annulled);
        const auto before_slot = current_registers();
        emit_flagged_delay_slot(instr);
        a.mov(x86::r8d, fallthrough);
        emit_count_from(x86::r8d);
        emit_branch_interrupt_check(taken, x86::r8d);
        jmp_with_registers(taken, slot_plan.loop >= 0);

        bind(annulled);
        set_current_registers(before_slot);
        a.mov(x86::r8d, instr.addr);
        emit_count_from(x86::r8d);
        emit_branch_interrupt_check(fallthrough, x86::r8d);
        emit_fallthrough(fallthrough);
        return;
    }

    const auto join = code_label();
    // Select the guest PC while the comparison flags are live. R12 survives
    // register allocation and helper calls made by the delay slot.
    a.mov(x86::r12d, fallthrough);
    if (annul)
    {
        const auto execute = code_label();
        a.j(taken_cond, execute);
        write_back_registers_for_call();
        a.mov(x86::r8d, instr.addr);
        a.jmp(join);
        bind(execute);
        a.mov(x86::r12d, taken);
    }
    else
    {
        const auto displacement = static_cast<int32_t>(taken - fallthrough);
        if (displacement >= -128 && displacement <= 127)
            lea_reg32_reg32_imm32(x86::r8, x86::r12, displacement);
        else
            a.mov(x86::r8d, taken);
        a.cmov(taken_cond, x86::r12d, x86::r8d);
        if (likely)
        {
            a.mov(x86::r8d, fallthrough);
            lea_reg32_reg32_imm32(x86::r9, x86::r8, -8);
            a.cmov(negate(taken_cond), x86::r8d, x86::r9d);
        }
    }

    emit_flagged_delay_slot(instr);

    if (slot_plan.loop_linked)
    {
        const LoopExit loop{
            .kind = kind,
            .taken = taken,
            .fallthrough = fallthrough,
            .first = g_fragment.start + slot_plan.loop,
            .branch = branch_index,
            .annul = annul,
        };
        clean_registers(g_fragment.plan(loop.first).entry);
        if (!likely || annul) a.mov(x86::r8d, fallthrough);
        if (annul) bind(join);
        if (can_emit_fast_countdown_loop(loop.first, loop.branch))
            emit_loop_exit_with_countdown(loop);
        else
            emit_loop_exit(loop);
        return;
    }

    // Count in scratch R8, since EAX can carry a guest value.
    if (!likely) a.mov(x86::r8d, fallthrough);
    emit_count_from(x86::r8d);
    emit_selected_exit(taken, fallthrough, x86::r8d, slot_plan.loop >= 0);
}

void emit_branch_test(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    const uint32_t taken_addr = instr.addr + 4 + instr.f.i.immediate * 4;
    const uint32_t fallthrough_addr = instr.addr + 8;
    if (g_codegeni.active_run)
    {
        a.test(branch_result_reg.r8(), branch_result_reg.r8());
        emit_coalesced_exit(instr, taken_addr, fallthrough_addr, x86::CondCode::kEqual);
        return;
    }

    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    a.mov(x86::r12d, fallthrough_addr);
    a.mov(x86::edx, taken_addr);
    a.cmovne(x86::r12d, x86::edx);
    emit_selected_exit(taken_addr, fallthrough_addr, x86::eax);
}

void emit_branch_test_out(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    const auto skip = code_label();
    a.je(skip);
    emit_jump_out_to(instr, instr.addr + 4 + instr.f.i.immediate * 4);

    bind(skip);
    emit_check_interrupt_out(instr.addr + 8);
    emit_fallthrough(instr.addr + 8);
}

void emit_branch_test_idle(const R4300::precomp_instr &)
{
    auto &a = assembler();
    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    const auto skip = code_label();
    a.short_().je(skip);

    emit_idle_count_advance();

    bind(skip);
}

void emit_likely_branch_test(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    flush_registers();
    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    const auto skip = code_label();
    a.je(skip);
    emit_delay_slot(instr);
    emit_check_interrupt_out(instr.addr + 4 + instr.f.i.immediate * 4);
    jmp(instr.addr + 4 + instr.f.i.immediate * 4);

    bind(skip);
    emit_update_count(instr.addr);
    emit_check_interrupt_out(instr.addr + 8);
    emit_fallthrough(instr.addr + 8);
}

void emit_likely_branch_test_out(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    flush_registers();
    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    const auto skip = code_label();
    a.je(skip);
    emit_delay_slot(instr);
    emit_jump_out_to(instr, instr.addr + 4 + instr.f.i.immediate * 4);

    bind(skip);
    emit_update_count(instr.addr);
    emit_check_interrupt_out(instr.addr + 8);
    emit_fallthrough(instr.addr + 8);
}
} // namespace Core::Dynarec
