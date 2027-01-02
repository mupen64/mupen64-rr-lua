/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::TLB
{
struct Entry
{
    int16_t mask;
    int32_t vpn2;
    char g;
    unsigned char asid;
    int32_t pfn_even;
    char c_even;
    char d_even;
    char v_even;
    int32_t pfn_odd;
    char c_odd;
    char d_odd;
    char v_odd;
    char r;
    // int32_t check_parity_mask;

    uint32_t start_even;
    uint32_t end_even;
    uint32_t phys_even;
    uint32_t start_odd;
    uint32_t end_odd;
    uint32_t phys_odd;
};

void map_tlb_pages(uint32_t start, uint32_t end, uint32_t physical, bool writable);

/** Implements TLBWI and TLBWR. */
void write_entry(uint32_t index);

/** Implements TLBR. */
void read_entry(uint32_t index);

/** Implements TLBP. */
void probe_entry();

/** Start of the addresses that GoldenEye always has mapped to its ROM, whatever the TLB contains. */
constexpr uint32_t fixed_mapping_start = 0x7F000000;

/** Whether the ROM is GoldenEye. */
bool has_fixed_mapping();

uint32_t virtual_to_physical_address(uint32_t addresse, int32_t w);
int32_t probe_nop(uint32_t address);

/**
 * Checks if an address can be written to, and raises the exception of a store if not. Unaligned stores need this before
 * they read the old value, which would raise the exception of a load.
 */
bool check_store(uint32_t address);
} // namespace Core::TLB
