/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include "lua/LuaTypes.hpp"
#include "lua/LuaThread.hpp"
#include "Common.Views/Lua/Values.hpp"
#include "lua/LuaWindow.hpp"
#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <sol/sol.hpp>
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

void LuaRealmManager::call_window_message(void *wnd, unsigned int msg, std::uintptr_t w, std::intptr_t l)
{
    if (m_callback_counts[REG_WINDOWMESSAGE] == 0) return;

    LuaThread::post([=] {
        LuaRealmManager::instance().call_by_key(REG_WINDOWMESSAGE, [=](const auto &fn) {
            return fn(reinterpret_cast<lua_Integer>(wnd), msg, static_cast<lua_Integer>(w), l);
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
    controllers.last[index].store(*input);
    if (m_callback_counts[REG_ATINPUT] == 0) return;

    LuaThread::invoke([&] {
        if (m_callback_counts[REG_ATINPUT] == 0) return;
        call_by_key(REG_ATINPUT, [index](const auto &fn) { return fn(index); });
        ++controllers.input_count;

        if (controllers.overridden[index])
        {
            *input = controllers.overrides[index];
            controllers.last[index].store(*input);
            controllers.overridden[index] = false;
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
        LuaRealmManager::instance().call_by_key(
            REG_ATWARPMODIFYSTATUSCHANGED, [status](const auto &fn) { return fn(status); });
    });
}

static void call_window_event(HWND hwnd, uint8_t key, const LuaRealmManager::Invoke &invoke)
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
        call_window_event(hwnd, REG_ATKEY, [&args](const auto &fn) {
            sol::state_view lua(fn.lua_state());
            auto event = lua.create_table();
            if (args.keycode) event["keycode"] = *args.keycode;
            if (args.keycode2) event["keycode2"] = *args.keycode2;
            if (args.pressed) event["pressed"] = *args.pressed;
            if (args.text) event["text"] = *args.text;
            event["ctrl"] = args.ctrl;
            event["alt"] = args.alt;
            event["shift"] = args.shift;
            event["meta"] = args.meta;
            event["repeat"] = args.repeat;
            return fn(event);
        });
    });
}

void LuaRealmManager::call_atmouse(const LuaMouseEventArgs &args, HWND hwnd)
{
    if (!has_realms()) return;
    LuaThread::post([args, hwnd] {
        call_window_event(hwnd, REG_ATMOUSE, [&args](const auto &fn) {
            sol::state_view lua(fn.lua_state());
            auto event = lua.create_table();
            event["x"] = args.x;
            event["y"] = args.y;
            event["ctrl"] = args.ctrl;
            event["alt"] = args.alt;
            event["shift"] = args.shift;
            event["meta"] = args.meta;
            if (args.x_wheel) event["x_wheel"] = *args.x_wheel;
            if (args.y_wheel) event["y_wheel"] = *args.y_wheel;
            if (args.button) event["button"] = *args.button;
            if (args.pressed) event["pressed"] = *args.pressed;
            if (args.double_click) event["double_click"] = *args.double_click;
            if (args.triple_click) event["triple_click"] = *args.triple_click;
            return fn(event);
        });
    });
}

bool LuaRealmManager::call_by_key(LuaRealm *realm, callback_key key, const Invoke &invoke)
{
    need(LuaThread::is_current(), "not on Lua thread");
    const auto it = realm->m_handlers.find(key);
    if (it == realm->m_handlers.end()) return true;

    // Handlers can subscribe or unsubscribe while the event is being dispatched.
    const auto handlers = it->second;
    for (const auto &fn : handlers)
    {
        const auto result = invoke(*fn);
        if (result.valid()) continue;

        const auto message = LuaCore::error_message(result);
        realm->print_line(message);
        g_view_logger->info("Lua error: {}", message);
        return false;
    }
    return true;
}

void LuaRealmManager::call_by_key(callback_key key, const Invoke &invoke)
{
    const auto realms = this->realms();
    for (const auto &realm : realms)
    {
        if (!realm->is_stopping && !call_by_key(realm.get(), key, invoke)) realm->stop();
    }
}

void LuaRealm::subscribe(LuaCore::CallbackKey key, sol::main_protected_function function, bool unregister)
{
    if (m_stopped) throw sol::error("the script has stopped");

    auto &handlers = m_handlers[key];
    auto &count = LuaRealmManager::instance().m_callback_counts[key];
    if (unregister)
    {
        const auto it = std::ranges::find_if(handlers, [&](const auto &entry) { return *entry == function; });
        if (it == handlers.end()) throw sol::error("unregister_function: not found function");
        handlers.erase(it);
        --count;
    }
    else
    {
        handlers.push_back(std::make_shared<sol::main_protected_function>(std::move(function)));
        ++count;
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
