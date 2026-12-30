/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::R4300
{
// The interpreters and dynarecs share these records. Keep their per-host
// layout independent of the assembler and code generation interfaces.
struct reg_cache_struct
{
#if defined(_M_X64) || defined(__x86_64__)
    static constexpr int32_t register_count = 9;
    static constexpr int32_t xmm_register_count = 12;
    int64_t *needed_registers[register_count]; // One full guest value per cached host register.
    uint8_t needed_xmm[xmm_register_count];    // 0=none, 1..32=single(0..31), 33..64=double(0..31)
    inline int64_t *&needed_register(int32_t host);
#elif defined(_M_IX86) || defined(__i386__)
    void *needed_registers[8];
    void *&needed_register(int32_t host) { return needed_registers[host]; }
#endif
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
    bool need_cop1_check;
#endif
};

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
    // Offset of the compiled instruction in the code of its block. Expects the registers in reg_cache_infos to be
    // loaded.
    uint32_t local_addr;
    // Offset of the code for entering the block at this instruction, which loads these registers first.
    uint32_t entry_addr;
    uint32_t src;
    reg_cache_struct reg_cache_infos;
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
    precomp_instr *block;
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
