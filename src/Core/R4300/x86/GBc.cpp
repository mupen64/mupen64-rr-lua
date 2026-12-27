/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/x86/Assemble.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86/RegCache.hpp>

void dynarec_emit_bc1f_test()
{
    test_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);
    jne_rj(12);
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    jmp_imm_short(10);                             // 2
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
}

void dynarec_emit_bc1f()
{
#ifdef INTERPRET_BC1F
    dynarec_emit_interpreter_call((uint32_t)BC1F, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1F, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1f_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_bc1f_out()
{
#ifdef INTERPRET_BC1F_OUT
    dynarec_emit_interpreter_call((uint32_t)BC1F_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1F_OUT, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1f_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_bc1f_idle()
{
#ifdef INTERPRET_BC1F_IDLE
    dynarec_emit_interpreter_call((uint32_t)BC1F_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1F_IDLE, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1f_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bc1f();
#endif
}

void dynarec_emit_bc1t_test()
{
    test_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);
    je_rj(12);
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    jmp_imm_short(10);                             // 2
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
}

void dynarec_emit_bc1t()
{
#ifdef INTERPRET_BC1T
    dynarec_emit_interpreter_call((uint32_t)BC1T, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1T, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1t_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_bc1t_out()
{
#ifdef INTERPRET_BC1T_OUT
    dynarec_emit_interpreter_call((uint32_t)BC1T_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1T_OUT, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1t_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_bc1t_idle()
{
#ifdef INTERPRET_BC1T_IDLE
    dynarec_emit_interpreter_call((uint32_t)BC1T_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1T_IDLE, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1t_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bc1t();
#endif
}

void dynarec_emit_bc1fl()
{
#ifdef INTERPRET_BC1FL
    dynarec_emit_interpreter_call((uint32_t)BC1FL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1FL, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1f_test();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_bc1fl_out()
{
#ifdef INTERPRET_BC1FL_OUT
    dynarec_emit_interpreter_call((uint32_t)BC1FL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1FL_OUT, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1f_test();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_bc1fl_idle()
{
#ifdef INTERPRET_BC1FL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BC1FL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1FL_IDLE, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1f_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bc1fl();
#endif
}

void dynarec_emit_bc1tl()
{
#ifdef INTERPRET_BC1TL
    dynarec_emit_interpreter_call((uint32_t)BC1TL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1TL, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1t_test();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_bc1tl_out()
{
#ifdef INTERPRET_BC1TL_OUT
    dynarec_emit_interpreter_call((uint32_t)BC1TL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1TL_OUT, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1t_test();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_bc1tl_idle()
{
#ifdef INTERPRET_BC1TL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BC1TL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BC1TL_IDLE, 1);
        return;
    }

    dynarec_emit_check_cop1_unusable();
    dynarec_emit_bc1t_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bc1tl();
#endif
}
