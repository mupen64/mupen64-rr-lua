/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/ActionManager.hpp"
#include "Common.Views/Config.hpp"
#include "Common.Views/OptionItem.hpp"
#include "Common.Win32/ResizeAnchor.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Common/Assert.hpp"
#include "Common/MiscHelpers.hpp"
#include "Common/StrUtils.hpp"
#include "Main.hpp"
#include "RomBrowser.hpp"
#include "WinDarkMode.h"
#include <algorithm>
#include <cctype>
#include <components/CommandPalette.hpp>
#include <components/ConfigDialog.hpp>
#include <action/AppActions.hpp>
#include <components/ParameterPalette.hpp>
#include <Common.Views/Messages.hpp>
#include <HotkeyUtils.hpp>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include "CommandPalette.hpp"

struct ListboxItem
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
        OptionItem *item{};
        std::string search_path;
        std::vector<std::string> search_values;
    };

    struct ROMData
    {
        RomBrowser::SimpleROMInfo rom{};
    };

    std::variant<GroupData, ActionData, OptionData, ROMData> data{};

    static ListboxItem make_group(const std::string &group_name);
    static ListboxItem make_action(const std::string &action, const std::string &group);
    static ListboxItem make_option(OptionItem *item, const OptionGroup &group);
    static ListboxItem make_option_group(const OptionGroup &options_group);
    static ListboxItem make_rom(const RomBrowser::SimpleROMInfo &rom);

    /**
     * \return Whether the item is selectable.
     */
    [[nodiscard]] bool selectable() const;

    /**
     * \return Whether the item is enabled.
     */
    [[nodiscard]] bool enabled() const;

    /**
     * \return Whether the item matches the specified search query.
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
    ListboxItem() = default;
};

struct CommandPaletteContext
{
    HWND hwnd{};
    HWND text_hwnd{};
    HWND listbox_hwnd{};
    HWND edit_hwnd{};

    HTHEME button_theme{};

    bool closing{};
    bool dont_close_on_focus_loss{};

    // All items, built once when the command palette is shown.
    std::vector<ListboxItem> all_items{};
    // Currently displayed items, filtered by search query.
    std::vector<ListboxItem> items{};

    std::string search_query{};
    std::vector<std::string> actions{};
    std::vector<OptionGroup> option_groups{};
};

static CommandPaletteContext g_ctx{};

/**
 * \brief Normalizes a string for comparison.
 */
static std::string normalize(std::string str)
{
    if (str.contains(ActionManager::SEGMENT_SEPARATOR))
    {
        str = StrUtils::join_string(ActionManager::get_segments(str), " ");
    }
    std::ranges::transform(str, str.begin(), toupper);
    str = StrUtils::ctrim_string(str);
    return str;
}

ListboxItem ListboxItem::make_group(const std::string &group_name)
{
    ListboxItem item{};
    item.data = GroupData{group_name};
    return item;
}

ListboxItem ListboxItem::make_action(const std::string &action, const std::string &group)
{
    const auto hotkey = g_config.hotkeys.at(action);
    const auto hotkey_str = hotkey.is_empty() ? "" : hotkey.to_string();

    ListboxItem item{};
    item.data = ActionData{.text = ActionManager::get_display_name(action),
        .path = action,
        .search_path = normalize(action),
        .raw_display_name = ActionManager::get_display_name(action, true),
        .hotkey = hotkey_str,
        .enabled = ActionManager::get_enabled(action),
        .active = ActionManager::get_active(action),
        .activatable = ActionManager::get_activatability(action)};
    return item;
}

ListboxItem ListboxItem::make_option(OptionItem *options_item, const OptionGroup &group)
{
    OptionData option{.item = options_item, .search_path = normalize(group.name + " " + options_item->get_name())};
    if (options_item->type == OptionItem::Type::Enum)
    {
        for (const auto &value : options_item->possible_values)
        {
            option.search_values.emplace_back(normalize(value.first));
        }
    }

    ListboxItem item{};
    item.data = std::move(option);
    return item;
}

ListboxItem ListboxItem::make_option_group(const OptionGroup &options_group)
{
    ListboxItem item{};
    item.data = GroupData{.text = options_group.name};
    return item;
}

ListboxItem ListboxItem::make_rom(const RomBrowser::SimpleROMInfo &rom)
{
    ListboxItem item{};
    item.data = ROMData{.rom = rom};
    return item;
}

bool ListboxItem::selectable() const
{
    if (!this->enabled()) return false;

    if (std::holds_alternative<GroupData>(data))
    {
        return false;
    }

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

bool ListboxItem::matches_query(const std::string_view query) const
{
    if (query.empty())
    {
        return true;
    }

    if (std::holds_alternative<GroupData>(data))
    {
        const auto &text = std::get<GroupData>(data).text;
        const auto normalized_text = normalize(text);
        return normalized_text.contains(query);
    }

    if (std::holds_alternative<ROMData>(data))
    {
        const auto &rom = std::get<ROMData>(data).rom;
        const auto filename = std::filesystem::path(rom.path).filename().string();
        const auto normalized_filename = normalize(filename);
        return normalized_filename.contains(query);
    }

    if (std::holds_alternative<ActionData>(data))
    {
        const auto &action = std::get<ActionData>(data);
        const auto normalized_text = normalize(action.text);
        const auto normalized_display_name = normalize(action.raw_display_name);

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

std::optional<std::string> ListboxItem::get_primary_text() const
{
    if (std::holds_alternative<GroupData>(data))
    {
        return std::get<GroupData>(data).text;
    }

    if (std::holds_alternative<ROMData>(data))
    {
        const auto &rom = std::get<ROMData>(data).rom;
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

std::optional<std::string> ListboxItem::get_secondary_text() const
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

bool ListboxItem::enabled() const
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

/**
 * \brief Tries to invoke the item at the specified index. Closes the command palette if successful.
 */
static bool try_invoke(int32_t i)
{
    if (i == LB_ERR || i >= ListBox_GetCount(g_ctx.listbox_hwnd))
    {
        return false;
    }

    const auto item = reinterpret_cast<ListboxItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, i));

    if (std::holds_alternative<ListboxItem::ActionData>(item->data))
    {
        const auto &action = std::get<ListboxItem::ActionData>(item->data);
        const auto params = ActionManager::get_params(action.path);

        // If the action has parameters, we enter the parameter supplying flow.
        if (!params.empty())
        {
            SendMessage(g_ctx.hwnd, WM_CLOSE, 0, 0);
            ParameterPalette::show(action.path);
            return true;
        }

        SendMessage(g_ctx.hwnd, WM_CLOSE, 0, 0);
        ActionManager::invoke(action.path);
        return true;
    }

    if (std::holds_alternative<ListboxItem::OptionData>(item->data))
    {
        const auto &option = std::get<ListboxItem::OptionData>(item->data);

        // HACK: We want to keep the command palette open (in case the user cancels and wants to keep looking through
        // the command palette) while editing the option, but we also want to prevent it from closing
        EnableWindow(g_ctx.hwnd, false);
        g_ctx.dont_close_on_focus_loss = true;
        const auto confirmed = option.item->edit(g_ctx.hwnd);
        g_ctx.dont_close_on_focus_loss = false;
        EnableWindow(g_ctx.hwnd, true);

        if (confirmed)
        {
            AppConfig::apply_and_save();
            Messenger::broadcast<Messenger::Message::ConfigLoaded>();
            SendMessage(g_ctx.hwnd, WM_CLOSE, 0, 0);
            return true;
        }
        return false;
    }

    if (std::holds_alternative<ListboxItem::ROMData>(item->data))
    {
        const auto &rom = std::get<ListboxItem::ROMData>(item->data);
        SendMessage(g_ctx.hwnd, WM_CLOSE, 0, 0);
        AppActions::load_rom_from_path(rom.rom.path);
        return true;
    }

    return true;
}

/**
 * \brief Tries to change the hotkey of the item at the specified index. Closes the command palette if successful.
 */
static bool try_change_hotkey(int32_t i)
{
    if (i == LB_ERR || i >= ListBox_GetCount(g_ctx.listbox_hwnd))
    {
        return false;
    }

    const auto item = reinterpret_cast<ListboxItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, i));

    if (!item->selectable())
    {
        return false;
    }

    if (std::holds_alternative<ListboxItem::ActionData>(item->data))
    {
        const auto &action = std::get<ListboxItem::ActionData>(item->data);

        const auto previous_hotkey = g_config.hotkeys.at(action.path);
        auto hotkey = previous_hotkey;
        if (HotkeyUtils::show_prompt(g_main_ctx.hwnd, std::format("Choose a hotkey for {}", action.text), hotkey))
        {
            HotkeyUtils::try_associate_hotkey(g_main_ctx.hwnd, action.path, hotkey);
            if (g_config.hotkeys.at(action.path) != previous_hotkey) AppConfig::save();
        }
        return true;
    }

    return false;
}

/**
 * \brief Finds the index of the first selectable item in the item collection.
 */
static int32_t find_index_of_first_selectable_item()
{
    int32_t i = 0;
    for (const auto &item : g_ctx.items)
    {
        if (item.selectable())
        {
            return i;
        }
        i++;
    }
    return LB_ERR;
}

/**
 * \brief Adds actions to the listbox item collection.
 */
static void add_actions(const std::string_view query)
{
    // 1. Collect groups
    std::vector<std::string> unique_group_names;

    for (const auto &path : g_ctx.actions)
    {
        std::vector<std::string> segments = ActionManager::get_segments(path);

        if (segments.size() <= 1)
        {
            continue;
        }

        segments.pop_back();

        std::string group_name;
        for (size_t i = 0; i < segments.size(); ++i)
        {
            if (i > 0)
            {
                group_name += ActionManager::SEGMENT_SEPARATOR;
            }
            group_name += segments[i];
        }

        if (std::ranges::find(unique_group_names, group_name) == unique_group_names.end())
        {
            unique_group_names.emplace_back(group_name);
        }
    }

    // 2. For each group, add matching actions
    for (const auto &group : unique_group_names)
    {
        auto actions = ActionManager::get_actions_matching_filter(std::format("{} > *", group));

        auto segments = ActionManager::get_segments(group);
        for (auto &segment : segments)
        {
            segment = ActionManager::get_display_name(segment, true);
        }
        const auto name = StrUtils::join_string(segments, std::format(" {} ", ActionManager::SEGMENT_SEPARATOR));

        std::erase_if(actions, [&](const auto &action) {
            const auto action_segments = ActionManager::get_segments(action);
            const auto group_segments = ActionManager::get_segments(group);

            return action_segments.at(action_segments.size() - 2) != group_segments.back();
        });

        if (actions.empty())
        {
            continue;
        }

        g_ctx.all_items.emplace_back(ListboxItem::make_group(name));

        for (const auto &action : actions)
        {
            g_ctx.all_items.emplace_back(ListboxItem::make_action(action, group));
        }
    }
}

/**
 * \brief Adds configuration options to the listbox item collection.
 */
static void add_options()
{
    g_ctx.option_groups = ConfigDialog::get_option_groups();

    for (auto &group : g_ctx.option_groups)
    {
        std::erase_if(group.items, [&](OptionItem &item) { return item.type == OptionItem::Type::Hotkey; });

        if (group.items.empty())
        {
            continue;
        }

        g_ctx.all_items.emplace_back(ListboxItem::make_option_group(group));

        for (auto &item : group.items)
        {
            g_ctx.all_items.emplace_back(ListboxItem::make_option(&item, group));
        }
    }
}

/**
 * \brief Adds known ROMs to the listbox item collection.
 */
static void add_roms()
{
    g_ctx.all_items.emplace_back(ListboxItem::make_group("ROMs"));

    for (const auto &rom : RomBrowser::get_discovered_roms())
    {
        g_ctx.all_items.emplace_back(ListboxItem::make_rom(rom));
    }
}

/**
 * \brief Collects all listbox items.
 */
static void collect_items()
{
    g_ctx.all_items = {};
    const auto normalized_query = normalize(g_ctx.search_query);

    add_actions(normalized_query);
    add_options();
    add_roms();
}

/**
 * \brief Refreshes the listbox contents based on the current search query.
 */
static void refresh_listbox()
{
    g_ctx.items = {};

    const auto normalized_query = normalize(g_ctx.search_query);
    for (size_t i = 0; i < g_ctx.all_items.size(); i++)
    {
        const auto &item = g_ctx.all_items[i];

        if (!std::holds_alternative<ListboxItem::GroupData>(item.data)) continue;

        std::vector<ListboxItem> matching_children;
        for (size_t j = i + 1; j < g_ctx.all_items.size(); j++)
        {
            const auto &child_item = g_ctx.all_items[j];
            if (std::holds_alternative<ListboxItem::GroupData>(child_item.data)) break;
            if (child_item.matches_query(normalized_query)) matching_children.emplace_back(child_item);
        }

        if (!matching_children.empty())
        {
            g_ctx.items.emplace_back(item);
            for (const auto &child_item : matching_children)
            {
                g_ctx.items.emplace_back(child_item);
            }
        }
    }

    SetWindowRedraw(g_ctx.listbox_hwnd, FALSE);
    ListBox_ResetContent(g_ctx.listbox_hwnd);
    SendMessage(g_ctx.listbox_hwnd, LB_INITSTORAGE, g_ctx.items.size(), 0);

    for (const auto &item : g_ctx.items)
    {
        ListBox_AddItemData(g_ctx.listbox_hwnd, reinterpret_cast<LPARAM>(&item));
    }

    ListBox_SetCurSel(g_ctx.listbox_hwnd, find_index_of_first_selectable_item());

    SetWindowRedraw(g_ctx.listbox_hwnd, TRUE);
}

/**
 * \brief Moves the selection in the listbox by the specified amount.
 */
static void adjust_listbox_selection(const int32_t by)
{
    const int32_t count = ListBox_GetCount(g_ctx.listbox_hwnd);
    const auto initial_index = ListBox_GetCurSel(g_ctx.listbox_hwnd);

    int32_t new_index = initial_index;

    size_t attempts = 0;
    while (true)
    {
        new_index = MiscHelpers::wrapping_clamp(new_index + by, 0, count - 1);
        attempts++;

        if (new_index == LB_ERR || new_index >= count || attempts > count)
        {
            new_index = initial_index;
            break;
        }

        const auto item = reinterpret_cast<ListboxItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, new_index));

        if (item->selectable())
        {
            break;
        }
    }

    ListBox_SetCurSel(g_ctx.listbox_hwnd, new_index);
    listbox_ensure_visible(g_ctx.listbox_hwnd, new_index);
}
static LRESULT CALLBACK keyboard_interaction_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR ref_data)
{
    switch (msg)
    {
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, keyboard_interaction_subclass_proc, id);
        break;
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (wparam == VK_ESCAPE)
        {
            SendMessage(g_ctx.hwnd, WM_CLOSE, 0, 0);
            return FALSE;
        }
        if (wparam == VK_UP)
        {
            adjust_listbox_selection(-1);
            return FALSE;
        }
        if (wparam == VK_DOWN)
        {
            adjust_listbox_selection(1);
            return FALSE;
        }
        if (wparam == VK_RETURN)
        {
            try_invoke(ListBox_GetCurSel(g_ctx.listbox_hwnd));
            return FALSE;
        }
        if (wparam == VK_F2)
        {
            const auto selected_index = ListBox_GetCurSel(g_ctx.listbox_hwnd);

            // HACK: We want to keep the command palette open while changing the hotkey, but we also want to prevent it
            // from closing.
            EnableWindow(g_ctx.hwnd, false);
            g_ctx.dont_close_on_focus_loss = true;
            const auto success = try_change_hotkey(selected_index);
            EnableWindow(g_ctx.hwnd, true);
            g_ctx.dont_close_on_focus_loss = false;

            if (!success) return FALSE;

            SetFocus(g_ctx.edit_hwnd);
            collect_items();
            refresh_listbox();

            ListBox_SetCurSel(g_ctx.listbox_hwnd, selected_index + 1);

            return FALSE;
        }
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

static INT_PTR CALLBACK command_palette_proc(const HWND hwnd, const UINT msg, const WPARAM wparam, LPARAM lparam)
{
    switch (msg)
    {
    case WM_INITDIALOG: {
        g_ctx.hwnd = hwnd;
        g_ctx.button_theme = OpenThemeData(hwnd, L"BUTTON");
        g_ctx.text_hwnd = GetDlgItem(hwnd, IDC_COMMAND_PALETTE_TEXT);
        g_ctx.edit_hwnd = GetDlgItem(hwnd, IDC_COMMAND_PALETTE_EDIT);
        g_ctx.listbox_hwnd = GetDlgItem(hwnd, IDC_COMMAND_PALETTE_LIST);
        g_ctx.actions = ActionManager::get_actions_matching_filter("*");

        // 1. Remove the titlebar and prevent resizing.
        const LONG style = GetWindowLong(hwnd, GWL_STYLE);
        SetWindowLong(hwnd, GWL_STYLE, style & ~WS_CAPTION);
        attach_no_resize_subproc(hwnd);

        // 2. Add resize anchors
        ResizeAnchor::add_anchors(hwnd, {
                                            {g_ctx.text_hwnd, ResizeAnchor::horizontal_anchor},
                                            {g_ctx.edit_hwnd, ResizeAnchor::horizontal_anchor},
                                            {g_ctx.listbox_hwnd, ResizeAnchor::full_anchor},
                                        });

        // 3. Set a reasonable position and size for the dialog (centered horizontally, vertically top-justified)
        const RECT rc = CommandPalette::get_recommended_bounds();
        SetWindowPos(
            hwnd, nullptr, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_NOZORDER | SWP_FRAMECHANGED);

        // 4. Build the listbox
        collect_items();
        refresh_listbox();

        // 5. Subclass the controls for key event handling
        SetWindowSubclass(g_ctx.edit_hwnd, keyboard_interaction_subclass_proc, 0, 0);
        SetWindowSubclass(g_ctx.listbox_hwnd, keyboard_interaction_subclass_proc, 0, 0);

        // 6. Set the focus to the edit control
        SetFocus(g_ctx.edit_hwnd);

        SendMessage(g_ctx.edit_hwnd, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search actions, options, or ROMs");
        WinDarkMode::attach(hwnd);

        break;
    }
    case WM_DESTROY:
        CloseThemeData(g_ctx.button_theme);
        break;
    case WM_CLOSE:
        g_ctx.closing = true;
        DestroyWindow(g_ctx.hwnd);
        break;
    case WM_COMMAND:
        switch (LOWORD(wparam))
        {
        case IDC_COMMAND_PALETTE_EDIT:
            switch (HIWORD(wparam))
            {
            case EN_CHANGE: {
                const auto query = get_window_text(g_ctx.edit_hwnd).value();
                if (g_ctx.search_query != query)
                {
                    g_ctx.search_query = query;
                    refresh_listbox();
                }
                break;
            }
            default:
                break;
            }
            break;
        case IDC_COMMAND_PALETTE_LIST:
            switch (HIWORD(wparam))
            {
            case LBN_SELCHANGE:
                SetWindowRedraw(g_ctx.listbox_hwnd, FALSE);
                adjust_listbox_selection(-1);
                adjust_listbox_selection(1);
                SetWindowRedraw(g_ctx.listbox_hwnd, TRUE);
                InvalidateRect(g_ctx.listbox_hwnd, nullptr, TRUE);
                break;
            default:
                break;
            }
            break;
        default:
            break;
        }
        break;
    case WM_ACTIVATE:
        if (wparam == WA_INACTIVE && !g_ctx.closing && !g_ctx.dont_close_on_focus_loss)
        {
            PostMessage(hwnd, WM_CLOSE, 0, 0);
        }
        break;
    case WM_MEASUREITEM: {
        const auto pmis = (PMEASUREITEMSTRUCT)lparam;
        const auto scale = (double)GetDpiForWindow(hwnd) / 96.0;
        pmis->itemHeight = (UINT)(14.0 * scale);
        return TRUE;
    }
    case WM_CTLCOLORLISTBOX:
        return (INT_PTR)WinDarkMode::theme_data().listbox_bg_brush;
    case WM_DRAWITEM: {
        const auto pdis = reinterpret_cast<PDRAWITEMSTRUCT>(lparam);

        if (std::cmp_equal(pdis->itemID, -1))
        {
            break;
        }

        switch (pdis->itemAction)
        {
        case ODA_SELECT:
        case ODA_DRAWENTIRE: {
            const auto item = reinterpret_cast<ListboxItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, pdis->itemID));

            const auto enabled = item->enabled();

            COLORREF text_color;
            HBRUSH bg_brush;

            if (pdis->itemState & ODS_SELECTED && item->selectable())
            {
                text_color = GetSysColor(COLOR_HIGHLIGHTTEXT);
                bg_brush = GetSysColorBrush(COLOR_HIGHLIGHT);
            }
            else
            {
                text_color = WinDarkMode::theme_data().text_1_color;
                bg_brush = WinDarkMode::theme_data().listbox_bg_brush;
            }

            if (!enabled)
            {
                text_color = GetSysColor(COLOR_GRAYTEXT);
            }

            // 1. Draw the background
            FillRect(pdis->hDC, &pdis->rcItem, bg_brush);

            // 2. Draw the checkbox if applicable
            std::optional<bool> checked;
            if (const auto *action = std::get_if<ListboxItem::ActionData>(&item->data); action && action->activatable)
            {
                checked = action->active;
            }
            else if (const auto *option = std::get_if<ListboxItem::OptionData>(&item->data);
                option && option->item->type == OptionItem::Type::Bool)
            {
                checked = std::get<bool>(option->item->current_value.get());
            }
            int checkbox_width = 0;
            if (checked.has_value())
            {
                int32_t state_id;
                if (enabled)
                {
                    state_id = *checked ? CBS_CHECKEDNORMAL : CBS_UNCHECKEDNORMAL;
                }
                else
                {
                    state_id = *checked ? CBS_CHECKEDDISABLED : CBS_UNCHECKEDDISABLED;
                }

                SIZE checkbox_size{};
                GetThemePartSize(g_ctx.button_theme, nullptr, BP_CHECKBOX, state_id, nullptr, TS_TRUE, &checkbox_size);
                checkbox_width = checkbox_size.cx;

                RECT rc = pdis->rcItem;
                rc.left += 12;
                rc.right = rc.left + checkbox_width;
                rc.bottom = rc.top + checkbox_width;
                DrawThemeBackground(g_ctx.button_theme, pdis->hDC, BP_CHECKBOX, state_id, &rc, nullptr);
            }

            // 3. Draw the primary text if applicable
            SetBkMode(pdis->hDC, TRANSPARENT);
            SetTextColor(pdis->hDC, text_color);

            RECT base_rc = pdis->rcItem;
            base_rc.left += 12;
            if (checkbox_width > 0)
            {
                base_rc.left += checkbox_width + 4;
            }
            if (std::holds_alternative<ListboxItem::GroupData>(item->data))
            {
                base_rc.left = 4;
            }

            const auto primary_text = item->get_primary_text();
            if (primary_text.has_value())
            {
                DrawText(pdis->hDC, primary_text->c_str(), (int)primary_text->size(), &base_rc,
                    DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            }

            // 4. Draw the secondary text if applicable
            const auto secondary_text = item->get_secondary_text();
            if (secondary_text.has_value())
            {
                const auto text = limit_string(*secondary_text, 30);

                SIZE sz;
                GetTextExtentPoint32(pdis->hDC, text.c_str(), (int)text.size(), &sz);
                const int x = base_rc.right - sz.cx;

                DrawText(pdis->hDC, text.c_str(), (int)text.size(), &base_rc,
                    DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            }

            if (std::holds_alternative<ListboxItem::GroupData>(item->data))
            {
                const auto group = std::get<ListboxItem::GroupData>(item->data);
                HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DSHADOW));
                HGDIOBJ prev_obj = SelectObject(pdis->hDC, pen);

                SIZE sz;
                GetTextExtentPoint32(pdis->hDC, group.text.c_str(), (int)group.text.size(), &sz);

                MoveToEx(pdis->hDC, base_rc.left + sz.cx + 4,
                    pdis->rcItem.top + (pdis->rcItem.bottom - pdis->rcItem.top) / 2, nullptr);
                LineTo(pdis->hDC, pdis->rcItem.right, pdis->rcItem.top + (pdis->rcItem.bottom - pdis->rcItem.top) / 2);

                SelectObject(pdis->hDC, prev_obj);
            }
            // 6. Draw the focus rect
            if (pdis->itemState & ODS_FOCUS)
            {
                DrawFocusRect(pdis->hDC, &pdis->rcItem);
            }

            break;
        }
        default:
            break;
        }
        return TRUE;
    }
    default:
        return FALSE;
    }
    return TRUE;
}

void CommandPalette::show()
{
    g_ctx = {};
    const HWND hwnd =
        CreateDialog(g_main_ctx.hinst, MAKEINTRESOURCE(IDD_COMMAND_PALETTE), g_main_ctx.hwnd, command_palette_proc);
    ShowWindow(hwnd, SW_SHOW);
}

HWND CommandPalette::hwnd()
{
    return g_ctx.hwnd;
}

RECT CommandPalette::get_recommended_bounds(const std::optional<int32_t> preferred_height)
{
    RECT parent_rc{};
    GetClientRect(g_main_ctx.hwnd, &parent_rc);

    constexpr auto margin = 10;
    const auto width = std::max(400L, parent_rc.right / 3 - margin);
    const auto height = preferred_height.value_or(std::max(300L, (long)(parent_rc.bottom * 0.75) - margin));

    RECT rc;
    rc.left = parent_rc.right / 2 - width / 2;
    rc.top = margin;
    rc.right = rc.left + width;
    rc.bottom = rc.top + height;

    MapWindowRect(g_main_ctx.hwnd, HWND_DESKTOP, &rc);
    return rc;
}
