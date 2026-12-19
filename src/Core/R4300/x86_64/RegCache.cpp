/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "RegCache.hpp"
#include "R4300/x86_64/Assemble.hpp"
#include <R4300/R4300.hpp>
#include <R4300/Recomp.hpp>
#include <R4300/Recomph.hpp>
#include <cstddef>
#include <cstdint>

static uintptr_t reg_content[cache_register_slots];
static precomp_instr *last_access[cache_register_slots];
static precomp_instr *free_since[cache_register_slots];
static int32_t dirty[cache_register_slots];
static int32_t r64[cache_register_slots];
static uintptr_t r0;

void init_cache(precomp_instr *start)
{
    for (const int32_t i : cache_registers)
    {
        last_access[i] = NULL;
        free_since[i] = start;
    }
    r0 = (uintptr_t)reg;
}

void free_all_registers()
{
    for (const int32_t i : cache_registers)
    {
        if (last_access[i])
            free_register(i);
        else
        {
            while (free_since[i] <= dst)
            {
                free_since[i]->reg_cache_infos.needed_register(i) = NULL;
                free_since[i]++;
            }
        }
    }
}

static void write_back_register(int32_t host)
{
    if (r64[host] == -1)
    {
        movsxd_reg64_reg32(host, host);
        mov_m64_reg64((void *)reg_content[host], host);
    }
    else
    {
        mov_m32_reg32((void *)reg_content[host], host);
    }
}

void write_back_registers_for_call()
{
    for (const int32_t host : cache_registers)
    {
        if (!last_access[host] || !dirty[host]) continue;

        for (auto *instr = last_access[host] + 1; instr <= dst; ++instr)
            instr->reg_cache_infos.needed_register(host) = (void *)reg_content[host];
        last_access[host] = dst;
        write_back_register(host);
    }
}

void reload_registers_after_call(uintptr_t overwritten)
{
    for (const int32_t host : cache_registers)
    {
        if (!last_access[host]) continue;
        if (overwritten && (reg_content[host] == overwritten || reg_content[host] == overwritten + 4)) continue;

        mov_reg32_m32(host, (void *)reg_content[host]);
    }
}

void discard_clean_32bit_mappings()
{
    for (const int32_t host : cache_registers)
        if (last_access[host] && !dirty[host] && r64[host] == -1) free_register(host);
}

// this function frees a specific X86 GPR
void free_register(int32_t reg)
{
    precomp_instr *last;

    if (last_access[reg] != NULL && r64[reg] != -1 &&
        (uintptr_t)reg_content[reg] != (uintptr_t)reg_content[r64[reg]] - 4)
    {
        free_register(r64[reg]);
        return;
    }

    if (last_access[reg] != NULL)
        last = last_access[reg] + 1;
    else
        last = free_since[reg];

    while (last <= dst)
    {
        if (last_access[reg] != NULL && dirty[reg])
            last->reg_cache_infos.needed_register(reg) = (void *)reg_content[reg];
        else
            last->reg_cache_infos.needed_register(reg) = NULL;

        if (last_access[reg] != NULL && r64[reg] != -1)
        {
            if (dirty[r64[reg]])
                last->reg_cache_infos.needed_register(r64[reg]) = (void *)reg_content[r64[reg]];
            else
                last->reg_cache_infos.needed_register(r64[reg]) = NULL;
        }

        last++;
    }
    if (last_access[reg] == NULL)
    {
        free_since[reg] = dst + 1;
        return;
    }

    if (dirty[reg])
    {
        write_back_register(reg);
        if (r64[reg] != -1)
        {
            write_back_register(r64[reg]);
            dirty[r64[reg]] = 0;
        }
        dirty[reg] = 0;
    }
    last_access[reg] = NULL;
    free_since[reg] = dst + 1;
    if (r64[reg] != -1)
    {
        last_access[r64[reg]] = NULL;
        free_since[r64[reg]] = dst + 1;
    }
}

int32_t lru_register()
{
    uintptr_t oldest_access = static_cast<uintptr_t>(-1);
    int32_t reg = EAX;
    for (const int32_t i : cache_registers)
    {
        if ((uintptr_t)last_access[i] < oldest_access)
        {
            oldest_access = (uintptr_t)last_access[i];
            reg = i;
        }
    }
    return reg;
}

int32_t lru_register_exc1(int32_t exc1)
{
    uintptr_t oldest_access = static_cast<uintptr_t>(-1);
    int32_t reg = EAX;
    for (const int32_t i : cache_registers)
    {
        if (i != exc1 && (uintptr_t)last_access[i] < oldest_access)
        {
            oldest_access = (uintptr_t)last_access[i];
            reg = i;
        }
    }
    return reg;
}

// this function finds a register to put the data contained in addr,
// if there was another value before it's cleanly removed of the
// register cache. After that, the register number is returned.
// If data are already cached, the function only returns the register number
int32_t allocate_register(uintptr_t addr)
{
    uintptr_t oldest_access = UINTPTR_MAX;
    int32_t reg = EAX;

    // is it already cached ?
    if (addr != 0)
    {
        for (const int32_t i : cache_registers)
        {
            if (last_access[i] != NULL && (uintptr_t)reg_content[i] == addr)
            {
                precomp_instr *last = last_access[i] + 1;

                while (last <= dst)
                {
                    last->reg_cache_infos.needed_register(i) = (void *)reg_content[i];
                    last++;
                }
                last_access[i] = dst;
                if (r64[i] != -1)
                {
                    last = last_access[r64[i]] + 1;

                    while (last <= dst)
                    {
                        last->reg_cache_infos.needed_register(r64[i]) = (void *)reg_content[r64[i]];
                        last++;
                    }
                    last_access[r64[i]] = dst;
                }

                return i;
            }
        }
    }

    // if it's not cached, we take the least recently used register
    for (const int32_t i : cache_registers)
    {
        if ((uintptr_t)last_access[i] < oldest_access)
        {
            oldest_access = (uintptr_t)last_access[i];
            reg = i;
        }
    }

    if (last_access[reg])
        free_register(reg);
    else
    {
        while (free_since[reg] <= dst)
        {
            free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            free_since[reg]++;
        }
    }

    last_access[reg] = dst;
    reg_content[reg] = addr;
    dirty[reg] = 0;
    r64[reg] = -1;

    if (addr != 0)
    {
        if (addr == r0 || addr == r0 + 1)
            xor_reg32_reg32(reg, reg);
        else
            mov_reg64_m64(reg, (void *)addr);
    }

    return reg;
}

// this function is similar to allocate_register except it loads
// a 64 bits value, and return the register number of the LSB part
int32_t allocate_64_register1(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (last_access[i] != NULL && reg_content[i] == addr)
        {
            if (r64[i] == -1)
            {
                allocate_register(addr);
                reg2 = allocate_register(dirty[i] ? 0 : addr + 4);
                r64[i] = reg2;
                r64[reg2] = i;

                if (dirty[i])
                {
                    reg_content[reg2] = addr + 4;
                    dirty[reg2] = 1;
                    mov_reg32_reg32(reg2, i);
                    sar_reg32_imm8(reg2, 31);
                }

                return i;
            }
        }
    }

    reg1 = allocate_register(addr);
    reg2 = allocate_register(addr + 4);
    r64[reg1] = reg2;
    r64[reg2] = reg1;

    return reg1;
}

// this function is similar to allocate_register except it loads
// a 64 bits value, and return the register number of the MSB part
int32_t allocate_64_register2(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (last_access[i] != NULL && reg_content[i] == addr)
        {
            if (r64[i] == -1)
            {
                allocate_register(addr);
                reg2 = allocate_register(dirty[i] ? 0 : addr + 4);
                r64[i] = reg2;
                r64[reg2] = i;

                if (dirty[i])
                {
                    reg_content[reg2] = addr + 4;
                    dirty[reg2] = 1;
                    mov_reg32_reg32(reg2, i);
                    sar_reg32_imm8(reg2, 31);
                }

                return reg2;
            }
        }
    }

    reg1 = allocate_register(addr);
    reg2 = allocate_register(addr + 4);
    r64[reg1] = reg2;
    r64[reg2] = reg1;

    return reg2;
}

// Returns 1 for a pair, 0 for a standalone entry, and -1 to consult memory.
int32_t is64(uintptr_t addr)
{
    for (const int32_t i : cache_registers)
    {
        if (last_access[i] != NULL && reg_content[i] == addr)
        {
            // COMPAT: Preserve legacy x86 behavior for movie compatibility.
            // A clean standalone entry may hold only the low half of a 64-bit
            // guest value, so treating it as 32-bit can give the wrong branch result.
            if (r64[i] == -1) return 0;
            return 1;
        }
    }
    return -1;
}

static int32_t allocate_register_for_write(uintptr_t addr, int32_t exclude)
{
    uintptr_t oldest_access = UINTPTR_MAX;
    int32_t reg = EAX;

    // is it already cached ?
    for (const int32_t i : cache_registers)
    {
        if (last_access[i] != NULL && reg_content[i] == addr)
        {
            precomp_instr *last = last_access[i] + 1;

            while (last <= dst)
            {
                last->reg_cache_infos.needed_register(i) = NULL;
                last++;
            }
            last_access[i] = dst;
            dirty[i] = 1;
            if (r64[i] != -1)
            {
                last = last_access[r64[i]] + 1;
                while (last <= dst)
                {
                    last->reg_cache_infos.needed_register(r64[i]) = NULL;
                    last++;
                }
                free_since[r64[i]] = dst + 1;
                last_access[r64[i]] = NULL;
                r64[i] = -1;
            }

            return i;
        }
    }

    // if it's not cached, we take the least recently used register
    for (const int32_t i : cache_registers)
    {
        if (i != exclude && (uintptr_t)last_access[i] < oldest_access)
        {
            oldest_access = (uintptr_t)last_access[i];
            reg = i;
        }
    }

    if (last_access[reg])
        free_register(reg);
    else
    {
        while (free_since[reg] <= dst)
        {
            free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            free_since[reg]++;
        }
    }

    last_access[reg] = dst;
    reg_content[reg] = addr;
    dirty[reg] = 1;
    r64[reg] = -1;

    return reg;
}

int32_t allocate_register_w(uintptr_t addr)
{
    return allocate_register_for_write(addr, -1);
}

void allocate_64_register_overwrite(uintptr_t addr, int32_t &low, int32_t &high)
{
    low = allocate_register_w(addr);
    high = allocate_register_for_write(addr + 4, low);
    set_64_register_state(low, high, addr, 1);
}

int32_t allocate_64_register1_w(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (last_access[i] != NULL && reg_content[i] == addr)
        {
            if (r64[i] == -1)
            {
                allocate_register_w(addr);
                reg2 = lru_register();
                if (last_access[reg2]) free_register(reg2);
                r64[i] = reg2;
                r64[reg2] = i;
                last_access[reg2] = dst;

                reg_content[reg2] = addr + 4;
                dirty[reg2] = 1;
                mov_reg32_reg32(reg2, i);
                sar_reg32_imm8(reg2, 31);

                return i;
            }
            else
            {
                last_access[i] = dst;
                last_access[r64[i]] = dst;
                dirty[i] = dirty[r64[i]] = 1;
                return i;
            }
        }
    }

    reg1 = allocate_register_w(addr);
    reg2 = lru_register();
    if (last_access[reg2])
        free_register(reg2);
    else
    {
        while (free_since[reg2] <= dst)
        {
            free_since[reg2]->reg_cache_infos.needed_register(reg2) = NULL;
            free_since[reg2]++;
        }
    }
    r64[reg1] = reg2;
    r64[reg2] = reg1;
    last_access[reg2] = dst;
    reg_content[reg2] = addr + 4;
    dirty[reg2] = 1;

    return reg1;
}

int32_t allocate_64_register2_w(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (last_access[i] != NULL && reg_content[i] == addr)
        {
            if (r64[i] == -1)
            {
                allocate_register_w(addr);
                reg2 = lru_register();
                if (last_access[reg2]) free_register(reg2);
                r64[i] = reg2;
                r64[reg2] = i;
                last_access[reg2] = dst;

                reg_content[reg2] = addr + 4;
                dirty[reg2] = 1;
                mov_reg32_reg32(reg2, i);
                sar_reg32_imm8(reg2, 31);

                return reg2;
            }
            else
            {
                last_access[i] = dst;
                last_access[r64[i]] = dst;
                dirty[i] = dirty[r64[i]] = 1;
                return r64[i];
            }
        }
    }

    reg1 = allocate_register_w(addr);
    reg2 = lru_register();
    if (last_access[reg2])
        free_register(reg2);
    else
    {
        while (free_since[reg2] <= dst)
        {
            free_since[reg2]->reg_cache_infos.needed_register(reg2) = NULL;
            free_since[reg2]++;
        }
    }
    r64[reg1] = reg2;
    r64[reg2] = reg1;
    last_access[reg2] = dst;
    reg_content[reg2] = addr + 4;
    dirty[reg2] = 1;

    return reg2;
}

void set_register_state(int32_t reg, uintptr_t addr, int32_t d)
{
    last_access[reg] = dst;
    reg_content[reg] = addr;
    r64[reg] = -1;
    dirty[reg] = d;
}

void set_64_register_state(int32_t reg1, int32_t reg2, uintptr_t addr, int32_t d)
{
    last_access[reg1] = dst;
    last_access[reg2] = dst;
    reg_content[reg1] = addr;
    reg_content[reg2] = addr + 4;
    r64[reg1] = reg2;
    r64[reg2] = reg1;
    dirty[reg1] = d;
    dirty[reg2] = d;
}

void lock_register(int32_t reg)
{
    free_register(reg);
    last_access[reg] = (precomp_instr *)UINTPTR_MAX;
    reg_content[reg] = 0;
}

void unlock_register(int32_t reg)
{
    last_access[reg] = NULL;
}

void force_32(int32_t reg)
{
    if (r64[reg] != -1)
    {
        precomp_instr *last = last_access[reg] + 1;

        while (last <= dst)
        {
            if (dirty[reg])
                last->reg_cache_infos.needed_register(reg) = (void *)reg_content[reg];
            else
                last->reg_cache_infos.needed_register(reg) = NULL;

            if (dirty[r64[reg]])
                last->reg_cache_infos.needed_register(r64[reg]) = (void *)reg_content[r64[reg]];
            else
                last->reg_cache_infos.needed_register(r64[reg]) = NULL;

            last++;
        }

        if (dirty[reg])
        {
            // Collapsing a 64-bit pair down to a 32-bit value: the surviving low
            // half must be sign-extended (its former high half is discarded).
            // movsxd keeps the low 32 bits intact and sets the upper 32 to the
            // sign, so reg stays a valid live register afterwards.
            movsxd_reg64_reg32(reg, reg);
            mov_m64_reg64((void *)reg_content[reg], reg);
            dirty[reg] = 0;
        }
        last_access[r64[reg]] = NULL;
        free_since[r64[reg]] = dst + 1;
        r64[reg] = -1;
    }
}

void allocate_register_manually(int32_t reg, uintptr_t addr)
{

    if (last_access[reg] != NULL && reg_content[reg] == addr)
    {
        precomp_instr *last = last_access[reg] + 1;

        while (last <= dst)
        {
            last->reg_cache_infos.needed_register(reg) = (void *)reg_content[reg];
            last++;
        }
        last_access[reg] = dst;
        if (r64[reg] != -1)
        {
            last = last_access[r64[reg]] + 1;

            while (last <= dst)
            {
                last->reg_cache_infos.needed_register(r64[reg]) = (void *)reg_content[r64[reg]];
                last++;
            }
            last_access[r64[reg]] = dst;
        }
        return;
    }

    if (last_access[reg])
        free_register(reg);
    else
    {
        while (free_since[reg] <= dst)
        {
            free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            free_since[reg]++;
        }
    }

    // is it already cached ?
    for (const int32_t i : cache_registers)
    {
        if (last_access[i] != NULL && reg_content[i] == addr)
        {
            precomp_instr *last = last_access[i] + 1;

            while (last <= dst)
            {
                last->reg_cache_infos.needed_register(i) = (void *)reg_content[i];
                last++;
            }
            last_access[i] = dst;
            if (r64[i] != -1)
            {
                last = last_access[r64[i]] + 1;

                while (last <= dst)
                {
                    last->reg_cache_infos.needed_register(r64[i]) = (void *)reg_content[r64[i]];
                    last++;
                }
                last_access[r64[i]] = dst;
            }

            mov_reg32_reg32(reg, i);
            last_access[reg] = dst;
            r64[reg] = r64[i];
            if (r64[reg] != -1) r64[r64[reg]] = reg;
            dirty[reg] = dirty[i];
            reg_content[reg] = reg_content[i];
            free_since[i] = dst + 1;
            last_access[i] = NULL;

            return;
        }
    }

    last_access[reg] = dst;
    reg_content[reg] = addr;
    dirty[reg] = 0;
    r64[reg] = -1;

    if (addr != 0)
    {
        if (addr == r0 || addr == r0 + 1)
            xor_reg32_reg32(reg, reg);
        else
            mov_reg64_m64(reg, (void *)addr);
    }
}

void allocate_register_manually_w(int32_t reg, uintptr_t addr, int32_t load)
{

    if (last_access[reg] != NULL && reg_content[reg] == addr)
    {
        precomp_instr *last = last_access[reg] + 1;

        while (last <= dst)
        {
            last->reg_cache_infos.needed_register(reg) = (void *)reg_content[reg];
            last++;
        }
        last_access[reg] = dst;

        if (r64[reg] != -1)
        {
            last = last_access[r64[reg]] + 1;

            while (last <= dst)
            {
                last->reg_cache_infos.needed_register(r64[reg]) = (void *)reg_content[r64[reg]];
                last++;
            }
            last_access[r64[reg]] = NULL;
            free_since[r64[reg]] = dst + 1;
            r64[reg] = -1;
        }
        dirty[reg] = 1;
        return;
    }

    if (last_access[reg])
        free_register(reg);
    else
    {
        while (free_since[reg] <= dst)
        {
            free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            free_since[reg]++;
        }
    }

    // is it already cached ?
    for (const int32_t i : cache_registers)
    {
        if (last_access[i] != NULL && reg_content[i] == addr)
        {
            precomp_instr *last = last_access[i] + 1;

            while (last <= dst)
            {
                last->reg_cache_infos.needed_register(i) = (void *)reg_content[i];
                last++;
            }
            last_access[i] = dst;
            if (r64[i] != -1)
            {
                last = last_access[r64[i]] + 1;
                while (last <= dst)
                {
                    last->reg_cache_infos.needed_register(r64[i]) = NULL;
                    last++;
                }
                free_since[r64[i]] = dst + 1;
                last_access[r64[i]] = NULL;
                r64[i] = -1;
            }

            if (load) mov_reg32_reg32(reg, i);
            last_access[reg] = dst;
            dirty[reg] = 1;
            r64[reg] = -1;
            reg_content[reg] = reg_content[i];
            free_since[i] = dst + 1;
            last_access[i] = NULL;

            return;
        }
    }

    last_access[reg] = dst;
    reg_content[reg] = addr;
    dirty[reg] = 1;
    r64[reg] = -1;

    if (addr != 0 && load)
    {
        if (addr == r0 || addr == r0 + 1)
            xor_reg32_reg32(reg, reg);
        else
            mov_reg64_m64(reg, (void *)addr);
    }
}

void build_wrapper(precomp_instr *instr, unsigned char *code, precomp_block *block)
{
    int32_t j = 0;

    // Reload needed registers, then jump to block->code + local_addr (R10 scratch, R11 target).
    // Must NOT touch RSP: always entered via `jmp` at the block's canonical RSP%16==8 (passe2 stub,
    // genjr/jalr fast paths, and the dyna_jump thunk which already did `add rsp,8`). A `sub rsp,8`
    // here would misalign the whole block and crash AVX-aligned C callees (e.g. std::format).

    for (const int32_t i : cache_registers)
    {
        if (instr->reg_cache_infos.needed_register(i) != NULL)
        {
            // mov r10, imm64
            code[j++] = 0x49;
            code[j++] = 0xBA;
            *((uintptr_t *)&code[j]) = (uintptr_t)instr->reg_cache_infos.needed_register(i);
            j += 8;

            // mov reg32_i, [r10]
            code[j++] = 0x41 | ((i & 8) >> 1);
            code[j++] = 0x8B;
            code[j++] = ((i & 7) << 3) | 0x02;
        }
    }

    // Compute the target at RUNTIME from the live fields, not a baked absolute: block->code moves
    // on realloc and local_addr is recomputed on re-recompile, so a baked value would go stale.
    // Their *addresses* are stable, so load through them each run. R10 scratch, R11 target.

    // mov r10, imm64(&block->code)
    code[j++] = 0x49;
    code[j++] = 0xBA;
    *((uintptr_t *)&code[j]) = (uintptr_t)&block->code;
    j += 8;

    // mov r11, [r10]        (r11 = block->code, live)
    code[j++] = 0x4D;
    code[j++] = 0x8B;
    code[j++] = 0x1A;

    // mov r10, imm64(&instr->local_addr)
    code[j++] = 0x49;
    code[j++] = 0xBA;
    *((uintptr_t *)&code[j]) = (uintptr_t)&instr->local_addr;
    j += 8;

    // add r11, [r10]        (r11 += instr->local_addr, live)
    code[j++] = 0x4D;
    code[j++] = 0x03;
    code[j++] = 0x1A;

    // jmp r11
    code[j++] = 0x49;
    code[j++] = 0xFF;
    code[j++] = 0xE3;
}

void build_wrappers(precomp_instr *instr, int32_t start, int32_t end, precomp_block *block)
{
    for (int32_t i = start; i < end; i++)
    {
        instr[i].reg_cache_infos.need_map = 0;
        for (const int32_t reg : cache_registers)
        {
            if (instr[i].reg_cache_infos.needed_register(reg) != NULL)
            {
                instr[i].reg_cache_infos.need_map = 1;
                build_wrapper(&instr[i], instr[i].reg_cache_infos.jump_wrapper, block);
                break;
            }
        }
    }
}

void simplify_access()
{
    dst->local_addr = code_length;
    for (const int32_t i : cache_registers) dst->reg_cache_infos.needed_register(i) = NULL;
}
