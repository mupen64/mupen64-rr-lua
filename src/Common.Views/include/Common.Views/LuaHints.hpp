/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <algorithm>
#include <expected>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <Common/StrUtils.hpp>

inline const std::string LUA_HINT_RESTART_WITH_EMU = "restart_with_emu";

/**
 * \brief The hints scripts can set with emu.set_hint, mapped to their default and allowed values.
 */
inline const StrUtils::unordered_string_map<std::pair<std::string, std::vector<std::string>>> LUA_HINTS = {
    {LUA_HINT_RESTART_WITH_EMU, {"1", {"0", "1"}}},
};

/**
 * \brief Checks that a hint exists and accepts the given value.
 * \return An error message if it does not, otherwise nothing.
 */
inline std::expected<void, std::string> lua_check_hint(std::string_view name, std::string_view value)
{
    const auto it = LUA_HINTS.find(name);
    if (it == LUA_HINTS.end()) return std::unexpected(std::format("Unknown hint '{}'", name));

    const auto &allowed = it->second.second;
    if (std::ranges::find(allowed, value) == allowed.end())
        return std::unexpected(
            std::format("Invalid value '{}' for hint '{}'. Allowed values: {}", value, name, allowed));

    return {};
}
