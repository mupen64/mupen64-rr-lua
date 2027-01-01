/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstddef>
#include <cstdio>

namespace Core::Memory
{
/// Reads a cartridge or controller pak save file from its start. Leaves the rest of the buffer alone if the file is
/// shorter.
inline void read_save_file(std::FILE *file, void *data, size_t size)
{
    std::fseek(file, 0, SEEK_SET);
    std::fread(data, 1, size, file);
}

inline void write_save_file(std::FILE *file, const void *data, size_t size)
{
    std::fseek(file, 0, SEEK_SET);
    std::fwrite(data, 1, size, file);
}
} // namespace Core::Memory
