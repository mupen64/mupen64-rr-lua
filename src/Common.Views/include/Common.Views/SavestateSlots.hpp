/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Common/IOUtils.hpp"
#include "Core/API.hpp"
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

/**
 * \brief Provides functionality for savestate slot management.
 */
namespace SavestateSlots
{
inline constexpr int slots_per_row = 10;
inline constexpr int row_count = 10;
inline constexpr int slot_count = slots_per_row * row_count;

/**
 * \brief Gets the country name used in savestate filenames.
 * \param country_code The country code from the ROM header.
 *
 * Existing savestates depend on these names, so they must not be changed or translated.
 */
inline std::string country_for_filename(uint16_t country_code)
{
    switch (country_code & 0xFF)
    {
    case 0:
        return "Demo";
    case '7':
        return "Beta";
    case 0x41:
        return "USA/Japan";
    case 0x44:
        return "Germany";
    case 0x45:
        return "USA";
    case 0x46:
        return "France";
    case 'I':
        return "Italy";
    case 0x4A:
        return "Japan";
    case 'S':
        return "Spain";
    case 0x55:
    case 0x59:
        return "Australia";
    case 0x50:
    case 0x58:
    case 0x20:
    case 0x21:
    case 0x38:
    case 0x70:
        return "Europe";
    default:
        return std::format("Unknown ({})", country_code & 0xFF);
    }
}

/**
 * \brief Returns the filename used to store a savestate slot for the current ROM.
 * \param core Core context for the current ROM.
 * \param slot Savestate slot number.
 * \returns The filename for the given slot.
 */
inline std::string filename_for_slot(const Core::CoreCtx &core, size_t slot)
{
    const auto *header = core.vr_get_rom_header();
    return std::format("{} {}.st{}", IOUtils::rom_name_to_string(reinterpret_cast<const char *>(header->nom)),
        country_for_filename(header->Country_code), slot);
}

/**
 * \brief Parses a savestate slot number from a lowercase ".stN" extension.
 * \param extension File extension to parse.
 * \returns The slot number, or std::nullopt if the extension is invalid or out of range.
 */
inline std::optional<int> slot_from_extension(std::string_view extension)
{
    if (!extension.starts_with(".st")) return std::nullopt;
    extension.remove_prefix(3);

    int slot{};
    const auto end = extension.data() + extension.size();
    const auto result = std::from_chars(extension.data(), end, slot);
    if (result.ec != std::errc{} || result.ptr != end || slot < 0 || slot >= slot_count) return std::nullopt;
    return slot;
}
} // namespace SavestateSlots
