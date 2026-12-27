/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <cstdint>

void dynarec_emit_bltz_test()
{
    int32_t rs_64bit = is64((uintptr_t)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uintptr_t)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs, 0);
    }
    else if (rs_64bit == -1)
    {
        cmp_m32_imm32(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 0);
    }
    else
    {
        int32_t rs2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs2, 0);
    }
    set_reg8_cc(branch_result_reg, X64Condition::Less);
}

void dynarec_emit_bgez_test()
{
    int32_t rs_64bit = is64((uintptr_t)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uintptr_t)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs, 0);
    }
    else if (rs_64bit == -1)
    {
        cmp_m32_imm32(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 0);
    }
    else
    {
        int32_t rs2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs2, 0);
    }
    set_reg8_cc(branch_result_reg, X64Condition::GreaterEqual);
}

void dynarec_emit_branchlink()
{
    int32_t r31_64bit = is64((uintptr_t)&g_r4300.reg[31]);

    if (!r31_64bit)
    {
        int32_t r31 = allocate_register_w((uintptr_t)&g_r4300.reg[31]);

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
        int32_t r311 = allocate_64_register1_w((uintptr_t)&g_r4300.reg[31]);
        int32_t r312 = allocate_64_register2_w((uintptr_t)&g_r4300.reg[31]);

        mov_reg32_imm32(r311, g_recomp.dst->addr + 8);
        if (g_recomp.dst->addr & 0x80000000)
            mov_reg32_imm32(r312, 0xFFFFFFFF);
        else
            xor_reg32_reg32(r312, r312);
    }
}
