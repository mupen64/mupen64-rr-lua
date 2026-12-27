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
#include <cstdint>

void MFC1()
{
    if (check_cop1_unusable()) return;
    rrt32 = *((int32_t *)g_r4300.reg_cop1_simple[core_rfs]);
    sign_extended(core_rrt);
    g_r4300.PC++;
}

void DMFC1()
{
    if (check_cop1_unusable()) return;
    core_rrt = *((int64_t *)g_r4300.reg_cop1_double[core_rfs]);
    g_r4300.PC++;
}

void CFC1()
{
    if (check_cop1_unusable()) return;
    if (core_rfs == 31)
    {
        rrt32 = g_r4300.FCR31;
        sign_extended(core_rrt);
    }
    if (core_rfs == 0)
    {
        rrt32 = g_r4300.FCR0;
        sign_extended(core_rrt);
    }
    g_r4300.PC++;
}

void MTC1()
{
    if (check_cop1_unusable()) return;
    *((int32_t *)g_r4300.reg_cop1_simple[core_rfs]) = rrt32;
    g_r4300.PC++;
}

void DMTC1()
{
    if (check_cop1_unusable()) return;
    *((int64_t *)g_r4300.reg_cop1_double[core_rfs]) = core_rrt;
    g_r4300.PC++;
}

void CTC1()
{
    if (check_cop1_unusable()) return;
    if (core_rfs == 31) g_r4300.FCR31 = rrt32;
    switch ((g_r4300.FCR31 & 3))
    {
    case 0:
        g_r4300.rounding_mode = MUP_ROUND_NEAREST;
        break;
    case 1:
        g_r4300.rounding_mode = MUP_ROUND_TRUNC;
        break;
    case 2:
        g_r4300.rounding_mode = MUP_ROUND_CEIL;
        break;
    case 3:
        g_r4300.rounding_mode = MUP_ROUND_FLOOR;
        break;
    }
    set_rounding();
    // if ((FCR31 >> 7) & 0x1F) g_core->log_info("FPU Exception enabled : {:#06x}",
    //				   (int32_t)((FCR31 >> 7) & 0x1F));
    g_r4300.PC++;
}

void CVT_S_L()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    *g_r4300.reg_cop1_simple[core_cffd] = *((int64_t *)g_r4300.reg_cop1_double[core_cffs]);
    g_r4300.PC++;
}

void CVT_D_L()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    *g_r4300.reg_cop1_double[core_cffd] = *((int64_t *)g_r4300.reg_cop1_double[core_cffs]);
    g_r4300.PC++;
}

void CVT_S_W()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    *g_r4300.reg_cop1_simple[core_cffd] = *((int32_t *)g_r4300.reg_cop1_simple[core_cffs]);
    g_r4300.PC++;
}

void CVT_D_W()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    *g_r4300.reg_cop1_double[core_cffd] = *((int32_t *)g_r4300.reg_cop1_simple[core_cffs]);
    g_r4300.PC++;
}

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

// Double-precision operations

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
