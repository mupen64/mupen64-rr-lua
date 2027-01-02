/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include <Common/IOUtils.hpp>
#include "Main.hpp"
#include <WinDarkMode.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <sol/sol.hpp>
#include <vector>
#include <lua/LuaWindow.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
#include <lua/LuaValues.hpp>
#include <components/HotkeyTracker.hpp>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace
{
constexpr const char *WINDOW_MT = "Mupen.Window";
constexpr const wchar_t *WINDOW_CLASS = L"MupenLuaWindow";

std::string_view anchor_side(std::string_view anchor)
{
    if (anchor.ends_with("_full")) anchor.remove_suffix(5);
    return anchor;
}

LuaWindow *check_window(const sol::object &self, bool allow_closed = false)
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

sol::object get_window(lua_State *L, LuaWindow *window)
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

sol::table window_callbacks(const sol::object &self)
{
    auto *L = self.lua_state();
    self.push();
    lua_getuservalue(L, -1);
    const sol::table callbacks(L, -1);
    lua_pop(L, 2);
    return callbacks;
}

void subscribe(const sol::object &self, const sol::function &callback, const sol::object &remove, uint8_t key)
{
    // sol accepts nil for function parameters.
    if (!callback.valid()) throw sol::error("expected a function");

    const auto type = remove.get_type();
    const bool unregister = remove.valid() && (type != sol::type::boolean || remove.as<bool>());
    check_window(self, key == LuaRealmManager::REG_CLOSED && unregister);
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

sol::table size(const sol::object &self)
{
    auto *window = check_window(self);
    RECT rect{};
    if (!GetClientRect(window->hwnd, &rect)) throw sol::error("failed to query window size");
    return sol::state_view(self.lua_state())
        .create_table_with("x", rect.right - rect.left, "y", rect.bottom - rect.top);
}

sol::table mouse_position(const sol::object &self)
{
    auto *window = check_window(self);
    POINT position{};
    if (!GetCursorPos(&position) || !ScreenToClient(window->hwnd, &position))
        throw sol::error("failed to query mouse position");
    return sol::state_view(self.lua_state()).create_table_with("x", position.x, "y", position.y);
}

void resize(const sol::object &self, lua_Integer requested_width, lua_Integer requested_height)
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

bool window_option(const sol::table &options, const char *name, bool fallback)
{
    const sol::object value = options[name];
    if (!value.valid()) return fallback;
    if (value.get_type() != sol::type::boolean) throw sol::error(std::string(name) + " must be a boolean");
    return value.as<bool>();
}
} // namespace

bool LuaWindow::call(
    uint8_t key, const std::function<sol::protected_function_result(const sol::main_protected_function &)> &invoke)
{
    if (closed && key != LuaRealmManager::REG_CLOSED) return true;
    auto *L = realm->l();
    lua_rawgetp(L, LUA_REGISTRYINDEX, this);
    const sol::object self(L, -1);
    lua_pop(L, 1);
    if (!self.valid()) return true;

    const auto callbacks = window_callbacks(self).raw_get<sol::optional<sol::table>>(key);
    if (!callbacks) return true;
    const auto count = callbacks->size();
    std::vector<sol::main_protected_function> snapshot;
    snapshot.reserve(count);
    // Without an explicit handler, sol looks one up in _G. This runs outside a protected call, so a script's strict
    // __index metamethod could raise an unprotected error there.
    const sol::reference handler = sol::make_object(
        L, &sol::c_call<decltype(&sol::default_traceback_error_handler), &sol::default_traceback_error_handler>);
    for (size_t i = 1; i <= count; ++i) snapshot.emplace_back(L, callbacks->raw_get<sol::main_object>(i), handler);

    auto *previous = realm->active_renderer;
    realm->active_renderer = renderer ? renderer.get() : &realm->renderer;
    bool success = true;
    for (const auto &callback : snapshot)
    {
        if (closed && key != LuaRealmManager::REG_CLOSED) break;
        const auto result = invoke(callback);
        if (result.valid()) continue;
        auto message = LuaCore::error_message(result);
        if (message.empty()) message = "Lua window callback failed";
        realm->print(realm, message + "\r\n");
        g_view_logger->info("Lua error: {}", message);
        success = false;
        break;
    }
    realm->active_renderer = previous;
    return success;
}

void LuaWindow::reposition()
{
    if (closed) return;
    LuaThread::on_ui([&] {
        if (updating_anchor || anchor.empty() || IsIconic(hwnd) || IsZoomed(hwnd) || IsIconic(g_main_ctx.hwnd)) return;
        RECT main_rect{}, rect{};
        if (!GetWindowRect(g_main_ctx.hwnd, &main_rect) || !GetWindowRect(hwnd, &rect)) return;

        const auto side = anchor_side(anchor);
        int width = rect.right - rect.left, height = rect.bottom - rect.top;
        if (anchor.ends_with("_full"))
        {
            if (side == "left" || side == "right")
                height = main_rect.bottom - main_rect.top;
            else
                width = main_rect.right - main_rect.left;
        }
        int x = main_rect.left, y = main_rect.top;
        if (side == "right") x = main_rect.right;
        if (side == "left") x -= width;
        if (side == "bottom") y = main_rect.bottom;
        if (side == "top") y -= height;
        const bool same_size = width == rect.right - rect.left && height == rect.bottom - rect.top;
        if (rect.left == x && rect.top == y && same_size) return;

        updating_anchor = true;
        SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE | (same_size ? SWP_NOSIZE : 0));
        updating_anchor = false;
    });
}

void LuaWindow::move_group()
{
    if (closed || !renderer || !renderer->gdi_back_dc) return;
    const auto size = renderer->dc_size;
    LuaThread::on_ui([&] {
        if (updating_anchor || anchor.empty() || IsIconic(hwnd) || IsZoomed(hwnd) || IsIconic(g_main_ctx.hwnd)) return;

        RECT main_rect{}, rect{}, client_rect{};
        if (!GetWindowRect(g_main_ctx.hwnd, &main_rect) || !GetWindowRect(hwnd, &rect) ||
            !GetClientRect(hwnd, &client_rect))
            return;

        if (static_cast<UINT32>(client_rect.right - client_rect.left) != size.width ||
            static_cast<UINT32>(client_rect.bottom - client_rect.top) != size.height)
            return;

        const auto side = anchor_side(anchor);
        int x = rect.left, y = rect.top;
        if (side == "right") x -= main_rect.right - main_rect.left;
        if (side == "left") x += rect.right - rect.left;
        if (side == "bottom") y -= main_rect.bottom - main_rect.top;
        if (side == "top") y += rect.bottom - rect.top;
        if (x == main_rect.left && y == main_rect.top) return;

        SetWindowPos(g_main_ctx.hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    });
}

bool LuaWindow::close()
{
    if (closed) return true;
    closed = true;
    if (renderer)
    {
        renderer->pre_shutdown();
        LuaThread::on_ui([&] { ShowWindow(hwnd, SW_HIDE); });
    }
    return call(LuaRealmManager::REG_CLOSED, [](const sol::main_protected_function &callback) { return callback(); });
}

LRESULT CALLBACK LuaWindow::wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    auto *window = reinterpret_cast<LuaWindow *>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE)
    {
        window = static_cast<LuaWindow *>(reinterpret_cast<CREATESTRUCTW *>(lparam)->lpCreateParams);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (!window) return DefWindowProcW(hwnd, msg, wparam, lparam);

    const auto dispatch = [window](auto func) {
        LuaThread::post([owner = window->owner, window, func] {
            const auto realm = owner.lock();
            if (!realm || realm->is_stopping) return;
            for (const auto &active : realm->windows)
            {
                if (active.get() == window && !active->closed)
                {
                    func(*active);
                    return;
                }
            }
        });
    };

    switch (msg)
    {
    case WM_NCDESTROY:
        handle_lua_window_events(hwnd, msg, wparam, lparam);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
        [[fallthrough]];
    case WM_CLOSE:
        if (msg == WM_NCDESTROY || window->closable)
            dispatch([](LuaWindow &window) {
                if (!window.close()) window.realm->stop();
            });
        if (msg == WM_CLOSE) return 0;
        break;
    case WM_CHAR:
        handle_lua_window_events(hwnd, msg, wparam, lparam);
        return 0;
    case WM_MOVE:
        if (!window->updating_anchor) dispatch([](LuaWindow &window) { window.move_group(); });
        break;
    case WM_EXITSIZEMOVE:
        dispatch([](LuaWindow &window) { window.reposition(); });
        break;
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED && !window->updating_anchor)
        {
            RECT rect{};
            GetClientRect(hwnd, &rect);
            dispatch([rect](LuaWindow &window) {
                window.renderer->resize(rect.right - rect.left, rect.bottom - rect.top);
                window.reposition();
            });
        }
        break;
    default:
        handle_lua_window_events(hwnd, msg, wparam, lparam);
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

namespace LuaCore::Window
{
void register_types(lua_State *L)
{
    luaL_newmetatable(L, WINDOW_MT);
    sol::table metatable(L, -1);
    lua_pop(L, 1);

    const auto bind_event = [&](const char *name, uint8_t key) {
        metatable.set_function(name, [key](const sol::object &self, const sol::function &callback,
                                         const sol::object &remove) { subscribe(self, callback, remove, key); });
    };
    bind_event("atpaint", LuaRealmManager::REG_ATPAINT);
    bind_event("atkey", LuaRealmManager::REG_ATKEY);
    bind_event("atmouse", LuaRealmManager::REG_ATMOUSE);
    bind_event("closed", LuaRealmManager::REG_CLOSED);
    metatable.set_function("resize", resize);
    metatable.set_function("size", size);
    metatable.set_function("mouse_position", mouse_position);
    metatable["__index"] = metatable;
    metatable["__metatable"] = "Window";
}

sol::object main(sol::this_state state)
{
    auto *realm = LuaRealmManager::instance().get_by_state(state);
    if (!realm->main_window)
    {
        realm->main_window = std::make_unique<LuaWindow>();
        realm->main_window->realm = realm;
        realm->main_window->hwnd = g_main_ctx.hwnd;
    }
    return get_window(state, realm->main_window.get());
}

sol::object create(const sol::table &options)
{
    const sol::object id_value = options["id"];
    if (id_value.get_type() != sol::type::string) throw sol::error("id must be a string");
    const auto id = id_value.as<std::string>();
    if (id.empty() || id.find('\0') != std::string::npos)
        throw sol::error("id must be nonempty and contain no NUL bytes");
    auto *realm = LuaRealmManager::instance().get_by_state(options.lua_state());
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
} // namespace LuaCore::Window
