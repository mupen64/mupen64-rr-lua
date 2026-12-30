/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Assembler.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace Core::Dynarec
{
namespace
{
std::vector<DynarecJump> jump_entries;
} // namespace

void init_jumps()
{
    jump_entries.clear();
}

void add_jump(uint32_t pc_addr, uint32_t mi_addr)
{
    jump_entries.push_back({mi_addr, pc_addr, 0, nullptr});
}

std::span<DynarecJump> jumps()
{
    return jump_entries;
}
} // namespace Core::Dynarec
