/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/CommandPaletteItem.hpp"
#include "Common.Views/ActionManager.hpp"
#include "Common.Views/Hotkey.hpp"
#include "Common.Views/OptionItem.hpp"
#include "Common/Assert.hpp"
#include "Common/StrUtils.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <utility>

/**
 * \brief Normalizes a string for comparison.
 */
std::string CommandPaletteItem::normalize_search_text(std::string text)
{
    if (text.contains('.'))
    {
        std::vector<std::string> parts;
        for (auto part : StrUtils::split_string(text, "."))
        {
            part = StrUtils::ctrim_string(part);
            if (!part.empty()) parts.emplace_back(part);
        }
        text = StrUtils::join_string(parts, " ");
    }
    std::ranges::transform(text, text.begin(), [](unsigned char ch) { return std::toupper(ch); });
    text = StrUtils::ctrim_string(text);
    return text;
}

CommandPaletteItem CommandPaletteItem::make_group(const std::string &group_name)
{
    CommandPaletteItem item{};
    item.data = GroupData{group_name};
    return item;
}

CommandPaletteItem CommandPaletteItem::make_action(const std::string &action, const Hotkey &hotkey)
{
    const auto hotkey_str = hotkey.is_empty() ? "" : hotkey.to_string();

    std::string display_path;
    std::string prefix;
    for (const auto &segment : ActionManager::get_segments(action))
    {
        if (!prefix.empty()) prefix += ActionManager::SEGMENT_SEPARATOR;
        prefix += segment;
        if (!display_path.empty()) display_path += " ";
        display_path += ActionManager::get_display_name(prefix, true);
    }

    CommandPaletteItem item{};
    item.data = ActionData{.text = ActionManager::get_display_name(action),
        .path = action,
        .search_path = normalize_search_text(action + " " + display_path),
        .raw_display_name = ActionManager::get_display_name(action, true),
        .hotkey = hotkey_str,
        .enabled = ActionManager::get_enabled(action),
        .active = ActionManager::get_active(action),
        .activatable = ActionManager::get_activatability(action)};
    return item;
}

CommandPaletteItem CommandPaletteItem::make_option(OptionItem &option_item, const std::string &group_name)
{
    OptionData option{
        .item = &option_item, .search_path = normalize_search_text(group_name + " " + option_item.get_name())};
    if (option_item.type == OptionItem::Type::Enum)
    {
        for (const auto &value : option_item.possible_values)
        {
            option.search_values.emplace_back(normalize_search_text(value.first));
        }
    }

    CommandPaletteItem item{};
    item.data = std::move(option);
    return item;
}

CommandPaletteItem CommandPaletteItem::make_rom(const std::string &path)
{
    CommandPaletteItem item{};
    item.data = ROMData{.path = path};
    return item;
}

bool CommandPaletteItem::selectable() const
{
    return !std::holds_alternative<GroupData>(data) && enabled();
}

bool CommandPaletteItem::matches_query(const std::string_view query) const
{
    if (query.empty())
    {
        return true;
    }

    if (std::holds_alternative<GroupData>(data))
    {
        const auto &text = std::get<GroupData>(data).text;
        const auto normalized_text = normalize_search_text(text);
        return normalized_text.contains(query);
    }

    if (std::holds_alternative<ROMData>(data))
    {
        const auto &rom = std::get<ROMData>(data);
        const auto filename = std::filesystem::path(rom.path).filename().string();
        const auto normalized_filename = normalize_search_text(filename);
        return normalized_filename.contains(query);
    }

    if (std::holds_alternative<ActionData>(data))
    {
        const auto &action = std::get<ActionData>(data);
        const auto normalized_text = normalize_search_text(action.text);
        const auto normalized_display_name = normalize_search_text(action.raw_display_name);

        return normalized_display_name.contains(query) || normalized_text.contains(query) ||
               action.search_path.contains(query);
    }

    if (std::holds_alternative<OptionData>(data))
    {
        const auto &option = std::get<OptionData>(data);
        return option.search_path.contains(query) ||
               std::ranges::any_of(option.search_values, [query](const auto &value) { return value.contains(query); });
    }

    need(false, "Unknown listbox item type in matches_query");

    return false;
}

std::optional<std::string> CommandPaletteItem::get_primary_text() const
{
    if (std::holds_alternative<GroupData>(data))
    {
        return std::get<GroupData>(data).text;
    }

    if (std::holds_alternative<ROMData>(data))
    {
        const auto &rom = std::get<ROMData>(data);
        return std::filesystem::path(rom.path).filename().string();
    }

    if (std::holds_alternative<ActionData>(data))
    {
        const auto &action = std::get<ActionData>(data);
        return action.text;
    }

    if (std::holds_alternative<OptionData>(data))
    {
        const auto &item = std::get<OptionData>(data).item;
        return item->get_name();
    }

    return std::nullopt;
}

std::optional<std::string> CommandPaletteItem::get_secondary_text() const
{
    if (std::holds_alternative<ActionData>(data))
    {
        const auto &action = std::get<ActionData>(data);
        return action.hotkey;
    }

    if (std::holds_alternative<OptionData>(data))
    {
        const auto &item = std::get<OptionData>(data).item;
        if (item->type == OptionItem::Type::Bool) return std::nullopt;
        return item->get_value_name();
    }

    return std::nullopt;
}

bool CommandPaletteItem::enabled() const
{
    if (std::holds_alternative<ActionData>(data))
    {
        return std::get<ActionData>(data).enabled;
    }

    if (std::holds_alternative<OptionData>(data))
    {
        return !std::get<OptionData>(data).item->get_readonly_reason().has_value();
    }

    return true;
}
