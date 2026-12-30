/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Views/LuaHelpers.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include "lua/LuaTypes.hpp"
#include "lua/LuaThread.hpp"
#include "lua/LuaWindow.hpp"
#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <lua.hpp>
#include <lua/LuaRealmManager.hpp>

#include <memory>

#include <Common/Assert.hpp>
#include <string>

// UI events can arrive while a script is making a synchronous call into Win32.
static void dispatch_core_callback(const std::function<void()> &func)
{
    if (is_on_gui_thread())
        LuaThread::post(func);
    else
        LuaThread::invoke(func);
}

static int invoke_key_callback(lua_State *l, const LuaKeyEventArgs &args)
{
    lua_newtable(l);
    if (args.keycode.has_value())
    {
        lua_pushstring(l, "keycode");
        lua_pushinteger(l, args.keycode.value());
        lua_settable(l, -3);
    }
    if (args.keycode2.has_value())
    {
        lua_pushstring(l, "keycode2");
        lua_pushinteger(l, args.keycode2.value());
        lua_settable(l, -3);
    }
    if (args.pressed.has_value())
    {
        lua_pushstring(l, "pressed");
        lua_pushboolean(l, args.pressed.value());
        lua_settable(l, -3);
    }
    if (args.text.has_value())
    {
        lua_pushstring(l, "text");
        lua_pushstring(l, args.text.value().c_str());
        lua_settable(l, -3);
    }
    lua_pushstring(l, "ctrl");
    lua_pushboolean(l, args.ctrl);
    lua_settable(l, -3);

    lua_pushstring(l, "alt");
    lua_pushboolean(l, args.alt);
    lua_settable(l, -3);

    lua_pushstring(l, "shift");
    lua_pushboolean(l, args.shift);
    lua_settable(l, -3);

    lua_pushstring(l, "meta");
    lua_pushboolean(l, args.meta);
    lua_settable(l, -3);

    lua_pushstring(l, "repeat");
    lua_pushboolean(l, args.repeat);
    lua_settable(l, -3);
    return lua_pcall(l, 1, 0, 0);
}

static int invoke_mouse_callback(lua_State *l, const LuaMouseEventArgs &args)
{
    lua_newtable(l);

    lua_pushstring(l, "x");
    lua_pushinteger(l, args.x);
    lua_settable(l, -3);

    lua_pushstring(l, "y");
    lua_pushinteger(l, args.y);
    lua_settable(l, -3);

    lua_pushstring(l, "ctrl");
    lua_pushboolean(l, args.ctrl);
    lua_settable(l, -3);

    lua_pushstring(l, "alt");
    lua_pushboolean(l, args.alt);
    lua_settable(l, -3);

    lua_pushstring(l, "shift");
    lua_pushboolean(l, args.shift);
    lua_settable(l, -3);

    lua_pushstring(l, "meta");
    lua_pushboolean(l, args.meta);
    lua_settable(l, -3);

    if (args.x_wheel.has_value())
    {
        lua_pushstring(l, "x_wheel");
        lua_pushinteger(l, args.x_wheel.value());
        lua_settable(l, -3);
    }

    if (args.y_wheel.has_value())
    {
        lua_pushstring(l, "y_wheel");
        lua_pushinteger(l, args.y_wheel.value());
        lua_settable(l, -3);
    }

    if (args.button.has_value())
    {
        lua_pushstring(l, "button");
        lua_pushinteger(l, args.button.value());
        lua_settable(l, -3);
    }

    if (args.pressed.has_value())
    {
        lua_pushstring(l, "pressed");
        lua_pushboolean(l, args.pressed.value());
        lua_settable(l, -3);
    }

    if (args.double_click.has_value())
    {
        lua_pushstring(l, "double_click");
        lua_pushboolean(l, args.double_click.value());
        lua_settable(l, -3);
    }

    if (args.triple_click.has_value())
    {
        lua_pushstring(l, "triple_click");
        lua_pushboolean(l, args.triple_click.value());
        lua_settable(l, -3);
    }

    return lua_pcall(l, 1, 0, 0);
}

static int register_function(lua_State *L, LuaRealmManager::callback_key key)
{
    lua_rawgeti(L, LUA_REGISTRYINDEX, key);
    if (lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_rawseti(L, LUA_REGISTRYINDEX, key);
        lua_rawgeti(L, LUA_REGISTRYINDEX, key);
    }
    int i = luaL_len(L, -1) + 1;
    lua_pushinteger(L, i);
    lua_pushvalue(L, -3); //
    lua_settable(L, -3);
    lua_pop(L, 1);
    return i;
}

static void unregister_function(lua_State *L, LuaRealmManager::callback_key key)
{
    lua_rawgeti(L, LUA_REGISTRYINDEX, key);
    if (lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        lua_newtable(L);
    }
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 0; i < n; i++)
    {
        lua_pushinteger(L, 1 + i);
        lua_gettable(L, -2);
        if (lua_rawequal(L, -1, -3))
        {
            lua_pop(L, 1);
            lua_getglobal(L, "table");
            lua_getfield(L, -1, "remove");
            lua_pushvalue(L, -3);
            lua_pushinteger(L, 1 + i);
            lua_call(L, 2, 0);
            lua_pop(L, 2);
            return;
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    lua_pushfstring(L, "unregister_function(%d): not found function", static_cast<int>(key));
    lua_error(L);
}

std::function<void(bool)> LuaRealmManager::completion_callback(lua_State *L, int index)
{
    if (lua_isnoneornil(L, index)) return {};
    luaL_checktype(L, index, LUA_TFUNCTION);

    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
    auto *main = lua_tothread(L, -1);
    lua_pop(L, 1);
    auto *realm = LuaRealmManager::instance().get_by_state(main);
    if (!realm || realm->is_stopping) return {};

    auto *callback = lua_optcallback(L, index);

    return [owner = realm->weak_from_this(), callback](bool success) {
        LuaThread::post([owner, callback, success] {
            const auto realm = owner.lock();
            if (!realm || realm->is_stopping) return;

            auto *L = realm->l();
            lua_pushcallback(L, callback);
            lua_pushboolean(L, success);
            if (lua_pcall(L, 1, 0, 0) != LUA_OK)
            {
                const char *error = lua_tostring(L, -1);
                realm->print(
                    realm.get(), std::string(error ? error : "Lua callback failed with a non-string error") + "\r\n");
                lua_pop(L, 1);
            }
        });
    };
}

void LuaRealmManager::call_window_message(void *wnd, unsigned int msg, std::uintptr_t w, std::intptr_t l)
{
    if (m_callback_counts[REG_WINDOWMESSAGE] == 0) return;

    LuaThread::post([=] {
        LuaRealmManager::instance().call_by_key(REG_WINDOWMESSAGE, [=](lua_State *state) {
            lua_pushinteger(state, (lua_Integer)wnd);
            lua_pushinteger(state, msg);
            lua_pushinteger(state, w);
            lua_pushinteger(state, l);
            return lua_pcall(state, 4, 0, 0);
        });
    });
}

void LuaRealmManager::call_vi()
{
    if (m_callback_counts[REG_ATVI] == 0) return;
    dispatch_core_callback([] { LuaRealmManager::instance().call_by_key(REG_ATVI); });
}

void LuaRealmManager::call_input(Core::CoreButtons *input, int index)
{
    g_main_ctx.last_controller_data[index].store(*input);
    if (m_callback_counts[REG_ATINPUT] == 0) return;

    LuaThread::invoke([&] {
        if (m_callback_counts[REG_ATINPUT] == 0) return;
        call_by_key(REG_ATINPUT, [index](lua_State *l) {
            lua_pushinteger(l, index);
            return lua_pcall(l, 1, 0, 0);
        });
        ++input_count;

        if (overwrite_controller_data[index])
        {
            *input = new_controller_data[index];
            g_main_ctx.last_controller_data[index].store(*input);
            overwrite_controller_data[index] = false;
        }
    });
}

void LuaRealmManager::call_interval()
{
    if (m_callback_counts[REG_ATINTERVAL] == 0) return;
    dispatch_core_callback([] { LuaRealmManager::instance().call_by_key(REG_ATINTERVAL); });
}

void LuaRealmManager::call_play_movie()
{
    if (m_callback_counts[REG_ATPLAYMOVIE] == 0) return;
    dispatch_core_callback([] { LuaRealmManager::instance().call_by_key(REG_ATPLAYMOVIE); });
}

void LuaRealmManager::call_stop_movie()
{
    if (m_callback_counts[REG_ATSTOPMOVIE] == 0) return;
    dispatch_core_callback([] { LuaRealmManager::instance().call_by_key(REG_ATSTOPMOVIE); });
}

void LuaRealmManager::call_load_state()
{
    if (m_callback_counts[REG_ATLOADSTATE] == 0) return;
    dispatch_core_callback([] { LuaRealmManager::instance().call_by_key(REG_ATLOADSTATE); });
}

void LuaRealmManager::call_save_state()
{
    if (m_callback_counts[REG_ATSAVESTATE] == 0) return;
    dispatch_core_callback([] { LuaRealmManager::instance().call_by_key(REG_ATSAVESTATE); });
}

void LuaRealmManager::call_reset()
{
    if (m_callback_counts[REG_ATRESET] == 0) return;
    dispatch_core_callback([] { LuaRealmManager::instance().call_by_key(REG_ATRESET); });
}

void LuaRealmManager::call_seek_completed()
{
    if (m_callback_counts[REG_ATSEEKCOMPLETED] == 0) return;
    dispatch_core_callback([] { LuaRealmManager::instance().call_by_key(REG_ATSEEKCOMPLETED); });
}

void LuaRealmManager::call_warp_modify_status_changed(const int32_t status)
{
    if (m_callback_counts[REG_ATWARPMODIFYSTATUSCHANGED] == 0) return;
    dispatch_core_callback([status] {
        LuaRealmManager::instance().call_by_key(REG_ATWARPMODIFYSTATUSCHANGED, [status](lua_State *l) {
            lua_pushinteger(l, status);
            return lua_pcall(l, 1, 0, 0);
        });
    });
}

static void call_window_event(HWND hwnd, uint8_t key, const std::function<int(lua_State *)> &invoke)
{
    // Hold realms alive while callbacks run and defer stops until after iteration.
    const auto realms = LuaRealmManager::instance().realms();
    for (const auto &realm : realms)
    {
        LuaWindow *target = nullptr;
        if (hwnd == g_main_ctx.hwnd)
            target = realm->main_window.get();
        else
            for (const auto &window : realm->windows)
                if (window->hwnd == hwnd && !window->closed) target = window.get();
        if (target && !target->call(key, invoke)) realm->stop();
    }
}

void LuaRealmManager::call_atkey(const LuaKeyEventArgs &args, HWND hwnd)
{
    if (!has_realms()) return;
    LuaThread::post([args, hwnd] {
        call_window_event(hwnd, REG_ATKEY, [&args](lua_State *l) { return invoke_key_callback(l, args); });
    });
}

void LuaRealmManager::call_atmouse(const LuaMouseEventArgs &args, HWND hwnd)
{
    if (!has_realms()) return;
    LuaThread::post([args, hwnd] {
        call_window_event(hwnd, REG_ATMOUSE, [&args](lua_State *l) { return invoke_mouse_callback(l, args); });
    });
}

bool invoke_callbacks_with_key_impl(
    const LuaRealm *lua, const std::function<int(lua_State *)> &function, LuaRealmManager::callback_key key)
{
    need(LuaThread::is_current(), "not on Lua thread");

    lua_State *L = lua->l();

    const auto top = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, key);
    if (lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        return true;
    }

    const lua_Integer n = luaL_len(L, -1);

    for (lua_Integer i = 0; i < n; i++)
    {
        lua_pushinteger(L, 1 + i);
        lua_gettable(L, -2);
        if (function(L))
        {
            const char *str = lua_tostring(L, -1);
            const std::string message = str ? str : "Lua callback failed with a non-string error object";
            lua->print(lua, message + "\r\n");
            g_view_logger->info("Lua error: {}", message);
            lua_settop(L, top);
            return false;
        }
    }
    lua_pop(L, 1);
    return true;
}

bool LuaRealmManager::call_by_key(
    const LuaRealm *lua, const callback_key key, const std::function<int(lua_State *)> &function)
{
    return invoke_callbacks_with_key_impl(lua, function, key);
}

void LuaRealmManager::call_by_key(callback_key key, const std::function<int(lua_State *)> &function)
{
    const auto realms = this->realms();
    for (const auto &realm : realms)
    {
        if (!realm->is_stopping && !invoke_callbacks_with_key_impl(realm.get(), function, key)) realm->stop();
    }
}

void LuaRealm::register_or_unregister_function(const uint8_t callback_key)
{
    lua_State *state = l();
    const auto key = static_cast<LuaRealmManager::callback_key>(callback_key);

    if (lua_toboolean(state, 2))
    {
        lua_pop(state, 1);
        unregister_function(state, key);
        LuaRealmManager::instance().m_callback_counts[key]--;
    }
    else
    {
        if (lua_gettop(state) == 2) lua_pop(state, 1);
        register_function(state, key);
        LuaRealmManager::instance().m_callback_counts[key]++;
    }
}

std::string LuaRealm::query_hint(const std::string &name)
{
    if (m_hints.contains(name)) return m_hints.at(name);
    return LUA_HINTS.at(name).first;
}

std::expected<void, std::string> LuaRealm::try_set_hint(const std::string &name, const std::string &value)
{
    if (auto result = lua_check_hint(name, value); !result) return result;

    m_hints[name] = value;
    return {};
}
