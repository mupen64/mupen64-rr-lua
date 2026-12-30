/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/modules/Win32Window.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include <sol/sol.hpp>

#include <WinDarkMode.h>

#include <Common.Win32/Common.hpp>
#include <Common/IOUtils.hpp>

#include <Common.Views/Lua/CallbackKey.hpp>

#include "Main.hpp"
#include <components/HotkeyTracker.hpp>
#include <lua/LuaRealm.hpp>
#include <lua/LuaRenderer.hpp>
#include <lua/LuaThread.hpp>
#include <lua/LuaWindow.hpp>

static constexpr const wchar_t *WINDOW_CLASS = L"MupenLuaWindow";

static bool window_option(const sol::table &options, const char *name, bool fallback)
{
    const sol::object value = options[name];
    if (!value.valid()) return fallback;
    if (value.get_type() != sol::type::boolean) throw sol::error(std::string(name) + " must be a boolean");
    return value.as<bool>();
}

Win32Window::Win32Window(LuaRealm &realm) : m_realm(realm)
{
}

void Win32Window::stop()
{
    m_stopped = true;
}

LuaWindow *Win32Window::check_window(const sol::object &self, bool allow_closed)
{
    auto *L = self.lua_state();
    self.push();
    const auto *value = static_cast<LuaWindow **>(luaL_testudata(L, -1, WINDOW_MT));
    lua_pop(L, 1);
    if (!value) throw sol::error("expected a Window");
    auto *window = *value;
    if (window->closed && !allow_closed) throw sol::error("window is closed");
    return window;
}

sol::object Win32Window::get_window(lua_State *L, LuaWindow *window)
{
    lua_rawgetp(L, LUA_REGISTRYINDEX, window);
    if (lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        auto **value = static_cast<LuaWindow **>(lua_newuserdata(L, sizeof(LuaWindow *)));
        *value = window;
        luaL_setmetatable(L, WINDOW_MT);
        lua_newtable(L);
        lua_setuservalue(L, -2);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, LUA_REGISTRYINDEX, window);
    }
    const sol::object self(L, -1);
    lua_pop(L, 1);
    return self;
}

void Win32Window::subscribe(
    const sol::object &self, const sol::function &callback, const sol::object &remove, uint8_t key)
{
    // sol accepts nil for function parameters.
    if (!callback.valid()) throw sol::error("expected a function");

    const auto type = remove.get_type();
    const bool unregister = remove.valid() && (type != sol::type::boolean || remove.as<bool>());
    check_window(self, key == LuaCore::REG_CLOSED && unregister);
    auto callbacks = window_callbacks(self);
    auto list = callbacks.raw_get<sol::optional<sol::table>>(key);
    if (!list)
    {
        list = sol::state_view(self.lua_state()).create_table();
        callbacks.raw_set(key, *list);
    }
    const auto count = list->size();
    if (unregister)
    {
        for (size_t i = 1; i <= count; ++i)
        {
            if (list->raw_get<sol::function>(i) != callback) continue;
            for (size_t j = i; j < count; ++j) list->raw_set(j, list->raw_get<sol::function>(j + 1));
            list->raw_set(count, sol::lua_nil);
            return;
        }
        throw sol::error("callback is not registered on this window");
    }
    list->raw_set(count + 1, callback);
}

void Win32Window::atpaint(const sol::object &self, const sol::function &callback, const sol::object &remove)
{
    subscribe(self, callback, remove, LuaCore::REG_ATPAINT);
}

void Win32Window::atkey(const sol::object &self, const sol::function &callback, const sol::object &remove)
{
    subscribe(self, callback, remove, LuaCore::REG_ATKEY);
}

void Win32Window::atmouse(const sol::object &self, const sol::function &callback, const sol::object &remove)
{
    subscribe(self, callback, remove, LuaCore::REG_ATMOUSE);
}

void Win32Window::closed(const sol::object &self, const sol::function &callback, const sol::object &remove)
{
    subscribe(self, callback, remove, LuaCore::REG_CLOSED);
}

sol::table Win32Window::size(const sol::object &self)
{
    auto *window = check_window(self);
    RECT rect{};
    if (!GetClientRect(window->hwnd, &rect)) throw sol::error("failed to query window size");
    return sol::state_view(self.lua_state())
        .create_table_with("x", rect.right - rect.left, "y", rect.bottom - rect.top);
}

sol::table Win32Window::mouse_position(const sol::object &self)
{
    auto *window = check_window(self);
    POINT position{};
    if (!GetCursorPos(&position) || !ScreenToClient(window->hwnd, &position))
        throw sol::error("failed to query mouse position");
    return sol::state_view(self.lua_state()).create_table_with("x", position.x, "y", position.y);
}

void Win32Window::resize(const sol::object &self, lua_Integer requested_width, lua_Integer requested_height)
{
    auto *window = check_window(self);
    const auto width = std::clamp<lua_Integer>(requested_width, 1, 32767);
    const auto height = std::clamp<lua_Integer>(requested_height, 1, 32767);

    const bool success = LuaThread::on_ui([&] {
        RECT client_rect{}, window_rect{};
        GetClientRect(window->hwnd, &client_rect);
        GetWindowRect(window->hwnd, &window_rect);
        const auto frame_width = (window_rect.right - window_rect.left) - (client_rect.right - client_rect.left);
        const auto frame_height = (window_rect.bottom - window_rect.top) - (client_rect.bottom - client_rect.top);
        const bool previous = window->updating_anchor;
        window->updating_anchor = true;
        const bool resized = SetWindowPos(window->hwnd, nullptr, 0, 0, static_cast<int>(width) + frame_width,
            static_cast<int>(height) + frame_height, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE);
        window->updating_anchor = previous;
        return resized;
    });
    if (!success) throw sol::error("failed to resize window");
    RECT rect{};
    if (window->renderer && GetClientRect(window->hwnd, &rect))
        window->renderer->resize(rect.right - rect.left, rect.bottom - rect.top);
    window->reposition();
}

sol::object Win32Window::main(sol::this_state state)
{
    // Finalizers can call in after the script has stopped.
    if (m_stopped) throw sol::error("the script has stopped");
    if (!m_realm.main_window)
    {
        m_realm.main_window = std::make_unique<LuaWindow>();
        m_realm.main_window->realm = &m_realm;
        m_realm.main_window->hwnd = g_main_ctx.hwnd;
    }
    return get_window(state, m_realm.main_window.get());
}

sol::object Win32Window::create(const sol::table &options)
{
    const sol::object id_value = options["id"];
    if (id_value.get_type() != sol::type::string) throw sol::error("id must be a string");
    const auto id = id_value.as<std::string>();
    if (id.empty() || id.find('\0') != std::string::npos)
        throw sol::error("id must be nonempty and contain no NUL bytes");
    auto *realm = &m_realm;
    if (realm->is_stopping) throw sol::error("cannot create windows while the script is stopping");
    for (const auto &window : realm->windows)
        if (window->id == id) throw sol::error("window id already exists: " + id);

    const sol::object anchor_value = options["anchor"];
    const std::string anchor = anchor_value.valid() ? anchor_value.as<const char *>() : "";
    const auto side = anchor_side(anchor);
    if (!anchor.empty() && side != "left" && side != "right" && side != "top" && side != "bottom")
        throw sol::error("invalid anchor");
    const sol::table dimensions = options["size"];
    const auto width = std::clamp<lua_Integer>(dimensions.get<lua_Integer>("x"), 1, 32767);
    const auto height = std::clamp<lua_Integer>(dimensions.get<lua_Integer>("y"), 1, 32767);

    const bool minimizable = window_option(options, "minimizable", true);
    const bool maximizable = window_option(options, "maximizable", false);
    const bool closable = window_option(options, "closable", true);

    auto window = std::make_unique<LuaWindow>();
    window->realm = realm;
    window->owner = realm->weak_from_this();
    window->id = id;
    window->anchor = anchor;
    window->closable = closable;
    window->renderer = std::make_unique<LuaRenderer>();

    window->hwnd = LuaThread::on_ui([&]() -> HWND {
        WNDCLASSW wc{};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = LuaWindow::wndproc;
        wc.hInstance = g_main_ctx.hinst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        wc.lpszClassName = WINDOW_CLASS;
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return nullptr;

        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | (minimizable ? WS_MINIMIZEBOX : 0) |
                            (maximizable ? WS_MAXIMIZEBOX : 0);
        RECT rect{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        AdjustWindowRect(&rect, style, FALSE);
        const auto hwnd = CreateWindowExW(0, WINDOW_CLASS, IOUtils::to_wide_string(window->id).c_str(), style,
            CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top, g_main_ctx.hwnd, nullptr,
            g_main_ctx.hinst, window.get());
        if (!hwnd) return nullptr;
        WinDarkMode::attach(hwnd, {.is_dialog = false});
        HotkeyTracker::attach(hwnd, "window.lua." + window->id);
        if (!closable) EnableMenuItem(GetSystemMenu(hwnd, FALSE), SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
        return hwnd;
    });
    if (!window->hwnd) throw sol::error("failed to create Lua window");
    auto *result = window.get();
    realm->windows.push_back(std::move(window));
    result->reposition();
    result->renderer->initialize(result->hwnd);
    auto self = get_window(options.lua_state(), result);
    LuaThread::on_ui([&] { ShowWindow(result->hwnd, SW_SHOWNOACTIVATE); });
    return self;
}
