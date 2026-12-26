/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Ops.hpp"
#include "R4300.hpp"
#include "Macros.hpp"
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
