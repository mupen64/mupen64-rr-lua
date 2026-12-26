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
#include <R4300/Recomph.hpp>
#include <R4300/Rom.hpp>

void map_tlb_pages(uint32_t start, uint32_t end, uint32_t physical, bool writable)
{
    if (start >= end || (start >= 0x80000000 && end < 0xC0000000) || physical >= 0x20000000) return;

    const uint32_t last_address = end - 1;
    for (uint32_t page = start >> 12; page <= (last_address >> 12); ++page)
    {
        const uint32_t address = std::min((page << 12) | 0xFFF, last_address);
        const uint32_t mapping = 0x80000000 | (physical + (address - start));
        g_r4300.tlb_lut_r[page] = mapping;
        if (writable) g_r4300.tlb_lut_w[page] = mapping;
    }
}

uint32_t virtual_to_physical_address(uint32_t addresse, int32_t w)
{
    if (addresse >= 0x7f000000 && addresse < 0x80000000) // golden eye hack (it uses TLB a lot)
    {
        if (g_r4300.rom.header.CRC1 == std::byteswap(0xDCBC50D1)) // US
            return 0xb0034b30 + (addresse & 0xFFFFFF);
        if (g_r4300.rom.header.CRC1 == std::byteswap(0x0414CA61)) // E
            return 0xb00329f0 + (addresse & 0xFFFFFF);
        if (g_r4300.rom.header.CRC1 == std::byteswap(0xA24F4CF1)) // J
            return 0xb0034b70 + (addresse & 0xFFFFFF);
    }
    if (w == 1)
    {
        if (g_r4300.tlb_lut_w[addresse >> 12])
            return (g_r4300.tlb_lut_w[addresse >> 12] & 0xFFFFF000) | (addresse & 0xFFF);
    }
    else
    {
        if (g_r4300.tlb_lut_r[addresse >> 12])
            return (g_r4300.tlb_lut_r[addresse >> 12] & 0xFFFFF000) | (addresse & 0xFFF);
    }
    TLB_refill_exception(addresse, w);
    return 0x00000000;
}

int32_t probe_nop(uint32_t address)
{
    uint32_t a;
    if (address < 0x80000000 || address > 0xc0000000)
    {
        if (g_r4300.tlb_lut_r[address >> 12])
            a = (g_r4300.tlb_lut_r[address >> 12] & 0xFFFFF000) | (address & 0xFFF);
        else
            return 0;
    }
    else
        a = address;

    if (a >= 0xa4000000 && a < 0xa4001000)
    {
        if (!g_r4300.SP_DMEM[(a & 0xFFF) / 4])
            return 1;
        else
            return 0;
    }
    else if (a >= 0x80000000 && a < 0x80800000)
    {
        if (!g_r4300.rdram[(a & 0x7FFFFF) / 4])
            return 1;
        else
            return 0;
    }
    else
        return 0;
}

void TLBR()
{
    int32_t index;
    index = core_Index & 0x1F;
    core_PageMask = g_r4300.tlb_e[index].mask << 13;
    core_EntryHi = ((g_r4300.tlb_e[index].vpn2 << 13) | g_r4300.tlb_e[index].asid);
    core_EntryLo0 = (g_r4300.tlb_e[index].pfn_even << 6) | (g_r4300.tlb_e[index].c_even << 3) |
                    (g_r4300.tlb_e[index].d_even << 2) | (g_r4300.tlb_e[index].v_even << 1) | g_r4300.tlb_e[index].g;
    core_EntryLo1 = (g_r4300.tlb_e[index].pfn_odd << 6) | (g_r4300.tlb_e[index].c_odd << 3) |
                    (g_r4300.tlb_e[index].d_odd << 2) | (g_r4300.tlb_e[index].v_odd << 1) | g_r4300.tlb_e[index].g;
    g_r4300.PC++;
}

void TLBWI()
{
    uint32_t i;

    if (g_r4300.tlb_e[core_Index & 0x3F].v_even)
    {
        for (i = g_r4300.tlb_e[core_Index & 0x3F].start_even >> 12;
            i <= g_r4300.tlb_e[core_Index & 0x3F].end_even >> 12; i++)
        {
            if (!g_r4300.invalid_code[i] && (g_r4300.invalid_code[g_r4300.tlb_lut_r[i] >> 12] ||
                                                g_r4300.invalid_code[(g_r4300.tlb_lut_r[i] >> 12) + 0x20000]))
                g_r4300.invalid_code[i] = 1;
            if (!g_r4300.invalid_code[i])
            {

                g_r4300.blocks[i]->hash =
                    xxh64::hash((const char *)&g_r4300.rdram[(g_r4300.tlb_lut_r[i] & 0x7FF000) / 4], 0x1000, 0);
                g_r4300.invalid_code[i] = 1;
            }
            else if (g_r4300.blocks[i])
            {
                g_r4300.blocks[i]->hash = 0;
            }
            g_r4300.tlb_lut_r[i] = 0;
        }
        if (g_r4300.tlb_e[core_Index & 0x3F].d_even)
            for (i = g_r4300.tlb_e[core_Index & 0x3F].start_even >> 12;
                i <= g_r4300.tlb_e[core_Index & 0x3F].end_even >> 12; i++)
                g_r4300.tlb_lut_w[i] = 0;
    }
    if (g_r4300.tlb_e[core_Index & 0x3F].v_odd)
    {
        for (i = g_r4300.tlb_e[core_Index & 0x3F].start_odd >> 12; i <= g_r4300.tlb_e[core_Index & 0x3F].end_odd >> 12;
            i++)
        {
            if (!g_r4300.invalid_code[i] && (g_r4300.invalid_code[g_r4300.tlb_lut_r[i] >> 12] ||
                                                g_r4300.invalid_code[(g_r4300.tlb_lut_r[i] >> 12) + 0x20000]))
                g_r4300.invalid_code[i] = 1;
            if (!g_r4300.invalid_code[i])
            {
                g_r4300.blocks[i]->hash =
                    xxh64::hash((const char *)&g_r4300.rdram[(g_r4300.tlb_lut_r[i] & 0x7FF000) / 4], 0x1000, 0);
                g_r4300.invalid_code[i] = 1;
            }
            else if (g_r4300.blocks[i])
            {
                g_r4300.blocks[i]->hash = 0;
            }
            g_r4300.tlb_lut_r[i] = 0;
        }
        if (g_r4300.tlb_e[core_Index & 0x3F].d_odd)
            for (i = g_r4300.tlb_e[core_Index & 0x3F].start_odd >> 12;
                i <= g_r4300.tlb_e[core_Index & 0x3F].end_odd >> 12; i++)
                g_r4300.tlb_lut_w[i] = 0;
    }
    g_r4300.tlb_e[core_Index & 0x3F].g = (core_EntryLo0 & core_EntryLo1 & 1);
    g_r4300.tlb_e[core_Index & 0x3F].pfn_even = (core_EntryLo0 & 0x3FFFFFC0) >> 6;
    g_r4300.tlb_e[core_Index & 0x3F].pfn_odd = (core_EntryLo1 & 0x3FFFFFC0) >> 6;
    g_r4300.tlb_e[core_Index & 0x3F].c_even = (core_EntryLo0 & 0x38) >> 3;
    g_r4300.tlb_e[core_Index & 0x3F].c_odd = (core_EntryLo1 & 0x38) >> 3;
    g_r4300.tlb_e[core_Index & 0x3F].d_even = (core_EntryLo0 & 0x4) >> 2;
    g_r4300.tlb_e[core_Index & 0x3F].d_odd = (core_EntryLo1 & 0x4) >> 2;
    g_r4300.tlb_e[core_Index & 0x3F].v_even = (core_EntryLo0 & 0x2) >> 1;
    g_r4300.tlb_e[core_Index & 0x3F].v_odd = (core_EntryLo1 & 0x2) >> 1;
    g_r4300.tlb_e[core_Index & 0x3F].asid = (core_EntryHi & 0xFF);
    g_r4300.tlb_e[core_Index & 0x3F].vpn2 = (core_EntryHi & 0xFFFFE000) >> 13;
    // tlb_e[Index&0x3F].r = (EntryHi & 0xC000000000000000LL) >> 62;
    g_r4300.tlb_e[core_Index & 0x3F].mask = (core_PageMask & 0x1FFE000) >> 13;

    g_r4300.tlb_e[core_Index & 0x3F].start_even = g_r4300.tlb_e[core_Index & 0x3F].vpn2 << 13;
    g_r4300.tlb_e[core_Index & 0x3F].end_even =
        g_r4300.tlb_e[core_Index & 0x3F].start_even + (g_r4300.tlb_e[core_Index & 0x3F].mask << 12) + 0xFFF;
    g_r4300.tlb_e[core_Index & 0x3F].phys_even = g_r4300.tlb_e[core_Index & 0x3F].pfn_even << 12;

    if (g_r4300.tlb_e[core_Index & 0x3F].v_even)
    {
        map_tlb_pages(g_r4300.tlb_e[core_Index & 0x3F].start_even, g_r4300.tlb_e[core_Index & 0x3F].end_even,
            g_r4300.tlb_e[core_Index & 0x3F].phys_even, g_r4300.tlb_e[core_Index & 0x3F].d_even);

        for (i = g_r4300.tlb_e[core_Index & 0x3F].start_even >> 12;
            i <= g_r4300.tlb_e[core_Index & 0x3F].end_even >> 12; i++)
        {
            if (g_r4300.blocks[i] && g_r4300.blocks[i]->hash)
            {
                if (g_r4300.blocks[i]->hash ==
                    xxh64::hash((const char *)&g_r4300.rdram[(g_r4300.tlb_lut_r[i] & 0x7FF000) / 4], 0x1000, 0))
                    g_r4300.invalid_code[i] = 0;
            }
        }
    }
    g_r4300.tlb_e[core_Index & 0x3F].start_odd = g_r4300.tlb_e[core_Index & 0x3F].end_even + 1;
    g_r4300.tlb_e[core_Index & 0x3F].end_odd =
        g_r4300.tlb_e[core_Index & 0x3F].start_odd + (g_r4300.tlb_e[core_Index & 0x3F].mask << 12) + 0xFFF;
    g_r4300.tlb_e[core_Index & 0x3F].phys_odd = g_r4300.tlb_e[core_Index & 0x3F].pfn_odd << 12;

    if (g_r4300.tlb_e[core_Index & 0x3F].v_odd)
    {
        map_tlb_pages(g_r4300.tlb_e[core_Index & 0x3F].start_odd, g_r4300.tlb_e[core_Index & 0x3F].end_odd,
            g_r4300.tlb_e[core_Index & 0x3F].phys_odd, g_r4300.tlb_e[core_Index & 0x3F].d_odd);

        for (i = g_r4300.tlb_e[core_Index & 0x3F].start_odd >> 12; i <= g_r4300.tlb_e[core_Index & 0x3F].end_odd >> 12;
            i++)
        {
            if (g_r4300.blocks[i] && g_r4300.blocks[i]->hash)
            {
                if (g_r4300.blocks[i]->hash ==
                    xxh64::hash((const char *)&g_r4300.rdram[(g_r4300.tlb_lut_r[i] & 0x7FF000) / 4], 0x1000, 0))
                    g_r4300.invalid_code[i] = 0;
            }
        }
    }
    g_r4300.PC++;
}

void TLBWR()
{
    uint32_t i;
    update_count();
    core_Random = (core_Count / 2 % (32 - core_Wired)) + core_Wired;

    if (g_r4300.tlb_e[core_Random].v_even)
    {
        for (i = g_r4300.tlb_e[core_Random].start_even >> 12; i <= g_r4300.tlb_e[core_Random].end_even >> 12; i++)
        {
            if (!g_r4300.invalid_code[i] && (g_r4300.invalid_code[g_r4300.tlb_lut_r[i] >> 12] ||
                                                g_r4300.invalid_code[(g_r4300.tlb_lut_r[i] >> 12) + 0x20000]))
                g_r4300.invalid_code[i] = 1;
            if (!g_r4300.invalid_code[i])
            {
                g_r4300.blocks[i]->hash =
                    xxh64::hash((const char *)&g_r4300.rdram[(g_r4300.tlb_lut_r[i] & 0x7FF000) / 4], 0x1000, 0);
                g_r4300.invalid_code[i] = 1;
            }
            else if (g_r4300.blocks[i])
            {
                g_r4300.blocks[i]->hash = 0;
            }
            g_r4300.tlb_lut_r[i] = 0;
        }
        if (g_r4300.tlb_e[core_Random].d_even)
            for (i = g_r4300.tlb_e[core_Random].start_even >> 12; i <= g_r4300.tlb_e[core_Random].end_even >> 12; i++)
                g_r4300.tlb_lut_w[i] = 0;
    }
    if (g_r4300.tlb_e[core_Random].v_odd)
    {
        for (i = g_r4300.tlb_e[core_Random].start_odd >> 12; i <= g_r4300.tlb_e[core_Random].end_odd >> 12; i++)
        {
            if (!g_r4300.invalid_code[i] && (g_r4300.invalid_code[g_r4300.tlb_lut_r[i] >> 12] ||
                                                g_r4300.invalid_code[(g_r4300.tlb_lut_r[i] >> 12) + 0x20000]))
                g_r4300.invalid_code[i] = 1;
            if (!g_r4300.invalid_code[i])
            {
                g_r4300.blocks[i]->hash =
                    xxh64::hash((const char *)&g_r4300.rdram[(g_r4300.tlb_lut_r[i] & 0x7FF000) / 4], 0x1000, 0);
                g_r4300.invalid_code[i] = 1;
            }
            else if (g_r4300.blocks[i])
            {
                g_r4300.blocks[i]->hash = 0;
            }
            g_r4300.tlb_lut_r[i] = 0;
        }
        if (g_r4300.tlb_e[core_Random].d_odd)
            for (i = g_r4300.tlb_e[core_Random].start_odd >> 12; i <= g_r4300.tlb_e[core_Random].end_odd >> 12; i++)
                g_r4300.tlb_lut_w[i] = 0;
    }
    g_r4300.tlb_e[core_Random].g = (core_EntryLo0 & core_EntryLo1 & 1);
    g_r4300.tlb_e[core_Random].pfn_even = (core_EntryLo0 & 0x3FFFFFC0) >> 6;
    g_r4300.tlb_e[core_Random].pfn_odd = (core_EntryLo1 & 0x3FFFFFC0) >> 6;
    g_r4300.tlb_e[core_Random].c_even = (core_EntryLo0 & 0x38) >> 3;
    g_r4300.tlb_e[core_Random].c_odd = (core_EntryLo1 & 0x38) >> 3;
    g_r4300.tlb_e[core_Random].d_even = (core_EntryLo0 & 0x4) >> 2;
    g_r4300.tlb_e[core_Random].d_odd = (core_EntryLo1 & 0x4) >> 2;
    g_r4300.tlb_e[core_Random].v_even = (core_EntryLo0 & 0x2) >> 1;
    g_r4300.tlb_e[core_Random].v_odd = (core_EntryLo1 & 0x2) >> 1;
    g_r4300.tlb_e[core_Random].asid = (core_EntryHi & 0xFF);
    g_r4300.tlb_e[core_Random].vpn2 = (core_EntryHi & 0xFFFFE000) >> 13;
    // tlb_e[Random].r = (EntryHi & 0xC000000000000000LL) >> 62;
    g_r4300.tlb_e[core_Random].mask = (core_PageMask & 0x1FFE000) >> 13;

    g_r4300.tlb_e[core_Random].start_even = g_r4300.tlb_e[core_Random].vpn2 << 13;
    g_r4300.tlb_e[core_Random].end_even =
        g_r4300.tlb_e[core_Random].start_even + (g_r4300.tlb_e[core_Random].mask << 12) + 0xFFF;
    g_r4300.tlb_e[core_Random].phys_even = g_r4300.tlb_e[core_Random].pfn_even << 12;

    if (g_r4300.tlb_e[core_Random].v_even)
    {
        map_tlb_pages(g_r4300.tlb_e[core_Random].start_even, g_r4300.tlb_e[core_Random].end_even,
            g_r4300.tlb_e[core_Random].phys_even, g_r4300.tlb_e[core_Random].d_even);

        for (i = g_r4300.tlb_e[core_Random].start_even >> 12; i <= g_r4300.tlb_e[core_Random].end_even >> 12; i++)
        {
            if (g_r4300.blocks[i] && g_r4300.blocks[i]->hash)
            {
                if (g_r4300.blocks[i]->hash ==
                    xxh64::hash((const char *)&g_r4300.rdram[(g_r4300.tlb_lut_r[i] & 0x7FF000) / 4], 0x1000, 0))
                    g_r4300.invalid_code[i] = 0;
            }
        }
    }
    g_r4300.tlb_e[core_Random].start_odd = g_r4300.tlb_e[core_Random].end_even + 1;
    g_r4300.tlb_e[core_Random].end_odd =
        g_r4300.tlb_e[core_Random].start_odd + (g_r4300.tlb_e[core_Random].mask << 12) + 0xFFF;
    g_r4300.tlb_e[core_Random].phys_odd = g_r4300.tlb_e[core_Random].pfn_odd << 12;

    if (g_r4300.tlb_e[core_Random].v_odd)
    {
        map_tlb_pages(g_r4300.tlb_e[core_Random].start_odd, g_r4300.tlb_e[core_Random].end_odd,
            g_r4300.tlb_e[core_Random].phys_odd, g_r4300.tlb_e[core_Random].d_odd);

        for (i = g_r4300.tlb_e[core_Random].start_odd >> 12; i <= g_r4300.tlb_e[core_Random].end_odd >> 12; i++)
        {
            if (g_r4300.blocks[i] && g_r4300.blocks[i]->hash)
            {
                if (g_r4300.blocks[i]->hash ==
                    xxh64::hash((const char *)&g_r4300.rdram[(g_r4300.tlb_lut_r[i] & 0x7FF000) / 4], 0x1000, 0))
                    g_r4300.invalid_code[i] = 0;
            }
        }
    }
    g_r4300.PC++;
}

void TLBP()
{
    int32_t i;
    core_Index |= 0x80000000;
    for (i = 0; i < 32; i++)
    {
        if (((g_r4300.tlb_e[i].vpn2 & (~g_r4300.tlb_e[i].mask)) ==
                (((core_EntryHi & 0xFFFFE000) >> 13) & (~g_r4300.tlb_e[i].mask))) &&
            ((g_r4300.tlb_e[i].g) || (g_r4300.tlb_e[i].asid == (core_EntryHi & 0xFF))))
        {
            core_Index = i;
            break;
        }
    }
    g_r4300.PC++;
}

void ERET()
{
    update_count();
    if (core_Status & 0x4)
    {
        critical_stop("Unexpected status register value in ERET");
    }
    else
    {
        core_Status &= 0xFFFFFFFD;
        jump_to(core_EPC);
    }
    g_r4300.llbit = 0;
    check_interrupt();
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}
