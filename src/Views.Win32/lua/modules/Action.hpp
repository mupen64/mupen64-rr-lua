/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common.Views/ActionManager.hpp>
#include <Common.Views/LegacyActionPath.hpp>
#include <lua/LuaCallback.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
#include <lua/modules/Hotkey.hpp>
#include <sol/sol.hpp>
#include <lua/LuaValues.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <unordered_map>
#include <vector>

namespace LuaCore::Action
{
static std::string check_action_id(
    const std::string &filter, bool allow_filter = false, ActionManager::ActionAddParams *registration = nullptr)
{
    if (filter.contains('>'))
    {
        if (auto path = LegacyActionPath::parse(filter, allow_filter))
        {
            if (registration)
            {
                registration->presentation = {
                    .has_separator = path->menu.back().has_separator, .menu_hidden = path->hidden};
                registration->menu_segments = std::move(path->menu);
            }
            return std::move(path->id);
        }
        throw sol::error("Malformed action path");
    }
    if (allow_filter && filter.empty()) return filter;
    if ((allow_filter || !filter.contains('*')) &&
        LuaThread::on_ui([&] { return !ActionManager::get_segments(filter).empty(); }))
        return filter;

    throw sol::error(allow_filter ? "Expected a dot-separated action filter" : "Expected a dot-separated action ID");
}

/**
 * \brief Reads the presentation fields of a table, keeping the given values for missing ones.
 */
static ActionManager::PresentationParams read_presentation(
    const sol::table &table, ActionManager::PresentationParams params = {})
{
    params.has_separator = truthy(table["has_separator"], params.has_separator);
    params.menu_hidden = truthy(table["menu_hidden"], params.menu_hidden);
    return params;
}

template <typename R> static R read_result(const sol::protected_function_result &result)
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

template <typename R> struct ActionCallback : LuaCallback
{
    template <typename... Args> R operator()(const Args &...args) const
    {
        if constexpr (std::is_void_v<R>)
        {
            invoke([&](LuaRealm &, const auto &fn) { (*fn)(sol::as_table(args)...); });
        }
        else
        {
            R value{};
            invoke([&](LuaRealm &, const auto &fn) { value = read_result<R>((*fn)(args...)); });
            return value;
        }
    }
};

template <typename R, typename... Args>
static void bind_callback(LuaRealm &realm, LuaRealm::ActionRegistration &registration,
    std::function<R(Args...)> &target, const sol::object &value)
{
    if (value.get_type() != sol::type::function) return;
    auto &fn = registration.callbacks.emplace_back(std::make_shared<sol::main_protected_function>(value));
    target = ActionCallback<R>{{realm.weak_from_this(), fn}};
}

template <typename R, typename... Args>
static void export_callback(sol::table &table, const char *name, const std::function<R(Args...)> &fn)
{
    const auto *callback = fn.template target<ActionCallback<R>>();
    if (!callback) return;
    auto owner = callback->owner.lock();
    if (!owner || owner->l() != sol::main_thread(table.lua_state())) return;
    if (auto original = callback->function.lock()) table[name] = *original;
}

static bool add(const sol::table &options)
{
    auto &realm = *LuaRealmManager::instance().get_by_state(options.lua_state());
    LuaRealm::ActionRegistration registration;
    registration.original = options.get<std::string>("path");
    ActionManager::ActionAddParams params{};
    params.path = check_action_id(registration.original, false, &params);
    params.presentation = read_presentation(options, params.presentation);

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
            bind_callback(realm, registration, param.validator, entry["validator"]);
            bind_callback(realm, registration, param.get_initial_value, entry["get_initial_value"]);
            bind_callback(realm, registration, param.get_hints, entry["get_hints"]);
        }
    }

    bind_callback(realm, registration, params.on_press, options["on_press"]);
    bind_callback(realm, registration, params.on_release, options["on_release"]);
    bind_callback(realm, registration, params.get_display_name, options["get_display_name"]);
    bind_callback(realm, registration, params.get_enabled, options["get_enabled"]);
    bind_callback(realm, registration, params.get_active, options["get_active"]);

    params.on_removed = [owner = realm.weak_from_this(), path = params.path] {
        LuaThread::invoke_reentrant([&] {
            if (auto realm = owner.lock()) realm->registered_actions.erase(path);
        });
    };

    // add can synchronously query the callbacks before it returns.
    if (!realm.registered_actions.try_emplace(params.path, std::move(registration)).second) return false;
    const auto added = LuaThread::on_ui([&] { return ActionManager::add(params); });
    if (!added) realm.registered_actions.erase(params.path);
    return added;
}

static sol::table get_params(sol::this_state state, const std::string &path)
{
    const auto id = check_action_id(path);
    const auto params = LuaThread::on_ui([&] { return ActionManager::get_params(id); });
    sol::state_view lua(state);
    auto result = lua.create_table();
    for (const auto &param : params)
    {
        auto entry = lua.create_table_with("key", param.key, "name", param.name);
        export_callback(entry, "validator", param.validator);
        export_callback(entry, "get_initial_value", param.get_initial_value);
        export_callback(entry, "get_hints", param.get_hints);
        result.add(entry);
    }
    return result;
}

template <auto Operation> static auto matching_actions(sol::this_state state, const std::string &filter)
{
    const auto id = check_action_id(filter, true);
    // Removal invalidates the registrations before we can return their legacy names.
    std::unordered_map<std::string, std::string> originals;
    if (filter.contains('>'))
        for (const auto &[key, action] : LuaRealmManager::instance().get_by_state(state)->registered_actions)
            originals.emplace(key, action.original);
    auto actions = LuaThread::on_ui([&] { return Operation(id); });
    for (auto &path : actions)
        if (const auto it = originals.find(path); it != originals.end()) path = it->second;
    return sol::as_table(std::move(actions));
}

static bool associate_hotkey(const std::string &path, const sol::table &options, sol::object overwrite)
{
    const auto id = check_action_id(path);
    const auto hotkey = Hotkey::check_hotkey(options);
    const bool replace = truthy(overwrite);
    return LuaThread::on_ui([&] { return ActionManager::associate_hotkey(id, hotkey, replace); });
}

static void set_presentation_parameters(const std::string &path, const sol::table &options)
{
    const auto id = check_action_id(path);
    const auto params = read_presentation(options);
    LuaThread::on_ui([&] { ActionManager::set_presentation_parameters(id, params); });
}

static sol::table get_presentation_parameters(sol::this_state state, const std::string &path)
{
    const auto id = check_action_id(path);
    const auto params = LuaThread::on_ui([&] { return ActionManager::get_presentation_parameters(id); });
    return sol::state_view(state).create_table_with(
        "has_separator", params.has_separator, "menu_hidden", params.menu_hidden);
}

static void begin_batch_work()
{
    LuaThread::on_ui(ActionManager::begin_batch_work);
}

static void end_batch_work()
{
    LuaThread::on_ui(ActionManager::end_batch_work);
}

template <auto Operation, bool Filter = false> static auto query(const std::string &path)
{
    const auto id = check_action_id(path, Filter);
    return LuaThread::on_ui([&] { return Operation(id); });
}

static std::string get_display_name(const std::string &filter, sol::object ignore_override)
{
    const auto id = check_action_id(filter, true);
    const bool ignore = truthy(ignore_override);
    return LuaThread::on_ui([&] { return ActionManager::get_display_name(id, ignore); });
}

static void invoke(const std::string &path, sol::object up, sol::object release_on_repress, sol::object args)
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
    LuaThread::on_ui([&] { ActionManager::invoke(id, release, repeat, params); });
}

static void lock_hotkeys(bool lock, sol::object keys)
{
    std::vector<::Hotkey> only;
    if (keys.valid())
    {
        const auto list = keys.as<sol::table>();
        for (size_t i = 1, count = list.size(); i <= count; ++i)
            only.push_back(Hotkey::check_hotkey(list.get<sol::table>(i)));
    }
    LuaThread::on_ui([&] { ActionManager::lock_hotkeys(lock, only); });
}

static bool get_hotkeys_locked()
{
    return LuaThread::on_ui([] { return ActionManager::get_locked_hotkeys().has_value(); });
}

static sol::object get_locked_hotkeys(sol::this_state state)
{
    const auto keys = LuaThread::on_ui([] { return ActionManager::get_locked_hotkeys(); });
    sol::state_view lua(state);
    if (!keys) return sol::make_object(lua, sol::nil);
    auto result = lua.create_table();
    for (const auto &hotkey : *keys) result.add(Hotkey::make_hotkey(lua, hotkey));
    return result;
}
} // namespace LuaCore::Action
