/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common.Views/Hotkey.hpp>
#include <unordered_map>
#include <string>
#include <functional>
#include <optional>

/**
 * \brief A module responsible for managing actions.
 */
namespace ActionManager
{
/**
 * \brief The character used to separate segments in action paths and filters.
 */
const std::string SEGMENT_SEPARATOR = ".";

/**
 * \brief An action filter that can be used to match actions in the action registry.
 * Filters use dot-separated, lowercase kebab-case segments, e.g. `category.name`.
 * The `*` wildcard can be used to match any child from that segment onwards.
 * The wildcard must always be the last segment in the filter: wildcard-based wide lookups like `a.*.c` aren't
 * supported.
 *
 * Example queries:
 * `*` - matches all actions.
 * `mupen64.file.*` - matches `mupen64.file.load-rom`, `mupen64.file.recent-roms.load-recent-item-5`,
 * etc... `mupen64.file` - matches nothing, because `file` has no action associated with it.
 */
using action_filter = std::string;

/**
 * \brief A fully-qualified action path in the format `"category.name"`, using lowercase kebab-case segments.
 * An action path is a subset of the action filter that contains no wildcards and is used to uniquely identify an
 * action.
 */
using action_path = std::string;

/**
 * \brief Represents a collection of action arguments' keys to their values.
 */
using action_argument_map = std::unordered_map<std::string, std::string>;

/**
 * \brief Represents an action parameter.
 */
struct ActionParam
{
    /**
     * \brief The key of the parameter.
     */
    std::string key{};

    /**
     * \brief The display name of the parameter.
     */
    std::string name{};

    /**
     * \brief A validator function that takes in a parameter value and optionally returns an error message if the
     * validation failed.
     */
    std::function<std::optional<std::string>(std::string_view)> validator = [](const auto &) { return std::nullopt; };

    /**
     * \brief A function that returns the initial value of the parameter. Can be null.
     */
    std::function<std::string()> get_initial_value{};

    /**
     * \brief A function that returns hints for the parameter based on the current input. Can be null.
     */
    std::function<std::vector<std::string>(std::string_view)> get_hints{};
};

struct MenuSegment
{
    std::string label;
    bool has_separator{};
};

/**
 * \brief Represents how an action is presented.
 */
struct PresentationParams
{
    /**
     * \brief Whether a separator should be displayed after the action.
     */
    bool has_separator{};

    /**
     * \brief Whether the action should be hidden. Hidden actions can still be invoked.
     */
    bool menu_hidden{};
};

/**
 * \brief Represents action creation parameters.
 */
struct ActionAddParams
{
    /**
     * \brief The action's path.
     */
    action_path path{};

    /**
     * \brief The action parameters.
     */
    std::vector<ActionParam> params{};

    /**
     * \brief The callback to be invoked when the action is pressed. If this action has parameters, they will be
     * supplied as an argument map. Can be null.
     */
    std::function<void(const action_argument_map &params)> on_press;

    /**
     * \brief The callback to be invoked when the action is released. Can be null.
     */
    std::function<void()> on_release;

    /**
     * \brief The callback to be invoked prior to the action being removed from the registry. Can be null.
     */
    std::function<void()> on_removed;

    /**
     * \brief The function used to determine the function's display name. If null, the display name will be derived from
     * the path.
     */
    std::function<std::string()> get_display_name;

    /**
     * \brief The function used to determine whether the action is enabled. If null, the action will be considered
     * enabled.
     */
    std::function<bool()> get_enabled;

    /**
     * \brief The function used to determine whether the action is "active". The active state usually means a checked or
     * toggled UI state. If null, the action will be considered inactive.
     */
    std::function<bool()> get_active;

    /**
     * \brief How the action is presented.
     */
    PresentationParams presentation{};

    // Optional presentation for each segment of the ID, including parent menus.
    std::vector<MenuSegment> menu_segments{};
};

/**
 * \brief Adds an action to the action registry.
 * If an action with the same path already exists, the operation will fail.
 * If adding the action causes another action to gain a child (e.g. there's an action `a.b`, and we're adding
 * `a.b.c.d`), the operation will fail. To add the action, delete the original action (`a.b`) first. \param params The
 * action parameters. \return Whether the operation succeeded.
 * \threadsafety This function is not thread-safe.
 */
bool add(const ActionAddParams &params);

/**
 * \brief Removes actions matching the specified filter.
 * \param filter A filter.
 * \return A collection containing the paths of the actions that were removed.
 * \threadsafety This function is not thread-safe.
 */
std::vector<action_path> remove(const action_filter &filter);

/**
 * \brief Associates a hotkey with an action by its path, while replacing any existing hotkey association for that
 * action. \param path A path. \param hotkey The hotkey to associate with the action. \param overwrite_existing Whether
 * the any existing hotkey association will be overwritten. If false, the hotkey will only be associated if the action
 * has no hotkey associated with it already. \return Whether the operation succeeded.
 * \threadsafety This function is not thread-safe.
 */
bool associate_hotkey(const action_path &path, const Hotkey &hotkey, bool overwrite_existing = true);

/**
 * \brief Begins a batch operation. Batches all updates caused by `add`, `remove`, and `associate_hotkey` into one at
 * the succeeding call to `end_batch_work`.
 * \threadsafety This function is not thread-safe.
 */
void begin_batch_work();

/**
 * \brief Ends a batch operation.
 * \threadsafety This function is not thread-safe.
 */
void end_batch_work();

/**
 * \brief Notifies about the display name of actions matching a filter changing.
 * \param filter A filter.
 * \threadsafety This function is not thread-safe.
 */
void notify_display_name_changed(const action_filter &filter);

/**
 * \brief Notifies about the enabled state of actions matching a filter changing.
 * \param filter A filter.
 * \threadsafety This function is not thread-safe.
 */
void notify_enabled_changed(const action_filter &filter);

/**
 * \brief Notifies about the active state of actions matching a filter changing.
 * \param filter A filter.
 * \threadsafety This function is not thread-safe.
 */
void notify_active_changed(const action_filter &filter);

/**
 * \brief Gets the display name for a given filter.
 * \param filter A filter.
 * \param ignore_override Whether to ignore the display name override.
 * \return The action's display name or an empty string if the display name couldn't be resolved.
 * \threadsafety This function is not thread-safe.
 */
std::string get_display_name(const action_filter &filter, bool ignore_override = false);

/**
 * \brief Gets whether an action is enabled.
 * \param path A path.
 * \return The action's enabled state.
 * \threadsafety This function is not thread-safe.
 */
bool get_enabled(const action_path &path);

/**
 * \brief Gets whether an action is active.
 * \param path A path.
 * \return The action's active state.
 * \threadsafety This function is not thread-safe.
 */
bool get_active(const action_path &path);

/**
 * \brief Sets how an action is presented, which may be an action with children.
 * If there is no action at the path yet, the parameters are kept for when it gains children. An action with children
 * loses them once its last child is removed.
 * \param path An action path.
 * \param params The presentation parameters. Replaces all previous ones.
 * \threadsafety This function is not thread-safe.
 */
void set_presentation_parameters(const action_path &path, const PresentationParams &params);

/**
 * \brief Gets how an action is presented, which may be an action with children.
 * \param path An action path.
 * \return The presentation parameters.
 * \threadsafety This function is not thread-safe.
 */
PresentationParams get_presentation_parameters(const action_path &path);

/**
 * \brief Gets whether an action has been registered with an active state callback.
 * \param path A path.
 * \return The action's activatability.
 * \threadsafety This function is not thread-safe.
 */
bool get_activatability(const action_path &path);

/**
 * \brief Gets the parameters associated with an action.
 * \param path A path.
 * \return The action's parameters.
 * \threadsafety This function is not thread-safe.
 */
std::vector<ActionParam> get_params(const action_path &path);

/**
 * \brief Gets all action paths that match the specified filter.
 * \param filter A filter.
 * \return A collection of action paths that match the filter.
 * \threadsafety This function is not thread-safe.
 */
std::vector<action_path> get_actions_matching_filter(const action_filter &filter);

/**
 * \brief Gets the segments of a filter.
 * \param filter A filter.
 * \return A collection of the filter's segments, or an empty collection for an invalid filter.
 * \threadsafety This function is not thread-safe.
 */
std::vector<action_filter> get_segments(const action_filter &filter);

/**
 * \brief Manually invokes an action by its path. If the action has an up callback, is already pressed down, and `up` is
 * false, only the up callback will be invoked.
 * \param path A path.
 * \param up If true, the action is considered to be released, otherwise it is considered to be pressed down.
 * \param release_on_repress If true, if the action is already pressed down and `up` is false, the action will first be
 * released before being pressed down again. If false, the action will only be pressed down. Defaults to true.
 * \param params The action parameters.
 * \threadsafety This function is not thread-safe.
 */
void invoke(
    const action_path &path, bool up = false, bool release_on_repress = true, const action_argument_map &params = {});

/**
 * \brief Locks or unlocks action invocations from hotkeys.
 * \param lock Whether to lock or unlock action invocations from hotkeys.
 * \param only The hotkeys to lock invocations for. If empty, all hotkeys are locked. Ignored when unlocking.
 * \threadsafety This function is not thread-safe.
 */
void lock_hotkeys(bool lock, const std::vector<Hotkey> &only = {});

/**
 * \return The hotkeys locked by `lock_hotkeys`, or `std::nullopt` if hotkeys are unlocked.
 * \threadsafety This function is not thread-safe.
 */
std::optional<std::vector<Hotkey>> get_locked_hotkeys();

/**
 * \return Whether invocations from this hotkey are currently locked.
 * \threadsafety This function is not thread-safe.
 */
bool is_hotkey_locked(const Hotkey &hotkey);

} // namespace ActionManager
