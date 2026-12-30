/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <Core.hpp>
#include <R4300/BlockCache.hpp>
#include <R4300/Ops.hpp>

#include <cstdint>

namespace Core::Dynarec
{
bool can_compile_jump()
{
    const auto addr = g_recomp.dst->addr;
    const auto &block = *g_recomp.dst_block;
    // The delay slot would be in a page that the block doesn't get invalidated by.
    const bool leaves_page = addr == block.end - 4 && block.start != 0xa4000000 && !R4300::can_leave_page(block);
    return g_params->cfg->is_compiled_jump_enabled && !leaves_page;
}

template <void (*Fallback)(), void (*...Emit)()> static void emit_branch()
{
    if (!can_compile_jump())
    {
        emit_interpreter_call(reinterpret_cast<uintptr_t>(Fallback), 1);
        return;
    }
    (Emit(), ...);
}

template <void (*Fallback)(), LocalBranchKind Kind, bool Likely> static void emit_local_branch_op()
{
#if defined(_M_X64) || defined(__x86_64__)
    if (can_compile_jump())
        emit_local_branch(Kind, Likely);
    else
        emit_interpreter_call(reinterpret_cast<uintptr_t>(Fallback), 1);
#else
    auto emit_cmp = [] {
        if constexpr (Kind == LocalBranchKind::Eq)
            emit_beq_test();
        else if constexpr (Kind == LocalBranchKind::Ne)
            emit_bne_test();
        else if constexpr (Kind == LocalBranchKind::LtZero)
            emit_bltz_test();
        else if constexpr (Kind == LocalBranchKind::GeZero)
            emit_bgez_test();
        else if constexpr (Kind == LocalBranchKind::LeZero)
            emit_blez_test();
        else if constexpr (Kind == LocalBranchKind::GtZero)
            emit_bgtz_test();
        else if constexpr (Kind == LocalBranchKind::Bc1f)
            emit_bc1f_test();
        else if constexpr (Kind == LocalBranchKind::Bc1t)
            emit_bc1t_test();
    };
    if (!can_compile_jump())
    {
        emit_interpreter_call(reinterpret_cast<uintptr_t>(Fallback), 1);
        return;
    }
    if constexpr (Kind == LocalBranchKind::Bc1f || Kind == LocalBranchKind::Bc1t) emit_check_cop1_unusable();
    emit_cmp();
    if constexpr (Likely)
    {
        flush_registers();
        emit_likely_branch_test();
    }
    else
    {
        emit_delay_slot();
        emit_branch_test();
    }
#endif
}

void emit_bc1f()
{
    emit_local_branch_op<R4300::BC1F, LocalBranchKind::Bc1f, false>();
}

void emit_bc1f_out()
{
    emit_branch<R4300::BC1F_OUT, emit_check_cop1_unusable, emit_bc1f_test, emit_delay_slot, emit_branch_test_out>();
}

void emit_bc1f_idle()
{
    emit_branch<R4300::BC1F_IDLE, emit_check_cop1_unusable, emit_bc1f_test, emit_branch_test_idle, emit_bc1f>();
}

void emit_bc1t()
{
    emit_local_branch_op<R4300::BC1T, LocalBranchKind::Bc1t, false>();
}

void emit_bc1t_out()
{
    emit_branch<R4300::BC1T_OUT, emit_check_cop1_unusable, emit_bc1t_test, emit_delay_slot, emit_branch_test_out>();
}

void emit_bc1t_idle()
{
    emit_branch<R4300::BC1T_IDLE, emit_check_cop1_unusable, emit_bc1t_test, emit_branch_test_idle, emit_bc1t>();
}

void emit_bc1fl()
{
    emit_local_branch_op<R4300::BC1FL, LocalBranchKind::Bc1f, true>();
}

void emit_bc1fl_out()
{
    emit_branch<R4300::BC1FL_OUT, emit_check_cop1_unusable, emit_bc1f_test, flush_registers,
        emit_likely_branch_test_out>();
}

void emit_bc1fl_idle()
{
    emit_branch<R4300::BC1FL_IDLE, emit_check_cop1_unusable, emit_bc1f_test, emit_branch_test_idle, emit_bc1fl>();
}

void emit_bc1tl()
{
    emit_local_branch_op<R4300::BC1TL, LocalBranchKind::Bc1t, true>();
}

void emit_bc1tl_out()
{
    emit_branch<R4300::BC1TL_OUT, emit_check_cop1_unusable, emit_bc1t_test, flush_registers,
        emit_likely_branch_test_out>();
}

void emit_bc1tl_idle()
{
    emit_branch<R4300::BC1TL_IDLE, emit_check_cop1_unusable, emit_bc1t_test, emit_branch_test_idle, emit_bc1tl>();
}
void emit_bltz()
{
    emit_local_branch_op<R4300::BLTZ, LocalBranchKind::LtZero, false>();
}

void emit_bltz_out()
{
    emit_branch<R4300::BLTZ_OUT, emit_bltz_test, emit_delay_slot, emit_branch_test_out>();
}

void emit_bltz_idle()
{
    emit_branch<R4300::BLTZ_IDLE, emit_bltz_test, emit_branch_test_idle, emit_bltz>();
}

void emit_bgez()
{
    emit_local_branch_op<R4300::BGEZ, LocalBranchKind::GeZero, false>();
}

void emit_bgez_out()
{
    emit_branch<R4300::BGEZ_OUT, emit_bgez_test, emit_delay_slot, emit_branch_test_out>();
}

void emit_bgez_idle()
{
    emit_branch<R4300::BGEZ_IDLE, emit_bgez_test, emit_branch_test_idle, emit_bgez>();
}

void emit_bltzl()
{
    emit_local_branch_op<R4300::BLTZL, LocalBranchKind::LtZero, true>();
}

void emit_bltzl_out()
{
    emit_branch<R4300::BLTZL_OUT, emit_bltz_test, flush_registers, emit_likely_branch_test_out>();
}

void emit_bltzl_idle()
{
    emit_branch<R4300::BLTZL_IDLE, emit_bltz_test, emit_branch_test_idle, emit_bltzl>();
}

void emit_bgezl()
{
    emit_local_branch_op<R4300::BGEZL, LocalBranchKind::GeZero, true>();
}

void emit_bgezl_out()
{
    emit_branch<R4300::BGEZL_OUT, emit_bgez_test, flush_registers, emit_likely_branch_test_out>();
}

void emit_bgezl_idle()
{
    emit_branch<R4300::BGEZL_IDLE, emit_bgez_test, emit_branch_test_idle, emit_bgezl>();
}

void emit_bltzal()
{
    emit_branch<R4300::BLTZAL, emit_bltz_test, emit_branchlink, emit_delay_slot, emit_branch_test>();
}

void emit_bltzal_out()
{
    emit_branch<R4300::BLTZAL_OUT, emit_bltz_test, emit_branchlink, emit_delay_slot, emit_branch_test_out>();
}

void emit_bltzal_idle()
{
    emit_branch<R4300::BLTZAL_IDLE, emit_bltz_test, emit_branchlink, emit_branch_test_idle, emit_bltzal>();
}

void emit_bgezal()
{
    emit_branch<R4300::BGEZAL, emit_bgez_test, emit_branchlink, emit_delay_slot, emit_branch_test>();
}

void emit_bgezal_out()
{
    emit_branch<R4300::BGEZAL_OUT, emit_bgez_test, emit_branchlink, emit_delay_slot, emit_branch_test_out>();
}

void emit_bgezal_idle()
{
    emit_branch<R4300::BGEZAL_IDLE, emit_bgez_test, emit_branchlink, emit_branch_test_idle, emit_bgezal>();
}

void emit_bltzall()
{
    emit_branch<R4300::BLTZALL, emit_bltz_test, emit_branchlink, flush_registers, emit_likely_branch_test>();
}

void emit_bltzall_out()
{
    emit_branch<R4300::BLTZALL_OUT, emit_bltz_test, emit_branchlink, flush_registers, emit_likely_branch_test_out>();
}

void emit_bltzall_idle()
{
    emit_branch<R4300::BLTZALL_IDLE, emit_bltz_test, emit_branchlink, emit_branch_test_idle, emit_bltzall>();
}

void emit_bgezall()
{
    emit_branch<R4300::BGEZALL, emit_bgez_test, emit_branchlink, flush_registers, emit_likely_branch_test>();
}

void emit_bgezall_out()
{
    emit_branch<R4300::BGEZALL_OUT, emit_bgez_test, emit_branchlink, flush_registers, emit_likely_branch_test_out>();
}

void emit_bgezall_idle()
{
    emit_branch<R4300::BGEZALL_IDLE, emit_bgez_test, emit_branchlink, emit_branch_test_idle, emit_bgezall>();
}
template <void (*Fallback)(), bool NotEqual, bool Likely> static void emit_local_equality()
{
    emit_local_branch_op<Fallback, NotEqual ? LocalBranchKind::Ne : LocalBranchKind::Eq, Likely>();
}

void emit_beq()
{
    emit_local_equality<R4300::BEQ, false, false>();
}

void emit_beq_out()
{
    emit_branch<R4300::BEQ_OUT, emit_beq_test, emit_delay_slot, emit_branch_test_out>();
}

void emit_beq_idle()
{
    emit_branch<R4300::BEQ_IDLE, emit_beq_test, emit_branch_test_idle, emit_beq>();
}

void emit_bne()
{
    emit_local_equality<R4300::BNE, true, false>();
}

void emit_bne_out()
{
    emit_branch<R4300::BNE_OUT, emit_bne_test, emit_delay_slot, emit_branch_test_out>();
}

void emit_bne_idle()
{
    emit_branch<R4300::BNE_IDLE, emit_bne_test, emit_branch_test_idle, emit_bne>();
}

void emit_blez()
{
    emit_local_branch_op<R4300::BLEZ, LocalBranchKind::LeZero, false>();
}

void emit_blez_out()
{
    emit_branch<R4300::BLEZ_OUT, emit_blez_test, emit_delay_slot, emit_branch_test_out>();
}

void emit_blez_idle()
{
    emit_branch<R4300::BLEZ_IDLE, emit_blez_test, emit_branch_test_idle, emit_blez>();
}

void emit_bgtz()
{
    emit_local_branch_op<R4300::BGTZ, LocalBranchKind::GtZero, false>();
}

void emit_bgtz_out()
{
    emit_branch<R4300::BGTZ_OUT, emit_bgtz_test, emit_delay_slot, emit_branch_test_out>();
}

void emit_bgtz_idle()
{
    emit_branch<R4300::BGTZ_IDLE, emit_bgtz_test, emit_branch_test_idle, emit_bgtz>();
}

void emit_beql()
{
    emit_local_equality<R4300::BEQL, false, true>();
}

void emit_beql_out()
{
    emit_branch<R4300::BEQL_OUT, emit_beq_test, flush_registers, emit_likely_branch_test_out>();
}

void emit_beql_idle()
{
    emit_branch<R4300::BEQL_IDLE, emit_beq_test, emit_branch_test_idle, emit_beql>();
}

void emit_bnel()
{
    emit_local_equality<R4300::BNEL, true, true>();
}

void emit_bnel_out()
{
    emit_branch<R4300::BNEL_OUT, emit_bne_test, flush_registers, emit_likely_branch_test_out>();
}

void emit_bnel_idle()
{
    emit_branch<R4300::BNEL_IDLE, emit_bne_test, emit_branch_test_idle, emit_bnel>();
}

void emit_blezl()
{
    emit_local_branch_op<R4300::BLEZL, LocalBranchKind::LeZero, true>();
}

void emit_blezl_out()
{
    emit_branch<R4300::BLEZL_OUT, emit_blez_test, flush_registers, emit_likely_branch_test_out>();
}

void emit_blezl_idle()
{
    emit_branch<R4300::BLEZL_IDLE, emit_blez_test, emit_branch_test_idle, emit_blezl>();
}

void emit_bgtzl()
{
    emit_local_branch_op<R4300::BGTZL, LocalBranchKind::GtZero, true>();
}

void emit_bgtzl_out()
{
    emit_branch<R4300::BGTZL_OUT, emit_bgtz_test, flush_registers, emit_likely_branch_test_out>();
}

void emit_bgtzl_idle()
{
    emit_branch<R4300::BGTZL_IDLE, emit_bgtz_test, emit_branch_test_idle, emit_bgtzl>();
}
} // namespace Core::Dynarec
