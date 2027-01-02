/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/API.hpp>

namespace Core::Rom
{
/** The number of zeroed bytes that follow the cartridge memory. */
inline constexpr size_t padding = 0x10000;

/**
 * \brief Reads the specified rom and initializes the active ROM state
 * \param path The rom's path
 * \return Whether the operation succeeded
 */
bool load(std::filesystem::path path);

void byteswap(uint8_t *rom);

CoreROMHeader *get_rom_header();

enum class TvRegion
{
    PAL,
    NTSC,
    Unknown,
};

/**
 * \brief Gets the television standard of the consoles that a ROM with this country code is for. The callers differ in
 * how they treat unknown codes.
 */
TvRegion tv_region(uint16_t country_code);

uint32_t get_vis_per_second(uint16_t country_code);
CoreSystemType system_type_for_country_code(uint16_t country_code);
uint32_t get_audio_sample_rate();

/**
 * \brief Gets the country name used in the core's save file names and logs.
 *
 * Existing save files depend on these names, so they must not be changed or translated. Views have their own for
 * display.
 */
std::string country_code_to_country_name(uint16_t country_code);
} // namespace Core::Rom
