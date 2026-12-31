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

namespace Core::Exception
{
// NOTE: SM64 and HackerSM64 never enable 64-bit addressing. Their libultra also uses the same handler for both refill
// vectors.
static bool uses_64bit_addressing()
{
    const uint32_t status = R4300::Status();
    if (status & 0x6u) return status & 0x80u; // EXL or ERL force kernel mode
    switch ((status >> 3) & 3u)               // KSU
    {
    case 0: // kernel
        return status & 0x80u;
    case 1: // supervisor
        return status & 0x40u;
    default: // user
        return status & 0x20u;
    }
}

static uint32_t exception_vector(bool tlb_refill)
{
    const uint32_t base = (R4300::Status() & (1u << 22)) ? 0xBFC00200u : 0x80000000u; // Status.BEV
    if (!tlb_refill) return base + 0x180u;
    return uses_64bit_addressing() ? base + 0x80u : base;
}

static void set_bad_address_regs(uint32_t address)
{
    const uint64_t badvaddr = static_cast<uint64_t>(static_cast<int32_t>(address));
    R4300::cop0_set_64(8, badvaddr);
    const uint64_t ctx = (R4300::cop0_get_64(4) & 0xFFFFFFFFFF800000ULL) | ((badvaddr >> 9) & 0x00000000007FFFF0ULL);
    R4300::cop0_set_64(4, ctx);
    const uint64_t xctx = (R4300::cop0_get_64(20) & 0xFFFFFFFE00000000ULL) |
                          ((badvaddr >> 31) & 0x0000000180000000ULL) | ((badvaddr >> 9) & 0x000000007FFFFFF0ULL);
    R4300::cop0_set_64(20, xctx);
    const uint64_t entry_hi =
        (badvaddr & 0xC00000FFFFFFE000ULL) | (static_cast<uint64_t>(R4300::g_state.reg_cop0[10]) & 0xFFu);
    R4300::cop0_set_64(10, entry_hi);
}

void address_error_exception(uint32_t address, int32_t w)
{
    if (!R4300::g_state.dynacore && w != 2) R4300::update_count();
    const uint32_t exc_code = (w == 1) ? (5u << 2) : (4u << 2); // AdES / AdEL
    // Preserve Cause.BD (if EXL=1) and Cause.IP; clear Cause.CE.
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | exc_code;
    set_bad_address_regs(address);
    if (w == 2 && !(R4300::Status() & 0x2u))
    {
        R4300::cop0_set_64(14, static_cast<uint64_t>(static_cast<int32_t>(address)));
        R4300::Cause() &= 0x7FFFFFFFu;
        R4300::Status() |= 0x2u;
    }
    exception_general();
}

// Unused, an TLB entry is marked as invalid
void TLB_invalid_exception()
{
    if (R4300::g_state.delay_slot)
    {
        R4300::g_state.skip_jump = 1;
        R4300::critical_stop({TextKey::error_delay_slot_tlb_refill});
    }
    R4300::critical_stop({TextKey::error_tlb_invalid});
}

// Unused, 64-bit miss (is this even used on n64?)
void XTLB_refill_exception(uint64_t addresse)
{
    R4300::critical_stop({TextKey::error_xtlb_refill});
}

// Means no usable virtual->physical translation exists
void TLB_refill_exception(uint32_t address, int32_t w)
{
    // jump_to clears this, but an interpreted branch must still be abandoned if its delay slot raised the exception.
    // (cf. https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/r4300/cp0.c#L184-L211)
    const bool dynarec_interp = R4300::g_state.dynarec_interp;
    // g_core->log_error("TLB_refill_exception:{:#06x}\n", address);
    if (!R4300::g_state.dynacore && w != 2) R4300::update_count();
    // Only a true miss uses the refill vector. Invalid and clean pages go through the general one.
    // (cf. https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/r4300/cp0.c#L263-L277)
    bool refill = address < 0x80000000 || address >= 0xc0000000;
    bool modified = false;
    const uint32_t asid = R4300::EntryHi() & 0xFFu;
    for (const auto &e : R4300::g_state.tlb_e)
    {
        if (!e.g && e.asid != asid) continue;
        const bool even = address >= e.start_even && address <= e.end_even;
        const bool odd = address >= e.start_odd && address <= e.end_odd;
        if (!even && !odd) continue;
        refill = false;
        modified = w == 1 && (even ? e.v_even && !e.d_even : e.v_odd && !e.d_odd);
        break;
    }

    const uint32_t exc_code = modified ? (1u << 2) : (w == 1) ? (3u << 2) : (2u << 2);
    // Preserve Cause.BD (if EXL=1) and Cause.IP; clear Cause.CE.
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | exc_code;
    set_bad_address_regs(address);
    if (R4300::Status() & 0x2u) // EXL=1: do not modify EPC, Cause.BD, or Status.EXL
    {
        const uint32_t vector = exception_vector(false);
        if (R4300::g_state.interpcore)
            PureInterp::g_state.address = vector;
        else
            R4300::jump_to(vector);
    }
    else
    {
        if (!R4300::g_state.interpcore)
        {
            if (w != 2)
                R4300::EPC() = R4300::g_state.PC->addr;
            else
                R4300::EPC() = address;
        }
        else
            R4300::EPC() = PureInterp::g_state.address;

        if (w != 2) R4300::EPC() -= 4;

        if (R4300::g_state.delay_slot == 1 || R4300::g_state.delay_slot == 3)
        {
            R4300::Cause() |= 0x80000000u;
            R4300::EPC() -= 4;
        }
        else
        {
            R4300::Cause() &= 0x7FFFFFFFu;
        }
        R4300::g_state.reg_cop0_hi[14] = (R4300::EPC() & 0x80000000u) ? 0xFFFFFFFFu : 0u;
        R4300::Status() |= 0x2u; // EXL=1

        const uint32_t vector = exception_vector(refill);
        if (R4300::g_state.interpcore)
            PureInterp::g_state.address = vector;
        else
            R4300::jump_to(vector);
    }

    if (R4300::g_state.interpcore)
        R4300::g_state.last_addr = PureInterp::g_state.address;
    else
        R4300::g_state.last_addr = R4300::g_state.PC->addr;

#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (R4300::g_state.dynacore)
    {
        Dynarec::jump();
        if (!dynarec_interp) R4300::g_state.delay_slot = 0;
    }
#endif

    if (!R4300::g_state.dynacore || dynarec_interp)
    {
        R4300::g_state.dynarec_interp = 0;
        if (R4300::g_state.delay_slot)
        {
            if (R4300::g_state.interpcore)
                R4300::g_state.skip_jump = PureInterp::g_state.address;
            else
                R4300::g_state.skip_jump = R4300::g_state.PC->addr;
            R4300::g_state.next_interrupt = 0;
        }
    }
}

// Unused, aka TLB modified Exception, entry is not writable
void TLB_mod_exception()
{
    R4300::critical_stop({TextKey::error_tlb_mod});
}

void integer_overflow_exception()
{
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | (12u << 2);
    exception_general();
}

// Unused, handled somewhere else
void coprocessor_unusable_exception()
{
    R4300::critical_stop({TextKey::error_coprocessor_unusable});
}

// General handler, passes execution to default n64 handler
void exception_general()
{
    R4300::update_count();
    if (!(R4300::Status() & 0x2u))
    {
        // Exception return address
        if (!R4300::g_state.interpcore)
            R4300::EPC() = R4300::g_state.PC->addr;
        else
            R4300::EPC() = PureInterp::g_state.address;

        // Highest bit of Cause tells if exception has been executed in branch delay slot
        if (R4300::g_state.delay_slot == 1 || R4300::g_state.delay_slot == 3)
        {
            R4300::Cause() |= 0x80000000u;
            R4300::EPC() -= 4;
        }
        else
        {
            R4300::Cause() &= 0x7FFFFFFFu;
        }
        R4300::g_state.reg_cop0_hi[14] = (R4300::EPC() & 0x80000000u) ? 0xFFFFFFFFu : 0u;

        // EXL bit, 1 = exception level
        R4300::Status() |= 0x2u;
    }

    const bool dynarec_interp = R4300::g_state.dynarec_interp;
    const uint32_t vector = exception_vector(false);
    if (R4300::g_state.interpcore)
    {
        PureInterp::g_state.address = vector;
        R4300::g_state.last_addr = PureInterp::g_state.address;
    }
    else
    {
        R4300::jump_to(vector);
        R4300::g_state.last_addr = R4300::g_state.PC->addr;
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (R4300::g_state.dynacore)
    {
        Dynarec::jump();
        if (!dynarec_interp) R4300::g_state.delay_slot = 0;
    }
#endif
    if (!R4300::g_state.dynacore || dynarec_interp)
    {
        R4300::g_state.dynarec_interp = 0;
        if (R4300::g_state.delay_slot)
        {
            if (R4300::g_state.interpcore)
                R4300::g_state.skip_jump = PureInterp::g_state.address;
            else
                R4300::g_state.skip_jump = R4300::g_state.PC->addr;
            R4300::g_state.next_interrupt = 0;
        }
    }
}
} // namespace Core::Exception
