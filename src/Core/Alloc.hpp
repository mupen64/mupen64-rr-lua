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
void free_exec(void *ptr);
/** Reserves address space for data. Has to be committed before using it, and gets freed with release(). */
void *reserve(size_t size);
/** Makes the start of a reserved range usable. Keeps the contents of memory that already is. */
bool commit(void *ptr, size_t size);
void release(void *ptr);
} // namespace Core::Alloc
