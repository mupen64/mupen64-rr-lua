/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Assembler.hpp"

#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/Macros.hpp>

#include <cstdlib>

namespace Core::Dynarec
{
namespace
{
DynarecJump *jump_entries{};
int32_t jump_count{};
int32_t jump_capacity{};
} // namespace

void init_jumps(void *block_table, int32_t count)
{
    if (block_table)
    {
        jump_entries = static_cast<DynarecJump *>(block_table);
        jump_count = count;
        jump_capacity = count;
    }
    else
    {
        jump_entries = static_cast<DynarecJump *>(std::malloc(R4300::JUMP_TABLE_SIZE * sizeof(DynarecJump)));
        jump_count = 0;
        jump_capacity = R4300::JUMP_TABLE_SIZE;
    }
}

void finish_assembler(void **block_jumps_table, int32_t *block_jumps_number)
{
    *block_jumps_table = jump_entries;
    *block_jumps_number = jump_count;
}

void add_jump(uint32_t pc_addr, uint32_t mi_addr)
{
    if (jump_count == jump_capacity)
    {
        jump_capacity += R4300::JUMP_TABLE_SIZE;
        jump_entries = static_cast<DynarecJump *>(std::realloc(jump_entries, jump_capacity * sizeof(DynarecJump)));
    }
    jump_entries[jump_count++] = {mi_addr, pc_addr};
}

std::span<DynarecJump> jumps()
{
    return {jump_entries, static_cast<std::size_t>(jump_count)};
}

void adjust_jump_offsets(int32_t body_start, int32_t bytes_saved)
{
    const auto entries = jumps();
    for (auto jump = entries.rbegin(); jump != entries.rend() && jump->pc_addr >= static_cast<uint32_t>(body_start);
        ++jump)
        jump->pc_addr -= bytes_saved;
}
} // namespace Core::Dynarec
