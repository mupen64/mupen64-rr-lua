/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "TLB.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <xxh64.h>

#include "Memory.hpp"
#include <R4300/Exception.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Rom.hpp>

namespace Core::TLB
{
void map_tlb_pages(uint32_t start, uint32_t end, uint32_t physical, bool writable)
{
    if (start >= end || (start >= 0x80000000 && end < 0xC0000000) || physical >= 0x20000000) return;

    const uint32_t last_address = end - 1;
    for (uint32_t page = start >> 12; page <= (last_address >> 12); ++page)
    {
        const uint32_t address = std::min((page << 12) | 0xFFF, last_address);
        const uint32_t mapping = 0x80000000 | (physical + (address - start));
        R4300::g_state.tlb_lut_r[page] = mapping;
        if (writable) R4300::g_state.tlb_lut_w[page] = mapping;
    }
}

uint32_t virtual_to_physical_address(uint32_t addresse, int32_t w)
{
    if (addresse >= 0x7f000000 && addresse < 0x80000000) // golden eye hack (it uses TLB a lot)
    {
        if (R4300::g_state.rom.header.CRC1 == std::byteswap(0xDCBC50D1)) // US
            return 0xb0034b30 + (addresse & 0xFFFFFF);
        if (R4300::g_state.rom.header.CRC1 == std::byteswap(0x0414CA61)) // E
            return 0xb00329f0 + (addresse & 0xFFFFFF);
        if (R4300::g_state.rom.header.CRC1 == std::byteswap(0xA24F4CF1)) // J
            return 0xb0034b70 + (addresse & 0xFFFFFF);
    }
    if (w == 1)
    {
        if (R4300::g_state.tlb_lut_w[addresse >> 12])
            return (R4300::g_state.tlb_lut_w[addresse >> 12] & 0xFFFFF000) | (addresse & 0xFFF);
    }
    else
    {
        if (R4300::g_state.tlb_lut_r[addresse >> 12])
            return (R4300::g_state.tlb_lut_r[addresse >> 12] & 0xFFFFF000) | (addresse & 0xFFF);
    }
    Exception::TLB_refill_exception(addresse, w);
    return 0x00000000;
}

int32_t probe_nop(uint32_t address)
{
    uint32_t a;
    if (address < 0x80000000 || address > 0xc0000000)
    {
        if (R4300::g_state.tlb_lut_r[address >> 12])
            a = (R4300::g_state.tlb_lut_r[address >> 12] & 0xFFFFF000) | (address & 0xFFF);
        else
            return 0;
    }
    else
        a = address;

    if (a >= 0xa4000000 && a < 0xa4001000)
    {
        if (!R4300::g_state.SP_DMEM[(a & 0xFFF) / 4])
            return 1;
        else
            return 0;
    }
    else if (a >= 0x80000000 && a < 0x80800000)
    {
        if (!R4300::g_state.rdram[(a & 0x7FFFFF) / 4])
            return 1;
        else
            return 0;
    }
    else
        return 0;
}

static void invalidate_tlb_range(uint32_t start, uint32_t end, bool dirty)
{
    for (uint32_t i = start >> 12; i <= end >> 12; i++)
    {
        const uint32_t phys = R4300::g_state.tlb_lut_r[i];
        if (!R4300::g_state.invalid_code[i] &&
            (R4300::g_state.invalid_code[phys >> 12] || R4300::g_state.invalid_code[(phys >> 12) + 0x20000]))
            R4300::g_state.invalid_code[i] = 1;
        if (!R4300::g_state.invalid_code[i])
        {
            if (phys >= 0x80000000u && phys < 0x80800000u)
                R4300::g_state.blocks[i]->hash =
                    xxh64::hash((const char *)&R4300::g_state.rdram[(phys & 0x7FF000) / 4], 0x1000, 0);
            else if (R4300::g_state.blocks[i])
                R4300::g_state.blocks[i]->hash = 0;
            R4300::g_state.invalid_code[i] = 1;
        }
        else if (R4300::g_state.blocks[i])
        {
            R4300::g_state.blocks[i]->hash = 0;
        }
        R4300::g_state.tlb_lut_r[i] = 0;
    }
    if (dirty)
    {
        for (uint32_t i = start >> 12; i <= end >> 12; i++) R4300::g_state.tlb_lut_w[i] = 0;
    }
}

static void revalidate_tlb_range(uint32_t start, uint32_t end)
{
    for (uint32_t i = start >> 12; i <= end >> 12; i++)
    {
        if (!R4300::g_state.blocks[i] || !R4300::g_state.blocks[i]->hash) continue;
        const uint32_t phys = R4300::g_state.tlb_lut_r[i];
        if (phys >= 0x80000000u && phys < 0x80800000u &&
            R4300::g_state.blocks[i]->hash ==
                xxh64::hash((const char *)&R4300::g_state.rdram[(phys & 0x7FF000) / 4], 0x1000, 0))
            R4300::g_state.invalid_code[i] = 0;
    }
}

static void write_tlb_entry(uint32_t index)
{
    Entry &entry = R4300::g_state.tlb_e[index & 0x1Fu];
    if (entry.v_even) invalidate_tlb_range(entry.start_even, entry.end_even, entry.d_even != 0);
    if (entry.v_odd) invalidate_tlb_range(entry.start_odd, entry.end_odd, entry.d_odd != 0);

    entry.g = (R4300::EntryLo0() & R4300::EntryLo1() & 1);
    entry.pfn_even = (R4300::EntryLo0() & 0x3FFFFFC0) >> 6;
    entry.pfn_odd = (R4300::EntryLo1() & 0x3FFFFFC0) >> 6;
    entry.c_even = (R4300::EntryLo0() & 0x38) >> 3;
    entry.c_odd = (R4300::EntryLo1() & 0x38) >> 3;
    entry.d_even = (R4300::EntryLo0() & 0x4) >> 2;
    entry.d_odd = (R4300::EntryLo1() & 0x4) >> 2;
    entry.v_even = (R4300::EntryLo0() & 0x2) >> 1;
    entry.v_odd = (R4300::EntryLo1() & 0x2) >> 1;
    entry.asid = (R4300::EntryHi() & 0xFF);
    entry.vpn2 = (R4300::EntryHi() & 0xFFFFE000) >> 13;
    entry.mask = (R4300::PageMask() & 0x1FFE000) >> 13;

    const uint32_t masked_vpn2 = entry.vpn2 & ~entry.mask;
    entry.start_even = masked_vpn2 << 13;
    entry.end_even = entry.start_even + (entry.mask << 12) + 0xFFF;
    entry.phys_even = entry.pfn_even << 12;

    if (entry.v_even)
    {
        map_tlb_pages(entry.start_even, entry.end_even, entry.phys_even, entry.d_even);
        revalidate_tlb_range(entry.start_even, entry.end_even);
    }

    entry.start_odd = entry.end_even + 1;
    entry.end_odd = entry.start_odd + (entry.mask << 12) + 0xFFF;
    entry.phys_odd = entry.pfn_odd << 12;

    if (entry.v_odd)
    {
        map_tlb_pages(entry.start_odd, entry.end_odd, entry.phys_odd, entry.d_odd);
        revalidate_tlb_range(entry.start_odd, entry.end_odd);
    }
}

} // namespace Core::TLB

namespace Core::R4300
{
void TLBR()
{
    int32_t index;
    index = Index() & 0x1F;
    PageMask() = g_state.tlb_e[index].mask << 13;
    EntryHi() = ((g_state.tlb_e[index].vpn2 << 13) | g_state.tlb_e[index].asid);
    EntryLo0() = (g_state.tlb_e[index].pfn_even << 6) | (g_state.tlb_e[index].c_even << 3) |
                 (g_state.tlb_e[index].d_even << 2) | (g_state.tlb_e[index].v_even << 1) | g_state.tlb_e[index].g;
    EntryLo1() = (g_state.tlb_e[index].pfn_odd << 6) | (g_state.tlb_e[index].c_odd << 3) |
                 (g_state.tlb_e[index].d_odd << 2) | (g_state.tlb_e[index].v_odd << 1) | g_state.tlb_e[index].g;
    g_state.PC++;
}

void TLBWI()
{
    TLB::write_tlb_entry(Index() & 0x1Fu);
    g_state.PC++;
}

void TLBWR()
{
    update_count();
    const uint32_t wired = Wired();
    Random() = (wired >= 32u) ? ((Count() / 2u) % 32u) : (((Count() / 2u) % (32u - wired)) + wired);
    TLB::write_tlb_entry(Random());
    g_state.PC++;
}

void TLBP()
{
    int32_t i;
    Index() |= 0x80000000;
    for (i = 0; i < 32; i++)
    {
        if (((g_state.tlb_e[i].vpn2 & (~g_state.tlb_e[i].mask)) ==
                (((EntryHi() & 0xFFFFE000) >> 13) & (~g_state.tlb_e[i].mask))) &&
            ((g_state.tlb_e[i].g) || (g_state.tlb_e[i].asid == (EntryHi() & 0xFF))))
        {
            Index() = i;
            break;
        }
    }
    g_state.PC++;
}

void ERET()
{
    update_count();
    if (Status() & 0x4u)
    {
        Status() &= ~0x4u;
        jump_to(ErrorEPC());
    }
    else
    {
        Status() &= ~0x2u;
        jump_to(EPC());
    }
    g_state.llbit = 0;
    Interrupt::check_interrupt();
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}
} // namespace Core::R4300
