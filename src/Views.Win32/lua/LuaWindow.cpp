/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Main.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <sol/sol.hpp>
#include <vector>
#include <lua/LuaWindow.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
#include <Common.Views/Lua/Values.hpp>
#include <string_view>

std::string_view anchor_side(std::string_view anchor)
{
    if (anchor.ends_with("_full")) anchor.remove_suffix(5);
    return anchor;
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
        realm->print_line(message);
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
