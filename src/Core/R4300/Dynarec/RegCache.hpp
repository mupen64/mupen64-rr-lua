/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Precomp.hpp>

#include <cstdint>
#include <span>

namespace Core::Dynarec
{
inline void init_register_cache(std::span<const int32_t> registers, R4300::precomp_instr **last_access,
    R4300::precomp_instr **free_since, R4300::precomp_instr *start)
{
    for (const int32_t reg : registers)
    {
        last_access[reg] = nullptr;
        free_since[reg] = start;
    }
}

inline void flush_register_cache(std::span<const int32_t> registers, R4300::precomp_instr **last_access,
    R4300::precomp_instr **free_since, R4300::precomp_instr *end, void (*spill)(int32_t))
{
    for (const int32_t reg : registers)
    {
        if (last_access[reg])
            spill(reg);
        else
        {
            auto *&instr = free_since[reg];
            for (; instr <= end; ++instr) instr->reg_cache_infos.needed_register(reg) = nullptr;
        }
    }
}

inline int32_t least_recently_used_register(
    std::span<const int32_t> registers, R4300::precomp_instr *const *last_access, int32_t excluded = -1)
{
    uintptr_t oldest = UINTPTR_MAX;
    int32_t result = registers.front();
    for (const int32_t reg : registers)
    {
        const auto access = reinterpret_cast<uintptr_t>(last_access[reg]);
        if (reg != excluded && access < oldest)
        {
            oldest = access;
            result = reg;
        }
    }
    return result;
}
} // namespace Core::Dynarec
