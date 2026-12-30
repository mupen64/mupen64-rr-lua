/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common.Views/ActionManager.hpp>
#include <Common/StrUtils.hpp>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// COMPAT: Converts legacy action paths to IDs.
namespace LegacyActionPath
{
struct Path
{
    std::string id;
    std::vector<ActionManager::MenuSegment> menu;
    bool hidden{};
};

inline std::string to_segment(std::string_view label)
{
    constexpr std::string_view hex = "0123456789abcdef";
    std::string segment = "legacy";
    for (const unsigned char ch : label)
    {
        segment += hex[ch >> 4];
        segment += hex[ch & 15];
    }
    return segment;
}

inline std::optional<Path> parse(std::string_view path, bool allow_filter = false)
{
    Path result;
    for (auto part : StrUtils::split_string(path, ">"))
    {
        auto label = StrUtils::ctrim_string(part);
        if (result.hidden || result.id.ends_with('*')) return std::nullopt;
        if (!result.id.empty()) result.id += '.';
        if (allow_filter && label == "*")
        {
            result.id += '*';
            continue;
        }
        if (label.contains('*')) return std::nullopt;

        result.hidden = label.starts_with('#');
        if (result.hidden) label.remove_prefix(1);
        const bool separator = label.ends_with("---");
        if (separator) label.remove_suffix(3);
        label = StrUtils::ctrim_string(label);
        if (label.empty()) return std::nullopt;

        result.menu.push_back({std::string(label), separator});
        result.id += to_segment(StrUtils::ctrim_string(part));
    }
    return result;
}
} // namespace LegacyActionPath
