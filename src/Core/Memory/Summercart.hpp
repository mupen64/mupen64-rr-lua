/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <filesystem>

namespace Core::Summercart
{
struct SummerCartState
{
    char buffer[8192];
    uint32_t status;
    uint32_t data0;
    uint32_t data1;
    uint32_t sd_sector;
    char cfg_rom_write;
    char sd_byteswap;
    char unlock;
    char lock_seq;
    char pad[492];
};

void save(const std::filesystem::path &path);
void load(const std::filesystem::path &path);
void init();
uint32_t read(uint32_t address);
void write(uint32_t address, uint32_t value);
} // namespace Core::Summercart
