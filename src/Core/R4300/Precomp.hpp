/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <bitset>
#include <cstdint>

namespace Core::R4300
{
struct precomp_instr
{
    void (*ops)();

    union {
        struct
        {
            int64_t *rs;
            int64_t *rt;
            int16_t immediate;
        } i;

        struct
        {
            uint32_t inst_index;
        } j;

        struct
        {
            int64_t *rs;
            int64_t *rt;
            int64_t *rd;
            unsigned char sa;
            unsigned char nrd;
        } r;

        struct
        {
            unsigned char base;
            unsigned char ft;
            int16_t offset;
        } lf;

        struct
        {
            unsigned char ft;
            unsigned char fs;
            unsigned char fd;
        } cf;
    } f;

    uintptr_t addr;
    uint32_t src;
    void (*s_ops)();
};

inline constexpr int32_t page_slots = 0x1000 / 4;
#if defined(_M_X64) || defined(__x86_64__)
// Code can continue in the following pages. This is the same limit as in mupen64plus-core's new_dynarec
// (cf.
// https://github.com/mupen64plus/mupen64plus-core/blob/eb403312affbf1e17ad3338367e9a998b2dc90a0/src/device/r4300/new_dynarec/new_dynarec.c#L279).
inline constexpr int32_t max_fragment_slots = 4096;
inline constexpr int32_t max_block_slots = page_slots + max_fragment_slots;
#else
inline constexpr int32_t max_fragment_slots = page_slots;
inline constexpr int32_t max_block_slots = page_slots + page_slots / 4 - 1;
#endif
// Every block ends with up to two FIN_BLOCK instructions, since a branch at its end can skip the first one.
inline constexpr int32_t block_end_slots = 2;

/**
 * The code of a page. Code that runs into the following pages gets compiled as a part of the block it started in, so
 * the instructions there can exist in multiple blocks. Changing a page therefore also invalidates the blocks that run
 * into it, but not the other way around.
 */
struct precomp_block
{
    // The decoded instructions. Only the cached interpreter has them, the dynarec just decodes them while compiling.
    precomp_instr *block;
    // Offsets of the code for entering the block at each instruction, which first loads the guest registers that the
    // compiled instruction expects. Only exists in the dynarec.
    uint32_t *entry_points;
    int32_t entry_point_count;
    // The instructions of the page that code has been compiled from, including code of other blocks. Only used by the
    // dynarec, since the cached interpreter keeps track of this in the instructions.
    std::bitset<page_slots> compiled_words;
    uintptr_t start;
    uintptr_t end;
    // End of the instructions that code in this block can branch to. Past `end` if the block runs into other pages.
    uintptr_t code_end;
    // End of the instructions in other pages that the block has been compiled from.
    uintptr_t source_end;
    // Set once a change to another page has invalidated the block, so that it doesn't happen over and over.
    bool stays_in_page;
    unsigned char *code;
    uint32_t code_length;
    uint32_t max_code_length;
    void *jumps_table;
    int32_t jumps_number;
    uint64_t hash;
};
} // namespace Core::R4300
