/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <span>

namespace Core::Dynarec
{
struct DynarecJump
{
    uint32_t mi_addr;
    uint32_t pc_addr;
};

void init_jumps(void *block_table, int32_t count);
void add_jump(uint32_t pc_addr, uint32_t mi_addr);
std::span<DynarecJump> jumps();
void adjust_jump_offsets(int32_t body_start, int32_t bytes_saved);
} // namespace Core::Dynarec
