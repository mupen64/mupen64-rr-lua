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
    unsigned char jump_wrapper[register_count * 13 + xmm_register_count * 16 + 64];
    inline int64_t *&needed_register(int32_t host);
#elif defined(_M_IX86) || defined(__i386__)
    void *needed_registers[8];
    void *&needed_register(int32_t host) { return needed_registers[host]; }
    unsigned char jump_wrapper[62];
#endif
    bool need_map;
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
    uint32_t local_addr;
    uint32_t src;
    reg_cache_struct reg_cache_infos;
    void (*s_ops)();
};

struct precomp_block
{
    precomp_instr *block;
    uintptr_t start;
    uintptr_t end;
    unsigned char *code;
    uint32_t code_length;
    uint32_t max_code_length;
    void *jumps_table;
    int32_t jumps_number;
#if defined(_M_X64) || defined(__x86_64__)
    int32_t interrupt_delivery_offset; // Zero until this block emits an interrupt delivery routine.
#endif
    uint64_t hash;
};
} // namespace Core::R4300
