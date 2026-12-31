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
#include <R4300/Precomp.hpp>
#include <cmath>
#include <cstdint>

namespace Core::R4300
{
void MFC1()
{
    if (check_cop1_unusable()) return;
    if (g_state.PC->f.r.rt != g_state.reg)
    {
        rrt32() = *((int32_t *)g_state.reg_cop1_simple[rfs()]);
        sign_extended(rrt());
    }
    g_state.PC++;
}

void DMFC1()
{
    if (check_cop1_unusable()) return;
    if (g_state.PC->f.r.rt != g_state.reg) rrt() = *((int64_t *)g_state.reg_cop1_double[rfs()]);
    g_state.PC++;
}

void CFC1()
{
    if (check_cop1_unusable()) return;
    if (g_state.PC->f.r.rt != g_state.reg)
    {
        if (rfs() == 31)
        {
            rrt32() = g_state.FCR31;
            sign_extended(rrt());
        }
        if (rfs() == 0)
        {
            rrt32() = g_state.FCR0;
            sign_extended(rrt());
        }
    }
    g_state.PC++;
}

void MTC1()
{
    if (check_cop1_unusable()) return;
    *((int32_t *)g_state.reg_cop1_simple[rfs()]) = rrt32();
    g_state.PC++;
}

void DMTC1()
{
    if (check_cop1_unusable()) return;
    *((int64_t *)g_state.reg_cop1_double[rfs()]) = rrt();
    g_state.PC++;
}

void CTC1()
{
    if (check_cop1_unusable()) return;
    if (rfs() == 31) g_state.FCR31 = rrt32() & fcr31_write_mask;
    switch ((g_state.FCR31 & 3))
    {
    case 0:
        g_state.rounding_mode = MUP_ROUND_NEAREST;
        break;
    case 1:
        g_state.rounding_mode = MUP_ROUND_TRUNC;
        break;
    case 2:
        g_state.rounding_mode = MUP_ROUND_CEIL;
        break;
    case 3:
        g_state.rounding_mode = MUP_ROUND_FLOOR;
        break;
    }
    set_rounding();
    // if ((FCR31 >> 7) & 0x1F) g_core->log_info("FPU Exception enabled : {:#06x}",
    //				   (int32_t)((FCR31 >> 7) & 0x1F));
    if (rfs() == 31 && check_fcr31_exception()) return;
    g_state.PC++;
}

void CVT_S_L()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    *g_state.reg_cop1_simple[cffd()] = *((int64_t *)g_state.reg_cop1_double[cffs()]);
    g_state.PC++;
}

void CVT_D_L()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    *g_state.reg_cop1_double[cffd()] = *((int64_t *)g_state.reg_cop1_double[cffs()]);
    g_state.PC++;
}

void CVT_S_W()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    *g_state.reg_cop1_simple[cffd()] = *((int32_t *)g_state.reg_cop1_simple[cffs()]);
    g_state.PC++;
}

void CVT_D_W()
{
    if (check_cop1_unusable()) return;
    set_rounding();
    *g_state.reg_cop1_double[cffd()] = *((int32_t *)g_state.reg_cop1_simple[cffs()]);
    g_state.PC++;
}

void ADD_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cfft()])) return;
    *g_state.reg_cop1_simple[cffd()] = *g_state.reg_cop1_simple[cffs()] + *g_state.reg_cop1_simple[cfft()];
    if (reject_float_output(*g_state.reg_cop1_simple[cffd()])) return;
    g_state.PC++;
}

void SUB_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cfft()])) return;
    *g_state.reg_cop1_simple[cffd()] = *g_state.reg_cop1_simple[cffs()] - *g_state.reg_cop1_simple[cfft()];
    if (reject_float_output(*g_state.reg_cop1_simple[cffd()])) return;
    g_state.PC++;
}

void MUL_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cfft()])) return;
    *g_state.reg_cop1_simple[cffd()] = *g_state.reg_cop1_simple[cffs()] * *g_state.reg_cop1_simple[cfft()];
    if (reject_float_output(*g_state.reg_cop1_simple[cffd()])) return;
    g_state.PC++;
}

void DIV_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cfft()])) return;
    *g_state.reg_cop1_simple[cffd()] = *g_state.reg_cop1_simple[cffs()] / *g_state.reg_cop1_simple[cfft()];
    if (reject_float_output(*g_state.reg_cop1_simple[cffd()])) return;
    g_state.PC++;
}

void SQRT_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    *g_state.reg_cop1_simple[cffd()] = sqrt(*g_state.reg_cop1_simple[cffs()]);
    if (reject_float_output(*g_state.reg_cop1_simple[cffd()])) return;
    g_state.PC++;
}

void ABS_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    *g_state.reg_cop1_simple[cffd()] = fabs(*g_state.reg_cop1_simple[cffs()]);
    // ABS cannot fail
    g_state.PC++;
}

void MOV_S()
{
    if (check_cop1_unusable()) return;
    // MOV is not an arithmetic instruction, no check needed
    *g_state.reg_cop1_simple[cffd()] = *g_state.reg_cop1_simple[cffs()];
    g_state.PC++;
}

void NEG_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    *g_state.reg_cop1_simple[cffd()] = -(*g_state.reg_cop1_simple[cffs()]);
    // NEG cannot fail
    g_state.PC++;
}

void ROUND_L_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int64_t, MUP_ROUND_NEAREST>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_double[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void TRUNC_L_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int64_t, MUP_ROUND_TRUNC>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_double[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void CEIL_L_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int64_t, MUP_ROUND_CEIL>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_double[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void FLOOR_L_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int64_t, MUP_ROUND_FLOOR>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_double[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void ROUND_W_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int32_t, MUP_ROUND_NEAREST>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_simple[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void TRUNC_W_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int32_t, MUP_ROUND_TRUNC>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_simple[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void CEIL_W_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int32_t, MUP_ROUND_CEIL>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_simple[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void FLOOR_W_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int32_t, MUP_ROUND_FLOOR>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_simple[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void CVT_D_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    *g_state.reg_cop1_double[cffd()] = *g_state.reg_cop1_simple[cffs()];
    g_state.PC++;
}

void CVT_W_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int32_t>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_simple[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void CVT_L_S()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_simple[cffs()])) return;
    convert_to_integer<int64_t>(g_state.reg_cop1_simple[cffs()], g_state.reg_cop1_double[cffd()]);
    if (reject_float_conversion()) return;
    g_state.PC++;
}

void C_F_S()
{
    if (check_cop1_unusable()) return;
    g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_UN_S()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()]))
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_EQ_S()
{
    if (check_cop1_unusable()) return;
    const float a = *g_state.reg_cop1_simple[cffs()], b = *g_state.reg_cop1_simple[cfft()];
    // COMPAT: The dynarec interprets some instructions, such as the first one of a block that hasn't been compiled yet.
    // Those have always compared NaNs accurately, even though its compiled code didn't. Following the setting there
    // could desync movies that were recorded with the legacy behaviour.
    if (std::isnan(a) || std::isnan(b) ? !g_state.dynacore && !is_ceqs_accurate() : a == b)
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_UEQ_S()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()]) ||
        *g_state.reg_cop1_simple[cffs()] == *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_OLT_S()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_state.reg_cop1_simple[cffs()]) && !std::isnan(*g_state.reg_cop1_simple[cfft()]) &&
        *g_state.reg_cop1_simple[cffs()] < *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_ULT_S()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()]) ||
        *g_state.reg_cop1_simple[cffs()] < *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_OLE_S()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_state.reg_cop1_simple[cffs()]) && !std::isnan(*g_state.reg_cop1_simple[cfft()]) &&
        *g_state.reg_cop1_simple[cffs()] <= *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_ULE_S()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()]) ||
        *g_state.reg_cop1_simple[cffs()] <= *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

// From here down are the *signaling* comparisons (condition bit 3 set): they raise Invalid
// Operation on any NaN operand, quiet ones included, so they need this check. The unordered
// half above only signals on a signaling NaN and just folds NaN into the result instead.
// Gated on float_exception_emulation like every other FP-exception check (Cop1Helpers.hpp).
void C_SF_S()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()])))
    {
        fail_float_input();
        return;
    }
    g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_NGLE_S()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()])))
    {
        fail_float_input();
        return;
    }
    g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_SEQ_S()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_simple[cffs()] == *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_NGL_S()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_simple[cffs()] == *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_LT_S()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_simple[cffs()] < *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_NGE_S()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_simple[cffs()] < *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_LE_S()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_simple[cffs()] <= *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_NGT_S()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_simple[cffs()]) || std::isnan(*g_state.reg_cop1_simple[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_simple[cffs()] <= *g_state.reg_cop1_simple[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

// Double-precision operations

void ADD_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    if (reject_float_input(*g_state.reg_cop1_double[cfft()])) return;
    *g_state.reg_cop1_double[cffd()] = *g_state.reg_cop1_double[cffs()] + *g_state.reg_cop1_double[cfft()];
    if (reject_float_output(*g_state.reg_cop1_double[cffd()])) return;
    g_state.PC++;
}

void SUB_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    if (reject_float_input(*g_state.reg_cop1_double[cfft()])) return;
    *g_state.reg_cop1_double[cffd()] = *g_state.reg_cop1_double[cffs()] - *g_state.reg_cop1_double[cfft()];
    if (reject_float_output(*g_state.reg_cop1_double[cffd()])) return;
    g_state.PC++;
}

void MUL_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    if (reject_float_input(*g_state.reg_cop1_double[cfft()])) return;
    *g_state.reg_cop1_double[cffd()] = *g_state.reg_cop1_double[cffs()] * *g_state.reg_cop1_double[cfft()];
    if (reject_float_output(*g_state.reg_cop1_double[cffd()])) return;
    g_state.PC++;
}

void DIV_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    if (reject_float_input(*g_state.reg_cop1_double[cfft()])) return;
    *g_state.reg_cop1_double[cffd()] = *g_state.reg_cop1_double[cffs()] / *g_state.reg_cop1_double[cfft()];
    if (reject_float_output(*g_state.reg_cop1_double[cffd()])) return;
    g_state.PC++;
}

void SQRT_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    *g_state.reg_cop1_double[cffd()] = sqrt(*g_state.reg_cop1_double[cffs()]);
    if (reject_float_output(*g_state.reg_cop1_double[cffd()])) return;
    g_state.PC++;
}

void ABS_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    *g_state.reg_cop1_double[cffd()] = fabs(*g_state.reg_cop1_double[cffs()]);
    // ABS cannot fail
    g_state.PC++;
}

void MOV_D()
{
    if (check_cop1_unusable()) return;
    // MOV is not an arithmetic instruction, no check needed
    *g_state.reg_cop1_double[cffd()] = *g_state.reg_cop1_double[cffs()];
    g_state.PC++;
}

void NEG_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    *g_state.reg_cop1_double[cffd()] = -(*g_state.reg_cop1_double[cffs()]);
    // NEG cannot fail
    g_state.PC++;
}

void ROUND_L_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int64_t, MUP_ROUND_NEAREST>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_double[cffd()]);
    g_state.PC++;
}

void TRUNC_L_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int64_t, MUP_ROUND_TRUNC>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_double[cffd()]);
    g_state.PC++;
}

void CEIL_L_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int64_t, MUP_ROUND_CEIL>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_double[cffd()]);
    g_state.PC++;
}

void FLOOR_L_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int64_t, MUP_ROUND_FLOOR>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_double[cffd()]);
    g_state.PC++;
}

void ROUND_W_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int32_t, MUP_ROUND_NEAREST>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_simple[cffd()]);
    g_state.PC++;
}

void TRUNC_W_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int32_t, MUP_ROUND_TRUNC>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_simple[cffd()]);
    g_state.PC++;
}

void CEIL_W_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int32_t, MUP_ROUND_CEIL>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_simple[cffd()]);
    g_state.PC++;
}

void FLOOR_W_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int32_t, MUP_ROUND_FLOOR>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_simple[cffd()]);
    g_state.PC++;
}

void CVT_S_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    if (get_sync_config().wii_vc_emulation)
    {
        set_rounding(MUP_ROUND_TRUNC);
    }
    *g_state.reg_cop1_simple[cffd()] = *g_state.reg_cop1_double[cffs()];
    if (get_sync_config().wii_vc_emulation)
    {
        set_rounding();
    }
    if (reject_float_output(*g_state.reg_cop1_simple[cffd()])) return;
    g_state.PC++;
}

void CVT_W_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int32_t>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_simple[cffd()]);
    g_state.PC++;
}

void CVT_L_D()
{
    if (check_cop1_unusable()) return;
    if (reject_float_input(*g_state.reg_cop1_double[cffs()])) return;
    convert_to_integer<int64_t>(g_state.reg_cop1_double[cffs()], g_state.reg_cop1_double[cffd()]);
    g_state.PC++;
}

void C_F_D()
{
    if (check_cop1_unusable()) return;
    g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_UN_D()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()]))
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_EQ_D()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_state.reg_cop1_double[cffs()]) && !std::isnan(*g_state.reg_cop1_double[cfft()]) &&
        *g_state.reg_cop1_double[cffs()] == *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_UEQ_D()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()]) ||
        *g_state.reg_cop1_double[cffs()] == *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_OLT_D()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_state.reg_cop1_double[cffs()]) && !std::isnan(*g_state.reg_cop1_double[cfft()]) &&
        *g_state.reg_cop1_double[cffs()] < *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_ULT_D()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()]) ||
        *g_state.reg_cop1_double[cffs()] < *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_OLE_D()
{
    if (check_cop1_unusable()) return;
    if (!std::isnan(*g_state.reg_cop1_double[cffs()]) && !std::isnan(*g_state.reg_cop1_double[cfft()]) &&
        *g_state.reg_cop1_double[cffs()] <= *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_ULE_D()
{
    if (check_cop1_unusable()) return;
    if (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()]) ||
        *g_state.reg_cop1_double[cffs()] <= *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

// Signaling comparisons, as in Cop1S.cpp: a NaN operand raises Invalid Operation here,
// while the unordered half above just folds NaN into the comparison result.
void C_SF_D()
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()])))
    {
        fail_float_input();
        return;
    }
    g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_NGLE_D()
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()])))
    {
        fail_float_input();
        return;
    }
    g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_SEQ_D()
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_double[cffs()] == *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_NGL_D()
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_double[cffs()] == *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_LT_D()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_double[cffs()] < *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_NGE_D()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_double[cffs()] < *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_LE_D()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_double[cffs()] <= *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}

void C_NGT_D()
{
    if (check_cop1_unusable()) return;
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*g_state.reg_cop1_double[cffs()]) || std::isnan(*g_state.reg_cop1_double[cfft()])))
    {
        fail_float_input();
        return;
    }
    if (*g_state.reg_cop1_double[cffs()] <= *g_state.reg_cop1_double[cfft()])
        g_state.FCR31 |= 0x800000;
    else
        g_state.FCR31 &= ~0x800000;
    g_state.PC++;
}
} // namespace Core::R4300
