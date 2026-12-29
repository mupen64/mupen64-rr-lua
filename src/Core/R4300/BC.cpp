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

namespace Core::R4300
{
void BC1F()
{
    if (check_cop1_unusable()) return;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if ((g_state.FCR31 & 0x800000) == 0 && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BC1F_OUT()
{
    if (check_cop1_unusable()) return;
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && (g_state.FCR31 & 0x800000) == 0)
        jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BC1F_IDLE()
{
    int32_t skip;
    if ((g_state.FCR31 & 0x800000) == 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BC1F();
    }
    else
        BC1F();
}

void BC1T()
{
    if (check_cop1_unusable()) return;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if ((g_state.FCR31 & 0x800000) != 0 && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BC1T_OUT()
{
    if (check_cop1_unusable()) return;
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && (g_state.FCR31 & 0x800000) != 0)
        jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BC1T_IDLE()
{
    int32_t skip;
    if ((g_state.FCR31 & 0x800000) != 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BC1T();
    }
    else
        BC1T();
}

void BC1FL()
{
    if (check_cop1_unusable()) return;
    if ((g_state.FCR31 & 0x800000) == 0)
    {
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    }
    else
        g_state.PC += 2;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BC1FL_OUT()
{
    if (check_cop1_unusable()) return;
    if ((g_state.FCR31 & 0x800000) == 0)
    {
        g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    }
    else
        g_state.PC += 2;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BC1FL_IDLE()
{
    int32_t skip;
    if ((g_state.FCR31 & 0x800000) == 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BC1FL();
    }
    else
        BC1FL();
}

void BC1TL()
{
    if (check_cop1_unusable()) return;
    if ((g_state.FCR31 & 0x800000) != 0)
    {
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    }
    else
        g_state.PC += 2;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BC1TL_OUT()
{
    if (check_cop1_unusable()) return;
    if ((g_state.FCR31 & 0x800000) != 0)
    {
        g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
        g_state.PC++;
        g_state.delay_slot = 1;
        g_state.PC->ops();
        update_count();
        g_state.delay_slot = 0;
        if (!g_state.skip_jump) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    }
    else
        g_state.PC += 2;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BC1TL_IDLE()
{
    int32_t skip;
    if ((g_state.FCR31 & 0x800000) != 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BC1TL();
    }
    else
        BC1TL();
}
} // namespace Core::R4300
