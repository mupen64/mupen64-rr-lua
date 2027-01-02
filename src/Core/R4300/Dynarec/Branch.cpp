/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <Core.hpp>
#include <R4300/BlockCache.hpp>
#include <R4300/Ops.hpp>
#include <R4300/x86_64/RegCache.hpp>

#include <cstdint>

namespace Core::Dynarec
{
bool can_compile_jump(const R4300::precomp_block &block, uint32_t addr)
{
    // The delay slot would be in a page that the block doesn't get invalidated by.
    const bool leaves_page = addr == block.end - 4 && block.start != 0xa4000000 && !R4300::can_leave_page(block);
    return g_params->cfg->is_compiled_jump_enabled && !leaves_page;
}

bool can_compile_jump(const R4300::precomp_instr &instr)
{
    return can_compile_jump(*g_fragment.block, static_cast<uint32_t>(instr.addr));
}

template <LocalBranchKind Kind> static void emit_condition(const R4300::precomp_instr &instr)
{
    emit_branch_condition(instr, Kind);
}

template <void (*Fallback)(), Emitter... Emit> static void emit_branch(const R4300::precomp_instr &instr)
{
    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(Fallback), 1);
        return;
    }
    (Emit(instr), ...);
}

template <void (*Fallback)(), LocalBranchKind Kind, bool Likely>
static void emit_local_branch_op(const R4300::precomp_instr &instr)
{
    if (can_compile_jump(instr))
        emit_local_branch(instr, Kind, Likely);
    else
        emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(Fallback), 1);
}

void emit_bc1f(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BC1F, LocalBranchKind::Bc1f, false>(instr);
}

void emit_bc1f_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BC1F_OUT, emit_condition<LocalBranchKind::Bc1f>, emit_delay_slot, emit_branch_test_out>(instr);
}

void emit_bc1f_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BC1F_IDLE, emit_condition<LocalBranchKind::Bc1f>, emit_branch_test_idle, emit_bc1f>(instr);
}

void emit_bc1t(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BC1T, LocalBranchKind::Bc1t, false>(instr);
}

void emit_bc1t_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BC1T_OUT, emit_condition<LocalBranchKind::Bc1t>, emit_delay_slot, emit_branch_test_out>(instr);
}

void emit_bc1t_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BC1T_IDLE, emit_condition<LocalBranchKind::Bc1t>, emit_branch_test_idle, emit_bc1t>(instr);
}

void emit_bc1fl(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BC1FL, LocalBranchKind::Bc1f, true>(instr);
}

void emit_bc1fl_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BC1FL_OUT, emit_condition<LocalBranchKind::Bc1f>, emit_likely_branch_test_out>(instr);
}

void emit_bc1fl_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BC1FL_IDLE, emit_condition<LocalBranchKind::Bc1f>, emit_branch_test_idle, emit_bc1fl>(instr);
}

void emit_bc1tl(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BC1TL, LocalBranchKind::Bc1t, true>(instr);
}

void emit_bc1tl_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BC1TL_OUT, emit_condition<LocalBranchKind::Bc1t>, emit_likely_branch_test_out>(instr);
}

void emit_bc1tl_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BC1TL_IDLE, emit_condition<LocalBranchKind::Bc1t>, emit_branch_test_idle, emit_bc1tl>(instr);
}
void emit_bltz(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BLTZ, LocalBranchKind::LtZero, false>(instr);
}

void emit_bltz_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZ_OUT, emit_condition<LocalBranchKind::LtZero>, emit_delay_slot, emit_branch_test_out>(instr);
}

void emit_bltz_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZ_IDLE, emit_condition<LocalBranchKind::LtZero>, emit_branch_test_idle, emit_bltz>(instr);
}

void emit_bgez(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BGEZ, LocalBranchKind::GeZero, false>(instr);
}

void emit_bgez_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZ_OUT, emit_condition<LocalBranchKind::GeZero>, emit_delay_slot, emit_branch_test_out>(instr);
}

void emit_bgez_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZ_IDLE, emit_condition<LocalBranchKind::GeZero>, emit_branch_test_idle, emit_bgez>(instr);
}

void emit_bltzl(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BLTZL, LocalBranchKind::LtZero, true>(instr);
}

void emit_bltzl_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZL_OUT, emit_condition<LocalBranchKind::LtZero>, emit_likely_branch_test_out>(instr);
}

void emit_bltzl_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZL_IDLE, emit_condition<LocalBranchKind::LtZero>, emit_branch_test_idle, emit_bltzl>(instr);
}

void emit_bgezl(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BGEZL, LocalBranchKind::GeZero, true>(instr);
}

void emit_bgezl_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZL_OUT, emit_condition<LocalBranchKind::GeZero>, emit_likely_branch_test_out>(instr);
}

void emit_bgezl_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZL_IDLE, emit_condition<LocalBranchKind::GeZero>, emit_branch_test_idle, emit_bgezl>(instr);
}

void emit_bltzal(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZAL, emit_condition<LocalBranchKind::LtZero>, emit_branchlink, emit_delay_slot,
        emit_branch_test>(instr);
}

void emit_bltzal_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZAL_OUT, emit_condition<LocalBranchKind::LtZero>, emit_branchlink, emit_delay_slot,
        emit_branch_test_out>(instr);
}

void emit_bltzal_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZAL_IDLE, emit_condition<LocalBranchKind::LtZero>, emit_branchlink, emit_branch_test_idle,
        emit_bltzal>(instr);
}

void emit_bgezal(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZAL, emit_condition<LocalBranchKind::GeZero>, emit_branchlink, emit_delay_slot,
        emit_branch_test>(instr);
}

void emit_bgezal_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZAL_OUT, emit_condition<LocalBranchKind::GeZero>, emit_branchlink, emit_delay_slot,
        emit_branch_test_out>(instr);
}

void emit_bgezal_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZAL_IDLE, emit_condition<LocalBranchKind::GeZero>, emit_branchlink, emit_branch_test_idle,
        emit_bgezal>(instr);
}

void emit_bltzall(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZALL, emit_condition<LocalBranchKind::LtZero>, emit_branchlink, emit_likely_branch_test>(
        instr);
}

void emit_bltzall_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZALL_OUT, emit_condition<LocalBranchKind::LtZero>, emit_branchlink,
        emit_likely_branch_test_out>(instr);
}

void emit_bltzall_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLTZALL_IDLE, emit_condition<LocalBranchKind::LtZero>, emit_branchlink, emit_branch_test_idle,
        emit_bltzall>(instr);
}

void emit_bgezall(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZALL, emit_condition<LocalBranchKind::GeZero>, emit_branchlink, emit_likely_branch_test>(
        instr);
}

void emit_bgezall_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZALL_OUT, emit_condition<LocalBranchKind::GeZero>, emit_branchlink,
        emit_likely_branch_test_out>(instr);
}

void emit_bgezall_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGEZALL_IDLE, emit_condition<LocalBranchKind::GeZero>, emit_branchlink, emit_branch_test_idle,
        emit_bgezall>(instr);
}
template <void (*Fallback)(), bool NotEqual, bool Likely>
static void emit_local_equality(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<Fallback, NotEqual ? LocalBranchKind::Ne : LocalBranchKind::Eq, Likely>(instr);
}

void emit_beq(const R4300::precomp_instr &instr)
{
    emit_local_equality<R4300::BEQ, false, false>(instr);
}

void emit_beq_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BEQ_OUT, emit_condition<LocalBranchKind::Eq>, emit_delay_slot, emit_branch_test_out>(instr);
}

void emit_beq_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BEQ_IDLE, emit_condition<LocalBranchKind::Eq>, emit_branch_test_idle, emit_beq>(instr);
}

void emit_bne(const R4300::precomp_instr &instr)
{
    emit_local_equality<R4300::BNE, true, false>(instr);
}

void emit_bne_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BNE_OUT, emit_condition<LocalBranchKind::Ne>, emit_delay_slot, emit_branch_test_out>(instr);
}

void emit_bne_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BNE_IDLE, emit_condition<LocalBranchKind::Ne>, emit_branch_test_idle, emit_bne>(instr);
}

void emit_blez(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BLEZ, LocalBranchKind::LeZero, false>(instr);
}

void emit_blez_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLEZ_OUT, emit_condition<LocalBranchKind::LeZero>, emit_delay_slot, emit_branch_test_out>(instr);
}

void emit_blez_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLEZ_IDLE, emit_condition<LocalBranchKind::LeZero>, emit_branch_test_idle, emit_blez>(instr);
}

void emit_bgtz(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BGTZ, LocalBranchKind::GtZero, false>(instr);
}

void emit_bgtz_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGTZ_OUT, emit_condition<LocalBranchKind::GtZero>, emit_delay_slot, emit_branch_test_out>(instr);
}

void emit_bgtz_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGTZ_IDLE, emit_condition<LocalBranchKind::GtZero>, emit_branch_test_idle, emit_bgtz>(instr);
}

void emit_beql(const R4300::precomp_instr &instr)
{
    emit_local_equality<R4300::BEQL, false, true>(instr);
}

void emit_beql_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BEQL_OUT, emit_condition<LocalBranchKind::Eq>, emit_likely_branch_test_out>(instr);
}

void emit_beql_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BEQL_IDLE, emit_condition<LocalBranchKind::Eq>, emit_branch_test_idle, emit_beql>(instr);
}

void emit_bnel(const R4300::precomp_instr &instr)
{
    emit_local_equality<R4300::BNEL, true, true>(instr);
}

void emit_bnel_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BNEL_OUT, emit_condition<LocalBranchKind::Ne>, emit_likely_branch_test_out>(instr);
}

void emit_bnel_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BNEL_IDLE, emit_condition<LocalBranchKind::Ne>, emit_branch_test_idle, emit_bnel>(instr);
}

void emit_blezl(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BLEZL, LocalBranchKind::LeZero, true>(instr);
}

void emit_blezl_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLEZL_OUT, emit_condition<LocalBranchKind::LeZero>, emit_likely_branch_test_out>(instr);
}

void emit_blezl_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BLEZL_IDLE, emit_condition<LocalBranchKind::LeZero>, emit_branch_test_idle, emit_blezl>(instr);
}

void emit_bgtzl(const R4300::precomp_instr &instr)
{
    emit_local_branch_op<R4300::BGTZL, LocalBranchKind::GtZero, true>(instr);
}

void emit_bgtzl_out(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGTZL_OUT, emit_condition<LocalBranchKind::GtZero>, emit_likely_branch_test_out>(instr);
}

void emit_bgtzl_idle(const R4300::precomp_instr &instr)
{
    emit_branch<R4300::BGTZL_IDLE, emit_condition<LocalBranchKind::GtZero>, emit_branch_test_idle, emit_bgtzl>(instr);
}
} // namespace Core::Dynarec
