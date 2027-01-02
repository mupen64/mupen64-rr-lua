/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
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

DynarecJump &add_jump(uint32_t pc_addr, uint32_t mi_addr)
{
    return jump_entries.emplace_back(DynarecJump{.mi_addr = mi_addr, .pc_addr = pc_addr});
}

std::span<DynarecJump> jumps()
{
    return jump_entries;
}
} // namespace Core::Dynarec
