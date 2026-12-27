/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "R4300.hpp"
#include <R4300/Precomp.hpp>
#include "Ops.hpp"
#include "Macros.hpp"
#include "Interrupt.hpp"
#include <cstdint>

void BC1F()
{
    if (check_cop1_unusable()) return;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if ((g_r4300.FCR31 & 0x800000) == 0 && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BC1F_OUT()
{
    if (check_cop1_unusable()) return;
    g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump && (g_r4300.FCR31 & 0x800000) == 0)
        jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BC1F_IDLE()
{
    int32_t skip;
    if ((g_r4300.FCR31 & 0x800000) == 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BC1F();
    }
    else
        BC1F();
}

void BC1T()
{
    if (check_cop1_unusable()) return;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if ((g_r4300.FCR31 & 0x800000) != 0 && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BC1T_OUT()
{
    if (check_cop1_unusable()) return;
    g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump && (g_r4300.FCR31 & 0x800000) != 0)
        jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BC1T_IDLE()
{
    int32_t skip;
    if ((g_r4300.FCR31 & 0x800000) != 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BC1T();
    }
    else
        BC1T();
}

void BC1FL()
{
    if (check_cop1_unusable()) return;
    if ((g_r4300.FCR31 & 0x800000) == 0)
    {
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    }
    else
        g_r4300.PC += 2;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BC1FL_OUT()
{
    if (check_cop1_unusable()) return;
    if ((g_r4300.FCR31 & 0x800000) == 0)
    {
        g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    }
    else
        g_r4300.PC += 2;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BC1FL_IDLE()
{
    int32_t skip;
    if ((g_r4300.FCR31 & 0x800000) == 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BC1FL();
    }
    else
        BC1FL();
}

void BC1TL()
{
    if (check_cop1_unusable()) return;
    if ((g_r4300.FCR31 & 0x800000) != 0)
    {
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    }
    else
        g_r4300.PC += 2;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BC1TL_OUT()
{
    if (check_cop1_unusable()) return;
    if ((g_r4300.FCR31 & 0x800000) != 0)
    {
        g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    }
    else
        g_r4300.PC += 2;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BC1TL_IDLE()
{
    int32_t skip;
    if ((g_r4300.FCR31 & 0x800000) != 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BC1TL();
    }
    else
        BC1TL();
}
