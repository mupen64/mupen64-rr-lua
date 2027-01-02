/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Views/Config.hpp"
#include "Common.hpp"
#include <action/ActionMenu.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <Common/Assert.hpp>
#include <Common.Views/Messages.hpp>
#include <Common.Views/ActionManager.hpp>
#include <components/ParameterPalette.hpp>

const auto MANAGED_MENU_CTX = "Mupen64_ManagedMenuContext";

struct MenuItem
{
    uint16_t id{};
    size_t position_under_parent{};
    HMENU popup_handle{};
    HMENU parent_menu{};
    bool has_menu{};

    std::string action_path{};
    std::vector<MenuItem> children{};

  private:
    std::string m_path{};
    bool m_has_separator{};

  public:
    explicit MenuItem(const std::string &path, bool has_separator = false);

    /**
     * \brief Performs a depth-first iteration over the menu item tree, applying the given action to each item. The
     * action is also applied to the initial item itself.
     */
    void iterate_children_and_self(const std::function<void(MenuItem &item)> &action);

    [[nodiscard]] const auto &raw_path() const { return m_path; }

    [[nodiscard]] const bool &has_separator() const { return m_has_separator; }
};

struct ActionMenuContext
{
    HWND hwnd{};
    HMENU menu_bar{};
    MenuItem menu{"Root"};
    size_t menu_id_counter{};
    std::optional<ActionManager::action_path> include_filter{};
    std::optional<ActionManager::action_path> exclude_filter{};
    std::optional<ActionManager::action_filter> root{};
    std::set<std::string> enabled_state_invalidated_actions{};
    std::set<std::string> active_state_invalidated_actions{};
    std::set<std::string> display_name_invalidated_actions{};
};

struct ActionMenuGlobalContext
{
    std::vector<ActionMenuContext *> active_contexts{};
    std::vector<std::string> actions{};
};

static ActionMenuGlobalContext g_am_ctx{};

MenuItem::MenuItem(const std::string &path, const bool has_separator)
{
    this->m_path = path;
    this->m_has_separator = has_separator;
}

void MenuItem::iterate_children_and_self(const std::function<void(MenuItem &item)> &action)
{
    action(*this);
    for (auto &child : children)
    {
        child.iterate_children_and_self(action);
    }
}

/**
 * \brief Walks the command tree to find the command item corresponding to the "Name" segment of the fully-qualified
 * action path.
 */
static MenuItem *find_item_by_path(ActionMenuContext &ctx, const std::string &path)
{
    MenuItem *found_item = nullptr;

    ctx.menu.iterate_children_and_self([&](MenuItem &item) {
        if (item.action_path == path)
        {
            found_item = &item;
        }
    });

    return found_item;
}

/**
 * \brief Gets the effective display name for the given menu item, including any accelerator text if applicable.
 */
static std::string get_display_name(const MenuItem &item)
{
    const auto &action_or_menu_path = item.action_path.empty() ? item.raw_path() : item.action_path;
    auto display_name = ActionManager::get_display_name(action_or_menu_path);

    // Add the accelerator text if there is any :P
    if (!item.action_path.empty() && g_config.hotkeys.contains(item.action_path))
    {
        const auto hotkey = g_config.hotkeys.at(item.action_path);
        if (!hotkey.is_empty())
        {
            display_name += std::format("\t{}", hotkey.to_string());
        }
    }

    return display_name;
}

/**
 * \brief Updates the display names of the specified menu items.
 */
static void update_display_names(ActionMenuContext &ctx, const std::set<std::string> &actions)
{
    MENUITEMINFO mii{};
    mii.cbSize = sizeof(MENUITEMINFO);
    mii.fMask = MIIM_STRING;

    for (const auto &action : actions)
    {
        const auto item = find_item_by_path(ctx, action);
        if (!item)
        {
            continue;
        }
        if (!item->has_menu)
        {
            return;
        }

        const auto display_name = get_display_name(*item);
        // This is fine cause its internally copied on SetMenuItemInfo call
        mii.dwTypeData = const_cast<char *>(display_name.c_str());
        mii.cch = display_name.length();

        if (!SetMenuItemInfo(item->parent_menu, item->position_under_parent, TRUE, &mii))
        {
            g_view_logger->error("ActionManager::update_menu_names: Couldn't update name of '{}'.", display_name);
        }
    }
}

/**
 * \brief Updates the enabled states of the specified menu items.
 */
static void update_enabled_states(ActionMenuContext &ctx, const std::set<std::string> &actions)
{
    for (const auto &action : actions)
    {
        const auto item = find_item_by_path(ctx, action);
        if (!item)
        {
            continue;
        }

        const bool enabled = ActionManager::get_enabled(action);
        EnableMenuItem(ctx.menu_bar, item->id, enabled ? MF_ENABLED : (MF_DISABLED | MF_GRAYED));
    }
}

/**
 * \brief Updates the active states of the specified menu items.
 */
static void update_active_states(ActionMenuContext &ctx, const std::set<std::string> &actions)
{
    for (const auto &action : actions)
    {
        const auto item = find_item_by_path(ctx, action);
        if (!item)
        {
            continue;
        }

        const bool active = ActionManager::get_active(action);
        CheckMenuItem(ctx.menu_bar, item->id, active ? MF_CHECKED : MF_UNCHECKED);
    }
}

static bool handle_menu_interaction(ActionMenuContext &ctx, const size_t id)
{
    std::string found_action_path;
    ctx.menu.iterate_children_and_self([&](const MenuItem &item) {
        if (item.id == id)
        {
            found_action_path = item.action_path;
        }
    });

    if (found_action_path.empty())
    {
        return false;
    }

    const auto params = ActionManager::get_params(found_action_path);

    // Has params: hand off to ParameterPalette.
    if (!params.empty())
    {
        ParameterPalette::show(found_action_path);
        return true;
    }

    ActionManager::invoke(found_action_path);

    return true;
}

/**
 * \brief Determines whether an action should be visible in the menu, which it isn't if it or a menu holding it is
 * hidden. The first root_size segments, which form the menu's root, are ignored.
 */
static bool is_visible_in_menu(const std::vector<std::string> &segments, const size_t root_size)
{
    std::string path;
    for (size_t i = 0; i < segments.size(); ++i)
    {
        if (i > 0) path += ActionManager::SEGMENT_SEPARATOR;
        path += segments[i];
        if (i >= root_size && ActionManager::get_presentation_parameters(path).menu_hidden) return false;
    }
    return true;
}

/**
 * \brief Builds the initial menu tree based on the registered actions' paths.
 */
static void build_initial_menu_tree(ActionMenuContext &ctx)
{
    ctx.menu = MenuItem("Root");

    std::set<ActionManager::action_path> included_actions;
    if (ctx.include_filter)
    {
        const auto actions = ActionManager::get_actions_matching_filter(*ctx.include_filter);
        included_actions.insert(actions.begin(), actions.end());
    }

    std::set<ActionManager::action_path> excluded_actions;
    if (ctx.exclude_filter)
    {
        const auto actions = ActionManager::get_actions_matching_filter(*ctx.exclude_filter);
        excluded_actions.insert(actions.begin(), actions.end());
    }

    auto root_parts = ctx.root ? ActionManager::get_segments(*ctx.root) : std::vector<std::string>{};
    if (!root_parts.empty() && root_parts.back() == "*")
    {
        root_parts.pop_back();
    }

    for (const auto &path : g_am_ctx.actions)
    {
        if ((ctx.include_filter && !included_actions.contains(path)) || excluded_actions.contains(path))
        {
            continue;
        }

        std::vector<std::string> parts = ActionManager::get_segments(path);
        if (!is_visible_in_menu(parts, root_parts.size()))
        {
            continue;
        }
        if (!root_parts.empty())
        {
            if (parts.size() <= root_parts.size() ||
                !std::ranges::equal(root_parts, parts | std::views::take(root_parts.size())))
            {
                continue;
            }
            parts.erase(parts.begin(), std::next(parts.begin(), static_cast<std::ptrdiff_t>(root_parts.size())));
        }

        std::string path_up_to_here;
        path_up_to_here.reserve((root_parts.size() + parts.size()) * 20);
        for (const auto &part : root_parts)
        {
            path_up_to_here += part;
            path_up_to_here += ActionManager::SEGMENT_SEPARATOR;
        }

        MenuItem *current = &ctx.menu;

        for (size_t i = 0; i < parts.size(); ++i)
        {
            path_up_to_here += parts[i];

            const auto it = std::ranges::find_if(
                current->children, [&](const MenuItem &item) { return item.raw_path() == path_up_to_here; });

            if (it != current->children.end())
            {
                current = &*it;
            }
            else
            {
                current->children.emplace_back(
                    path_up_to_here, ActionManager::get_presentation_parameters(path_up_to_here).has_separator);
                current = &current->children.back();
            }

            if (i == parts.size() - 1)
            {
                current->action_path = path;
            }

            path_up_to_here += ActionManager::SEGMENT_SEPARATOR;
        }
    }
}

/**
 * \brief Adds menu items to the specified parent menu based on the command tree structure.
 */
static void add_menu_items(ActionMenuContext &ctx, MenuItem &item, const HMENU parent_menu)
{
    ctx.menu_id_counter++;
    need(ctx.menu_id_counter <= IDM_RESERVED_END,
        std::format("Menu ID counter overflow: {} (max {})", ctx.menu_id_counter, IDM_RESERVED_END).c_str());

    item.id = (uint16_t)ctx.menu_id_counter;
    item.parent_menu = parent_menu;
    item.position_under_parent = GetMenuItemCount(parent_menu);
    item.has_menu = true;

    const bool has_action = !item.action_path.empty();

    const auto display_name = get_display_name(item);
    const auto enabled = has_action ? ActionManager::get_enabled(item.action_path) : true;
    const auto active = has_action ? ActionManager::get_active(item.action_path) : true;

    auto initialize_menu_item_state = [&] {
        if (!enabled)
        {
            EnableMenuItem(parent_menu, item.id, MF_DISABLED | MF_GRAYED);
        }

        if (active)
        {
            CheckMenuItem(parent_menu, item.id, MF_CHECKED);
        }
    };

    if (item.children.empty())
    {
        AppendMenu(parent_menu, MF_STRING, item.id, display_name.c_str());
        initialize_menu_item_state();

        if (item.has_separator())
        {
            AppendMenu(parent_menu, MF_SEPARATOR, 0, nullptr);
        }

        return;
    }

    item.popup_handle = CreatePopupMenu();
    AppendMenu(parent_menu, MF_STRING | MF_POPUP, (UINT_PTR)item.popup_handle, display_name.c_str());
    initialize_menu_item_state();

    if (item.has_separator())
    {
        AppendMenu(parent_menu, MF_SEPARATOR, 0, nullptr);
    }

    for (auto &child : item.children)
    {
        add_menu_items(ctx, child, item.popup_handle);
    }
}

/**
 * \brief Deletes the current menu of the context's window and sets it to a new menu.
 */
static void reset_menu(ActionMenuContext &ctx)
{
    const HMENU prev_menu = GetMenu(ctx.hwnd);

    ctx.menu_bar = CreateMenu();
    SetMenu(ctx.hwnd, ctx.menu_bar);

    if (IsMenu(prev_menu)) DestroyMenu(prev_menu);
}

static void build_menu(ActionMenuContext &ctx)
{
    SetWindowRedraw(ctx.hwnd, false);

    reset_menu(ctx);

    build_initial_menu_tree(ctx);

    if (!ctx.menu.children.empty())
    {
        ctx.menu_id_counter = 0;
        if (ctx.root)
        {
            for (auto &item : ctx.menu.children)
            {
                add_menu_items(ctx, item, ctx.menu_bar);
            }
        }
        else
        {
            for (auto &item : ctx.menu.children.at(0).children)
            {
                add_menu_items(ctx, item, ctx.menu_bar);
            }
            for (size_t i = 1; i < ctx.menu.children.size(); ++i)
            {
                add_menu_items(ctx, ctx.menu.children[i], ctx.menu_bar);
            }
        }
    }

    SetWindowRedraw(ctx.hwnd, true);
    DrawMenuBar(ctx.hwnd);
}

static LRESULT CALLBACK action_menu_wnd_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR sId, DWORD_PTR dwRefData)
{
    auto ctx = static_cast<ActionMenuContext *>(GetProp(hwnd, MANAGED_MENU_CTX));

    switch (msg)
    {
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, action_menu_wnd_subclass_proc, sId);
        RemoveProp(hwnd, MANAGED_MENU_CTX);
        std::erase_if(g_am_ctx.active_contexts, [=](const auto &other_ctx) { return ctx == other_ctx; });
        delete ctx;
        ctx = nullptr;
        break;
    case WM_INITMENU: {
        update_enabled_states(*ctx, ctx->enabled_state_invalidated_actions);
        update_active_states(*ctx, ctx->active_state_invalidated_actions);
        update_display_names(*ctx, ctx->display_name_invalidated_actions);
        DrawMenuBar(ctx->hwnd);

        ctx->enabled_state_invalidated_actions.clear();
        ctx->active_state_invalidated_actions.clear();
        ctx->display_name_invalidated_actions.clear();
        break;
    }
    case WM_COMMAND:
        if (handle_menu_interaction(*ctx, LOWORD(wParam)))
        {
            return 0;
        }
        break;
    default:
        break;
    }

    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void ActionMenu::init()
{
    Messenger::subscribe<Messenger::Message::ActionRegistryChanged>([] {
        g_am_ctx.actions = ActionManager::get_actions_matching_filter("*");
        for (const auto &ctx : g_am_ctx.active_contexts)
        {
            build_menu(*ctx);
        }
    });

    // OPTIMIZATION: Instead of updating **all** menu item states on WM_INITMENU,
    // we subscribe to the change notifications and store a set of "invalidated" menu items and only update the changed
    // items in WM_INITMENU.
    Messenger::subscribe<Messenger::Message::ActionDisplayNameChanged>([](const std::vector<std::string> &actions) {
        for (const auto &action : actions)
        {
            for (const auto &ctx : g_am_ctx.active_contexts)
            {
                ctx->display_name_invalidated_actions.insert(action);
            }
        }
    });

    Messenger::subscribe<Messenger::Message::ActionEnabledChanged>([](const std::vector<std::string> &actions) {
        for (const auto &action : actions)
        {
            for (const auto &ctx : g_am_ctx.active_contexts)
            {
                ctx->enabled_state_invalidated_actions.insert(action);
            }
        }
    });

    Messenger::subscribe<Messenger::Message::ActionActiveChanged>([](const std::vector<std::string> &actions) {
        for (const auto &action : actions)
        {
            for (const auto &ctx : g_am_ctx.active_contexts)
            {
                ctx->active_state_invalidated_actions.insert(action);
            }
        }
    });
}

bool ActionMenu::add_managed_menu(const HWND hwnd, std::optional<ActionManager::action_path> include_filter,
    std::optional<ActionManager::action_path> exclude_filter, std::optional<ActionManager::action_filter> root)
{
    auto context = new ActionMenuContext();
    context->hwnd = hwnd;
    context->include_filter = std::move(include_filter);
    context->exclude_filter = std::move(exclude_filter);
    context->root = std::move(root);
    g_am_ctx.active_contexts.push_back(context);

    SetProp(hwnd, MANAGED_MENU_CTX, context);

    SetWindowSubclass(hwnd, action_menu_wnd_subclass_proc, 0, reinterpret_cast<DWORD_PTR>(context));

    g_am_ctx.actions = ActionManager::get_actions_matching_filter("*");
    build_menu(*context);

    return true;
}
