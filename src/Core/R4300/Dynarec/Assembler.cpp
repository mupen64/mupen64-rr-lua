/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Assembler.hpp"

#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/Macros.hpp>

#include <cstdlib>

namespace
{
DynarecJump *jumps{};
int32_t jump_count{};
int32_t jump_capacity{};
} // namespace

void dynarec_init_jumps(void *block_table, int32_t count)
{
    if (block_table)
    {
        jumps = static_cast<DynarecJump *>(block_table);
        jump_count = count;
        jump_capacity = count;
    }
    else
    {
        jumps = static_cast<DynarecJump *>(std::malloc(JUMP_TABLE_SIZE * sizeof(DynarecJump)));
        jump_count = 0;
        jump_capacity = JUMP_TABLE_SIZE;
    }
}

void dynarec_finish_assembler(void **block_jumps_table, int32_t *block_jumps_number)
{
    *block_jumps_table = jumps;
    *block_jumps_number = jump_count;
}

void dynarec_add_jump(uint32_t pc_addr, uint32_t mi_addr)
{
    if (jump_count == jump_capacity)
    {
        jump_capacity += JUMP_TABLE_SIZE;
        jumps = static_cast<DynarecJump *>(std::realloc(jumps, jump_capacity * sizeof(DynarecJump)));
    }
    jumps[jump_count++] = {mi_addr, pc_addr};
}

std::span<DynarecJump> dynarec_jumps()
{
    return {jumps, static_cast<std::size_t>(jump_count)};
}

void dynarec_adjust_jump_offsets(int32_t body_start, int32_t bytes_saved)
{
    const auto entries = dynarec_jumps();
    for (auto jump = entries.rbegin(); jump != entries.rend() && jump->pc_addr >= static_cast<uint32_t>(body_start);
        ++jump)
        jump->pc_addr -= bytes_saved;
}
