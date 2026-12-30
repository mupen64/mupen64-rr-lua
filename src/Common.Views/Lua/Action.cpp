/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Action.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include <sol/sol.hpp>

#include <Common.Views/ActionManager.hpp>
#include <Common.Views/Hotkey.hpp>
#include <Common.Views/LegacyActionPath.hpp>
#include <Common.Views/Lua/Values.hpp>

namespace LuaCore
{
namespace
{
template <typename R> R read_result(const sol::protected_function_result &result)
{
    if (!result.valid() || !result.return_count()) return {};
    if constexpr (std::is_same_v<R, bool>)
        return result.get_type() == sol::type::boolean && result.get<bool>();
    else if constexpr (std::is_same_v<R, std::vector<std::string>>)
    {
        R hints;
        if (result.get_type() != sol::type::table) return hints;
        auto table = result.get<sol::table>();
        for (size_t i = 1, n = table.size(); i <= n; ++i)
            if (auto hint = as_string(table[i])) hints.push_back(std::move(*hint));
        return hints;
    }
    else if constexpr (std::is_same_v<R, std::string>)
        return as_string(result.get<sol::object>()).value_or("");
    else
        return as_string(result.get<sol::object>());
}

template <typename R> struct ActionCallback : Callback
{
    template <typename... Args> R operator()(const Args &...args) const
    {
        if constexpr (std::is_void_v<R>)
        {
            this->invoke([&](ScriptHost &, const auto &fn) { (*fn)(sol::as_table(args)...); });
        }
        else
        {
            R value{};
            this->invoke([&](ScriptHost &, const auto &fn) { value = read_result<R>((*fn)(args...)); });
            return value;
        }
    }
};

template <typename R, typename... Args>
void bind_callback(Scheduler &scheduler, ScriptHost &host, std::vector<Callback::Function> &callbacks,
    std::function<R(Args...)> &target, const sol::object &value)
{
    if (value.get_type() != sol::type::function) return;
    auto &fn = callbacks.emplace_back(std::make_shared<sol::main_protected_function>(value));
    target = ActionCallback<R>{{&scheduler, host.weak_host(), fn}};
}

template <typename R, typename... Args>
void export_callback(ScriptHost &host, sol::table &table, const char *name, const std::function<R(Args...)> &fn)
{
    const auto *callback = fn.template target<ActionCallback<R>>();
    if (!callback) return;
    auto owner = callback->owner.lock();
    if (!owner || owner != host.weak_host().lock()) return;
    if (auto original = callback->function.lock()) table[name] = *original;
}
} // namespace

template <typename F> auto Action::query(const std::string &path, F operation, bool allow_filter)
{
    const auto id = check_action_id(path, allow_filter);
    return m_scheduler.on_ui([&] { return operation(id); });
}

template <typename F> Action::Paths Action::matching_actions(const std::string &filter, F operation)
{
    const auto id = check_action_id(filter, true);
    // Removal invalidates the registrations before we can return their legacy names.
    std::unordered_map<std::string, std::string> originals;
    if (filter.contains('>'))
        for (const auto &[key, action] : m_registered_actions) originals.emplace(key, action.original);
    auto actions = m_scheduler.on_ui([&] { return operation(id); });
    for (auto &path : actions)
        if (const auto it = originals.find(path); it != originals.end()) path = it->second;
    return sol::as_table(std::move(actions));
}

void Action::register_functions(sol::state_view lua)
{
    auto action = lua.create_named_table("action");
    action.set_function("add", &Action::add, this);
    action.set_function("remove", &Action::remove, this);
    action.set_function("associate_hotkey", &Action::associate_hotkey, this);
    action.set_function("begin_batch_work", &Action::begin_batch_work, this);
    action.set_function("end_batch_work", &Action::end_batch_work, this);
    action.set_function("notify_display_name_changed", &Action::notify_display_name_changed, this);
    action.set_function("notify_enabled_changed", &Action::notify_enabled_changed, this);
    action.set_function("notify_active_changed", &Action::notify_active_changed, this);
    action.set_function("get_display_name", &Action::get_display_name, this);
    action.set_function("get_enabled", &Action::get_enabled, this);
    action.set_function("get_active", &Action::get_active, this);
    action.set_function("get_activatability", &Action::get_activatability, this);
    action.set_function("get_params", &Action::get_params, this);
    action.set_function("get_actions_matching_filter", &Action::get_actions_matching_filter, this);
    action.set_function("invoke", &Action::invoke, this);
    action.set_function("lock_hotkeys", &Action::lock_hotkeys, this);
    action.set_function("get_hotkeys_locked", &Action::get_hotkeys_locked, this);
    action.set_function("get_locked_hotkeys", &Action::get_locked_hotkeys, this);
}

void Action::stop()
{
    m_stopped = true;

    // Removal reenters the Lua thread and erases each registration.
    std::vector<std::string> paths;
    for (const auto &[path, registration] : m_registered_actions) paths.push_back(path);
    m_scheduler.on_ui([&] {
        ActionManager::begin_batch_work();
        for (const auto &path : paths) ActionManager::remove(path);
        ActionManager::end_batch_work();
    });
    m_registered_actions.clear();
}

bool Action::add(const sol::table &options)
{
    if (m_stopped) throw sol::error("the script has stopped");

    ActionRegistration registration;
    registration.original = options.get<std::string>("path");
    ActionManager::ActionAddParams params{};
    params.path = check_action_id(registration.original, false, &params);
    params.has_separator = truthy(options["has_separator"], params.has_separator);
    params.menu_hidden = truthy(options["menu_hidden"], params.menu_hidden);

    const auto bind = [&](auto &target, const sol::object &value) {
        bind_callback(m_scheduler, m_host, registration.callbacks, target, value);
    };

    const sol::object fields = options["params"];
    if (fields.valid())
    {
        if (fields.get_type() != sol::type::table) throw sol::error("Expected 'params' field to be a table");
        const auto list = fields.as<sol::table>();
        for (size_t i = 1, count = list.size(); i <= count; ++i)
        {
            const sol::table entry = list[i];
            auto &param = params.params.emplace_back();
            param.key = check_string(entry.get<sol::object>("key"));
            param.name = check_string(entry.get<sol::object>("name"));
            bind(param.validator, entry["validator"]);
            bind(param.get_initial_value, entry["get_initial_value"]);
            bind(param.get_hints, entry["get_hints"]);
        }
    }

    bind(params.on_press, options["on_press"]);
    bind(params.on_release, options["on_release"]);
    bind(params.get_display_name, options["get_display_name"]);
    bind(params.get_enabled, options["get_enabled"]);
    bind(params.get_active, options["get_active"]);

    // The action can outlive the script, so `this` is only used while the script is alive.
    params.on_removed = [this, scheduler = &m_scheduler, owner = m_host.weak_host(), path = params.path] {
        scheduler->invoke_lua([&] {
            if (auto host = owner.lock()) m_registered_actions.erase(path);
        });
    };

    // add can synchronously query the callbacks before it returns.
    if (!m_registered_actions.try_emplace(params.path, std::move(registration)).second) return false;
    const auto added = m_scheduler.on_ui([&] { return ActionManager::add(params); });
    if (!added) m_registered_actions.erase(params.path);
    return added;
}

Action::Paths Action::remove(const std::string &filter)
{
    return matching_actions(filter, ActionManager::remove);
}

bool Action::associate_hotkey(const std::string &path, const sol::table &options, sol::object overwrite)
{
    const auto id = check_action_id(path);
    const auto hotkey = m_hotkey.check_hotkey(options);
    const bool replace = truthy(overwrite);
    return m_scheduler.on_ui([&] { return ActionManager::associate_hotkey(id, hotkey, replace); });
}

void Action::begin_batch_work()
{
    m_scheduler.on_ui(ActionManager::begin_batch_work);
}

void Action::end_batch_work()
{
    m_scheduler.on_ui(ActionManager::end_batch_work);
}

void Action::notify_display_name_changed(const std::string &filter)
{
    query(filter, ActionManager::notify_display_name_changed, true);
}

void Action::notify_enabled_changed(const std::string &filter)
{
    query(filter, ActionManager::notify_enabled_changed, true);
}

void Action::notify_active_changed(const std::string &filter)
{
    query(filter, ActionManager::notify_active_changed, true);
}

std::string Action::get_display_name(const std::string &filter, sol::object ignore_override)
{
    const auto id = check_action_id(filter, true);
    const bool ignore = truthy(ignore_override);
    return m_scheduler.on_ui([&] { return ActionManager::get_display_name(id, ignore); });
}

bool Action::get_enabled(const std::string &path)
{
    return query(path, ActionManager::get_enabled);
}

bool Action::get_active(const std::string &path)
{
    return query(path, ActionManager::get_active);
}

bool Action::get_activatability(const std::string &path)
{
    return query(path, ActionManager::get_activatability);
}

sol::table Action::get_params(sol::this_state state, const std::string &path)
{
    const auto id = check_action_id(path);
    const auto params = m_scheduler.on_ui([&] { return ActionManager::get_params(id); });
    sol::state_view lua(state);
    auto result = lua.create_table();
    for (const auto &param : params)
    {
        auto entry = lua.create_table_with("key", param.key, "name", param.name);
        export_callback(m_host, entry, "validator", param.validator);
        export_callback(m_host, entry, "get_initial_value", param.get_initial_value);
        export_callback(m_host, entry, "get_hints", param.get_hints);
        result.add(entry);
    }
    return result;
}

Action::Paths Action::get_actions_matching_filter(const std::string &filter)
{
    return matching_actions(filter, ActionManager::get_actions_matching_filter);
}

void Action::invoke(const std::string &path, sol::object up, sol::object release_on_repress, sol::object args)
{
    const auto id = check_action_id(path);
    ActionManager::action_argument_map params;
    if (args.valid())
    {
        if (args.get_type() != sol::type::table) throw sol::error("Expected a table at argument 4");
        for (const auto &[key, value] : args.as<sol::table>())
        {
            auto k = as_string(key);
            auto v = as_string(value);
            if (!k || !v) throw sol::error("Action parameter table must contain string-to-string entries");
            params.emplace(std::move(*k), std::move(*v));
        }
    }
    const bool release = truthy(up);
    const bool repeat = truthy(release_on_repress, true);
    m_scheduler.on_ui([&] { ActionManager::invoke(id, release, repeat, params); });
}

void Action::lock_hotkeys(bool lock, sol::object keys)
{
    std::vector<::Hotkey> only;
    if (keys.valid())
    {
        const auto list = keys.as<sol::table>();
        for (size_t i = 1, count = list.size(); i <= count; ++i)
            only.push_back(m_hotkey.check_hotkey(list.get<sol::table>(i)));
    }
    m_scheduler.on_ui([&] { ActionManager::lock_hotkeys(lock, only); });
}

bool Action::get_hotkeys_locked()
{
    return m_scheduler.on_ui([] { return ActionManager::get_locked_hotkeys().has_value(); });
}

sol::object Action::get_locked_hotkeys(sol::this_state state)
{
    const auto keys = m_scheduler.on_ui([] { return ActionManager::get_locked_hotkeys(); });
    sol::state_view lua(state);
    if (!keys) return sol::make_object(lua, sol::nil);
    auto result = lua.create_table();
    for (const auto &hotkey : *keys) result.add(Hotkey::make_hotkey(lua, hotkey));
    return result;
}

std::string Action::check_action_id(
    const std::string &filter, bool allow_filter, ActionManager::ActionAddParams *registration)
{
    if (filter.contains('>'))
    {
        if (auto path = LegacyActionPath::parse(filter, allow_filter))
        {
            if (registration)
            {
                registration->menu_hidden = path->hidden;
                registration->has_separator = path->menu.back().has_separator;
                registration->menu_segments = std::move(path->menu);
            }
            return std::move(path->id);
        }
        throw sol::error("Malformed action path");
    }
    if (allow_filter && filter.empty()) return filter;
    if ((allow_filter || !filter.contains('*')) &&
        m_scheduler.on_ui([&] { return !ActionManager::get_segments(filter).empty(); }))
        return filter;

    throw sol::error(allow_filter ? "Expected a dot-separated action filter" : "Expected a dot-separated action ID");
}
} // namespace LuaCore
