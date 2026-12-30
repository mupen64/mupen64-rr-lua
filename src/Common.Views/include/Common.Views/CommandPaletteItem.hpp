/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct Hotkey;
struct OptionItem;

/**
 * An action, setting, ROM, or group heading in the command palette.
 */
struct CommandPaletteItem
{
    struct GroupData
    {
        std::string text;
    };

    struct ActionData
    {
        std::string text;
        std::string path{};
        std::string search_path;
        std::string raw_display_name{};
        std::string hotkey{};

        bool enabled{};
        bool active{};
        bool activatable{};
    };

    struct OptionData
    {
        // The option must outlive the palette item.
        OptionItem *item{};
        std::string search_path;
        std::vector<std::string> search_values;
    };

    struct ROMData
    {
        std::string path;
    };

    std::variant<GroupData, ActionData, OptionData, ROMData> data{};

    static CommandPaletteItem make_group(const std::string &group_name);
    static CommandPaletteItem make_action(const std::string &action, const Hotkey &hotkey);
    static CommandPaletteItem make_option(OptionItem &item, const std::string &group_name);
    static CommandPaletteItem make_rom(const std::string &path);

    [[nodiscard]] static std::string normalize_search_text(std::string text);

    /**
     * \return Whether the item is selectable.
     */
    [[nodiscard]] bool selectable() const;

    /**
     * \return Whether the item is enabled.
     */
    [[nodiscard]] bool enabled() const;

    /**
     * \return Whether the item matches the specified normalized search query.
     */
    [[nodiscard]] bool matches_query(const std::string_view query) const;

    /**
     * \return The primary text to display for this item, if any.
     */
    [[nodiscard]] std::optional<std::string> get_primary_text() const;

    /**
     * \return The secondary text to display for this item, if any.
     */
    [[nodiscard]] std::optional<std::string> get_secondary_text() const;

  private:
    CommandPaletteItem() = default;
};
