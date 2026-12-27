/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <Core.hpp>
#include <R4300/Ops.hpp>

#include <cstdint>

bool dynarec_can_compile_jump()
{
    const auto addr = g_recomp.dst->addr;
    const bool crosses_mapped_page = (addr & 0xFFF) == 0xFFC && (addr < 0x80000000 || addr >= 0xC0000000);
    return g_core->cfg->is_compiled_jump_enabled && !crosses_mapped_page;
}

template <void (*Fallback)(), void (*...Emit)()> static void emit_branch()
{
    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(Fallback), 1);
        return;
    }
    (Emit(), ...);
}

void dynarec_emit_bc1f()
{
#ifdef INTERPRET_BC1F
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1F), 1);
#else
    emit_branch<BC1F, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1f_test, dynarec_emit_delay_slot,
        dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_bc1f_out()
{
#ifdef INTERPRET_BC1F_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1F_OUT), 1);
#else
    emit_branch<BC1F_OUT, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1f_test, dynarec_emit_delay_slot,
        dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_bc1f_idle()
{
#ifdef INTERPRET_BC1F_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1F_IDLE), 1);
#else
    emit_branch<BC1F_IDLE, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1f_test, dynarec_emit_branch_test_idle,
        dynarec_emit_bc1f>();
#endif
}

void dynarec_emit_bc1t()
{
#ifdef INTERPRET_BC1T
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1T), 1);
#else
    emit_branch<BC1T, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1t_test, dynarec_emit_delay_slot,
        dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_bc1t_out()
{
#ifdef INTERPRET_BC1T_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1T_OUT), 1);
#else
    emit_branch<BC1T_OUT, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1t_test, dynarec_emit_delay_slot,
        dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_bc1t_idle()
{
#ifdef INTERPRET_BC1T_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1T_IDLE), 1);
#else
    emit_branch<BC1T_IDLE, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1t_test, dynarec_emit_branch_test_idle,
        dynarec_emit_bc1t>();
#endif
}

void dynarec_emit_bc1fl()
{
#ifdef INTERPRET_BC1FL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1FL), 1);
#else
    emit_branch<BC1FL, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1f_test, dynarec_flush_registers,
        dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_bc1fl_out()
{
#ifdef INTERPRET_BC1FL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1FL_OUT), 1);
#else
    emit_branch<BC1FL_OUT, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1f_test, dynarec_flush_registers,
        dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_bc1fl_idle()
{
#ifdef INTERPRET_BC1FL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1FL_IDLE), 1);
#else
    emit_branch<BC1FL_IDLE, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1f_test, dynarec_emit_branch_test_idle,
        dynarec_emit_bc1fl>();
#endif
}

void dynarec_emit_bc1tl()
{
#ifdef INTERPRET_BC1TL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1TL), 1);
#else
    emit_branch<BC1TL, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1t_test, dynarec_flush_registers,
        dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_bc1tl_out()
{
#ifdef INTERPRET_BC1TL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1TL_OUT), 1);
#else
    emit_branch<BC1TL_OUT, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1t_test, dynarec_flush_registers,
        dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_bc1tl_idle()
{
#ifdef INTERPRET_BC1TL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BC1TL_IDLE), 1);
#else
    emit_branch<BC1TL_IDLE, dynarec_emit_check_cop1_unusable, dynarec_emit_bc1t_test, dynarec_emit_branch_test_idle,
        dynarec_emit_bc1tl>();
#endif
}
void dynarec_emit_bltz()
{
#ifdef INTERPRET_BLTZ
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZ), 1);
#else
    emit_branch<BLTZ, dynarec_emit_bltz_test, dynarec_emit_delay_slot, dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_bltz_out()
{
#ifdef INTERPRET_BLTZ_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZ_OUT), 1);
#else
    emit_branch<BLTZ_OUT, dynarec_emit_bltz_test, dynarec_emit_delay_slot, dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_bltz_idle()
{
#ifdef INTERPRET_BLTZ_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZ_IDLE), 1);
#else
    emit_branch<BLTZ_IDLE, dynarec_emit_bltz_test, dynarec_emit_branch_test_idle, dynarec_emit_bltz>();
#endif
}

void dynarec_emit_bgez()
{
#ifdef INTERPRET_BGEZ
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZ), 1);
#else
    emit_branch<BGEZ, dynarec_emit_bgez_test, dynarec_emit_delay_slot, dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_bgez_out()
{
#ifdef INTERPRET_BGEZ_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZ_OUT), 1);
#else
    emit_branch<BGEZ_OUT, dynarec_emit_bgez_test, dynarec_emit_delay_slot, dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_bgez_idle()
{
#ifdef INTERPRET_BGEZ_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZ_IDLE), 1);
#else
    emit_branch<BGEZ_IDLE, dynarec_emit_bgez_test, dynarec_emit_branch_test_idle, dynarec_emit_bgez>();
#endif
}

void dynarec_emit_bltzl()
{
#ifdef INTERPRET_BLTZL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZL), 1);
#else
    emit_branch<BLTZL, dynarec_emit_bltz_test, dynarec_flush_registers, dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_bltzl_out()
{
#ifdef INTERPRET_BLTZL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZL_OUT), 1);
#else
    emit_branch<BLTZL_OUT, dynarec_emit_bltz_test, dynarec_flush_registers, dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_bltzl_idle()
{
#ifdef INTERPRET_BLTZL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZL_IDLE), 1);
#else
    emit_branch<BLTZL_IDLE, dynarec_emit_bltz_test, dynarec_emit_branch_test_idle, dynarec_emit_bltzl>();
#endif
}

void dynarec_emit_bgezl()
{
#ifdef INTERPRET_BGEZL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZL), 1);
#else
    emit_branch<BGEZL, dynarec_emit_bgez_test, dynarec_flush_registers, dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_bgezl_out()
{
#ifdef INTERPRET_BGEZL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZL_OUT), 1);
#else
    emit_branch<BGEZL_OUT, dynarec_emit_bgez_test, dynarec_flush_registers, dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_bgezl_idle()
{
#ifdef INTERPRET_BGEZL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZL_IDLE), 1);
#else
    emit_branch<BGEZL_IDLE, dynarec_emit_bgez_test, dynarec_emit_branch_test_idle, dynarec_emit_bgezl>();
#endif
}

void dynarec_emit_bltzal()
{
#ifdef INTERPRET_BLTZAL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZAL), 1);
#else
    emit_branch<BLTZAL, dynarec_emit_bltz_test, dynarec_emit_branchlink, dynarec_emit_delay_slot,
        dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_bltzal_out()
{
#ifdef INTERPRET_BLTZAL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZAL_OUT), 1);
#else
    emit_branch<BLTZAL_OUT, dynarec_emit_bltz_test, dynarec_emit_branchlink, dynarec_emit_delay_slot,
        dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_bltzal_idle()
{
#ifdef INTERPRET_BLTZAL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZAL_IDLE), 1);
#else
    emit_branch<BLTZAL_IDLE, dynarec_emit_bltz_test, dynarec_emit_branchlink, dynarec_emit_branch_test_idle,
        dynarec_emit_bltzal>();
#endif
}

void dynarec_emit_bgezal()
{
#ifdef INTERPRET_BGEZAL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZAL), 1);
#else
    emit_branch<BGEZAL, dynarec_emit_bgez_test, dynarec_emit_branchlink, dynarec_emit_delay_slot,
        dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_bgezal_out()
{
#ifdef INTERPRET_BGEZAL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZAL_OUT), 1);
#else
    emit_branch<BGEZAL_OUT, dynarec_emit_bgez_test, dynarec_emit_branchlink, dynarec_emit_delay_slot,
        dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_bgezal_idle()
{
#ifdef INTERPRET_BGEZAL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZAL_IDLE), 1);
#else
    emit_branch<BGEZAL_IDLE, dynarec_emit_bgez_test, dynarec_emit_branchlink, dynarec_emit_branch_test_idle,
        dynarec_emit_bgezal>();
#endif
}

void dynarec_emit_bltzall()
{
#ifdef INTERPRET_BLTZALL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZALL), 1);
#else
    emit_branch<BLTZALL, dynarec_emit_bltz_test, dynarec_emit_branchlink, dynarec_flush_registers,
        dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_bltzall_out()
{
#ifdef INTERPRET_BLTZALL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZALL_OUT), 1);
#else
    emit_branch<BLTZALL_OUT, dynarec_emit_bltz_test, dynarec_emit_branchlink, dynarec_flush_registers,
        dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_bltzall_idle()
{
#ifdef INTERPRET_BLTZALL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLTZALL_IDLE), 1);
#else
    emit_branch<BLTZALL_IDLE, dynarec_emit_bltz_test, dynarec_emit_branchlink, dynarec_emit_branch_test_idle,
        dynarec_emit_bltzall>();
#endif
}

void dynarec_emit_bgezall()
{
#ifdef INTERPRET_BGEZALL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZALL), 1);
#else
    emit_branch<BGEZALL, dynarec_emit_bgez_test, dynarec_emit_branchlink, dynarec_flush_registers,
        dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_bgezall_out()
{
#ifdef INTERPRET_BGEZALL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZALL_OUT), 1);
#else
    emit_branch<BGEZALL_OUT, dynarec_emit_bgez_test, dynarec_emit_branchlink, dynarec_flush_registers,
        dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_bgezall_idle()
{
#ifdef INTERPRET_BGEZALL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGEZALL_IDLE), 1);
#else
    emit_branch<BGEZALL_IDLE, dynarec_emit_bgez_test, dynarec_emit_branchlink, dynarec_emit_branch_test_idle,
        dynarec_emit_bgezall>();
#endif
}
void dynarec_emit_beq()
{
#ifdef INTERPRET_BEQ
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BEQ), 1);
#else
    emit_branch<BEQ, dynarec_emit_beq_test, dynarec_emit_delay_slot, dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_beq_out()
{
#ifdef INTERPRET_BEQ_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BEQ_OUT), 1);
#else
    emit_branch<BEQ_OUT, dynarec_emit_beq_test, dynarec_emit_delay_slot, dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_beq_idle()
{
#ifdef INTERPRET_BEQ_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BEQ_IDLE), 1);
#else
    emit_branch<BEQ_IDLE, dynarec_emit_beq_test, dynarec_emit_branch_test_idle, dynarec_emit_beq>();
#endif
}

void dynarec_emit_bne()
{
#ifdef INTERPRET_BNE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BNE), 1);
#else
    emit_branch<BNE, dynarec_emit_bne_test, dynarec_emit_delay_slot, dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_bne_out()
{
#ifdef INTERPRET_BNE_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BNE_OUT), 1);
#else
    emit_branch<BNE_OUT, dynarec_emit_bne_test, dynarec_emit_delay_slot, dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_bne_idle()
{
#ifdef INTERPRET_BNE_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BNE_IDLE), 1);
#else
    emit_branch<BNE_IDLE, dynarec_emit_bne_test, dynarec_emit_branch_test_idle, dynarec_emit_bne>();
#endif
}

void dynarec_emit_blez()
{
#ifdef INTERPRET_BLEZ
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLEZ), 1);
#else
    emit_branch<BLEZ, dynarec_emit_blez_test, dynarec_emit_delay_slot, dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_blez_out()
{
#ifdef INTERPRET_BLEZ_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLEZ_OUT), 1);
#else
    emit_branch<BLEZ_OUT, dynarec_emit_blez_test, dynarec_emit_delay_slot, dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_blez_idle()
{
#ifdef INTERPRET_BLEZ_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLEZ_IDLE), 1);
#else
    emit_branch<BLEZ_IDLE, dynarec_emit_blez_test, dynarec_emit_branch_test_idle, dynarec_emit_blez>();
#endif
}

void dynarec_emit_bgtz()
{
#ifdef INTERPRET_BGTZ
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGTZ), 1);
#else
    emit_branch<BGTZ, dynarec_emit_bgtz_test, dynarec_emit_delay_slot, dynarec_emit_branch_test>();
#endif
}

void dynarec_emit_bgtz_out()
{
#ifdef INTERPRET_BGTZ_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGTZ_OUT), 1);
#else
    emit_branch<BGTZ_OUT, dynarec_emit_bgtz_test, dynarec_emit_delay_slot, dynarec_emit_branch_test_out>();
#endif
}

void dynarec_emit_bgtz_idle()
{
#ifdef INTERPRET_BGTZ_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGTZ_IDLE), 1);
#else
    emit_branch<BGTZ_IDLE, dynarec_emit_bgtz_test, dynarec_emit_branch_test_idle, dynarec_emit_bgtz>();
#endif
}

void dynarec_emit_beql()
{
#ifdef INTERPRET_BEQL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BEQL), 1);
#else
    emit_branch<BEQL, dynarec_emit_beq_test, dynarec_flush_registers, dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_beql_out()
{
#ifdef INTERPRET_BEQL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BEQL_OUT), 1);
#else
    emit_branch<BEQL_OUT, dynarec_emit_beq_test, dynarec_flush_registers, dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_beql_idle()
{
#ifdef INTERPRET_BEQL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BEQL_IDLE), 1);
#else
    emit_branch<BEQL_IDLE, dynarec_emit_beq_test, dynarec_emit_branch_test_idle, dynarec_emit_beql>();
#endif
}

void dynarec_emit_bnel()
{
#ifdef INTERPRET_BNEL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BNEL), 1);
#else
    emit_branch<BNEL, dynarec_emit_bne_test, dynarec_flush_registers, dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_bnel_out()
{
#ifdef INTERPRET_BNEL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BNEL_OUT), 1);
#else
    emit_branch<BNEL_OUT, dynarec_emit_bne_test, dynarec_flush_registers, dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_bnel_idle()
{
#ifdef INTERPRET_BNEL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BNEL_IDLE), 1);
#else
    emit_branch<BNEL_IDLE, dynarec_emit_bne_test, dynarec_emit_branch_test_idle, dynarec_emit_bnel>();
#endif
}

void dynarec_emit_blezl()
{
#ifdef INTERPRET_BLEZL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLEZL), 1);
#else
    emit_branch<BLEZL, dynarec_emit_blez_test, dynarec_flush_registers, dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_blezl_out()
{
#ifdef INTERPRET_BLEZL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLEZL_OUT), 1);
#else
    emit_branch<BLEZL_OUT, dynarec_emit_blez_test, dynarec_flush_registers, dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_blezl_idle()
{
#ifdef INTERPRET_BLEZL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BLEZL_IDLE), 1);
#else
    emit_branch<BLEZL_IDLE, dynarec_emit_blez_test, dynarec_emit_branch_test_idle, dynarec_emit_blezl>();
#endif
}

void dynarec_emit_bgtzl()
{
#ifdef INTERPRET_BGTZL
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGTZL), 1);
#else
    emit_branch<BGTZL, dynarec_emit_bgtz_test, dynarec_flush_registers, dynarec_emit_likely_branch_test>();
#endif
}

void dynarec_emit_bgtzl_out()
{
#ifdef INTERPRET_BGTZL_OUT
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGTZL_OUT), 1);
#else
    emit_branch<BGTZL_OUT, dynarec_emit_bgtz_test, dynarec_flush_registers, dynarec_emit_likely_branch_test_out>();
#endif
}

void dynarec_emit_bgtzl_idle()
{
#ifdef INTERPRET_BGTZL_IDLE
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(BGTZL_IDLE), 1);
#else
    emit_branch<BGTZL_IDLE, dynarec_emit_bgtz_test, dynarec_emit_branch_test_idle, dynarec_emit_bgtzl>();
#endif
}
