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
#ifdef INTERPRET_BC1F
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1F), 1);
#else
    emit_local_branch_op<R4300::BC1F, LocalBranchKind::Bc1f, false>();
#endif
}

void emit_bc1f_out()
{
#ifdef INTERPRET_BC1F_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1F_OUT), 1);
#else
    emit_branch<R4300::BC1F_OUT, emit_check_cop1_unusable, emit_bc1f_test, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_bc1f_idle()
{
#ifdef INTERPRET_BC1F_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1F_IDLE), 1);
#else
    emit_branch<R4300::BC1F_IDLE, emit_check_cop1_unusable, emit_bc1f_test, emit_branch_test_idle, emit_bc1f>();
#endif
}

void emit_bc1t()
{
#ifdef INTERPRET_BC1T
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1T), 1);
#else
    emit_local_branch_op<R4300::BC1T, LocalBranchKind::Bc1t, false>();
#endif
}

void emit_bc1t_out()
{
#ifdef INTERPRET_BC1T_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1T_OUT), 1);
#else
    emit_branch<R4300::BC1T_OUT, emit_check_cop1_unusable, emit_bc1t_test, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_bc1t_idle()
{
#ifdef INTERPRET_BC1T_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1T_IDLE), 1);
#else
    emit_branch<R4300::BC1T_IDLE, emit_check_cop1_unusable, emit_bc1t_test, emit_branch_test_idle, emit_bc1t>();
#endif
}

void emit_bc1fl()
{
#ifdef INTERPRET_BC1FL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1FL), 1);
#else
    emit_local_branch_op<R4300::BC1FL, LocalBranchKind::Bc1f, true>();
#endif
}

void emit_bc1fl_out()
{
#ifdef INTERPRET_BC1FL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1FL_OUT), 1);
#else
    emit_branch<R4300::BC1FL_OUT, emit_check_cop1_unusable, emit_bc1f_test, flush_registers,
        emit_likely_branch_test_out>();
#endif
}

void emit_bc1fl_idle()
{
#ifdef INTERPRET_BC1FL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1FL_IDLE), 1);
#else
    emit_branch<R4300::BC1FL_IDLE, emit_check_cop1_unusable, emit_bc1f_test, emit_branch_test_idle, emit_bc1fl>();
#endif
}

void emit_bc1tl()
{
#ifdef INTERPRET_BC1TL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1TL), 1);
#else
    emit_local_branch_op<R4300::BC1TL, LocalBranchKind::Bc1t, true>();
#endif
}

void emit_bc1tl_out()
{
#ifdef INTERPRET_BC1TL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1TL_OUT), 1);
#else
    emit_branch<R4300::BC1TL_OUT, emit_check_cop1_unusable, emit_bc1t_test, flush_registers,
        emit_likely_branch_test_out>();
#endif
}

void emit_bc1tl_idle()
{
#ifdef INTERPRET_BC1TL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BC1TL_IDLE), 1);
#else
    emit_branch<R4300::BC1TL_IDLE, emit_check_cop1_unusable, emit_bc1t_test, emit_branch_test_idle, emit_bc1tl>();
#endif
}
void emit_bltz()
{
#ifdef INTERPRET_BLTZ
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZ), 1);
#else
    emit_local_branch_op<R4300::BLTZ, LocalBranchKind::LtZero, false>();
#endif
}

void emit_bltz_out()
{
#ifdef INTERPRET_BLTZ_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZ_OUT), 1);
#else
    emit_branch<R4300::BLTZ_OUT, emit_bltz_test, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_bltz_idle()
{
#ifdef INTERPRET_BLTZ_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZ_IDLE), 1);
#else
    emit_branch<R4300::BLTZ_IDLE, emit_bltz_test, emit_branch_test_idle, emit_bltz>();
#endif
}

void emit_bgez()
{
#ifdef INTERPRET_BGEZ
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZ), 1);
#else
    emit_local_branch_op<R4300::BGEZ, LocalBranchKind::GeZero, false>();
#endif
}

void emit_bgez_out()
{
#ifdef INTERPRET_BGEZ_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZ_OUT), 1);
#else
    emit_branch<R4300::BGEZ_OUT, emit_bgez_test, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_bgez_idle()
{
#ifdef INTERPRET_BGEZ_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZ_IDLE), 1);
#else
    emit_branch<R4300::BGEZ_IDLE, emit_bgez_test, emit_branch_test_idle, emit_bgez>();
#endif
}

void emit_bltzl()
{
#ifdef INTERPRET_BLTZL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZL), 1);
#else
    emit_local_branch_op<R4300::BLTZL, LocalBranchKind::LtZero, true>();
#endif
}

void emit_bltzl_out()
{
#ifdef INTERPRET_BLTZL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZL_OUT), 1);
#else
    emit_branch<R4300::BLTZL_OUT, emit_bltz_test, flush_registers, emit_likely_branch_test_out>();
#endif
}

void emit_bltzl_idle()
{
#ifdef INTERPRET_BLTZL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZL_IDLE), 1);
#else
    emit_branch<R4300::BLTZL_IDLE, emit_bltz_test, emit_branch_test_idle, emit_bltzl>();
#endif
}

void emit_bgezl()
{
#ifdef INTERPRET_BGEZL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZL), 1);
#else
    emit_local_branch_op<R4300::BGEZL, LocalBranchKind::GeZero, true>();
#endif
}

void emit_bgezl_out()
{
#ifdef INTERPRET_BGEZL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZL_OUT), 1);
#else
    emit_branch<R4300::BGEZL_OUT, emit_bgez_test, flush_registers, emit_likely_branch_test_out>();
#endif
}

void emit_bgezl_idle()
{
#ifdef INTERPRET_BGEZL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZL_IDLE), 1);
#else
    emit_branch<R4300::BGEZL_IDLE, emit_bgez_test, emit_branch_test_idle, emit_bgezl>();
#endif
}

void emit_bltzal()
{
#ifdef INTERPRET_BLTZAL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZAL), 1);
#else
    emit_branch<R4300::BLTZAL, emit_bltz_test, emit_branchlink, emit_delay_slot, emit_branch_test>();
#endif
}

void emit_bltzal_out()
{
#ifdef INTERPRET_BLTZAL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZAL_OUT), 1);
#else
    emit_branch<R4300::BLTZAL_OUT, emit_bltz_test, emit_branchlink, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_bltzal_idle()
{
#ifdef INTERPRET_BLTZAL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZAL_IDLE), 1);
#else
    emit_branch<R4300::BLTZAL_IDLE, emit_bltz_test, emit_branchlink, emit_branch_test_idle, emit_bltzal>();
#endif
}

void emit_bgezal()
{
#ifdef INTERPRET_BGEZAL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZAL), 1);
#else
    emit_branch<R4300::BGEZAL, emit_bgez_test, emit_branchlink, emit_delay_slot, emit_branch_test>();
#endif
}

void emit_bgezal_out()
{
#ifdef INTERPRET_BGEZAL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZAL_OUT), 1);
#else
    emit_branch<R4300::BGEZAL_OUT, emit_bgez_test, emit_branchlink, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_bgezal_idle()
{
#ifdef INTERPRET_BGEZAL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZAL_IDLE), 1);
#else
    emit_branch<R4300::BGEZAL_IDLE, emit_bgez_test, emit_branchlink, emit_branch_test_idle, emit_bgezal>();
#endif
}

void emit_bltzall()
{
#ifdef INTERPRET_BLTZALL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZALL), 1);
#else
    emit_branch<R4300::BLTZALL, emit_bltz_test, emit_branchlink, flush_registers, emit_likely_branch_test>();
#endif
}

void emit_bltzall_out()
{
#ifdef INTERPRET_BLTZALL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZALL_OUT), 1);
#else
    emit_branch<R4300::BLTZALL_OUT, emit_bltz_test, emit_branchlink, flush_registers, emit_likely_branch_test_out>();
#endif
}

void emit_bltzall_idle()
{
#ifdef INTERPRET_BLTZALL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLTZALL_IDLE), 1);
#else
    emit_branch<R4300::BLTZALL_IDLE, emit_bltz_test, emit_branchlink, emit_branch_test_idle, emit_bltzall>();
#endif
}

void emit_bgezall()
{
#ifdef INTERPRET_BGEZALL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZALL), 1);
#else
    emit_branch<R4300::BGEZALL, emit_bgez_test, emit_branchlink, flush_registers, emit_likely_branch_test>();
#endif
}

void emit_bgezall_out()
{
#ifdef INTERPRET_BGEZALL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZALL_OUT), 1);
#else
    emit_branch<R4300::BGEZALL_OUT, emit_bgez_test, emit_branchlink, flush_registers, emit_likely_branch_test_out>();
#endif
}

void emit_bgezall_idle()
{
#ifdef INTERPRET_BGEZALL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGEZALL_IDLE), 1);
#else
    emit_branch<R4300::BGEZALL_IDLE, emit_bgez_test, emit_branchlink, emit_branch_test_idle, emit_bgezall>();
#endif
}
template <void (*Fallback)(), bool NotEqual, bool Likely> static void emit_local_equality()
{
    emit_local_branch_op<Fallback, NotEqual ? LocalBranchKind::Ne : LocalBranchKind::Eq, Likely>();
}

void emit_beq()
{
#ifdef INTERPRET_BEQ
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BEQ), 1);
#else
    emit_local_equality<R4300::BEQ, false, false>();
#endif
}

void emit_beq_out()
{
#ifdef INTERPRET_BEQ_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BEQ_OUT), 1);
#else
    emit_branch<R4300::BEQ_OUT, emit_beq_test, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_beq_idle()
{
#ifdef INTERPRET_BEQ_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BEQ_IDLE), 1);
#else
    emit_branch<R4300::BEQ_IDLE, emit_beq_test, emit_branch_test_idle, emit_beq>();
#endif
}

void emit_bne()
{
#ifdef INTERPRET_BNE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BNE), 1);
#else
    emit_local_equality<R4300::BNE, true, false>();
#endif
}

void emit_bne_out()
{
#ifdef INTERPRET_BNE_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BNE_OUT), 1);
#else
    emit_branch<R4300::BNE_OUT, emit_bne_test, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_bne_idle()
{
#ifdef INTERPRET_BNE_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BNE_IDLE), 1);
#else
    emit_branch<R4300::BNE_IDLE, emit_bne_test, emit_branch_test_idle, emit_bne>();
#endif
}

void emit_blez()
{
#ifdef INTERPRET_BLEZ
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLEZ), 1);
#else
    emit_local_branch_op<R4300::BLEZ, LocalBranchKind::LeZero, false>();
#endif
}

void emit_blez_out()
{
#ifdef INTERPRET_BLEZ_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLEZ_OUT), 1);
#else
    emit_branch<R4300::BLEZ_OUT, emit_blez_test, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_blez_idle()
{
#ifdef INTERPRET_BLEZ_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLEZ_IDLE), 1);
#else
    emit_branch<R4300::BLEZ_IDLE, emit_blez_test, emit_branch_test_idle, emit_blez>();
#endif
}

void emit_bgtz()
{
#ifdef INTERPRET_BGTZ
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGTZ), 1);
#else
    emit_local_branch_op<R4300::BGTZ, LocalBranchKind::GtZero, false>();
#endif
}

void emit_bgtz_out()
{
#ifdef INTERPRET_BGTZ_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGTZ_OUT), 1);
#else
    emit_branch<R4300::BGTZ_OUT, emit_bgtz_test, emit_delay_slot, emit_branch_test_out>();
#endif
}

void emit_bgtz_idle()
{
#ifdef INTERPRET_BGTZ_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGTZ_IDLE), 1);
#else
    emit_branch<R4300::BGTZ_IDLE, emit_bgtz_test, emit_branch_test_idle, emit_bgtz>();
#endif
}

void emit_beql()
{
#ifdef INTERPRET_BEQL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BEQL), 1);
#else
    emit_local_equality<R4300::BEQL, false, true>();
#endif
}

void emit_beql_out()
{
#ifdef INTERPRET_BEQL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BEQL_OUT), 1);
#else
    emit_branch<R4300::BEQL_OUT, emit_beq_test, flush_registers, emit_likely_branch_test_out>();
#endif
}

void emit_beql_idle()
{
#ifdef INTERPRET_BEQL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BEQL_IDLE), 1);
#else
    emit_branch<R4300::BEQL_IDLE, emit_beq_test, emit_branch_test_idle, emit_beql>();
#endif
}

void emit_bnel()
{
#ifdef INTERPRET_BNEL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BNEL), 1);
#else
    emit_local_equality<R4300::BNEL, true, true>();
#endif
}

void emit_bnel_out()
{
#ifdef INTERPRET_BNEL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BNEL_OUT), 1);
#else
    emit_branch<R4300::BNEL_OUT, emit_bne_test, flush_registers, emit_likely_branch_test_out>();
#endif
}

void emit_bnel_idle()
{
#ifdef INTERPRET_BNEL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BNEL_IDLE), 1);
#else
    emit_branch<R4300::BNEL_IDLE, emit_bne_test, emit_branch_test_idle, emit_bnel>();
#endif
}

void emit_blezl()
{
#ifdef INTERPRET_BLEZL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLEZL), 1);
#else
    emit_local_branch_op<R4300::BLEZL, LocalBranchKind::LeZero, true>();
#endif
}

void emit_blezl_out()
{
#ifdef INTERPRET_BLEZL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLEZL_OUT), 1);
#else
    emit_branch<R4300::BLEZL_OUT, emit_blez_test, flush_registers, emit_likely_branch_test_out>();
#endif
}

void emit_blezl_idle()
{
#ifdef INTERPRET_BLEZL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BLEZL_IDLE), 1);
#else
    emit_branch<R4300::BLEZL_IDLE, emit_blez_test, emit_branch_test_idle, emit_blezl>();
#endif
}

void emit_bgtzl()
{
#ifdef INTERPRET_BGTZL
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGTZL), 1);
#else
    emit_local_branch_op<R4300::BGTZL, LocalBranchKind::GtZero, true>();
#endif
}

void emit_bgtzl_out()
{
#ifdef INTERPRET_BGTZL_OUT
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGTZL_OUT), 1);
#else
    emit_branch<R4300::BGTZL_OUT, emit_bgtz_test, flush_registers, emit_likely_branch_test_out>();
#endif
}

void emit_bgtzl_idle()
{
#ifdef INTERPRET_BGTZL_IDLE
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::BGTZL_IDLE), 1);
#else
    emit_branch<R4300::BGTZL_IDLE, emit_bgtz_test, emit_branch_test_idle, emit_bgtzl>();
#endif
}
} // namespace Core::Dynarec
