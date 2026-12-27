/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "RegCache.hpp"
#include "R4300/x86_64/Assemble.hpp"
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <cstddef>
#include <cstdint>

namespace
{
struct RegisterCacheInternal
{
    uintptr_t reg_content[cache_register_slots]{};
    precomp_instr *last_access[cache_register_slots]{};
    precomp_instr *free_since[cache_register_slots]{};
    bool dirty[cache_register_slots]{};
    int8_t r64[cache_register_slots]{};
    uintptr_t r0{};
};

RegisterCacheInternal g_reg_cachei;
} // namespace

void init_cache(precomp_instr *start)
{
    for (const int32_t i : cache_registers)
    {
        g_reg_cachei.last_access[i] = NULL;
        g_reg_cachei.free_since[i] = start;
    }
    g_reg_cachei.r0 = (uintptr_t)g_r4300.reg;
}

void free_all_registers()
{
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i])
            free_register(i);
        else
        {
            while (g_reg_cachei.free_since[i] <= g_recomp.dst)
            {
                g_reg_cachei.free_since[i]->reg_cache_infos.needed_register(i) = NULL;
                g_reg_cachei.free_since[i]++;
            }
        }
    }
}

static void write_back_register(int32_t host)
{
    if (g_reg_cachei.r64[host] == -1)
    {
        movsxd_reg64_reg32(host, host);
        mov_m64_reg64((void *)g_reg_cachei.reg_content[host], host);
    }
    else
    {
        mov_m32_reg32((void *)g_reg_cachei.reg_content[host], host);
    }
}

void write_back_registers_for_call()
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host] || !g_reg_cachei.dirty[host]) continue;

        for (auto *instr = g_reg_cachei.last_access[host] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_register(host) = (void *)g_reg_cachei.reg_content[host];
        g_reg_cachei.last_access[host] = g_recomp.dst;
        write_back_register(host);
    }
}

void reload_registers_after_call(uintptr_t overwritten)
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host]) continue;
        if (overwritten &&
            (g_reg_cachei.reg_content[host] == overwritten || g_reg_cachei.reg_content[host] == overwritten + 4))
            continue;

        mov_reg32_m32(host, (void *)g_reg_cachei.reg_content[host]);
    }
}

void discard_clean_32bit_mappings()
{
    for (const int32_t host : cache_registers)
        if (g_reg_cachei.last_access[host] && !g_reg_cachei.dirty[host] && g_reg_cachei.r64[host] == -1)
            free_register(host);
}

// this function frees a specific X86 GPR
void free_register(int32_t reg)
{
    precomp_instr *last;

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.r64[reg] != -1 &&
        (uintptr_t)g_reg_cachei.reg_content[reg] != (uintptr_t)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]] - 4)
    {
        free_register(g_reg_cachei.r64[reg]);
        return;
    }

    if (g_reg_cachei.last_access[reg] != NULL)
        last = g_reg_cachei.last_access[reg] + 1;
    else
        last = g_reg_cachei.free_since[reg];

    while (last <= g_recomp.dst)
    {
        if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.dirty[reg])
            last->reg_cache_infos.needed_register(reg) = (void *)g_reg_cachei.reg_content[reg];
        else
            last->reg_cache_infos.needed_register(reg) = NULL;

        if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.r64[reg] != -1)
        {
            if (g_reg_cachei.dirty[g_reg_cachei.r64[reg]])
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) =
                    (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
            else
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) = NULL;
        }

        last++;
    }
    if (g_reg_cachei.last_access[reg] == NULL)
    {
        g_reg_cachei.free_since[reg] = g_recomp.dst + 1;
        return;
    }

    if (g_reg_cachei.dirty[reg])
    {
        write_back_register(reg);
        if (g_reg_cachei.r64[reg] != -1)
        {
            write_back_register(g_reg_cachei.r64[reg]);
            g_reg_cachei.dirty[g_reg_cachei.r64[reg]] = 0;
        }
        g_reg_cachei.dirty[reg] = 0;
    }
    g_reg_cachei.last_access[reg] = NULL;
    g_reg_cachei.free_since[reg] = g_recomp.dst + 1;
    if (g_reg_cachei.r64[reg] != -1)
    {
        g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = NULL;
        g_reg_cachei.free_since[g_reg_cachei.r64[reg]] = g_recomp.dst + 1;
    }
}

int32_t lru_register()
{
    uintptr_t oldest_access = static_cast<uintptr_t>(-1);
    int32_t reg = EAX;
    for (const int32_t i : cache_registers)
    {
        if ((uintptr_t)g_reg_cachei.last_access[i] < oldest_access)
        {
            oldest_access = (uintptr_t)g_reg_cachei.last_access[i];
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
        if (i != exc1 && (uintptr_t)g_reg_cachei.last_access[i] < oldest_access)
        {
            oldest_access = (uintptr_t)g_reg_cachei.last_access[i];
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
            if (g_reg_cachei.last_access[i] != NULL && (uintptr_t)g_reg_cachei.reg_content[i] == addr)
            {
                precomp_instr *last = g_reg_cachei.last_access[i] + 1;

                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_register(i) = (void *)g_reg_cachei.reg_content[i];
                    last++;
                }
                g_reg_cachei.last_access[i] = g_recomp.dst;
                if (g_reg_cachei.r64[i] != -1)
                {
                    last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;

                    while (last <= g_recomp.dst)
                    {
                        last->reg_cache_infos.needed_register(g_reg_cachei.r64[i]) =
                            (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[i]];
                        last++;
                    }
                    g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
                }

                return i;
            }
        }
    }

    // if it's not cached, we take the least recently used register
    for (const int32_t i : cache_registers)
    {
        if ((uintptr_t)g_reg_cachei.last_access[i] < oldest_access)
        {
            oldest_access = (uintptr_t)g_reg_cachei.last_access[i];
            reg = i;
        }
    }

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 0;
    g_reg_cachei.r64[reg] = -1;

    if (addr != 0)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + sizeof(uint32_t))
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
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register(addr);
                reg2 = allocate_register(g_reg_cachei.dirty[i] ? 0 : addr + 4);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;

                if (g_reg_cachei.dirty[i])
                {
                    g_reg_cachei.reg_content[reg2] = addr + 4;
                    g_reg_cachei.dirty[reg2] = 1;
                    mov_reg32_reg32(reg2, i);
                    sar_reg32_imm8(reg2, 31);
                }

                return i;
            }
        }
    }

    reg1 = allocate_register(addr);
    reg2 = allocate_register(addr + 4);
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;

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
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register(addr);
                reg2 = allocate_register(g_reg_cachei.dirty[i] ? 0 : addr + 4);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;

                if (g_reg_cachei.dirty[i])
                {
                    g_reg_cachei.reg_content[reg2] = addr + 4;
                    g_reg_cachei.dirty[reg2] = 1;
                    mov_reg32_reg32(reg2, i);
                    sar_reg32_imm8(reg2, 31);
                }

                return reg2;
            }
        }
    }

    reg1 = allocate_register(addr);
    reg2 = allocate_register(addr + 4);
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;

    return reg2;
}

// Returns 1 for a pair, 0 for a standalone entry, and -1 to consult memory.
int32_t is64(uintptr_t addr)
{
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            // COMPAT: Preserve legacy x86 behavior for movie compatibility.
            // A clean standalone entry may hold only the low half of a 64-bit
            // guest value, so treating it as 32-bit can give the wrong branch result.
            if (g_reg_cachei.r64[i] == -1) return 0;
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
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(i) = NULL;
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            g_reg_cachei.dirty[i] = 1;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;
                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_register(g_reg_cachei.r64[i]) = NULL;
                    last++;
                }
                g_reg_cachei.free_since[g_reg_cachei.r64[i]] = g_recomp.dst + 1;
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = NULL;
                g_reg_cachei.r64[i] = -1;
            }

            return i;
        }
    }

    // if it's not cached, we take the least recently used register
    for (const int32_t i : cache_registers)
    {
        if (i != exclude && (uintptr_t)g_reg_cachei.last_access[i] < oldest_access)
        {
            oldest_access = (uintptr_t)g_reg_cachei.last_access[i];
            reg = i;
        }
    }

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 1;
    g_reg_cachei.r64[reg] = -1;

    return reg;
}

int32_t allocate_register_w(uintptr_t addr)
{
    return allocate_register_for_write(addr, -1);
}

static void set_64_register_state(int32_t reg1, int32_t reg2, uintptr_t addr, int32_t d);

void allocate_64_register_overwrite(uintptr_t addr, int32_t &low, int32_t &high)
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host] || g_reg_cachei.reg_content[host] != addr || g_reg_cachei.r64[host] == -1)
            continue;
        low = host;
        high = g_reg_cachei.r64[host];
        for (auto *instr = g_reg_cachei.last_access[low] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_register(low) = nullptr;
        for (auto *instr = g_reg_cachei.last_access[high] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_register(high) = nullptr;
        set_64_register_state(low, high, addr, 1);
        return;
    }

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
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register_w(addr);
                reg2 = lru_register();
                if (g_reg_cachei.last_access[reg2]) free_register(reg2);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;
                g_reg_cachei.last_access[reg2] = g_recomp.dst;

                g_reg_cachei.reg_content[reg2] = addr + 4;
                g_reg_cachei.dirty[reg2] = 1;
                mov_reg32_reg32(reg2, i);
                sar_reg32_imm8(reg2, 31);

                return i;
            }
            else
            {
                g_reg_cachei.last_access[i] = g_recomp.dst;
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
                g_reg_cachei.dirty[i] = g_reg_cachei.dirty[g_reg_cachei.r64[i]] = 1;
                return i;
            }
        }
    }

    reg1 = allocate_register_w(addr);
    reg2 = lru_register();
    if (g_reg_cachei.last_access[reg2])
        free_register(reg2);
    else
    {
        while (g_reg_cachei.free_since[reg2] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg2]->reg_cache_infos.needed_register(reg2) = NULL;
            g_reg_cachei.free_since[reg2]++;
        }
    }
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg2] = addr + 4;
    g_reg_cachei.dirty[reg2] = 1;

    return reg1;
}

int32_t allocate_64_register2_w(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register_w(addr);
                reg2 = lru_register();
                if (g_reg_cachei.last_access[reg2]) free_register(reg2);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;
                g_reg_cachei.last_access[reg2] = g_recomp.dst;

                g_reg_cachei.reg_content[reg2] = addr + 4;
                g_reg_cachei.dirty[reg2] = 1;
                mov_reg32_reg32(reg2, i);
                sar_reg32_imm8(reg2, 31);

                return reg2;
            }
            else
            {
                g_reg_cachei.last_access[i] = g_recomp.dst;
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
                g_reg_cachei.dirty[i] = g_reg_cachei.dirty[g_reg_cachei.r64[i]] = 1;
                return g_reg_cachei.r64[i];
            }
        }
    }

    reg1 = allocate_register_w(addr);
    reg2 = lru_register();
    if (g_reg_cachei.last_access[reg2])
        free_register(reg2);
    else
    {
        while (g_reg_cachei.free_since[reg2] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg2]->reg_cache_infos.needed_register(reg2) = NULL;
            g_reg_cachei.free_since[reg2]++;
        }
    }
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg2] = addr + 4;
    g_reg_cachei.dirty[reg2] = 1;

    return reg2;
}

void set_register_state(int32_t reg, uintptr_t addr, int32_t d)
{
    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.r64[reg] = -1;
    g_reg_cachei.dirty[reg] = d;
}

static void set_64_register_state(int32_t reg1, int32_t reg2, uintptr_t addr, int32_t d)
{
    g_reg_cachei.last_access[reg1] = g_recomp.dst;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg1] = addr;
    g_reg_cachei.reg_content[reg2] = addr + 4;
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.dirty[reg1] = d;
    g_reg_cachei.dirty[reg2] = d;
}

void lock_register(int32_t reg)
{
    free_register(reg);
    g_reg_cachei.last_access[reg] = (precomp_instr *)UINTPTR_MAX;
    g_reg_cachei.reg_content[reg] = 0;
}

void unlock_register(int32_t reg)
{
    g_reg_cachei.last_access[reg] = NULL;
}

void force_32(int32_t reg)
{
    if (g_reg_cachei.r64[reg] != -1)
    {
        precomp_instr *last = g_reg_cachei.last_access[reg] + 1;

        while (last <= g_recomp.dst)
        {
            if (g_reg_cachei.dirty[reg])
                last->reg_cache_infos.needed_register(reg) = (void *)g_reg_cachei.reg_content[reg];
            else
                last->reg_cache_infos.needed_register(reg) = NULL;

            if (g_reg_cachei.dirty[g_reg_cachei.r64[reg]])
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) =
                    (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
            else
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) = NULL;

            last++;
        }

        if (g_reg_cachei.dirty[reg])
        {
            // Collapsing a 64-bit pair down to a 32-bit value: the surviving low
            // half must be sign-extended (its former high half is discarded).
            // movsxd keeps the low 32 bits intact and sets the upper 32 to the
            // sign, so reg stays a valid live register afterwards.
            movsxd_reg64_reg32(reg, reg);
            mov_m64_reg64((void *)g_reg_cachei.reg_content[reg], reg);
            g_reg_cachei.dirty[reg] = 0;
        }
        g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = NULL;
        g_reg_cachei.free_since[g_reg_cachei.r64[reg]] = g_recomp.dst + 1;
        g_reg_cachei.r64[reg] = -1;
    }
}

void allocate_register_manually(int32_t reg, uintptr_t addr)
{

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.reg_content[reg] == addr)
    {
        precomp_instr *last = g_reg_cachei.last_access[reg] + 1;

        while (last <= g_recomp.dst)
        {
            last->reg_cache_infos.needed_register(reg) = (void *)g_reg_cachei.reg_content[reg];
            last++;
        }
        g_reg_cachei.last_access[reg] = g_recomp.dst;
        if (g_reg_cachei.r64[reg] != -1)
        {
            last = g_reg_cachei.last_access[g_reg_cachei.r64[reg]] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) =
                    (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
                last++;
            }
            g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = g_recomp.dst;
        }
        return;
    }

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    // is it already cached ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(i) = (void *)g_reg_cachei.reg_content[i];
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;

                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_register(g_reg_cachei.r64[i]) =
                        (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[i]];
                    last++;
                }
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
            }

            mov_reg32_reg32(reg, i);
            g_reg_cachei.last_access[reg] = g_recomp.dst;
            g_reg_cachei.r64[reg] = g_reg_cachei.r64[i];
            if (g_reg_cachei.r64[reg] != -1) g_reg_cachei.r64[g_reg_cachei.r64[reg]] = reg;
            g_reg_cachei.dirty[reg] = g_reg_cachei.dirty[i];
            g_reg_cachei.reg_content[reg] = g_reg_cachei.reg_content[i];
            g_reg_cachei.free_since[i] = g_recomp.dst + 1;
            g_reg_cachei.last_access[i] = NULL;

            return;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 0;
    g_reg_cachei.r64[reg] = -1;

    if (addr != 0)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + sizeof(uint32_t))
            xor_reg32_reg32(reg, reg);
        else
            mov_reg64_m64(reg, (void *)addr);
    }
}

void allocate_register_manually_w(int32_t reg, uintptr_t addr, int32_t load)
{

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.reg_content[reg] == addr)
    {
        precomp_instr *last = g_reg_cachei.last_access[reg] + 1;

        while (last <= g_recomp.dst)
        {
            last->reg_cache_infos.needed_register(reg) = (void *)g_reg_cachei.reg_content[reg];
            last++;
        }
        g_reg_cachei.last_access[reg] = g_recomp.dst;

        if (g_reg_cachei.r64[reg] != -1)
        {
            last = g_reg_cachei.last_access[g_reg_cachei.r64[reg]] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) =
                    (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
                last++;
            }
            g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = NULL;
            g_reg_cachei.free_since[g_reg_cachei.r64[reg]] = g_recomp.dst + 1;
            g_reg_cachei.r64[reg] = -1;
        }
        g_reg_cachei.dirty[reg] = 1;
        return;
    }

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    // is it already cached ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(i) = (void *)g_reg_cachei.reg_content[i];
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;
                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_register(g_reg_cachei.r64[i]) = NULL;
                    last++;
                }
                g_reg_cachei.free_since[g_reg_cachei.r64[i]] = g_recomp.dst + 1;
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = NULL;
                g_reg_cachei.r64[i] = -1;
            }

            if (load) mov_reg32_reg32(reg, i);
            g_reg_cachei.last_access[reg] = g_recomp.dst;
            g_reg_cachei.dirty[reg] = 1;
            g_reg_cachei.r64[reg] = -1;
            g_reg_cachei.reg_content[reg] = g_reg_cachei.reg_content[i];
            g_reg_cachei.free_since[i] = g_recomp.dst + 1;
            g_reg_cachei.last_access[i] = NULL;

            return;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 1;
    g_reg_cachei.r64[reg] = -1;

    if (addr != 0 && load)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + sizeof(uint32_t))
            xor_reg32_reg32(reg, reg);
        else
            mov_reg64_m64(reg, (void *)addr);
    }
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
                build_wrapper(&instr[i], block);
                break;
            }
        }
    }
}

void simplify_access()
{
    g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    for (const int32_t i : cache_registers) g_recomp.dst->reg_cache_infos.needed_register(i) = NULL;
}
