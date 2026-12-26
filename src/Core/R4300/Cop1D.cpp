/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>

#include <R4300/Cop1Helpers.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <cmath>

void ADD_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cfft]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs] + *g_r4300.reg_cop1_double[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_r4300.PC++;
}

void SUB_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cfft]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs] - *g_r4300.reg_cop1_double[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_r4300.PC++;
}

void MUL_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cfft]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs] * *g_r4300.reg_cop1_double[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_r4300.PC++;
}

void DIV_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cfft]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs] / *g_r4300.reg_cop1_double[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_r4300.PC++;
}

void SQRT_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    *g_r4300.reg_cop1_double[core_cffd] = sqrt(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_r4300.PC++;
}

void ABS_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    *g_r4300.reg_cop1_double[core_cffd] = fabs(*g_r4300.reg_cop1_double[core_cffs]);
    // ABS cannot fail
    g_r4300.PC++;
}

void MOV_D()
{
    if (check_cop1_unusable()) return;
    // MOV is not an arithmetic instruction, no check needed
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs];
    g_r4300.PC++;
}

void NEG_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    *g_r4300.reg_cop1_double[core_cffd] = -(*g_r4300.reg_cop1_double[core_cffs]);
    // NEG cannot fail
    g_r4300.PC++;
}

void ROUND_L_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_round_to_nearest();
    clear_x87_exceptions();
    FLOAT_CONVERT_L_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    set_rounding();
    g_r4300.PC++;
}

void TRUNC_L_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_trunc();
    clear_x87_exceptions();
    FLOAT_CONVERT_L_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    set_rounding();
    g_r4300.PC++;
}

void CEIL_L_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_ceil();
    clear_x87_exceptions();
    FLOAT_CONVERT_L_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    set_rounding();
    g_r4300.PC++;
}

void FLOOR_L_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_floor();
    clear_x87_exceptions();
    FLOAT_CONVERT_L_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    set_rounding();
    g_r4300.PC++;
}

void ROUND_W_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_round_to_nearest();
    clear_x87_exceptions();
    FLOAT_CONVERT_W_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    set_rounding();
    g_r4300.PC++;
}

void TRUNC_W_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_trunc();
    clear_x87_exceptions();
    FLOAT_CONVERT_W_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    set_rounding();
    g_r4300.PC++;
}

void CEIL_W_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_ceil();
    clear_x87_exceptions();
    FLOAT_CONVERT_W_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    set_rounding();
    g_r4300.PC++;
}

void FLOOR_W_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_floor();
    clear_x87_exceptions();
    FLOAT_CONVERT_W_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    set_rounding();
    g_r4300.PC++;
}

void CVT_S_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    if (g_core->cfg->wii_vc_emulation)
    {
        set_trunc();
    }
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_double[core_cffs];
    if (g_core->cfg->wii_vc_emulation)
    {
        set_rounding();
    }
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_r4300.PC++;
}

void CVT_W_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    clear_x87_exceptions();
    FLOAT_CONVERT_W_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    g_r4300.PC++;
}

void CVT_L_D()
{
    if (check_cop1_unusable()) return;
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    clear_x87_exceptions();
    FLOAT_CONVERT_L_D(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    g_r4300.PC++;
}

void C_F_D()
{
    if (check_cop1_unusable()) return;
    g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_UN_D()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft]))
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_EQ_D()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_r4300.reg_cop1_double[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_double[core_cfft]) &&
        *g_r4300.reg_cop1_double[core_cffs] == *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_UEQ_D()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft]) ||
        *g_r4300.reg_cop1_double[core_cffs] == *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_OLT_D()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_r4300.reg_cop1_double[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_double[core_cfft]) &&
        *g_r4300.reg_cop1_double[core_cffs] < *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_ULT_D()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft]) ||
        *g_r4300.reg_cop1_double[core_cffs] < *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_OLE_D()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_r4300.reg_cop1_double[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_double[core_cfft]) &&
        *g_r4300.reg_cop1_double[core_cffs] <= *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_ULE_D()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft]) ||
        *g_r4300.reg_cop1_double[core_cffs] <= *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

// Signaling comparisons, as in Cop1S.cpp: a NaN operand raises Invalid Operation here,
// while the unordered half above just folds NaN into the comparison result.
void C_SF_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_NGLE_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_SEQ_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] == *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_NGL_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] == *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_LT_D()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] < *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_NGE_D()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] < *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_LE_D()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] <= *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}

void C_NGT_D()
{
    if (check_cop1_unusable()) return;
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] <= *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_r4300.PC++;
}
