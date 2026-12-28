/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Dynarec.hpp"
#include <R4300/Exception.hpp>
#include <R4300/Interpreter/PureInterp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Macros.hpp>
#include <cstdint>

// Unused, this seems to be handled in pure_interp.c prefetch()
void address_error_exception()
{
    critical_stop("address_error_exception");
}

// Unused, an TLB entry is marked as invalid
void TLB_invalid_exception()
{
    if (g_r4300.delay_slot)
    {
        g_r4300.skip_jump = 1;
        critical_stop("Delay Slot - TLB refill exception");
    }
    critical_stop("TLB invalid exception");
}

// Unused, 64-bit miss (is this even used on n64?)
void XTLB_refill_exception(uint64_t addresse)
{
    critical_stop("XTLB refill exception");
}

// Means no such virtual->physical translation exists
void TLB_refill_exception(uint32_t address, int32_t w)
{
    int32_t usual_handler = 0, i;
    // g_core->log_error("TLB_refill_exception:{:#06x}\n", address);
    if (!g_r4300.dynacore && w != 2) update_count();
    if (w == 1)
        core_Cause = (3 << 2);
    else
        core_Cause = (2 << 2);
    core_BadVAddr = address;
    core_Context = (core_Context & 0xFF80000F) | ((address >> 9) & 0x007FFFF0);
    core_EntryHi = address & 0xFFFFE000;
    if (core_Status & 0x2) // Test de EXL
    {
        if (g_r4300.interpcore)
            g_pure_interpreter.address = 0x80000180;
        else
            jump_to(0x80000180);
        if (g_r4300.delay_slot == 1 || g_r4300.delay_slot == 3)
            core_Cause |= 0x80000000;
        else
            core_Cause &= 0x7FFFFFFF;
    }
    else
    {
        if (!g_r4300.interpcore)
        {
            if (w != 2)
                core_EPC = g_r4300.PC->addr;
            else
                core_EPC = address;
        }
        else
            core_EPC = g_pure_interpreter.address;

        core_Cause &= ~0x80000000;
        core_Status |= 0x2; // EXL=1

        if (address >= 0x80000000 && address < 0xc0000000) usual_handler = 1;
        for (i = 0; i < 32; i++)
        {
            if (/*tlb_e[i].v_even &&*/ address >= g_r4300.tlb_e[i].start_even && address <= g_r4300.tlb_e[i].end_even)
                usual_handler = 1;
            if (/*tlb_e[i].v_odd &&*/ address >= g_r4300.tlb_e[i].start_odd && address <= g_r4300.tlb_e[i].end_odd)
                usual_handler = 1;
        }
        if (usual_handler)
        {
            if (g_r4300.interpcore)
                g_pure_interpreter.address = 0x80000180;
            else
                jump_to(0x80000180);
        }
        else
        {
            if (g_r4300.interpcore)
                g_pure_interpreter.address = 0x80000000;
            else
                jump_to(0x80000000);
        }
    }
    if (g_r4300.delay_slot == 1 || g_r4300.delay_slot == 3)
    {
        core_Cause |= 0x80000000;
        core_EPC -= 4;
    }
    else
    {
        core_Cause &= 0x7FFFFFFF;
    }
    if (w != 2) core_EPC -= 4;

    if (g_r4300.interpcore)
        g_r4300.last_addr = g_pure_interpreter.address;
    else
        g_r4300.last_addr = g_r4300.PC->addr;

#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        dynarec_jump();
        if (!g_r4300.dynarec_interp) g_r4300.delay_slot = 0;
    }
#endif

    if (!g_r4300.dynacore || g_r4300.dynarec_interp)
    {
        g_r4300.dynarec_interp = 0;
        if (g_r4300.delay_slot)
        {
            if (g_pure_interpreter.address)
                g_r4300.skip_jump = g_pure_interpreter.address;
            else
                g_r4300.skip_jump = g_r4300.PC->addr;
            g_r4300.next_interrupt = 0;
        }
    }
}

// Unused, aka TLB modified Exception, entry is not writable
void TLB_mod_exception()
{
    critical_stop("TLB mod exception");
}

// Unused
void integer_overflow_exception()
{
    critical_stop("integer overflow exception");
}

// Unused, handled somewhere else
void coprocessor_unusable_exception()
{
    critical_stop("coprocessor_unusable_exception");
}

// General handler, passes execution to default n64 handler
void exception_general()
{
    update_count();
    // EXL bit, 1 = exception level
    core_Status |= 2;

    // Exception return address
    if (!g_r4300.interpcore)
        core_EPC = g_r4300.PC->addr;
    else
        core_EPC = g_pure_interpreter.address;

    // g_core->log_error("exception, Cause: {:#06x} EPC: {:#06x} \n", Cause, EPC);

    // Highest bit of Cause tells if exception has been executed in branch delay slot
    // delay_slot seems to always be 0 or 1, why is there reference to 3 ?
    // if delay_slot, arrange the registers as it should be on n64 (emu uses a variable)
    if (g_r4300.delay_slot == 1 || g_r4300.delay_slot == 3)
    {
        core_Cause |= 0x80000000;
        core_EPC -= 4;
    }
    else
    {
        core_Cause &= 0x7FFFFFFF; // make sure its cleared?
    }

    // exception handler is always at 0x80000180, continue there
    if (g_r4300.interpcore)
    {
        g_pure_interpreter.address = 0x80000180;
        g_r4300.last_addr = g_pure_interpreter.address;
    }
    else
    {
        jump_to(0x80000180);
        g_r4300.last_addr = g_r4300.PC->addr;
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        dynarec_jump();
        if (!g_r4300.dynarec_interp) g_r4300.delay_slot = 0;
    }
#endif
    if (!g_r4300.dynacore || g_r4300.dynarec_interp)
    {
        g_r4300.dynarec_interp = 0;
        if (g_r4300.delay_slot)
        {
            if (g_r4300.interpcore)
                g_r4300.skip_jump = g_pure_interpreter.address;
            else
                g_r4300.skip_jump = g_r4300.PC->addr;
            g_r4300.next_interrupt = 0;
        }
    }
}
