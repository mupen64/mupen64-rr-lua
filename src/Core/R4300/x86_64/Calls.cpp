/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Emitters.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <cassert>
#include <cstdint>
#include <cstring>

namespace Core::Dynarec
{
void emit_debug(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    // flush_registers();
    a.mov(state_mem(&g_codegeni.eax, 8), x86::rax);
    a.mov(state_mem(&g_codegeni.ebx, 8), x86::rbx);
    a.mov(state_mem(&g_codegeni.ecx, 8), x86::rcx);
    a.mov(state_mem(&g_codegeni.edx, 8), x86::rdx);
    a.mov(state_mem(&g_codegeni.esp, 8), x86::rsp);
    a.mov(state_mem(&g_codegeni.ebp, 8), x86::rbp);
    a.mov(state_mem(&g_codegeni.esi, 8), x86::rsi);
    a.mov(state_mem(&g_codegeni.edi, 8), x86::rdi);

    emit_set_pc(static_cast<uint32_t>(instr.addr));
    a.mov(state_mem(&R4300::g_state.vr_op, 4), (uintptr_t)(instr.src));
    mov_reg64_imm64(x86::rax, (uintptr_t)debug);
    call_reg64(x86::rax);

    a.mov(x86::rax, state_mem(&g_codegeni.eax, 8));
    a.mov(x86::rbx, state_mem(&g_codegeni.ebx, 8));
    a.mov(x86::rcx, state_mem(&g_codegeni.ecx, 8));
    a.mov(x86::rdx, state_mem(&g_codegeni.edx, 8));
    a.mov(x86::rsp, state_mem(&g_codegeni.esp, 8));
    a.mov(x86::rbp, state_mem(&g_codegeni.ebp, 8));
    a.mov(x86::rsi, state_mem(&g_codegeni.esi, 8));
    a.mov(x86::rdi, state_mem(&g_codegeni.edi, 8));
}

// Tells the helpers which instruction to interpret.
void emit_prepare_interpreter_call(const R4300::precomp_instr &instr, uintptr_t handler)
{
    emit_set_pc(static_cast<uint32_t>(instr.addr));
    assembler().mov(state_mem(&g_state.runtime.interpreter_call.word, 4), instr.src);
    mov_m64_imm64(&g_state.runtime.interpreter_call.handler, handler);
}

void emit_interpreter_call(const R4300::precomp_instr &instr, uintptr_t handler, int32_t jump)
{
    flush_registers();
    emit_prepare_interpreter_call(instr, handler);
    if (jump) mov_m64_imm64(&g_state.runtime.block, reinterpret_cast<uintptr_t>(g_fragment.block));
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(jump ? run_interpreted_branch : run_interpreter_call));
    call_reg64(x86::rax);
    if (jump) assembler().ud2();
}

void emit_count_from(const x86::Gp &count)
{
    auto &a = assembler();
    a.sub(count, state_mem(&R4300::g_state.last_addr, 4));
    a.shr(count, 1);
    a.add(count, state_mem(&R4300::Count(), 4));
    a.mov(state_mem(&R4300::Count(), 4), count);
}

void emit_update_count(uint32_t addr)
{
    assembler().mov(x86::eax, addr);
    emit_count_from(x86::eax);
}

void emit_ni(const R4300::precomp_instr &)
{
}

void emit_reserved(const R4300::precomp_instr &instr)
{
    emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(R4300::RESERVED), 0);
}

void emit_nop(const R4300::precomp_instr &)
{
}

void emit_call_sync_before()
{
    auto &a = assembler();
    if (g_codegeni.loop_countdown_addr)
    {
        a.mov(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
        a.sub(x86::r10d, x86::r12d);
        a.mov(state_mem(&R4300::Count(), 4), x86::r10d);
        a.mov(state_mem(&R4300::g_state.last_addr, 4), g_codegeni.loop_countdown_addr);
    }
    if (g_codegeni.delay_slot_flag_pending) a.mov(state_mem(&R4300::g_state.delay_slot, 1), 1);
}

void emit_call_sync_after()
{
    auto &a = assembler();
    if (g_codegeni.delay_slot_flag_pending) a.mov(state_mem(&R4300::g_state.delay_slot, 1), 0);
    if (!g_codegeni.loop_countdown_addr) return;
    // Clamp remaining cycles to 0 if the call scheduled an interrupt at or before Count().
    a.xor_(x86::r10d, x86::r10d);
    a.mov(x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.sub(x86::r12d, state_mem(&R4300::Count(), 4));
    a.cmovbe(x86::r12d, x86::r10d);
}

void emit_jump_cop1_unusable()
{
    auto &a = assembler();
    const auto &entry = memory_helpers().cop1_unusable;
    if (entry)
    {
        a.jmp(state_mem(&entry, 8));
        return;
    }
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(R4300::raise_cop1_unusable));
    call_reg64(x86::rax);
    a.ud2();
}

void emit_slow_path_call(const R4300::precomp_instr &instr, uintptr_t function)
{
    write_back_registers_for_call();
    emit_call_sync_before();
    emit_set_pc(static_cast<uint32_t>(instr.addr));
    mov_reg64_imm64(x86::rax, function);
    call_reg64(x86::rax);
    reload_registers_after_call();
    emit_call_sync_after();
}

void emit_check_cop1_unusable(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    if (current_registers().cop1_checked) return;
    auto checked = current_registers();
    checked.cop1_checked = true;
    set_current_registers(checked);

    // CU1 lives in the high byte of the little-endian Status register.
    // Keep cached GPRs alive on the fast path; flush only if raising the exception.
    a.test(state_mem(reinterpret_cast<const unsigned char *>(&R4300::Status()) + 3, 1),
        static_cast<uint8_t>(R4300::cop1_usable_mask >> 24));
    const auto slow = code_label();
    a.je(slow);
    const SlowPath path{slow};

    emit_slow_path_call(instr, reinterpret_cast<uintptr_t>(R4300::raise_cop1_unusable));
}

void emit_cache(const R4300::precomp_instr &)
{
}
} // namespace Core::Dynarec
