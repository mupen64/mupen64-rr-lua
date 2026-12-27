/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86/Assemble.hpp>
#include <R4300/x86/RegCache.hpp>

void dynarec_emit_bltz_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs, 0);
        jge_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else if (rs_64bit == -1)
    {
        cmp_m32_imm32(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 0);
        jge_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else
    {
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs2, 0);
        jge_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
}

void dynarec_emit_bltz()
{
#ifdef INTERPRET_BLTZ
    dynarec_emit_interpreter_call((uint32_t)BLTZ, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZ, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_bltz_out()
{
#ifdef INTERPRET_BLTZ_OUT
    dynarec_emit_interpreter_call((uint32_t)BLTZ_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZ_OUT, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_bltz_idle()
{
#ifdef INTERPRET_BLTZ_IDLE
    dynarec_emit_interpreter_call((uint32_t)BLTZ_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZ_IDLE, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bltz();
#endif
}

void dynarec_emit_bgez_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs, 0);
        jl_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else if (rs_64bit == -1)
    {
        cmp_m32_imm32(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 0);
        jl_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else
    {
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs2, 0);
        jl_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
}

void dynarec_emit_bgez()
{
#ifdef INTERPRET_BGEZ
    dynarec_emit_interpreter_call((uint32_t)BGEZ, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZ, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_bgez_out()
{
#ifdef INTERPRET_BGEZ_OUT
    dynarec_emit_interpreter_call((uint32_t)BGEZ_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZ_OUT, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_bgez_idle()
{
#ifdef INTERPRET_BGEZ_IDLE
    dynarec_emit_interpreter_call((uint32_t)BGEZ_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZ_IDLE, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bgez();
#endif
}

void dynarec_emit_bltzl()
{
#ifdef INTERPRET_BLTZL
    dynarec_emit_interpreter_call((uint32_t)BLTZL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZL, 1);
        return;
    }

    dynarec_emit_bltz_test();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_bltzl_out()
{
#ifdef INTERPRET_BLTZL_OUT
    dynarec_emit_interpreter_call((uint32_t)BLTZL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZL_OUT, 1);
        return;
    }

    dynarec_emit_bltz_test();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_bltzl_idle()
{
#ifdef INTERPRET_BLTZL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BLTZL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZL_IDLE, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bltzl();
#endif
}

void dynarec_emit_bgezl()
{
#ifdef INTERPRET_BGEZL
    dynarec_emit_interpreter_call((uint32_t)BGEZL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZL, 1);
        return;
    }

    dynarec_emit_bgez_test();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_bgezl_out()
{
#ifdef INTERPRET_BGEZL_OUT
    dynarec_emit_interpreter_call((uint32_t)BGEZL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZL_OUT, 1);
        return;
    }

    dynarec_emit_bgez_test();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_bgezl_idle()
{
#ifdef INTERPRET_BGEZL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BGEZL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZL_IDLE, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bgezl();
#endif
}

void dynarec_emit_branchlink()
{
    int32_t r31_64bit = is64((uint32_t *)&g_r4300.reg[31]);

    if (!r31_64bit)
    {
        int32_t r31 = allocate_register_w((uint32_t *)&g_r4300.reg[31]);

        mov_reg32_imm32(r31, g_recomp.dst->addr + 8);
    }
    else if (r31_64bit == -1)
    {
        mov_m32_imm32((uint32_t *)&g_r4300.reg[31], g_recomp.dst->addr + 8);
        if (g_recomp.dst->addr & 0x80000000)
            mov_m32_imm32(((uint32_t *)&g_r4300.reg[31]) + 1, 0xFFFFFFFF);
        else
            mov_m32_imm32(((uint32_t *)&g_r4300.reg[31]) + 1, 0);
    }
    else
    {
        int32_t r311 = allocate_64_register1_w((uint32_t *)&g_r4300.reg[31]);
        int32_t r312 = allocate_64_register2_w((uint32_t *)&g_r4300.reg[31]);

        mov_reg32_imm32(r311, g_recomp.dst->addr + 8);
        if (g_recomp.dst->addr & 0x80000000)
            mov_reg32_imm32(r312, 0xFFFFFFFF);
        else
            xor_reg32_reg32(r312, r312);
    }
}

void dynarec_emit_bltzal()
{
#ifdef INTERPRET_BLTZAL
    dynarec_emit_interpreter_call((uint32_t)BLTZAL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZAL, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_branchlink();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_bltzal_out()
{
#ifdef INTERPRET_BLTZAL_OUT
    dynarec_emit_interpreter_call((uint32_t)BLTZAL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZAL_OUT, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_branchlink();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_bltzal_idle()
{
#ifdef INTERPRET_BLTZAL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BLTZAL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZAL_IDLE, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_branchlink();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bltzal();
#endif
}

void dynarec_emit_bgezal()
{
#ifdef INTERPRET_BGEZAL
    dynarec_emit_interpreter_call((uint32_t)BGEZAL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZAL, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_branchlink();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_bgezal_out()
{
#ifdef INTERPRET_BGEZAL_OUT
    dynarec_emit_interpreter_call((uint32_t)BGEZAL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZAL_OUT, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_branchlink();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_bgezal_idle()
{
#ifdef INTERPRET_BGEZAL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BGEZAL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZAL_IDLE, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_branchlink();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bgezal();
#endif
}

void dynarec_emit_bltzall()
{
#ifdef INTERPRET_BLTZALL
    dynarec_emit_interpreter_call((uint32_t)BLTZALL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZALL, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_branchlink();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_bltzall_out()
{
#ifdef INTERPRET_BLTZALL_OUT
    dynarec_emit_interpreter_call((uint32_t)BLTZALL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZALL_OUT, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_branchlink();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_bltzall_idle()
{
#ifdef INTERPRET_BLTZALL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BLTZALL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLTZALL_IDLE, 1);
        return;
    }

    dynarec_emit_bltz_test();
    dynarec_emit_branchlink();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bltzall();
#endif
}

void dynarec_emit_bgezall()
{
#ifdef INTERPRET_BGEZALL
    dynarec_emit_interpreter_call((uint32_t)BGEZALL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZALL, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_branchlink();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_bgezall_out()
{
#ifdef INTERPRET_BGEZALL_OUT
    dynarec_emit_interpreter_call((uint32_t)BGEZALL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZALL_OUT, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_branchlink();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_bgezall_idle()
{
#ifdef INTERPRET_BGEZALL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BGEZALL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGEZALL_IDLE, 1);
        return;
    }

    dynarec_emit_bgez_test();
    dynarec_emit_branchlink();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bgezall();
#endif
}
