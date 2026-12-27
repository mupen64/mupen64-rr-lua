/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// BC1FL/BC1TL are fully JITed via dynarec_emit_likely_branch_test.

#include <Core.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <cstdint>

void dynarec_emit_bc1f_test()
{
    test_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);
    set_reg8_cc(branch_result_reg, X64Condition::Equal);
}

void dynarec_emit_bc1t_test()
{
    test_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);
    set_reg8_cc(branch_result_reg, X64Condition::NotEqual);
}
