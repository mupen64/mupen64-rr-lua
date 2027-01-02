/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/Hotkey.hpp"
#include <Common.Views/ActionManager.hpp>
#include <Common.Views/App.hpp>

#include <Common/Assert.hpp>

#include <Common.Views/Messages.hpp>
#include <Common.Views/Config.hpp>
#include <Common/LRUCache.hpp>
#include <Common/I18n.hpp>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using ActionParam = ActionManager::ActionParam;
using ActionAddParams = ActionManager::ActionAddParams;
using action_path = ActionManager::action_path;
using action_filter = ActionManager::action_filter;
using action_argument_map = ActionManager::action_argument_map;

struct Action
{
    ActionAddParams add_params{};

    std::string raw_name{};
    std::vector<std::string> segments{};

    std::optional<std::string> display_name{};
    std::optional<bool> enabled{};
    std::optional<bool> active{};

    bool pressed{};
    bool registered{true};
};

using ActionPtr = std::shared_ptr<Action>;

struct ActionManagerContext
{
    std::vector<ActionPtr> actions{};
    bool batched_work{};
    bool work_happened{};
    bool lock_hotkeys{};
    std::vector<Hotkey> locked_hotkeys{};
    std::map<action_path, ActionManager::PresentationParams> parent_presentations{};
    LRU::Cache<action_filter, std::vector<std::string>> segment_cache{256, [](const std::vector<std::string> &) {}};
    LRU::Cache<action_filter, std::vector<ActionPtr>> filter_result_cache{256, [](const std::vector<ActionPtr> &) {}};
};

static ActionManagerContext g_mgr{};

/**
 * \brief Finds all actions using the given filter.
 */
static std::vector<ActionPtr> get_action_ptrs_matching_filter(const action_filter &filter)
{
    if (g_mgr.filter_result_cache.contains(filter))
    {
        return g_mgr.filter_result_cache.get(filter).value();
    }

    std::vector<ActionPtr> result;

    // Special case: pure wildcard filter, matches everything.
    if (filter == "*")
    {
        result.reserve(g_mgr.actions.size());
        for (const auto &action : g_mgr.actions)
        {
            result.emplace_back(action);
        }

        g_mgr.filter_result_cache.add(filter, result);
        return result;
    }

    const auto filter_segments = ActionManager::get_segments(filter);
    if (filter_segments.empty())
    {
        g_mgr.filter_result_cache.add(filter, result);
        return result;
    }

    const bool has_wildcard = filter_segments.back() == "*";
    const size_t filter_segments_to_compare = has_wildcard ? filter_segments.size() - 1 : filter_segments.size();

    for (auto &action : g_mgr.actions)
    {
        if (has_wildcard)
        {
            // The path must have more segments than the filter if the filter ends with a wildcard, otherwise we aren't
            // deep enough.
            if (action->segments.size() <= filter_segments_to_compare)
            {
                continue;
            }
        }
        else
        {
            if (action->segments.size() != filter_segments_to_compare)
            {
                continue;
            }
        }

        bool is_match = true;
        for (size_t i = 0; i < filter_segments_to_compare; ++i)
        {
            if (action->segments[i] != filter_segments[i])
            {
                is_match = false;
                break;
            }
        }

        if (is_match)
        {
            result.emplace_back(action);
        }
    }

    g_mgr.filter_result_cache.add(filter, result);
    return result;
}

/**
 * \brief Tries to resolve a fully-qualified action path to a single action pointer.
 */
static ActionPtr get_single_action_ptr_matching_path(const action_path &path)
{
    if (path.contains("*"))
    {
        g_view_logger->error("ActionManager::get_single_action_ptr_matching_filter: Expected path without wildcard.");
        return nullptr;
    }

    const auto actions = get_action_ptrs_matching_filter(path);

    if (actions.empty())
    {
        return nullptr;
    }

    if (actions.size() > 1)
    {
        return nullptr;
    }

    return actions.front();
}

/**
 * \brief Creates of action paths from one of action pointers.
 */
static std::vector<std::string> map_action_ptrs_to_paths(const std::vector<ActionPtr> &actions)
{
    std::vector<std::string> paths;
    paths.reserve(actions.size());

    for (const auto &action : actions)
    {
        if (action->registered) paths.emplace_back(action->add_params.path);
    }

    return paths;
}

/**
 * \brief Updates the display names of the specified actions and returns the actions mapped to action paths.
 */
static std::vector<std::string> update_display_names(const std::vector<ActionPtr> &actions)
{
    for (const auto &action : actions)
    {
        if (!action->registered) continue;
        const auto &menu = action->add_params.menu_segments;
        const auto &name = menu.empty() ? action->segments.back() : menu.back().label;
        std::string display_name = name;

        const bool has_parameters = !action->add_params.params.empty();
        if (has_parameters) display_name = "> " + display_name;

        action->raw_name = display_name;

        bool has_override = false;
        if (action->add_params.get_display_name)
        {
            const auto override_display_name = action->add_params.get_display_name();
            if (!override_display_name.empty())
            {
                display_name = override_display_name;
                has_override = true;
            }
        }

        if (!has_override)
        {
            const auto translated_display_name = I18n::get().get(action->add_params.path);
            if (translated_display_name != action->add_params.path)
            {
                display_name = translated_display_name;
            }
        }

        action->display_name = std::make_optional(display_name);
    }
    return map_action_ptrs_to_paths(actions);
}

/**
 * \brief Updates the enabled states of the specified actions and returns the actions mapped to action paths.
 */
static std::vector<std::string> update_enabled_states(const std::vector<ActionPtr> &actions)
{
    for (const auto &action : actions)
    {
        if (!action->registered) continue;
        action->enabled = std::make_optional(action->add_params.get_enabled ? action->add_params.get_enabled() : true);
    }
    return map_action_ptrs_to_paths(actions);
}

/**
 * \brief Notifies about the active state of actions changing.
 */
static std::vector<std::string> update_active_states(const std::vector<ActionPtr> &actions)
{
    for (const auto &action : actions)
    {
        if (!action->registered) continue;
        action->active = std::make_optional(action->add_params.get_active ? action->add_params.get_active() : false);
    }
    return map_action_ptrs_to_paths(actions);
}

/**
 * \brief Notifies about the action registry changing.
 */
static void notify_action_registry_changed()
{
    Messenger::broadcast<Messenger::Message::ActionRegistryChanged>();
}

bool ActionManager::add(const ActionAddParams &params)
{
    const auto &path = params.path;
    const auto segments = get_segments(path);
    if (segments.size() < 2 || segments.back() == "*")
    {
        g_view_logger->error("ActionManager::add: Malformed action path '{}'.", path);
        return false;
    }

    // > If an action with the same path already exists, the operation will fail.
    if (get_single_action_ptr_matching_path(path) != nullptr)
    {
        g_view_logger->error("ActionManager::add: Action with path '{}' already exists.", path);
        return false;
    }

    // > If adding the action causes another action to gain a child (e.g. there's an action `a.b`, and we're adding
    // `a.b.c.d`), the operation will fail.
    // 1. Look for an action at each segment
    for (size_t i = 0; i < segments.size(); ++i)
    {
        // a. Build the path for each segment
        std::string segment_slice;
        for (size_t j = 0; j <= i; ++j)
        {
            if (j > 0)
            {
                segment_slice += SEGMENT_SEPARATOR;
            }
            segment_slice += segments[j];
        }

        // b. Check if this potential parent exists
        if (get_single_action_ptr_matching_path(segment_slice) != nullptr)
        {
            g_view_logger->error(
                "ActionManager::add: Adding '{}' would make '{}' gain a direct child, which is not allowed.", path,
                segment_slice);
            return false;
        }
    }

    Action action{};
    action.add_params = params;
    action.segments = segments;

    g_mgr.actions.emplace_back(std::make_shared<Action>(std::move(action)));
    g_mgr.filter_result_cache.clear();

    // Legacy configs can contain one map without the other
    if (!g_config.hotkeys.contains(path))
    {
        g_config.hotkeys[path] = Hotkey::make_unassigned();
    }
    if (!g_config.inital_hotkeys.contains(path))
    {
        g_config.inital_hotkeys[path] = Hotkey::make_unassigned();
    }

    g_mgr.work_happened = true;
    if (!g_mgr.batched_work)
    {
        notify_action_registry_changed();
    }

    return true;
}

/**
 * \brief Forgets the presentation parameters of the actions that lost their last child.
 */
static void forget_removed_parents(const std::vector<action_path> &removed_paths)
{
    std::erase_if(g_mgr.parent_presentations, [&](const auto &entry) {
        const auto prefix = entry.first + ActionManager::SEGMENT_SEPARATOR;
        const auto is_below = [&](const action_path &path) { return path.starts_with(prefix); };
        return std::ranges::any_of(removed_paths, is_below) &&
               get_action_ptrs_matching_filter(entry.first + ".*").empty();
    });
}

std::vector<action_path> ActionManager::remove(const action_filter &filter)
{
    const auto actions = get_action_ptrs_matching_filter(filter);

    std::vector<action_path> removed_paths;
    removed_paths.reserve(actions.size());

    for (const auto &action_to_be_removed : actions)
    {
        removed_paths.emplace_back(action_to_be_removed->add_params.path);
    }

    for (const auto &action : actions)
    {
        action->registered = false;
    }
    std::erase_if(g_mgr.actions, [](const ActionPtr &action) { return !action->registered; });
    g_mgr.filter_result_cache.clear();
    forget_removed_parents(removed_paths);

    for (const auto &action : actions)
    {
        if (action->add_params.on_removed)
        {
            action->add_params.on_removed();
        }
    }

    g_mgr.work_happened = true;
    if (!g_mgr.batched_work)
    {
        Messenger::broadcast<Messenger::Message::ActionRegistryChanged>();
    }

    return removed_paths;
}

bool ActionManager::associate_hotkey(const action_path &path, const Hotkey &hotkey, bool overwrite_existing)
{
    const auto action = get_single_action_ptr_matching_path(path);

    if (!action)
    {
        g_view_logger->error("ActionManager::associate_hotkey: '{}' didn't resolve to an action", path);
        return false;
    }

    need(g_config.hotkeys.contains(path) && g_config.inital_hotkeys.contains(path),
        "Action didn't have a hotkey entry.");

    const bool has_assignment = g_config.hotkeys.at(path).is_assigned();

    if (overwrite_existing)
    {
        if (!has_assignment)
        {
            g_config.inital_hotkeys[path] = hotkey;
        }

        g_config.hotkeys[path] = hotkey;
    }
    else
    {
        if (!has_assignment)
        {
            g_config.hotkeys[path] = hotkey;
            g_config.inital_hotkeys[path] = hotkey;
        }
    }

    g_mgr.work_happened = true;
    if (!g_mgr.batched_work)
    {
        notify_action_registry_changed();
    }

    return true;
}

static const ActionManager::MenuSegment *get_category(const action_path &path)
{
    const auto depth = ActionManager::get_segments(path).size();
    if (!depth || path.contains('*')) return nullptr;

    for (const auto &child : get_action_ptrs_matching_filter(path + ".*"))
    {
        const auto &menu = child->add_params.menu_segments;
        if (menu.size() > depth) return &menu[depth - 1];
    }
    return nullptr;
}

std::string ActionManager::get_display_name(const action_filter &filter, bool ignore_override)
{
    const auto actions = get_action_ptrs_matching_filter(filter);

    if (actions.empty() || actions.size() > 1)
    {
        const auto segments = get_segments(filter);
        if (segments.empty()) return {};

        if (const auto *category = get_category(filter)) return category->label;
        const auto friendly_name = I18n::get().get(filter);
        return friendly_name == filter ? segments.back() : friendly_name;
    }

    const auto action = actions.front();

    if (ignore_override)
    {
        if (action->raw_name.empty()) update_display_names({action});
        return action->raw_name;
    }

    if (!action->display_name.has_value())
    {
        update_display_names({action});
    }

    return action->display_name.value();
}

bool ActionManager::get_enabled(const action_path &path)
{
    const auto action = get_single_action_ptr_matching_path(path);

    if (!action)
    {
        g_view_logger->error("ActionManager::get_action_enabled: '{}' didn't resolve to an action", path);
        return false;
    }

    if (!action->enabled.has_value())
    {
        update_enabled_states({action});
    }

    return action->enabled.value();
}

bool ActionManager::get_active(const action_path &path)
{
    const auto action = get_single_action_ptr_matching_path(path);

    if (!action)
    {
        g_view_logger->error("ActionManager::get_action_active: '{}' didn't resolve to an action", path);
        return false;
    }

    if (!action->active.has_value())
    {
        update_active_states({action});
    }

    return action->active.value();
}

void ActionManager::set_presentation_parameters(const action_path &path, const PresentationParams &params)
{
    if (const auto action = get_single_action_ptr_matching_path(path))
    {
        action->add_params.presentation = params;
    }
    else
    {
        g_mgr.parent_presentations[path] = params;
    }

    g_mgr.work_happened = true;
    if (!g_mgr.batched_work)
    {
        notify_action_registry_changed();
    }
}

ActionManager::PresentationParams ActionManager::get_presentation_parameters(const action_path &path)
{
    if (const auto action = get_single_action_ptr_matching_path(path)) return action->add_params.presentation;

    if (const auto it = g_mgr.parent_presentations.find(path); it != g_mgr.parent_presentations.end())
        return it->second;

    // Legacy paths describe actions with children in the paths of those children.
    const auto *category = get_category(path);
    return {.has_separator = category && category->has_separator};
}

bool ActionManager::get_activatability(const action_path &path)
{
    const auto action = get_single_action_ptr_matching_path(path);

    if (!action)
    {
        g_view_logger->error("ActionManager::get_action_activatability: '{}' didn't resolve to an action", path);
        return false;
    }

    return action->add_params.get_active != nullptr;
}

std::vector<ActionParam> ActionManager::get_params(const action_path &path)
{
    const auto action = get_single_action_ptr_matching_path(path);

    if (!action)
    {
        g_view_logger->error("ActionManager::get_params: '{}' didn't resolve to an action", path);
        return {};
    }

    return action->add_params.params;
}

void ActionManager::begin_batch_work()
{
    g_mgr.batched_work = true;
    g_mgr.work_happened = false;
}

void ActionManager::end_batch_work()
{
    g_mgr.batched_work = false;
    if (!g_mgr.work_happened) return;
    notify_action_registry_changed();
}

void ActionManager::notify_display_name_changed(const action_filter &filter)
{
    const auto updated_actions = update_display_names(get_action_ptrs_matching_filter(filter));
    Messenger::broadcast<Messenger::Message::ActionDisplayNameChanged>(updated_actions);
}

void ActionManager::notify_enabled_changed(const action_filter &filter)
{
    const auto updated_actions = update_enabled_states(get_action_ptrs_matching_filter(filter));
    Messenger::broadcast<Messenger::Message::ActionEnabledChanged>(updated_actions);
}

void ActionManager::notify_active_changed(const action_filter &filter)
{
    const auto updated_actions = update_active_states(get_action_ptrs_matching_filter(filter));
    Messenger::broadcast<Messenger::Message::ActionActiveChanged>(updated_actions);
}

std::vector<action_path> ActionManager::get_actions_matching_filter(const action_filter &filter)
{
    const auto actions = get_action_ptrs_matching_filter(filter);

    std::vector<action_path> result;
    result.reserve(actions.size());

    for (const auto &action : actions)
    {
        result.emplace_back(action->add_params.path);
    }

    return result;
}

std::vector<action_filter> ActionManager::get_segments(const action_filter &filter)
{
    if (g_mgr.segment_cache.contains(filter))
    {
        return g_mgr.segment_cache.get(filter).value();
    }

    std::vector<action_filter> parts;
    auto remaining = std::string_view(filter);
    while (true)
    {
        const auto separator = remaining.find(SEGMENT_SEPARATOR);
        const auto segment = remaining.substr(0, separator);
        const bool last = separator == std::string_view::npos;
        if (!(last && segment == "*") &&
            (segment.empty() || segment.front() == '-' || segment.back() == '-' || segment.contains("--") ||
                segment.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string_view::npos))
        {
            parts.clear();
            break;
        }

        parts.emplace_back(segment);
        if (last) break;
        remaining.remove_prefix(separator + SEGMENT_SEPARATOR.size());
    }

    g_mgr.segment_cache.add(filter, parts);
    return parts;
}

/**
 * \brief Validates the given parameters against the action's parameter definitions.
 * \param action The action.
 * \param params The parameters to validate.
 * \return Whether the parameters are valid.
 */
static bool validate_params(const Action &action, const action_argument_map &params)
{
    // Fast path: no parameters needed, we ignore any supplied parameters.
    if (action.add_params.params.empty())
    {
        return true;
    }

    const auto expected_param_count = action.add_params.params.size();

    // Mismatch in parameter count means immediate failure.
    if (params.size() != expected_param_count)
    {
        // g_view_logger->error("ActionManager::validate_params: Action '{}' expected {} parameters, but got {}.",
        // action.add_params.path, expected_param_count, params.size());
        return false;
    }

    for (size_t i = 0; i < expected_param_count; ++i)
    {

        const auto &param = action.add_params.params[i];

        if (!params.contains(param.key))
        {
            g_view_logger->error("ActionManager::validate_params: Action '{}' missing parameter '{}'.",
                action.add_params.path, param.key);
            return false;
        }

        const auto &supplied_param = params.at(param.key);

        // Run validation, fail if that fails.
        const auto validation_result = param.validator(supplied_param);
        if (!action.registered) return false;
        if (validation_result.has_value())
        {
            g_view_logger->error("ActionManager::validate_params: Action '{}' parameter '{}' failed validation: {}",
                action.add_params.path, param.key, validation_result.value());
            return false;
        }
    }

    return true;
}

void ActionManager::invoke(
    const action_path &path, const bool up, const bool release_on_repress, const action_argument_map &params)
{
    const auto action = get_single_action_ptr_matching_path(path);

    if (!action)
    {
        g_view_logger->error("ActionManager::invoke: '{}' didn't resolve to an action", path);
        return;
    }

    if (!validate_params(*action, params))
    {
        return;
    }

    if (action->add_params.get_enabled && !action->add_params.get_enabled())
    {
        return;
    }

    if (!action->registered) return;

    if (up)
    {
        action->pressed = false;

        if (action->add_params.on_release)
        {
            const auto on_release = action->add_params.on_release;
            on_release();
        }
    }
    else
    {
        if (release_on_repress && action->add_params.on_release && action->pressed)
        {
            action->pressed = false;
            action->add_params.on_release();
            return;
        }

        if (action->add_params.on_press)
        {
            const auto on_press = action->add_params.on_press;
            on_press(params);
        }

        if (action->registered) action->pressed = true;
    }
}

void ActionManager::lock_hotkeys(const bool lock, const std::vector<Hotkey> &only)
{
    g_mgr.lock_hotkeys = lock;
    g_mgr.locked_hotkeys = lock ? only : std::vector<Hotkey>{};
}

std::optional<std::vector<Hotkey>> ActionManager::get_locked_hotkeys()
{
    if (!g_mgr.lock_hotkeys) return std::nullopt;
    return g_mgr.locked_hotkeys;
}

bool ActionManager::is_hotkey_locked(const Hotkey &hotkey)
{
    if (!g_mgr.lock_hotkeys) return false;
    if (g_mgr.locked_hotkeys.empty()) return true;
    return std::ranges::any_of(
        g_mgr.locked_hotkeys, [&](const Hotkey &locked) { return locked.conflicts_with(hotkey); });
}
