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

static uint32_t exception_vector(bool tlb_refill)
{
    const uint32_t base = (core_Status & (1u << 22)) ? 0xBFC00200u : 0x80000000u; // Status.BEV
    return tlb_refill ? base : (base + 0x180u);
}

static void set_bad_address_regs(uint32_t address)
{
    const uint64_t badvaddr = static_cast<uint64_t>(static_cast<int32_t>(address));
    cop0_set_64(8, badvaddr);
    const uint64_t ctx = (cop0_get_64(4) & 0xFFFFFFFFFF800000ULL) | ((badvaddr >> 9) & 0x00000000007FFFF0ULL);
    cop0_set_64(4, ctx);
    const uint64_t xctx = (cop0_get_64(20) & 0xFFFFFFFE00000000ULL) | ((badvaddr >> 31) & 0x0000000180000000ULL) |
                          ((badvaddr >> 9) & 0x000000007FFFFFF0ULL);
    cop0_set_64(20, xctx);
    const uint64_t entry_hi =
        (badvaddr & 0xC00000FFFFFFE000ULL) | (static_cast<uint64_t>(g_r4300.reg_cop0[10]) & 0xFFu);
    cop0_set_64(10, entry_hi);
}

void address_error_exception(uint32_t address, int32_t w)
{
    if (!g_r4300.dynacore && w != 2) update_count();
    const uint32_t exc_code = (w == 1) ? (5u << 2) : (4u << 2); // AdES / AdEL
    // Preserve Cause.BD (if EXL=1) and Cause.IP; clear Cause.CE.
    core_Cause = (core_Cause & 0x8000FF00u) | exc_code;
    set_bad_address_regs(address);
    if (w == 2 && !(core_Status & 0x2u))
    {
        cop0_set_64(14, static_cast<uint64_t>(static_cast<int32_t>(address)));
        core_Cause &= 0x7FFFFFFFu;
        core_Status |= 0x2u;
    }
    exception_general();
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
    const uint32_t exc_code = (w == 1) ? (3u << 2) : (2u << 2);
    // Preserve Cause.BD (if EXL=1) and Cause.IP; clear Cause.CE.
    core_Cause = (core_Cause & 0x8000FF00u) | exc_code;
    set_bad_address_regs(address);
    if (core_Status & 0x2u) // EXL=1: do not modify EPC, Cause.BD, or Status.EXL
    {
        const uint32_t vector = exception_vector(false);
        if (g_r4300.interpcore)
            g_pure_interpreter.address = vector;
        else
            jump_to(vector);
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

        if (w != 2) core_EPC -= 4;

        if (g_r4300.delay_slot == 1 || g_r4300.delay_slot == 3)
        {
            core_Cause |= 0x80000000u;
            core_EPC -= 4;
        }
        else
        {
            core_Cause &= 0x7FFFFFFFu;
        }
        g_r4300.reg_cop0_hi[14] = (core_EPC & 0x80000000u) ? 0xFFFFFFFFu : 0u;
        core_Status |= 0x2u; // EXL=1

        if (address >= 0x80000000 && address < 0xc0000000) usual_handler = 1;
        const uint32_t asid = core_EntryHi & 0xFFu;
        for (i = 0; i < 32; i++)
        {
            const auto &e = g_r4300.tlb_e[i];
            if (!e.g && e.asid != asid) continue;
            if (e.v_even && address >= e.start_even && address <= e.end_even) usual_handler = 1;
            if (e.v_odd && address >= e.start_odd && address <= e.end_odd) usual_handler = 1;
        }
        const uint32_t vector = exception_vector(!usual_handler);
        if (g_r4300.interpcore)
            g_pure_interpreter.address = vector;
        else
            jump_to(vector);
    }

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
    if (!(core_Status & 0x2u))
    {
        // Exception return address
        if (!g_r4300.interpcore)
            core_EPC = g_r4300.PC->addr;
        else
            core_EPC = g_pure_interpreter.address;

        // Highest bit of Cause tells if exception has been executed in branch delay slot
        if (g_r4300.delay_slot == 1 || g_r4300.delay_slot == 3)
        {
            core_Cause |= 0x80000000u;
            core_EPC -= 4;
        }
        else
        {
            core_Cause &= 0x7FFFFFFFu;
        }
        g_r4300.reg_cop0_hi[14] = (core_EPC & 0x80000000u) ? 0xFFFFFFFFu : 0u;

        // EXL bit, 1 = exception level
        core_Status |= 0x2u;
    }

    const uint32_t vector = exception_vector(false);
    if (g_r4300.interpcore)
    {
        g_pure_interpreter.address = vector;
        g_r4300.last_addr = g_pure_interpreter.address;
    }
    else
    {
        jump_to(vector);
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
