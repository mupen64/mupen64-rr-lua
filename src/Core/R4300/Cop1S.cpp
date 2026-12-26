/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Ops.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Cop1Helpers.hpp>
#include <cmath>

void ADD_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cfft]);
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs] + *g_r4300.reg_cop1_simple[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_r4300.PC++;
}

void SUB_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cfft]);
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs] - *g_r4300.reg_cop1_simple[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_r4300.PC++;
}

void MUL_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cfft]);
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs] * *g_r4300.reg_cop1_simple[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_r4300.PC++;
}

void DIV_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cfft]);
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs] / *g_r4300.reg_cop1_simple[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_r4300.PC++;
}

void SQRT_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    *g_r4300.reg_cop1_simple[core_cffd] = sqrt(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_r4300.PC++;
}

void ABS_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    *g_r4300.reg_cop1_simple[core_cffd] = fabs(*g_r4300.reg_cop1_simple[core_cffs]);
    // ABS cannot fail
    g_r4300.PC++;
}

void MOV_S()
{
    if (check_cop1_unusable()) return;
    // MOV is not an arithmetic instruction, no check needed
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs];
    g_r4300.PC++;
}

void NEG_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    *g_r4300.reg_cop1_simple[core_cffd] = -(*g_r4300.reg_cop1_simple[core_cffs]);
    // NEG cannot fail
    g_r4300.PC++;
}

void ROUND_L_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_round_to_nearest();
    clear_x87_exceptions();
    FLOAT_CONVERT_L_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    set_rounding();
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void TRUNC_L_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_trunc();
    clear_x87_exceptions();
    FLOAT_CONVERT_L_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    set_rounding();
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void CEIL_L_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_ceil();
    clear_x87_exceptions();
    FLOAT_CONVERT_L_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    set_rounding();
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void FLOOR_L_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_floor();
    clear_x87_exceptions();
    FLOAT_CONVERT_L_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    set_rounding();
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void ROUND_W_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_round_to_nearest();
    clear_x87_exceptions();
    FLOAT_CONVERT_W_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    set_rounding();
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void TRUNC_W_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_trunc();
    clear_x87_exceptions();
    FLOAT_CONVERT_W_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    set_rounding();
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void CEIL_W_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_ceil();
    clear_x87_exceptions();
    FLOAT_CONVERT_W_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    set_rounding();
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void FLOOR_W_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_floor();
    clear_x87_exceptions();
    FLOAT_CONVERT_W_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    set_rounding();
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void CVT_D_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs];
    g_r4300.PC++;
}

void CVT_W_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    clear_x87_exceptions();
    FLOAT_CONVERT_W_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void CVT_L_S()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    clear_x87_exceptions();
    FLOAT_CONVERT_L_S(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_r4300.PC++;
}

void C_F_S()
{
    if (check_cop1_unusable()) return;
    g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_UN_S()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft]))
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_EQ_S()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) &&
        *g_r4300.reg_cop1_simple[core_cffs] == *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_UEQ_S()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) ||
        *g_r4300.reg_cop1_simple[core_cffs] == *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_OLT_S()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) &&
        *g_r4300.reg_cop1_simple[core_cffs] < *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_ULT_S()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) ||
        *g_r4300.reg_cop1_simple[core_cffs] < *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_OLE_S()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) &&
        *g_r4300.reg_cop1_simple[core_cffs] <= *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_ULE_S()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) ||
        *g_r4300.reg_cop1_simple[core_cffs] <= *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

// From here down are the *signaling* comparisons (condition bit 3 set): they raise Invalid
// Operation on any NaN operand, quiet ones included, so they need this check. The unordered
// half above only signals on a signaling NaN and just folds NaN into the result instead.
// Gated on float_exception_emulation like every other FP-exception check (Cop1Helpers.hpp).
void C_SF_S()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_NGLE_S()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_SEQ_S()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] == *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_NGL_S()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] == *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_LT_S()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] < *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_NGE_S()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] < *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_LE_S()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] <= *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_NGT_S()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] <= *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}
