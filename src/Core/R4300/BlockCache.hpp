/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::R4300
{
struct precomp_block;

struct Fragment
{
    int32_t end;
    // Whether the code can't continue behind the end, as opposed to having been cut off.
    bool complete;
};

/** Returns whether the block's code can continue in the following pages. */
bool can_leave_page(const precomp_block &block);
/** Finds the end of the code that gets compiled when entering a block at an instruction. */
Fragment find_fragment(const int32_t *source, const precomp_block &block, int32_t start);
/** Returns whether code in the block can branch to an address without looking up another block. */
bool is_local_address(const precomp_block &block, uint32_t addr);
/** Marks the code of a page as outdated, along with the blocks that run into the page. */
void invalidate_page(uint32_t page);
precomp_block &get_or_create_block(uint32_t addr);
void init_blocks();
void free_blocks();
void init_block(precomp_block &block);
void prepare_block(int32_t *source, precomp_block *block, uint32_t addr);
void recompile(uint32_t addr);
} // namespace Core::R4300
