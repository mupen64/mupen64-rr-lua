/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstddef>

namespace Core::Alloc
{
void *malloc_exec(size_t size);
void *realloc_exec(void *ptr, size_t oldsize, size_t newsize);
void free_exec(void *ptr);
/** Reserves address space for data. Has to be committed before using it, and gets freed with release(). */
void *reserve(size_t size);
/** Makes the start of a reserved range usable. Keeps the contents of memory that already is. */
bool commit(void *ptr, size_t size);
void release(void *ptr);

struct DynarecCodeArenaStats
{
    size_t slabs;
    size_t mapped_bytes;
    size_t block_buffers;
    size_t live_bytes;
    size_t retired_bytes;
    size_t in_place_growths;
    size_t relocations;
};

unsigned char *alloc_dynarec_code(size_t size);
unsigned char *grow_dynarec_code(unsigned char *ptr, size_t oldsize, size_t newsize);
void free_dynarec_code(unsigned char *ptr);
DynarecCodeArenaStats release_dynarec_code_arena();

// Frees all buffers that were superseded by realloc_exec but could not be
// freed immediately because emitted code may still reference them. Must be
// called when the emulator core shuts down and no dynarec code is executing.
void free_all_deferred_exec_buffers();
} // namespace Core::Alloc
