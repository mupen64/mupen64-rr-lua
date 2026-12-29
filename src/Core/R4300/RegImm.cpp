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

namespace Core::R4300
{
void BLTZ()
{
    g_state.local_rs = irs();
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (g_state.local_rs < 0 && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BLTZ_OUT()
{
    g_state.local_rs = irs();
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && g_state.local_rs < 0) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BLTZ_IDLE()
{
    int32_t skip;
    if (irs() < 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BLTZ();
    }
    else
        BLTZ();
}

void BGEZ()
{
    g_state.local_rs = irs();
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (g_state.local_rs >= 0 && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BGEZ_OUT()
{
    g_state.local_rs = irs();
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && g_state.local_rs >= 0) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BGEZ_IDLE()
{
    int32_t skip;
    if (irs() >= 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BGEZ();
    }
    else
        BGEZ();
}

void BLTZL()
{
    if (irs() < 0)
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

void BLTZL_OUT()
{
    if (irs() < 0)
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

void BLTZL_IDLE()
{
    int32_t skip;
    if (irs() < 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BLTZL();
    }
    else
        BLTZL();
}

void BGEZL()
{
    if (irs() >= 0)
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

void BGEZL_OUT()
{
    if (irs() >= 0)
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

void BGEZL_IDLE()
{
    int32_t skip;
    if (irs() >= 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BGEZL();
    }
    else
        BGEZL();
}

void BLTZAL()
{
    g_state.local_rs = irs();
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (g_state.local_rs < 0 && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BLTZAL_OUT()
{
    g_state.local_rs = irs();
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && g_state.local_rs < 0) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BLTZAL_IDLE()
{
    int32_t skip;
    if (irs() < 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BLTZAL();
    }
    else
        BLTZAL();
}

void BGEZAL()
{
    g_state.local_rs = irs();
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (g_state.local_rs >= 0 && !g_state.skip_jump) g_state.PC += (g_state.PC - 2)->f.i.immediate - 1;
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BGEZAL_OUT()
{
    g_state.local_rs = irs();
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    g_state.jump_target = (int32_t)g_state.PC->f.i.immediate;
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump && g_state.local_rs >= 0) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void BGEZAL_IDLE()
{
    int32_t skip;
    if (irs() >= 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BGEZAL();
    }
    else
        BGEZAL();
}

void BLTZALL()
{
    g_state.local_rs = irs();
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    if (g_state.local_rs < 0)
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

void BLTZALL_OUT()
{
    g_state.local_rs = irs();
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    if (g_state.local_rs < 0)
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

void BLTZALL_IDLE()
{
    int32_t skip;
    if (irs() < 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BLTZALL();
    }
    else
        BLTZALL();
}

void BGEZALL()
{
    g_state.local_rs = irs();
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    if (g_state.local_rs >= 0)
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

void BGEZALL_OUT()
{
    g_state.local_rs = irs();
    g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    if (g_state.local_rs >= 0)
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

void BGEZALL_IDLE()
{
    int32_t skip;
    if (irs() >= 0)
    {
        update_count();
        skip = g_state.next_interrupt - Count();
        if (skip > 3)
            Count() += (skip & 0xFFFFFFFC);
        else
            BGEZALL();
    }
    else
        BGEZALL();
}
} // namespace Core::R4300
