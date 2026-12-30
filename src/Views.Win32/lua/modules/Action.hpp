/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <lua.hpp>

#include <Common.Views/ActionManager.hpp>
#include <Common.Views/LegacyActionPath.hpp>
#include <string>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
#include <lua/modules/Hotkey.hpp>
#include <Common/IOUtils.hpp>
#include <string_view>

namespace LuaCore::Action
{
template <typename F> static auto dispatch_callback(const std::weak_ptr<LuaRealm> &owner, F func)
{
    using Result = std::invoke_result_t<F, LuaRealm &>;
    if constexpr (std::is_void_v<Result>)
    {
        LuaThread::invoke_reentrant([&] {
            if (const auto realm = owner.lock()) func(*realm);
        });
    }
    else
    {
        Result result{};
        LuaThread::invoke_reentrant([&] {
            if (const auto realm = owner.lock()) result = func(*realm);
        });
        return result;
    }
}

static std::string check_action_id(
    lua_State *L, int index, bool allow_filter = false, ActionManager::ActionAddParams *registration = nullptr)
{
    size_t length;
    const auto value = luaL_checklstring(L, index, &length);
    const std::string_view filter(value, length);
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
        luaL_error(L, "Malformed action path");
    }
    if (allow_filter && filter.empty()) return value;
    if ((allow_filter || !filter.contains('*')) &&
        LuaThread::on_ui([&] { return !ActionManager::get_segments(std::string(filter)).empty(); }))
        return value;

    luaL_error(L, allow_filter ? "Expected a dot-separated action filter" : "Expected a dot-separated action ID");
    std::unreachable();
}

static std::pair<ActionManager::ActionParam, ActionParamMeta> check_action_param(
    lua_State *L, int index, const std::weak_ptr<LuaRealm> &owner, const std::shared_ptr<bool> &registered)
{
    if (lua_gettop(L) < 1 || !lua_istable(L, index))
    {
        luaL_error(L, "Expected a table at argument 1");
        std::unreachable();
    }

    ActionManager::ActionParam param{};
    ActionParamMeta meta{};

    lua_getfield(L, index, "key");
    param.key = luaL_checkstring(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, index, "name");
    param.name = luaL_checkstring(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, index, "validator");
    meta.validator = lua_optcallback(L, -1);
    lua_pop(L, 1);

    if (meta.validator)
    {
        param.validator = [=](std::string_view value) -> std::optional<std::string> {
            return dispatch_callback(owner, [&](LuaRealm &realm) -> std::optional<std::string> {
                if (!*registered) return {};
                auto *L = realm.l();
                lua_pushcallback(L, meta.validator, false);
                lua_pushstring(L, std::string(value).c_str());
                if (lua_pcall(L, 1, 1, 0) != LUA_OK)
                {
                    lua_pop(L, 1);
                    return std::nullopt;
                }

                if (lua_isstring(L, -1))
                {
                    const auto error_msg = luaL_checkstring(L, -1);
                    lua_pop(L, 1);
                    return error_msg;
                }
                else
                {
                    lua_pop(L, 1);
                    return std::nullopt;
                }
            });
        };
    }

    lua_getfield(L, index, "get_initial_value");
    meta.get_initial_value = lua_optcallback(L, -1);
    lua_pop(L, 1);

    if (meta.get_initial_value)
    {
        param.get_initial_value = [=]() -> std::string {
            return dispatch_callback(owner, [&](LuaRealm &realm) -> std::string {
                if (!*registered) return {};
                auto *L = realm.l();
                lua_pushcallback(L, meta.get_initial_value, false);
                std::string initial_value;
                if (lua_pcall(L, 0, 1, 0) == LUA_OK)
                {
                    const char *value = lua_tostring(L, -1);
                    if (value) initial_value = value;
                }
                lua_pop(L, 1);
                return initial_value;
            });
        };
    }

    lua_getfield(L, index, "get_hints");
    meta.get_hints = lua_optcallback(L, -1);
    lua_pop(L, 1);

    if (meta.get_hints)
    {
        param.get_hints = [=](const std::string_view input) -> std::vector<std::string> {
            return dispatch_callback(owner, [&](LuaRealm &realm) -> std::vector<std::string> {
                if (!*registered) return {};
                auto *L = realm.l();
                lua_pushcallback(L, meta.get_hints, false);
                lua_pushstring(L, std::string(input).c_str());
                lua_pcall(L, 1, 1, 0);

                std::vector<std::string> hints;
                if (lua_istable(L, -1))
                {
                    const int hints_table_index = lua_gettop(L);
                    const int hints_count = luaL_len(L, hints_table_index);
                    for (int i = 1; i <= hints_count; ++i)
                    {
                        lua_geti(L, hints_table_index, i);
                        if (const char *hint = lua_tostring(L, -1)) hints.push_back(hint);
                        lua_pop(L, 1);
                    }
                }
                lua_pop(L, 1);
                return hints;
            });
        };
    }

    return {param, meta};
}

static void push_action_params(lua_State *L, const ActionManager::action_argument_map &params)
{
    lua_newtable(L);
    for (const auto &[key, value] : params)
    {
        lua_pushstring(L, key.c_str());
        lua_pushstring(L, value.c_str());
        lua_settable(L, -3);
    }
}

static ActionManager::action_argument_map check_action_param_list(lua_State *L, int index)
{
    ActionManager::action_argument_map params;

    if (!lua_istable(L, index))
    {
        luaL_error(L, "Expected a table at argument %d", index);
    }

    if (index < 0) index = lua_gettop(L) + index + 1;

    lua_pushnil(L);
    while (lua_next(L, index) != 0)
    {

        if (!lua_isstring(L, -2) || !lua_isstring(L, -1))
        {
            luaL_error(L, "Action parameter table must contain string-to-string entries");
        }

        const auto key = lua_tostring(L, -2);
        const auto value = lua_tostring(L, -1);

        params.emplace(key, value);

        lua_pop(L, 1);
    }

    return params;
}

static std::pair<ActionManager::ActionAddParams, std::vector<ActionParamMeta>> check_action_add_params(
    lua_State *L, int index, std::string &original)
{
    if (lua_gettop(L) < 1 || !lua_istable(L, index))
    {
        luaL_error(L, "Expected a table at argument 1");
        std::unreachable();
    }

    ActionManager::ActionAddParams params{};
    const auto owner = LuaRealmManager::instance().get_by_state(L)->weak_from_this();
    const auto registered = std::make_shared<bool>(true);

    lua_getfield(L, 1, "path");
    params.path = check_action_id(L, -1, false, &params);
    original = lua_tostring(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 1, "has_separator");
    if (!lua_isnil(L, -1)) params.has_separator = lua_toboolean(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 1, "menu_hidden");
    if (!lua_isnil(L, -1)) params.menu_hidden = lua_toboolean(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 1, "params");
    std::vector<ActionParamMeta> params_metas{};
    if (!lua_isnil(L, -1))
    {
        if (!lua_istable(L, -1))
        {
            luaL_error(L, "Expected 'params' field to be a table");
            std::unreachable();
        }

        const int params_table_index = lua_gettop(L);
        const int params_count = luaL_len(L, params_table_index);
        for (int i = 1; i <= params_count; ++i)
        {
            lua_geti(L, params_table_index, i);
            int element_idx = lua_gettop(L);

            auto [param, meta] = check_action_param(L, element_idx, owner, registered);
            params.params.push_back(param);
            params_metas.push_back(meta);

            lua_pop(L, 1);
        }
    }

    lua_pop(L, 1);

    lua_getfield(L, 1, "on_press");

    auto on_press = lua_optcallback(L, -1);
    if (on_press)
    {
        params.on_press = [=](const ActionManager::action_argument_map &params) {
            dispatch_callback(owner, [&](LuaRealm &realm) {
                if (!*registered) return;
                auto *L = realm.l();
                lua_pushcallback(L, on_press, false);
                push_action_params(L, params);
                if (lua_pcall(L, 1, 0, 0) != LUA_OK) lua_pop(L, 1);
            });
        };
    }

    lua_pop(L, 1);

    lua_getfield(L, 1, "on_release");

    auto on_release = lua_optcallback(L, -1);
    if (on_release)
    {
        params.on_release = [=] {
            dispatch_callback(owner, [&](LuaRealm &realm) {
                if (!*registered) return;
                auto *L = realm.l();
                lua_pushcallback(L, on_release, false);
                if (lua_pcall(L, 0, 0, 0) != LUA_OK) lua_pop(L, 1);
            });
        };
    }

    lua_pop(L, 1);

    lua_getfield(L, 1, "get_display_name");

    auto get_display_name = lua_optcallback(L, -1);
    if (get_display_name)
    {
        params.get_display_name = [=] -> std::string {
            return dispatch_callback(owner, [&](LuaRealm &realm) -> std::string {
                if (!*registered) return {};
                auto *L = realm.l();
                lua_pushcallback(L, get_display_name, false);
                if (lua_pcall(L, 0, 1, 0) != LUA_OK)
                {
                    lua_pop(L, 1);
                    return "";
                }

                const char *display_name = lua_tostring(L, -1);
                std::string result = display_name ? display_name : "";
                lua_pop(L, 1);
                return result;
            });
        };
    }

    lua_pop(L, 1);

    lua_getfield(L, 1, "get_enabled");

    auto get_enabled = lua_optcallback(L, -1);
    if (get_enabled)
    {
        params.get_enabled = [=] -> bool {
            return dispatch_callback(owner, [&](LuaRealm &realm) -> bool {
                if (!*registered) return {};
                auto *L = realm.l();
                lua_pushcallback(L, get_enabled, false);
                bool enabled = false;
                if (lua_pcall(L, 0, 1, 0) == LUA_OK)
                {
                    enabled = lua_isboolean(L, -1) && lua_toboolean(L, -1);
                }
                lua_pop(L, 1);

                return enabled;
            });
        };
    }

    lua_pop(L, 1);

    lua_getfield(L, 1, "get_active");

    auto get_active = lua_optcallback(L, -1);
    if (get_active)
    {
        params.get_active = [=] -> bool {
            return dispatch_callback(owner, [&](LuaRealm &realm) -> bool {
                if (!*registered) return {};
                auto *L = realm.l();
                lua_pushcallback(L, get_active, false);
                bool active = false;
                if (lua_pcall(L, 0, 1, 0) == LUA_OK)
                {
                    active = lua_isboolean(L, -1) && lua_toboolean(L, -1);
                }
                lua_pop(L, 1);

                return active;
            });
        };
    }

    lua_pop(L, 1);

    params.on_removed = [=, path = params.path] {
        dispatch_callback(owner, [&](LuaRealm &realm) {
            *registered = false;
            auto *L = realm.l();
            lua_freecallback(L, on_press);
            lua_freecallback(L, on_release);
            lua_freecallback(L, get_enabled);
            lua_freecallback(L, get_active);
            lua_freecallback(L, get_display_name);

            for (const auto &meta : params_metas)
            {
                lua_freecallback(L, meta.validator);
                lua_freecallback(L, meta.get_initial_value);
                lua_freecallback(L, meta.get_hints);
            }
            realm.registered_actions.erase(path);
            realm.param_meta_map.erase(path);
        });
    };

    return {params, params_metas};
}

static int add(lua_State *L)
{
    auto lua = LuaRealmManager::instance().get_by_state(L);

    std::string original;
    const auto [params, meta] = check_action_add_params(L, 1, original);

    const auto result = LuaThread::on_ui([&] { return ActionManager::add(params); });

    if (result)
    {
        lua->registered_actions.emplace(params.path, std::move(original));
        lua->param_meta_map[params.path] = meta;
    }

    lua_pushboolean(L, result);
    return 1;
}

static void push_action_path(
    lua_State *L, const std::string &id, const decltype(LuaRealm::registered_actions) &registered_actions)
{
    if (std::string_view(lua_tostring(L, 1)).contains('>'))
    {
        const auto it = registered_actions.find(id);
        if (it != registered_actions.end())
        {
            lua_pushstring(L, it->second.c_str());
            return;
        }
    }
    lua_pushstring(L, id.c_str());
}

static int remove(lua_State *L)
{
    const auto filter = check_action_id(L, 1, true);

    const auto registered_actions = LuaRealmManager::instance().get_by_state(L)->registered_actions;
    const auto removed_actions = LuaThread::on_ui([&] { return ActionManager::remove(filter); });

    lua_newtable(L);
    size_t i = 1;
    for (const auto &action : removed_actions)
    {
        push_action_path(L, action, registered_actions);
        lua_seti(L, -2, i++);
    }

    return 1;
}

static int associate_hotkey(lua_State *L)
{
    const auto path = check_action_id(L, 1);
    const auto hotkey = Hotkey::check_hotkey(L, 2);
    const auto overwrite_existing = (bool)luaL_opt(L, lua_toboolean, 3, false);

    const auto result =
        LuaThread::on_ui([&] { return ActionManager::associate_hotkey(path, hotkey, overwrite_existing); });

    lua_pushboolean(L, result);
    return 1;
}

static int begin_batch_work(lua_State *L)
{
    LuaThread::on_ui([&] { ActionManager::begin_batch_work(); });
    return 0;
}

static int end_batch_work(lua_State *L)
{
    LuaThread::on_ui([&] { ActionManager::end_batch_work(); });
    return 0;
}

static int notify_display_name_changed(lua_State *L)
{
    const auto filter = check_action_id(L, 1, true);
    LuaThread::on_ui([&] { ActionManager::notify_display_name_changed(filter); });
    return 0;
}

static int notify_enabled_changed(lua_State *L)
{
    const auto filter = check_action_id(L, 1, true);
    LuaThread::on_ui([&] { ActionManager::notify_enabled_changed(filter); });
    return 0;
}

static int notify_active_changed(lua_State *L)
{
    const auto filter = check_action_id(L, 1, true);
    LuaThread::on_ui([&] { ActionManager::notify_active_changed(filter); });
    return 0;
}

static int get_display_name(lua_State *L)
{
    const auto filter = check_action_id(L, 1, true);
    const auto ignore_override = (bool)luaL_opt(L, lua_toboolean, 2, false);

    const auto result = LuaThread::on_ui([&] { return ActionManager::get_display_name(filter, ignore_override); });

    lua_pushstring(L, result.c_str());
    return 1;
}

static int get_enabled(lua_State *L)
{
    const auto path = check_action_id(L, 1);

    const auto result = LuaThread::on_ui([&] { return ActionManager::get_enabled(path); });

    lua_pushboolean(L, result);
    return 1;
}

static int get_active(lua_State *L)
{
    const auto path = check_action_id(L, 1);

    const auto result = LuaThread::on_ui([&] { return ActionManager::get_active(path); });

    lua_pushboolean(L, result);
    return 1;
}

static int get_activatability(lua_State *L)
{
    const auto path = check_action_id(L, 1);

    const auto result = LuaThread::on_ui([&] { return ActionManager::get_activatability(path); });

    lua_pushboolean(L, result);
    return 1;
}

static int get_params(lua_State *L)
{
    auto lua = LuaRealmManager::instance().get_by_state(L);

    const auto path = check_action_id(L, 1);

    const auto params = LuaThread::on_ui([&] { return ActionManager::get_params(path); });

    const auto meta_it = lua->param_meta_map.find(path);

    lua_newtable(L);
    size_t i = 1;
    for (const auto &param : params)
    {
        const auto meta = meta_it != lua->param_meta_map.end() ? meta_it->second[i - 1] : ActionParamMeta{};

        lua_newtable(L);

        lua_pushstring(L, param.key.c_str());
        lua_setfield(L, -2, "key");

        lua_pushstring(L, param.name.c_str());
        lua_setfield(L, -2, "name");

        lua_pushcallback(L, meta.validator, false);
        lua_setfield(L, -2, "validator");

        lua_pushcallback(L, meta.get_initial_value, false);
        lua_setfield(L, -2, "get_initial_value");

        lua_pushcallback(L, meta.get_hints, false);
        lua_setfield(L, -2, "get_hints");

        lua_seti(L, -2, i++);
    }

    return 1;
}

static int get_actions_matching_filter(lua_State *L)
{
    const auto filter = check_action_id(L, 1, true);
    const auto actions = LuaThread::on_ui([&] { return ActionManager::get_actions_matching_filter(filter); });
    const auto lua = LuaRealmManager::instance().get_by_state(L);

    lua_newtable(L);
    size_t i = 1;
    for (const auto &action : actions)
    {
        push_action_path(L, action, lua->registered_actions);
        lua_seti(L, -2, i++);
    }

    return 1;
}

static int invoke(lua_State *L)
{
    const auto path = check_action_id(L, 1);
    const auto up = (bool)luaL_opt(L, lua_toboolean, 2, false);
    const auto release_on_repress = (bool)luaL_opt(L, lua_toboolean, 3, true);
    const auto params = lua_isnoneornil(L, 4) ? ActionManager::action_argument_map{} : check_action_param_list(L, 4);

    LuaThread::on_ui([&] { ActionManager::invoke(path, up, release_on_repress, params); });

    return 0;
}

static int lock_hotkeys(lua_State *L)
{
    const bool lock = luaL_checkboolean(L, 1);

    std::vector<::Hotkey> only{};
    if (!lua_isnoneornil(L, 2))
    {
        luaL_checktype(L, 2, LUA_TTABLE);
        const auto count = static_cast<lua_Integer>(lua_rawlen(L, 2));
        for (lua_Integer i = 1; i <= count; ++i)
        {
            lua_rawgeti(L, 2, i);
            only.push_back(Hotkey::check_hotkey(L, lua_gettop(L)));
            lua_pop(L, 1);
        }
    }

    LuaThread::on_ui([&] { ActionManager::lock_hotkeys(lock, only); });

    return 0;
}

static int get_hotkeys_locked(lua_State *L)
{
    const auto locked_hotkeys = LuaThread::on_ui([&] { return ActionManager::get_locked_hotkeys(); });
    const auto any_locked = locked_hotkeys.has_value();
    lua_pushboolean(L, any_locked);
    return 1;
}

static int get_locked_hotkeys(lua_State *L)
{
    const auto locked_hotkeys = LuaThread::on_ui([&] { return ActionManager::get_locked_hotkeys(); });

    if (!locked_hotkeys.has_value())
    {
        lua_pushnil(L);
        return 1;
    }

    lua_newtable(L);
    size_t i = 1;
    for (const auto &hotkey : locked_hotkeys.value())
    {
        Hotkey::push_hotkey(L, hotkey);
        lua_seti(L, -2, i++);
    }

    return 1;
}
} // namespace LuaCore::Action
