/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "RegCache.hpp"
#include "Assemble.hpp"
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>

namespace
{
struct RegisterCacheInternal
{
    uint32_t *reg_content[8]{};
    precomp_instr *last_access[8]{};
    precomp_instr *free_since[8]{};
    bool dirty[8]{};
    int8_t r64[8]{};
    uint32_t *r0{};
};

RegisterCacheInternal g_reg_cachei;
} // namespace

void init_cache(precomp_instr *start)
{
    int32_t i;
    for (i = 0; i < 8; i++)
    {
        g_reg_cachei.last_access[i] = NULL;
        g_reg_cachei.free_since[i] = start;
    }
    g_reg_cachei.r0 = (uint32_t *)g_r4300.reg;
}

void free_all_registers()
{
    int32_t i;
    for (i = 0; i < 8; i++)
    {
        if (g_reg_cachei.last_access[i])
            free_register(i);
        else
        {
            while (g_reg_cachei.free_since[i] <= g_recomp.dst)
            {
                g_reg_cachei.free_since[i]->reg_cache_infos.needed_registers[i] = NULL;
                g_reg_cachei.free_since[i]++;
            }
        }
    }
}

// this function frees a specific X86 GPR
void free_register(int32_t reg)
{
    precomp_instr *last;

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.r64[reg] != -1 &&
        (int32_t)g_reg_cachei.reg_content[reg] != (int32_t)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]] - 4)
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
            last->reg_cache_infos.needed_registers[reg] = g_reg_cachei.reg_content[reg];
        else
            last->reg_cache_infos.needed_registers[reg] = NULL;

        if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.r64[reg] != -1)
        {
            if (g_reg_cachei.dirty[g_reg_cachei.r64[reg]])
                last->reg_cache_infos.needed_registers[g_reg_cachei.r64[reg]] =
                    g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
            else
                last->reg_cache_infos.needed_registers[g_reg_cachei.r64[reg]] = NULL;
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
        mov_m32_reg32(g_reg_cachei.reg_content[reg], reg);
        if (g_reg_cachei.r64[reg] == -1)
        {
            sar_reg32_imm8(reg, 31);
            mov_m32_reg32((uint32_t *)g_reg_cachei.reg_content[reg] + 1, reg);
        }
        else
            mov_m32_reg32(g_reg_cachei.reg_content[g_reg_cachei.r64[reg]], g_reg_cachei.r64[reg]);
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
    uint32_t oldest_access = 0xFFFFFFFF;
    int32_t i, reg = 0;
    for (i = 0; i < 8; i++)
    {
        if (i != ESP && (uint32_t)g_reg_cachei.last_access[i] < oldest_access)
        {
            oldest_access = (int32_t)g_reg_cachei.last_access[i];
            reg = i;
        }
    }
    return reg;
}

int32_t lru_register_exc1(int32_t exc1)
{
    uint32_t oldest_access = 0xFFFFFFFF;
    int32_t i, reg = 0;
    for (i = 0; i < 8; i++)
    {
        if (i != ESP && i != exc1 && (uint32_t)g_reg_cachei.last_access[i] < oldest_access)
        {
            oldest_access = (int32_t)g_reg_cachei.last_access[i];
            reg = i;
        }
    }
    return reg;
}

// this function finds a register to put the data contained in addr,
// if there was another value before it's cleanly removed of the
// register cache. After that, the register number is returned.
// If data are already cached, the function only returns the register number
int32_t allocate_register(uint32_t *addr)
{
    uint32_t oldest_access = 0xFFFFFFFF;
    int32_t reg = 0, i;

    // is it already cached ?
    if (addr != NULL)
    {
        for (i = 0; i < 8; i++)
        {
            if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
            {
                precomp_instr *last = g_reg_cachei.last_access[i] + 1;

                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_registers[i] = g_reg_cachei.reg_content[i];
                    last++;
                }
                g_reg_cachei.last_access[i] = g_recomp.dst;
                if (g_reg_cachei.r64[i] != -1)
                {
                    last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;

                    while (last <= g_recomp.dst)
                    {
                        last->reg_cache_infos.needed_registers[g_reg_cachei.r64[i]] =
                            g_reg_cachei.reg_content[g_reg_cachei.r64[i]];
                        last++;
                    }
                    g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
                }

                return i;
            }
        }
    }

    // if it's not cached, we take the least recently used register
    for (i = 0; i < 8; i++)
    {
        if (i != ESP && (uint32_t)g_reg_cachei.last_access[i] < oldest_access)
        {
            oldest_access = (int32_t)g_reg_cachei.last_access[i];
            reg = i;
        }
    }

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_registers[reg] = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 0;
    g_reg_cachei.r64[reg] = -1;

    if (addr != NULL)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + 1)
            xor_reg32_reg32(reg, reg);
        else
            mov_reg32_m32(reg, addr);
    }

    return reg;
}

// this function is similar to allocate_register except it loads
// a 64 bits value, and return the register number of the LSB part
int32_t allocate_64_register1(uint32_t *addr)
{
    int32_t reg1, reg2, i;

    // is it already cached as a 32 bits value ?
    for (i = 0; i < 8; i++)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register(addr);
                reg2 = allocate_register(g_reg_cachei.dirty[i] ? NULL : addr + 1);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;

                if (g_reg_cachei.dirty[i])
                {
                    g_reg_cachei.reg_content[reg2] = addr + 1;
                    g_reg_cachei.dirty[reg2] = 1;
                    mov_reg32_reg32(reg2, i);
                    sar_reg32_imm8(reg2, 31);
                }

                return i;
            }
        }
    }

    reg1 = allocate_register(addr);
    reg2 = allocate_register(addr + 1);
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;

    return reg1;
}

// this function is similar to allocate_register except it loads
// a 64 bits value, and return the register number of the MSB part
int32_t allocate_64_register2(uint32_t *addr)
{
    int32_t reg1, reg2, i;

    // is it already cached as a 32 bits value ?
    for (i = 0; i < 8; i++)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register(addr);
                reg2 = allocate_register(g_reg_cachei.dirty[i] ? NULL : addr + 1);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;

                if (g_reg_cachei.dirty[i])
                {
                    g_reg_cachei.reg_content[reg2] = addr + 1;
                    g_reg_cachei.dirty[reg2] = 1;
                    mov_reg32_reg32(reg2, i);
                    sar_reg32_imm8(reg2, 31);
                }

                return reg2;
            }
        }
    }

    reg1 = allocate_register(addr);
    reg2 = allocate_register(addr + 1);
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;

    return reg2;
}

// this function checks if the data located at addr are cached in a register
// and then, it returns 1  if it's a 64 bit value
//                      0  if it's a 32 bit value
//                      -1 if it's not cached
int32_t is64(uint32_t *addr)
{
    int32_t i;
    for (i = 0; i < 8; i++)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1) return 0;
            return 1;
        }
    }
    return -1;
}

int32_t allocate_register_w(uint32_t *addr)
{
    uint32_t oldest_access = 0xFFFFFFFF;
    int32_t reg = 0, i;

    // is it already cached ?
    for (i = 0; i < 8; i++)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_registers[i] = NULL;
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            g_reg_cachei.dirty[i] = 1;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;
                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_registers[g_reg_cachei.r64[i]] = NULL;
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
    for (i = 0; i < 8; i++)
    {
        if (i != ESP && (uint32_t)g_reg_cachei.last_access[i] < oldest_access)
        {
            oldest_access = (int32_t)g_reg_cachei.last_access[i];
            reg = i;
        }
    }

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_registers[reg] = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 1;
    g_reg_cachei.r64[reg] = -1;

    return reg;
}

int32_t allocate_64_register1_w(uint32_t *addr)
{
    int32_t reg1, reg2, i;

    // is it already cached as a 32 bits value ?
    for (i = 0; i < 8; i++)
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

                g_reg_cachei.reg_content[reg2] = addr + 1;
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
            g_reg_cachei.free_since[reg2]->reg_cache_infos.needed_registers[reg2] = NULL;
            g_reg_cachei.free_since[reg2]++;
        }
    }
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg2] = addr + 1;
    g_reg_cachei.dirty[reg2] = 1;

    return reg1;
}

int32_t allocate_64_register2_w(uint32_t *addr)
{
    int32_t reg1, reg2, i;

    // is it already cached as a 32 bits value ?
    for (i = 0; i < 8; i++)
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

                g_reg_cachei.reg_content[reg2] = addr + 1;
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
            g_reg_cachei.free_since[reg2]->reg_cache_infos.needed_registers[reg2] = NULL;
            g_reg_cachei.free_since[reg2]++;
        }
    }
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg2] = addr + 1;
    g_reg_cachei.dirty[reg2] = 1;

    return reg2;
}

void set_register_state(int32_t reg, uint32_t *addr, int32_t d)
{
    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.r64[reg] = -1;
    g_reg_cachei.dirty[reg] = d;
}

void set_64_register_state(int32_t reg1, int32_t reg2, uint32_t *addr, int32_t d)
{
    g_reg_cachei.last_access[reg1] = g_recomp.dst;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg1] = addr;
    g_reg_cachei.reg_content[reg2] = addr + 1;
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.dirty[reg1] = d;
    g_reg_cachei.dirty[reg2] = d;
}

void lock_register(int32_t reg)
{
    free_register(reg);
    g_reg_cachei.last_access[reg] = (precomp_instr *)0xFFFFFFFF;
    g_reg_cachei.reg_content[reg] = NULL;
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
                last->reg_cache_infos.needed_registers[reg] = g_reg_cachei.reg_content[reg];
            else
                last->reg_cache_infos.needed_registers[reg] = NULL;

            if (g_reg_cachei.dirty[g_reg_cachei.r64[reg]])
                last->reg_cache_infos.needed_registers[g_reg_cachei.r64[reg]] =
                    g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
            else
                last->reg_cache_infos.needed_registers[g_reg_cachei.r64[reg]] = NULL;

            last++;
        }

        if (g_reg_cachei.dirty[reg])
        {
            mov_m32_reg32(g_reg_cachei.reg_content[reg], reg);
            mov_m32_reg32(g_reg_cachei.reg_content[g_reg_cachei.r64[reg]], g_reg_cachei.r64[reg]);
            g_reg_cachei.dirty[reg] = 0;
        }
        g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = NULL;
        g_reg_cachei.free_since[g_reg_cachei.r64[reg]] = g_recomp.dst + 1;
        g_reg_cachei.r64[reg] = -1;
    }
}

void allocate_register_manually(int32_t reg, uint32_t *addr)
{
    int32_t i;

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.reg_content[reg] == addr)
    {
        precomp_instr *last = g_reg_cachei.last_access[reg] + 1;

        while (last <= g_recomp.dst)
        {
            last->reg_cache_infos.needed_registers[reg] = g_reg_cachei.reg_content[reg];
            last++;
        }
        g_reg_cachei.last_access[reg] = g_recomp.dst;
        if (g_reg_cachei.r64[reg] != -1)
        {
            last = g_reg_cachei.last_access[g_reg_cachei.r64[reg]] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_registers[g_reg_cachei.r64[reg]] =
                    g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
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
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_registers[reg] = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    // is it already cached ?
    for (i = 0; i < 8; i++)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_registers[i] = g_reg_cachei.reg_content[i];
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;

                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_registers[g_reg_cachei.r64[i]] =
                        g_reg_cachei.reg_content[g_reg_cachei.r64[i]];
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

    if (addr != NULL)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + 1)
            xor_reg32_reg32(reg, reg);
        else
            mov_reg32_m32(reg, addr);
    }
}

void allocate_register_manually_w(int32_t reg, uint32_t *addr, int32_t load)
{
    int32_t i;

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.reg_content[reg] == addr)
    {
        precomp_instr *last = g_reg_cachei.last_access[reg] + 1;

        while (last <= g_recomp.dst)
        {
            last->reg_cache_infos.needed_registers[reg] = g_reg_cachei.reg_content[reg];
            last++;
        }
        g_reg_cachei.last_access[reg] = g_recomp.dst;

        if (g_reg_cachei.r64[reg] != -1)
        {
            last = g_reg_cachei.last_access[g_reg_cachei.r64[reg]] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_registers[g_reg_cachei.r64[reg]] =
                    g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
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
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_registers[reg] = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    // is it already cached ?
    for (i = 0; i < 8; i++)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_registers[i] = g_reg_cachei.reg_content[i];
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;
                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_registers[g_reg_cachei.r64[i]] = NULL;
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

    if (addr != NULL && load)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + 1)
            xor_reg32_reg32(reg, reg);
        else
            mov_reg32_m32(reg, addr);
    }
}

// 0x81 0xEC 0x4 0x0 0x0 0x0  sub esp, 4
// 0xA1            0xXXXXXXXX mov eax, XXXXXXXX (&code start)
// 0x05            0xXXXXXXXX add eax, XXXXXXXX (local_addr)
// 0x89 0x04 0x24             mov [esp], eax
// 0x8B (reg<<3)|5 0xXXXXXXXX mov eax, [XXXXXXXX]
// 0x8B (reg<<3)|5 0xXXXXXXXX mov ebx, [XXXXXXXX]
// 0x8B (reg<<3)|5 0xXXXXXXXX mov ecx, [XXXXXXXX]
// 0x8B (reg<<3)|5 0xXXXXXXXX mov edx, [XXXXXXXX]
// 0x8B (reg<<3)|5 0xXXXXXXXX mov ebp, [XXXXXXXX]
// 0x8B (reg<<3)|5 0xXXXXXXXX mov esi, [XXXXXXXX]
// 0x8B (reg<<3)|5 0xXXXXXXXX mov edi, [XXXXXXXX]
// 0xC3 ret
// total : 62 bytes
static void build_wrapper(precomp_instr *instr, unsigned char *code, precomp_block *block)
{
    int32_t i;
    int32_t j = 0;

    //--
    /*code[j++] = 0xB8;
    *((uint32_t*)&code[j]) = (uint32_t)(fake);
    j+=4;
    code[j++] = 0xFF;
    code[j++] = 0xD0;*/
    //--

    code[j++] = 0x81;
    code[j++] = 0xEC;
    code[j++] = 0x04;
    code[j++] = 0x00;
    code[j++] = 0x00;
    code[j++] = 0x00;

    code[j++] = 0xA1;
    *((uint32_t *)&code[j]) = (uint32_t)(&block->code);
    j += 4;

    code[j++] = 0x05;
    *((uint32_t *)&code[j]) = (uint32_t)instr->local_addr;
    j += 4;

    code[j++] = 0x89;
    code[j++] = 0x04;
    code[j++] = 0x24;

    for (i = 0; i < 8; i++)
    {
        if (instr->reg_cache_infos.needed_registers[i] != NULL)
        {
            code[j++] = 0x8B;
            code[j++] = (i << 3) | 5;
            *((uint32_t *)&code[j]) = (uint32_t)instr->reg_cache_infos.needed_registers[i];
            j += 4;
        }
    }

    code[j++] = 0xC3;
}

void build_wrappers(precomp_instr *instr, int32_t start, int32_t end, precomp_block *block)
{
    int32_t i, reg;
    ;
    for (i = start; i < end; i++)
    {
        instr[i].reg_cache_infos.need_map = 0;
        for (reg = 0; reg < 8; reg++)
        {
            if (instr[i].reg_cache_infos.needed_registers[reg] != NULL)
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
    int32_t i;
    g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    for (i = 0; i < 8; i++) g_recomp.dst->reg_cache_infos.needed_registers[i] = NULL;
}
