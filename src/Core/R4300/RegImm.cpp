/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Ops.hpp>
#include <R4300/Macros.hpp>
#include <cstdint>

void BLTZ()
{
    g_r4300.local_rs = core_irs;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs < 0 && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLTZ_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump && g_r4300.local_rs < 0) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLTZ_IDLE()
{
    int32_t skip;
    if (core_irs < 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BLTZ();
    }
    else
        BLTZ();
}

void BGEZ()
{
    g_r4300.local_rs = core_irs;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs >= 0 && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGEZ_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump && g_r4300.local_rs >= 0) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGEZ_IDLE()
{
    int32_t skip;
    if (core_irs >= 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BGEZ();
    }
    else
        BGEZ();
}

void BLTZL()
{
    if (core_irs < 0)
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

void BLTZL_OUT()
{
    if (core_irs < 0)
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

void BLTZL_IDLE()
{
    int32_t skip;
    if (core_irs < 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BLTZL();
    }
    else
        BLTZL();
}

void BGEZL()
{
    if (core_irs >= 0)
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

void BGEZL_OUT()
{
    if (core_irs >= 0)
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

void BGEZL_IDLE()
{
    int32_t skip;
    if (core_irs >= 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BGEZL();
    }
    else
        BGEZL();
}

void BLTZAL()
{
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = g_r4300.PC->addr + 8;
    if ((&core_irs) != (g_r4300.reg + 31))
    {
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (g_r4300.local_rs < 0 && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    }
    else
        g_core->log_error("erreur dans bltzal");
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLTZAL_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = g_r4300.PC->addr + 8;
    if ((&core_irs) != (g_r4300.reg + 31))
    {
        g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump && g_r4300.local_rs < 0) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    }
    else
        g_core->log_error("erreur dans bltzal");
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLTZAL_IDLE()
{
    int32_t skip;
    if (core_irs < 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BLTZAL();
    }
    else
        BLTZAL();
}

void BGEZAL()
{
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = g_r4300.PC->addr + 8;
    if ((&core_irs) != (g_r4300.reg + 31))
    {
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (g_r4300.local_rs >= 0 && !g_r4300.skip_jump) g_r4300.PC += (g_r4300.PC - 2)->f.i.immediate - 1;
    }
    else
        g_core->log_info("erreur dans bgezal");
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGEZAL_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = g_r4300.PC->addr + 8;
    if ((&core_irs) != (g_r4300.reg + 31))
    {
        g_r4300.jump_target = (int32_t)g_r4300.PC->f.i.immediate;
        g_r4300.PC++;
        g_r4300.delay_slot = 1;
        g_r4300.PC->ops();
        update_count();
        g_r4300.delay_slot = 0;
        if (!g_r4300.skip_jump && g_r4300.local_rs >= 0) jump_to(g_r4300.PC->addr + ((g_r4300.jump_target - 1) << 2));
    }
    else
        g_core->log_info("erreur dans bgezal");
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGEZAL_IDLE()
{
    int32_t skip;
    if (core_irs >= 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BGEZAL();
    }
    else
        BGEZAL();
}

void BLTZALL()
{
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = g_r4300.PC->addr + 8;
    if ((&core_irs) != (g_r4300.reg + 31))
    {
        if (g_r4300.local_rs < 0)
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
    }
    else
        g_core->log_info("erreur dans bltzall");
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLTZALL_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = g_r4300.PC->addr + 8;
    if ((&core_irs) != (g_r4300.reg + 31))
    {
        if (g_r4300.local_rs < 0)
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
    }
    else
        g_core->log_info("erreur dans bltzall");
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BLTZALL_IDLE()
{
    int32_t skip;
    if (core_irs < 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BLTZALL();
    }
    else
        BLTZALL();
}

void BGEZALL()
{
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = g_r4300.PC->addr + 8;
    if ((&core_irs) != (g_r4300.reg + 31))
    {
        if (g_r4300.local_rs >= 0)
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
    }
    else
        g_core->log_info("erreur dans bgezall");
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGEZALL_OUT()
{
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = g_r4300.PC->addr + 8;
    if ((&core_irs) != (g_r4300.reg + 31))
    {
        if (g_r4300.local_rs >= 0)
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
    }
    else
        g_core->log_info("erreur dans bgezall");
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void BGEZALL_IDLE()
{
    int32_t skip;
    if (core_irs >= 0)
    {
        update_count();
        skip = g_r4300.next_interrupt - core_Count;
        if (skip > 3)
            core_Count += (skip & 0xFFFFFFFC);
        else
            BGEZALL();
    }
    else
        BGEZALL();
}
