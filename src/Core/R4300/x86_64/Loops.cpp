/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Emitters.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <Core.hpp>
#include <cassert>
#include <cstdint>
#include <cstring>

namespace Core::Dynarec
{
bool is_loop_fast_safe_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case NOP:
    case SYNC:
    case CACHE:
    case ADD:
    case ADDU:
    case SUB:
    case SUBU:
    case ADDI:
    case ADDIU:
    case DADD:
    case DADDU:
    case DSUB:
    case DSUBU:
    case DADDI:
    case DADDIU:
    case AND:
    case OR:
    case XOR:
    case NOR:
    case ANDI:
    case ORI:
    case XORI:
    case LUI:
    case SLL:
    case SRL:
    case SRA:
    case SLLV:
    case SRLV:
    case SRAV:
    case DSLL:
    case DSRL:
    case DSRA:
    case DSLL32:
    case DSRL32:
    case DSRA32:
    case DSLLV:
    case DSRLV:
    case DSRAV:
    case SLT:
    case SLTU:
    case SLTI:
    case SLTIU:
    case MULT:
    case MULTU:
    case DIV:
    case DIVU:
    case DMULTU:
    case MFHI:
    case MFLO:
    case MTHI:
    case MTLO:
    case LB:
    case LH:
    case LW:
    case LBU:
    case LHU:
    case LWU:
    case LD:
    case SB:
    case SH:
    case SW:
    case SD:
        return true;
    case LWC1:
    case LDC1:
    case SWC1:
    case SDC1:
    case MFC1:
    case MTC1:
    case DMFC1:
    case DMTC1:
    case CFC1:
    case ADD_S:
    case SUB_S:
    case MUL_S:
    case DIV_S:
    case SQRT_S:
    case ABS_S:
    case MOV_S:
    case NEG_S:
    case CVT_D_S:
    case CVT_S_W:
    case CVT_D_W:
    case CVT_S_L:
    case CVT_D_L:
    case TRUNC_W_S:
    case CVT_W_S:
    case C_F_S:
    case C_UN_S:
    case C_EQ_S:
    case C_UEQ_S:
    case C_OLT_S:
    case C_ULT_S:
    case C_OLE_S:
    case C_ULE_S:
    case C_SF_S:
    case C_NGLE_S:
    case C_SEQ_S:
    case C_NGL_S:
    case C_LT_S:
    case C_NGE_S:
    case C_LE_S:
    case C_NGT_S:
    case ADD_D:
    case SUB_D:
    case MUL_D:
    case DIV_D:
    case SQRT_D:
    case ABS_D:
    case MOV_D:
    case NEG_D:
    case TRUNC_W_D:
    case CVT_W_D:
    case C_F_D:
    case C_UN_D:
    case C_EQ_D:
    case C_UEQ_D:
    case C_OLT_D:
    case C_ULT_D:
    case C_OLE_D:
    case C_ULE_D:
    case C_SF_D:
    case C_NGLE_D:
    case C_SEQ_D:
    case C_NGL_D:
    case C_LT_D:
    case C_NGE_D:
    case C_LE_D:
    case C_NGT_D:
        return !g_params->cfg->float_exception_emulation;
    case CVT_S_D:
        return !g_params->cfg->float_exception_emulation && !g_params->cfg->wii_vc_emulation;
    default:
        return false;
    }
}

bool can_emit_fast_countdown_loop(int32_t taken_idx, int32_t branch_idx)
{
    if (g_ctx.tl_active && g_ctx.tl_active()) return false;
    if (branch_idx <= taken_idx || branch_idx - taken_idx > 20) return false;
    // Check body instructions [taken_idx, branch_idx) and the delay slot at branch_idx + 1.
    for (int32_t i = taken_idx; i < branch_idx; ++i)
    {
        if (!is_loop_fast_safe_opcode(R4300::identify_opcode(static_cast<uint32_t>(g_fragment.source[i]))))
            return false;
    }
    const auto ds_op = R4300::identify_opcode(static_cast<uint32_t>(g_fragment.source[branch_idx + 1]));
    return is_loop_fast_safe_opcode(ds_op);
}

static void emit_gen_interrupt()
{
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(x86::rax);
}

// Updates Count behind a loop, leaving it in R8, and handles interrupts. Without the delay slot, the registers have
// already been written back, and no longer are the ones that the loop expects.
static void emit_loop_interrupt_check(const LoopExit &loop)
{
    auto &a = assembler();
    // Count in scratch R8 so even EAX can carry a guest value around the loop.
    emit_count_from(x86::r8d);
    a.mov(state_mem(&R4300::g_state.last_addr, 4), x86::r12d);
    a.cmp(x86::r8d, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto interrupt = code_label();
    a.jae(interrupt);
    const SlowPath path{interrupt};
    const auto deliver = code_label();
    if (loop.annul)
    {
        emit_compare_destination(loop.taken, loop.fallthrough);
        a.jne(deliver);
    }
    write_back_registers_for_call();
    if (loop.annul) bind(deliver);
    emit_set_pc(x86::r12d);
    emit_gen_interrupt();
    reload_registers_after_call();
    a.mov(x86::r8d, state_mem(&R4300::Count(), 4));
}

void emit_loop_exit(const LoopExit &loop)
{
    emit_loop_interrupt_check(loop);
    emit_compare_destination(loop.taken, loop.fallthrough);
    je_loop_body(g_fragment.code_offset(loop.first));
    // Only fallthrough reaches here.
    if (loop.annul) set_current_registers({});
    clean_registers();
    emit_fallthrough(loop.fallthrough);
}

static void emit_countdown_delay_slot(int32_t index)
{
    g_codegeni.delay_slot_flag_pending = true;
    emit_planned_instruction(index);
    g_codegeni.delay_slot_flag_pending = false;
}

// Leaves Count in R10.
static void emit_count_from_countdown(uint32_t elapsed)
{
    auto &a = assembler();
    a.mov(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.sub(x86::r10d, x86::r12d);
    if (elapsed) a.add(x86::r10d, static_cast<int32_t>(elapsed));
    a.mov(state_mem(&R4300::Count(), 4), x86::r10d);
}

void emit_loop_exit_with_countdown(const LoopExit &loop)
{
    auto &a = assembler();
    auto *const saved_dst = g_recomp.dst;
    const uint32_t saved_src = g_recomp.src;
    const auto &entry = g_fragment.plan(loop.first).entry;
    const auto &branch_plan = g_fragment.plan(loop.branch);
    const int32_t slot = loop.branch + 1;
    const uint32_t body_delta = (loop.fallthrough - loop.taken) >> 1;
    const uint32_t exit_delta = loop.annul ? body_delta - 4 : body_delta;

    // First iteration uses the normal Count/last_addr update and interrupt check.
    emit_loop_interrupt_check(loop);

    const auto exit = code_label();
    const auto fallthrough = code_label();
    const auto loop_slow = code_label();
    const auto loop_fast = code_label();

    emit_compare_destination(loop.taken, loop.fallthrough);
    a.jne(fallthrough);
    a.mov(x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.sub(x86::r12d, x86::r8d);
    a.ja(loop_fast);
    bind(loop_slow);
    jmp_loop_body(g_fragment.code_offset(loop.first));

    bind(fallthrough);
    if (loop.annul) set_current_registers({});
    clean_registers();
    a.jmp(exit);

    // Emit a copy of the loop with R12 holding remaining cycles until next_interrupt. It can use the same registers.
    a.align(asmjit::AlignMode::kCode, 16);
    bind(loop_fast);
    set_current_registers(entry);
    g_codegeni.loop_countdown_addr = loop.taken;
    for (int32_t i = loop.first; i < loop.branch; ++i) emit_planned_instruction(i);

    g_recomp.dst = &g_fragment.instruction(loop.branch);
    g_recomp.src = static_cast<uint32_t>(g_fragment.source[loop.branch]);
    enter_instruction(branch_plan);
    begin_operands(branch_plan);
    const auto taken_cond = emit_local_branch_flags(loop.kind);
    const auto exit_fast = code_label();
    a.j(negate(taken_cond), exit_fast);

    const auto before_slot = current_registers();
    emit_countdown_delay_slot(slot);
    clean_registers(entry);
    a.sub(x86::r12d, static_cast<int32_t>(body_delta));
    a.ja(loop_fast);
    const auto interrupt = code_label();
    a.jmp(interrupt);
    {
        const SlowPath path{interrupt};
        emit_count_from_countdown(0);
        a.mov(state_mem(&R4300::g_state.last_addr, 4), loop.taken);
        write_back_registers_for_call();
        emit_set_pc(loop.taken);
        emit_gen_interrupt();
        reload_registers_after_call();
        a.mov(x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
        a.sub(x86::r12d, state_mem(&R4300::Count(), 4));
        a.ja(loop_fast);
        a.jmp(loop_slow);
    }

    // Exit path stays in .text so any delay-slot memory instruction can emit its own SlowPath.
    bind(exit_fast);
    set_current_registers(before_slot);
    if (!loop.annul) emit_countdown_delay_slot(slot);
    clean_registers();
    emit_count_from_countdown(exit_delta);
    a.mov(state_mem(&R4300::g_state.last_addr, 4), loop.fallthrough);
    a.cmp(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto exit_interrupt = code_label();
    a.jae(exit_interrupt);
    {
        const SlowPath path{exit_interrupt};
        emit_set_pc(loop.fallthrough);
        emit_gen_interrupt();
        reload_registers_after_call();
    }
    // Both ways out end with the same registers.
    bind(exit);
    if (loop.annul) set_current_registers({});
    emit_fallthrough(loop.fallthrough);

    g_codegeni.loop_countdown_addr = 0;
    g_recomp.dst = saved_dst;
    g_recomp.src = saved_src;
}
} // namespace Core::Dynarec
