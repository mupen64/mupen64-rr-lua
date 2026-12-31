/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Core::Dynarec
{
struct CodeFragment;
}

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

/** Instructions that have been compiled into one piece of code. Only used by the dynarec. */
struct CompiledRange
{
    int32_t start;
    int32_t end;
    // Whether the code is followed by instructions that look up the next block.
    bool ends_block;
    // The block's code_end while compiling, which decides where branches go.
    uintptr_t code_end;
    // Null once the code has expired.
    Dynarec::CodeFragment *fragment;

    /** Gets the end of the instructions that the code can be entered at. */
    [[nodiscard]] int32_t slot_end() const { return end + (ends_block ? block_end_slots : 0); }
};

/** Code that has to be compared with memory before it can be used again. Only used by the dynarec. */
struct OutdatedFragment
{
    // Hash of the fragment's inputs.
    size_t hash;
    Dynarec::CodeFragment *fragment;
};

/**
 * The code of a page. Code that runs into the following pages gets compiled as a part of the block it started in, so
 * the instructions there can exist in multiple blocks. Changing a page therefore also invalidates the blocks that run
 * into it, but not the other way around.
 */
struct precomp_block
{
    // The decoded instructions. Only the cached interpreter has them, the dynarec just decodes them while compiling.
    precomp_instr *block;
    // The compiled ranges, with the newest last. Only used by the dynarec.
    std::vector<CompiledRange> ranges;
    // One-based offsets of the newest code for each instruction in the code cache, or zero if there is none. Interrupts
    // and exceptions look up code millions of times, which is slow if they have to go through the ranges and fragments.
    // Only used by the dynarec.
    std::vector<uint32_t> entry_points;
    // Code from before the block has been reinitialized, with the newest last. It gets reused if it turns out that
    // nothing it depends on has changed. Only used by the dynarec.
    std::vector<OutdatedFragment> outdated;
    // The instructions that the block can be entered at without interpreting them, even if their code has expired. Only
    // used by the dynarec.
    std::bitset<max_block_slots + block_end_slots> compiled;
    // Set while the jumps inside of the outdated block look up their targets again.
    bool redirected;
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
    uint64_t hash;
};
} // namespace Core::R4300
