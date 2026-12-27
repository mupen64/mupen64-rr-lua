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

void dynarec_emit_bc1t_test()
{
    test_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);
    je_rj(12);
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    jmp_imm_short(10);                             // 2
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
}
