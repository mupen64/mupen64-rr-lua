/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Common/IOUtils.hpp"
#include "Core/API.hpp"
#include <cstddef>
#include <format>
#include <string>

namespace SavestateSlots
{
inline constexpr int slots_per_row = 10;
inline constexpr int row_count = 10;
inline constexpr int slot_count = slots_per_row * row_count;

inline std::string filename(const CoreCtx &core, size_t slot)
{
    const auto *header = core.vr_get_rom_header();
    return std::format("{} {}.st{}", IOUtils::rom_name_to_string(reinterpret_cast<const char *>(header->nom)),
        core.vr_country_code_to_country_name(header->Country_code), slot);
}
} // namespace SavestateSlots
