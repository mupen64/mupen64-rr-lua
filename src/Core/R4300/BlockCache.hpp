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

void init_blocks();
void free_blocks();
void init_block(precomp_block &block);
void prepare_block(int32_t *source, precomp_block *block, uint32_t addr);
void recompile(uint32_t addr);
} // namespace Core::R4300
