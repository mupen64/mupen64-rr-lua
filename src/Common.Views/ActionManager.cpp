/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/Hotkey.hpp"
#include <Common.Views/ActionManager.hpp>
#include <Common.Views/App.hpp>

#include <Common/Assert.hpp>
#include <Common/StrUtils.hpp>

#include <Common.Views/Messages.hpp>
#include <Common.Views/Config.hpp>
#include <Common/LRUCache.hpp>
#include <Common/I18n.hpp>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

using ActionParam = ActionManager::ActionParam;
using ActionAddParams = ActionManager::ActionAddParams;
using action_path = ActionManager::action_path;
using action_filter = ActionManager::action_filter;
using action_argument_map = ActionManager::action_argument_map;

static constexpr char action_path_separator_placeholder = '\x1f';
static constexpr std::string_view literal_period_placeholder = "\xee\x80\x80";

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
    LRU::Cache<action_filter, std::vector<std::string>> segment_cache{256, [](const std::vector<std::string> &) {}};
    LRU::Cache<action_filter, std::vector<ActionPtr>> filter_result_cache{256, [](const std::vector<ActionPtr> &) {}};
};

static ActionManagerContext g_mgr{};

static action_filter normalize_action_segment(std::string_view segment);
static action_filter restore_display_periods(action_filter text);
static std::string get_friendly_name_for_legacy_segment(std::string_view legacy_segment, bool has_parameters);
static action_filter normalize_filter_with_flags(const action_filter &filter, bool &has_separator, bool &menu_hidden);

/**
 * \brief Finds all actions using the given filter.
 */
static std::vector<ActionPtr> get_action_ptrs_matching_filter(const action_filter &filter)
{
    if (g_mgr.filter_result_cache.contains(filter))
    {
        return g_mgr.filter_result_cache.get(filter).value();
    }

    const auto normalized_filter = ActionManager::normalize_filter(filter);
    std::vector<ActionPtr> result;

    // Special case: pure wildcard filter, matches everything.
    if (normalized_filter == "*")
    {
        result.reserve(g_mgr.actions.size());
        for (const auto &action : g_mgr.actions)
        {
            result.emplace_back(action);
        }

        g_mgr.filter_result_cache.add(filter, result);
        return result;
    }

    const auto filter_segments = ActionManager::get_segments(normalized_filter);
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
 * \brief Checks whether the given fully-qualified action path is valid.
 */
static bool validate_action_path(const std::string &path)
{
    if (path.empty())
    {

        g_view_logger->error("Action path cannot be empty.");
        return false;
    }

    if (path.find(ActionManager::SEGMENT_SEPARATOR) == std::string::npos)
    {
        g_view_logger->error("Action path must contain at least one '{}'.", ActionManager::SEGMENT_SEPARATOR);
        return false;
    }

    return true;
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
        const auto &name = action->segments.back();
        std::string display_name = restore_display_periods(name);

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
    if (params.path.contains(literal_period_placeholder))
    {
        g_view_logger->error("ActionManager::add: Action paths cannot contain the reserved period placeholder.");
        return false;
    }

    bool has_separator = params.has_separator;
    bool menu_hidden = params.menu_hidden;
    const auto normalized_path = normalize_filter_with_flags(params.path, has_separator, menu_hidden);

    if (!validate_action_path(normalized_path))
    {
        g_view_logger->error("ActionManager::add: Malformed action path '{}'.", normalized_path);
        return false;
    }

    // > If an action with the same path already exists, the operation will fail.
    if (get_single_action_ptr_matching_path(normalized_path) != nullptr)
    {
        g_view_logger->error("ActionManager::add: Action with path '{}' already exists.", normalized_path);
        return false;
    }

    // > If adding the action causes another action to gain a child (e.g. there's an action `a.b`, and we're adding
    // `a.b.c.d`), the operation will fail.
    const auto segments = get_segments(normalized_path);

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
                "ActionManager::add: Adding '{}' would make '{}' gain a direct child, which is not allowed.",
                normalized_path, segment_slice);
            return false;
        }
    }

    const bool uses_legacy_format = params.path.contains('>');
    if (uses_legacy_format)
    {
        const auto legacy_segments = get_segments(params.path);
        std::string legacy_prefix;
        for (size_t i = 0; i < legacy_segments.size(); ++i)
        {
            if (!legacy_prefix.empty()) legacy_prefix += " > ";
            legacy_prefix += legacy_segments[i];

            const auto normalized_prefix = normalize_filter(legacy_prefix);
            const bool is_action_segment = i + 1 == legacy_segments.size();
            I18n::get().add(normalized_prefix,
                get_friendly_name_for_legacy_segment(legacy_segments[i], is_action_segment && !params.params.empty()),
                "en-us");
        }
    }

    Action action{};
    action.add_params = params;
    action.add_params.path = normalized_path;
    action.add_params.has_separator = has_separator;
    action.add_params.menu_hidden = menu_hidden;
    action.segments = segments;

    g_mgr.actions.emplace_back(std::make_shared<Action>(std::move(action)));
    g_mgr.filter_result_cache.clear();

    // Legacy configs can contain one map without the other
    if (!g_config.hotkeys.contains(normalized_path))
    {
        g_config.hotkeys[normalized_path] = Hotkey::make_unassigned();
    }
    if (!g_config.inital_hotkeys.contains(normalized_path))
    {
        g_config.inital_hotkeys[normalized_path] = Hotkey::make_unassigned();
    }

    g_mgr.work_happened = true;
    if (!g_mgr.batched_work)
    {
        notify_action_registry_changed();
    }

    return true;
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

    const auto normalized_path = action->add_params.path;

    need(g_config.hotkeys.contains(normalized_path) && g_config.inital_hotkeys.contains(normalized_path),
        "Action didn't have a hotkey entry.");

    const bool has_assignment = g_config.hotkeys.at(normalized_path).is_assigned();

    if (overwrite_existing)
    {
        if (!has_assignment)
        {
            g_config.inital_hotkeys[normalized_path] = hotkey;
        }

        g_config.hotkeys[normalized_path] = hotkey;
    }
    else
    {
        if (!has_assignment)
        {
            g_config.hotkeys[normalized_path] = hotkey;
            g_config.inital_hotkeys[normalized_path] = hotkey;
        }
    }

    g_mgr.work_happened = true;
    if (!g_mgr.batched_work)
    {
        notify_action_registry_changed();
    }

    return true;
}

std::string ActionManager::get_display_name(const action_filter &filter, bool ignore_override)
{
    const auto actions = get_action_ptrs_matching_filter(filter);

    if (actions.empty() || actions.size() > 1)
    {
        const auto normalized_filter = normalize_filter(filter);
        const auto segments = get_segments(normalized_filter);
        if (segments.empty()) return {};

        const auto friendly_name = I18n::get().get(normalized_filter);
        return friendly_name == normalized_filter ? restore_display_periods(segments.back()) : friendly_name;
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

bool ActionManager::get_has_separator(const action_path &path)
{
    const auto action = get_single_action_ptr_matching_path(path);

    if (!action)
    {
        g_view_logger->error("ActionManager::get_has_separator: '{}' didn't resolve to an action", path);
        return false;
    }

    return action->add_params.has_separator;
}

bool ActionManager::get_menu_hidden(const action_path &path)
{
    const auto action = get_single_action_ptr_matching_path(path);

    if (!action)
    {
        g_view_logger->error("ActionManager::get_menu_hidden: '{}' didn't resolve to an action", path);
        return false;
    }

    return action->add_params.menu_hidden;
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

static action_filter restore_display_periods(action_filter text)
{
    size_t position = 0;
    while ((position = text.find(literal_period_placeholder, position)) != std::string::npos)
    {
        text.replace(position, literal_period_placeholder.size(), ".");
        ++position;
    }
    return text;
}

/**
 * \brief Converts a legacy action segment into a human-readable display name.
 * \param legacy_segment The legacy action segment.
 * \param has_parameters Whether the action accepts parameters.
 * \return The human-readable display name.
 */
static std::string get_friendly_name_for_legacy_segment(
    const std::string_view legacy_segment, const bool has_parameters)
{
    auto display_name = std::string(legacy_segment);
    if (display_name.ends_with(ActionManager::SEPARATOR_SUFFIX))
    {
        display_name = StrUtils::ctrim_string(
            display_name.substr(0, display_name.size() - ActionManager::SEPARATOR_SUFFIX.size()));
    }
    if (display_name.starts_with(ActionManager::MENU_HIDDEN_PREFIX))
    {
        display_name = StrUtils::ctrim_string(display_name.substr(ActionManager::MENU_HIDDEN_PREFIX.size()));
    }
    display_name = restore_display_periods(std::move(display_name));
    if (has_parameters) display_name = "> " + display_name;
    return display_name;
}

static action_filter normalize_action_segment(const std::string_view segment)
{
    action_filter normalized;
    normalized.reserve(segment.size());

    bool pending_separator = false;
    for (size_t i = 0; i < segment.size(); ++i)
    {
        if (segment.substr(i).starts_with(literal_period_placeholder))
        {
            normalized.append(literal_period_placeholder);
            i += literal_period_placeholder.size() - 1;
            continue;
        }

        const auto character = static_cast<unsigned char>(segment[i]);
        if (std::isspace(character) || character == '_')
        {
            pending_separator = !normalized.empty();
            continue;
        }

        if (pending_separator && std::isalnum(character) && normalized.back() != '-')
        {
            normalized += '-';
        }
        pending_separator = false;

        if (std::isupper(character) && i > 0)
        {
            const auto previous_character = static_cast<unsigned char>(segment[i - 1]);
            if (std::islower(previous_character) && normalized.back() != '-')
            {
                normalized += '-';
            }
        }

        normalized += static_cast<char>(std::tolower(character));
    }

    return normalized;
}

std::vector<action_filter> ActionManager::get_segments(const action_filter &filter)
{
    if (g_mgr.segment_cache.contains(filter))
    {
        return g_mgr.segment_cache.get(filter).value();
    }

    if (filter.find(action_path_separator_placeholder) != std::string::npos)
    {
        return {};
    }

    const bool uses_legacy_separator = filter.find('>') != std::string::npos;
    std::string split_input;
    split_input.reserve(filter.size());
    if (uses_legacy_separator)
    {
        for (const char character : filter)
        {
            if (character == '>')
            {
                split_input += action_path_separator_placeholder;
            }
            else if (character == '.')
            {
                split_input.append(literal_period_placeholder);
            }
            else
            {
                split_input += character;
            }
        }
    }
    else
    {
        split_input = filter;
    }

    const std::string separator =
        uses_legacy_separator ? std::string(1, action_path_separator_placeholder) : SEGMENT_SEPARATOR;
    auto parts = StrUtils::split_string(split_input, separator) |
                 std::views::transform([](std::string_view part) { return StrUtils::ctrim_string(part); }) |
                 std::views::filter([](std::string_view part) { return !part.empty(); }) |
                 std::views::transform([](std::string_view part) { return std::string(part); }) |
                 std::ranges::to<std::vector<action_filter>>();

    g_mgr.segment_cache.add(filter, parts);

    return parts;
}

static action_filter normalize_filter_with_flags(const action_filter &filter, bool &has_separator, bool &menu_hidden)
{
    auto parts = ActionManager::get_segments(filter);
    bool has_legacy_hidden_prefix = false;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        auto &part = parts[i];

        if (part.starts_with(ActionManager::MENU_HIDDEN_PREFIX))
        {
            has_legacy_hidden_prefix = i == parts.size() - 1;
            part.erase(0, ActionManager::MENU_HIDDEN_PREFIX.size());
        }

        if (part.ends_with(ActionManager::SEPARATOR_SUFFIX))
        {
            has_separator |= i == parts.size() - 1;
            part.resize(part.size() - ActionManager::SEPARATOR_SUFFIX.size());
        }

        part = normalize_action_segment(part);
    }
    menu_hidden |= has_legacy_hidden_prefix;

    std::erase_if(parts, [](const action_filter &part) { return part.empty(); });
    if (!parts.empty() && parts.front() == "sm64-lua-redux")
    {
        parts.front() = "sm64luaredux";
    }

    if (parts.size() > 2 && parts.front() == "mupen64")
    {
        // Most built-in IDs follow directly from the old labels. These actions have IDs that differ from their labels.
        const auto parent =
            StrUtils::join_string(std::vector(parts.begin(), parts.end() - 1), ActionManager::SEGMENT_SEPARATOR);
        const auto label = restore_display_periods(parts.back());
        static constexpr struct
        {
            std::string_view parent;
            std::string_view label;
            std::string_view id;
        } aliases[] = {
            {"mupen64.file", "load-rom...", "load-rom"},
            {"mupen64.emulation", "multi-frame-advance...", "multi-frame-advance-direct"},
            {"mupen64.emulation", "multi-frame-advance+1", "multi-frame-advance-increment"},
            {"mupen64.emulation", "multi-frame-advance-1", "multi-frame-advance-decrement"},
            {"mupen64.emulation.save-state", "save-as-file...", "save-as-file"},
            {"mupen64.emulation.load-state", "load-from-file...", "load-from-file"},
            {"mupen64.movie", "start-movie-recording...", "start-movie-recording-direct"},
            {"mupen64.movie", "start-movie-playback...", "start-movie-playback-direct"},
            {"mupen64.utilities", "seek...", "seek"},
            {"mupen64.utilities", "start-trace-logger...", "start-trace-logger"},
            {"mupen64.utilities.video-capture", "start-capture...", "start-capture"},
            {"mupen64.utilities.video-capture", "start-capture-from-preset...", "start-capture-from-preset"},
            {"mupen64.lua-script", "load-script...", "load-script-direct"},
        };
        const auto alias = std::ranges::find_if(
            aliases, [&](const auto &entry) { return entry.parent == parent && entry.label == label; });
        if (alias != std::end(aliases))
        {
            parts.back() = alias->id;
            if (has_legacy_hidden_prefix &&
                (label == "load-rom..." || label == "seek..." || label == "start-capture..."))
                parts.back() += "-direct";
        }
    }
    return StrUtils::join_string(parts, ActionManager::SEGMENT_SEPARATOR);
}

ActionManager::action_filter ActionManager::normalize_filter(const action_filter &filter)
{
    bool has_separator = false;
    bool menu_hidden = false;
    return normalize_filter_with_flags(filter, has_separator, menu_hidden);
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
