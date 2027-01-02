/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/ActionManager.hpp"
#include "Common.Views/CommandPaletteItem.hpp"
#include "Common.Views/Config.hpp"
#include "Common.Views/OptionItem.hpp"
#include "Common.Win32/ResizeAnchor.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Common/MiscHelpers.hpp"
#include "Common/StrUtils.hpp"
#include "Main.hpp"
#include "RomBrowser.hpp"
#include "WinDarkMode.h"
#include <algorithm>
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
#include <variant>
#include <vector>
#include "CommandPalette.hpp"

struct CommandPaletteContext
{
    HWND hwnd{};
    HWND text_hwnd{};
    HWND listbox_hwnd{};
    HWND edit_hwnd{};

    HTHEME button_theme{};

    bool closing{};
    bool dont_close_on_focus_loss{};
    // Whether options have been edited but not applied yet. They're applied once the palette closes.
    bool config_dirty{};

    // All items, built once when the command palette is shown.
    std::vector<CommandPaletteItem> all_items{};
    // Currently displayed items, filtered by search query.
    std::vector<CommandPaletteItem> items{};

    std::string search_query{};
    std::vector<std::string> actions{};
    std::vector<OptionGroup> option_groups{};
};

static CommandPaletteContext g_ctx{};

// Posted to the palette to make it pick up item state changes.
constexpr UINT WM_REBUILD_ITEMS = WM_APP;

/**
 * \brief Tries to invoke the item at the specified index.
 * \param i The item's index.
 * \param keep_open Whether the command palette should stay open afterwards. It might still close, for example if the
 * invoked item opens a dialog and steals focus.
 * \return Whether the item was invoked.
 */
static bool try_invoke(int32_t i, const bool keep_open)
{
    if (i == LB_ERR || i >= ListBox_GetCount(g_ctx.listbox_hwnd))
    {
        return false;
    }

    const auto item = reinterpret_cast<CommandPaletteItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, i));

    if (!item->selectable())
    {
        return false;
    }

    // Closes the palette beforehand, or refreshes it afterwards if it's still around.
    const auto run = [keep_open](const auto &invoke) {
        if (!keep_open) SendMessage(g_ctx.hwnd, WM_CLOSE, 0, 0);
        invoke();
        // Posted, as action states are updated through the dispatcher.
        if (keep_open) PostMessage(g_ctx.hwnd, WM_REBUILD_ITEMS, 0, 0);
    };

    if (std::holds_alternative<CommandPaletteItem::ActionData>(item->data))
    {
        // Copied, as the item doesn't survive the palette closing or being rebuilt.
        const auto path = std::get<CommandPaletteItem::ActionData>(item->data).path;

        // If the action has parameters, we enter the parameter supplying flow.
        if (!ActionManager::get_params(path).empty())
        {
            SendMessage(g_ctx.hwnd, WM_CLOSE, 0, 0);
            ParameterPalette::show(path);
            return true;
        }

        run([&] { ActionManager::invoke(path); });
        return true;
    }

    if (std::holds_alternative<CommandPaletteItem::OptionData>(item->data))
    {
        const auto &option = std::get<CommandPaletteItem::OptionData>(item->data);

        // HACK: We want to keep the command palette open (in case the user cancels and wants to keep looking through
        // the command palette) while editing the option, but we also want to prevent it from closing
        EnableWindow(g_ctx.hwnd, false);
        g_ctx.dont_close_on_focus_loss = true;
        const auto confirmed = option.item->edit(g_ctx.hwnd);
        g_ctx.dont_close_on_focus_loss = false;
        EnableWindow(g_ctx.hwnd, true);

        if (!confirmed)
        {
            return false;
        }

        g_ctx.config_dirty = true;

        if (!keep_open)
        {
            SendMessage(g_ctx.hwnd, WM_CLOSE, 0, 0);
            return true;
        }

        // The edit dialog might have left another window active.
        SetActiveWindow(g_ctx.hwnd);
        SetFocus(g_ctx.edit_hwnd);
        PostMessage(g_ctx.hwnd, WM_REBUILD_ITEMS, 0, 0);
        return true;
    }

    if (std::holds_alternative<CommandPaletteItem::ROMData>(item->data))
    {
        const auto path = std::get<CommandPaletteItem::ROMData>(item->data).path;
        run([&] { AppActions::load_rom_from_path(path); });
        return true;
    }

    return false;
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

    const auto item = reinterpret_cast<CommandPaletteItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, i));

    if (!item->selectable())
    {
        return false;
    }

    if (std::holds_alternative<CommandPaletteItem::ActionData>(item->data))
    {
        const auto &action = std::get<CommandPaletteItem::ActionData>(item->data);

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
static void add_actions()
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
        auto actions = ActionManager::get_actions_matching_filter(std::format("{}.*", group));

        auto segments = ActionManager::get_segments(group);
        std::string prefix;
        for (auto &segment : segments)
        {
            if (!prefix.empty()) prefix += ActionManager::SEGMENT_SEPARATOR;
            prefix += segment;
            segment = ActionManager::get_display_name(prefix, true);
        }
        const auto name = StrUtils::join_string(segments, " > ");

        std::erase_if(actions, [&](const auto &action) {
            const auto action_segments = ActionManager::get_segments(action);
            const auto group_segments = ActionManager::get_segments(group);

            return action_segments.at(action_segments.size() - 2) != group_segments.back();
        });

        if (actions.empty())
        {
            continue;
        }

        g_ctx.all_items.emplace_back(CommandPaletteItem::make_group(name));

        for (const auto &action : actions)
        {
            g_ctx.all_items.emplace_back(CommandPaletteItem::make_action(action, g_config.hotkeys.at(action)));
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

        g_ctx.all_items.emplace_back(CommandPaletteItem::make_group(group.name));

        for (auto &item : group.items)
        {
            g_ctx.all_items.emplace_back(CommandPaletteItem::make_option(item, group.name));
        }
    }
}

/**
 * \brief Adds known ROMs to the listbox item collection.
 */
static void add_roms()
{
    g_ctx.all_items.emplace_back(CommandPaletteItem::make_group("ROMs"));

    for (const auto &rom : RomBrowser::get_discovered_roms())
    {
        g_ctx.all_items.emplace_back(CommandPaletteItem::make_rom(rom.path));
    }
}

/**
 * \brief Collects all listbox items.
 */
static void collect_items()
{
    g_ctx.all_items = {};
    add_actions();
    add_options();
    add_roms();
}

/**
 * \brief Refreshes the listbox contents based on the current search query.
 */
static void refresh_listbox()
{
    g_ctx.items = {};

    const auto normalized_query = CommandPaletteItem::normalize_search_text(g_ctx.search_query);
    for (size_t i = 0; i < g_ctx.all_items.size(); i++)
    {
        const auto &item = g_ctx.all_items[i];

        if (!std::holds_alternative<CommandPaletteItem::GroupData>(item.data)) continue;

        std::vector<CommandPaletteItem> matching_children;
        for (size_t j = i + 1; j < g_ctx.all_items.size(); j++)
        {
            const auto &child_item = g_ctx.all_items[j];
            if (std::holds_alternative<CommandPaletteItem::GroupData>(child_item.data)) break;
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

        const auto item = reinterpret_cast<CommandPaletteItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, new_index));

        if (item->selectable())
        {
            break;
        }
    }

    ListBox_SetCurSel(g_ctx.listbox_hwnd, new_index);
    listbox_ensure_visible(g_ctx.listbox_hwnd, new_index);
}

/**
 * \brief Recollects all items to pick up state changes, keeping the current selection and scroll position.
 */
static void rebuild_listbox_keeping_position()
{
    const auto selected_index = ListBox_GetCurSel(g_ctx.listbox_hwnd);
    const auto top_index = ListBox_GetTopIndex(g_ctx.listbox_hwnd);

    collect_items();
    refresh_listbox();

    ListBox_SetTopIndex(g_ctx.listbox_hwnd, top_index);

    const auto index = std::min(selected_index, ListBox_GetCount(g_ctx.listbox_hwnd) - 1);
    if (index == LB_ERR) return;

    ListBox_SetCurSel(g_ctx.listbox_hwnd, index);

    // The selected item might have become disabled.
    const auto item = reinterpret_cast<CommandPaletteItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, index));
    if (!item->selectable()) adjust_listbox_selection(1);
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
            const bool keep_open = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            try_invoke(ListBox_GetCurSel(g_ctx.listbox_hwnd), keep_open);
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
        if (std::exchange(g_ctx.config_dirty, false))
        {
            AppConfig::apply_and_save();
            Messenger::broadcast<Messenger::Message::ConfigLoaded>();
        }
        break;
    case WM_REBUILD_ITEMS:
        rebuild_listbox_keeping_position();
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
            const auto item =
                reinterpret_cast<CommandPaletteItem *>(ListBox_GetItemData(g_ctx.listbox_hwnd, pdis->itemID));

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
            if (const auto *action = std::get_if<CommandPaletteItem::ActionData>(&item->data);
                action && action->activatable)
            {
                checked = action->active;
            }
            else if (const auto *option = std::get_if<CommandPaletteItem::OptionData>(&item->data);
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
            if (std::holds_alternative<CommandPaletteItem::GroupData>(item->data))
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

            if (std::holds_alternative<CommandPaletteItem::GroupData>(item->data))
            {
                const auto group = std::get<CommandPaletteItem::GroupData>(item->data);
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
    // Invoking the command palette action from the palette while keeping it open would otherwise open a second one.
    if (IsWindow(g_ctx.hwnd)) return;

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
