/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Views/LuaHelpers.hpp"
#include <Common/IOUtils.hpp>
#include "Main.hpp"
#include <WinDarkMode.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <lua.hpp>
#include <lua/LuaWindow.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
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

LuaWindow *check_window(lua_State *L, bool allow_closed = false)
{
    auto *window = *static_cast<LuaWindow **>(luaL_checkudata(L, 1, WINDOW_MT));
    if (window->closed && !allow_closed) luaL_error(L, "window is closed");
    return window;
}

void push_window(lua_State *L, LuaWindow *window)
{
    lua_rawgetp(L, LUA_REGISTRYINDEX, window);
    if (!lua_isnil(L, -1)) return;
    lua_pop(L, 1);
    auto **value = static_cast<LuaWindow **>(lua_newuserdata(L, sizeof(LuaWindow *)));
    *value = window;
    luaL_setmetatable(L, WINDOW_MT);
    lua_newtable(L);
    lua_setuservalue(L, -2);
    lua_pushvalue(L, -1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, window);
}

int subscribe(lua_State *L, uint8_t key)
{
    check_window(L, key == LuaRealmManager::REG_CLOSED && lua_toboolean(L, 3));
    luaL_checktype(L, 2, LUA_TFUNCTION);
    const bool unregister = lua_toboolean(L, 3);
    lua_getuservalue(L, 1);
    lua_rawgeti(L, -1, key);
    if (lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, key);
    }
    const auto count = lua_rawlen(L, -1);
    if (unregister)
    {
        for (size_t i = 1; i <= count; ++i)
        {
            lua_rawgeti(L, -1, i);
            const bool match = lua_rawequal(L, -1, 2);
            lua_pop(L, 1);
            if (!match) continue;
            for (size_t j = i; j < count; ++j)
            {
                lua_rawgeti(L, -1, j + 1);
                lua_rawseti(L, -2, j);
            }
            lua_pushnil(L);
            lua_rawseti(L, -2, count);
            return 0;
        }
        return luaL_error(L, "callback is not registered on this window");
    }
    lua_pushvalue(L, 2);
    lua_rawseti(L, -2, count + 1);
    return 0;
}

int atpaint(lua_State *L)
{
    return subscribe(L, LuaRealmManager::REG_ATPAINT);
}
int atkey(lua_State *L)
{
    return subscribe(L, LuaRealmManager::REG_ATKEY);
}
int atmouse(lua_State *L)
{
    return subscribe(L, LuaRealmManager::REG_ATMOUSE);
}
int closed(lua_State *L)
{
    return subscribe(L, LuaRealmManager::REG_CLOSED);
}

int size(lua_State *L)
{
    auto *window = check_window(L);
    RECT rect{};
    if (!GetClientRect(window->hwnd, &rect)) return luaL_error(L, "failed to query window size");
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, rect.right - rect.left);
    lua_setfield(L, -2, "x");
    lua_pushinteger(L, rect.bottom - rect.top);
    lua_setfield(L, -2, "y");
    return 1;
}

int mouse_position(lua_State *L)
{
    auto *window = check_window(L);
    POINT position{};
    if (!GetCursorPos(&position) || !ScreenToClient(window->hwnd, &position))
        return luaL_error(L, "failed to query mouse position");
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, position.x);
    lua_setfield(L, -2, "x");
    lua_pushinteger(L, position.y);
    lua_setfield(L, -2, "y");
    return 1;
}

int resize(lua_State *L)
{
    auto *window = check_window(L);
    const auto width = std::clamp<lua_Integer>(luaL_checkinteger(L, 2), 1, 32767);
    const auto height = std::clamp<lua_Integer>(luaL_checkinteger(L, 3), 1, 32767);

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
    if (!success) return luaL_error(L, "failed to resize window");
    RECT rect{};
    if (window->renderer && GetClientRect(window->hwnd, &rect))
        window->renderer->resize(rect.right - rect.left, rect.bottom - rect.top);
    window->reposition();
    return 0;
}

bool window_option(lua_State *L, const char *name, bool fallback)
{
    lua_getfield(L, 1, name);
    const bool value = lua_isnil(L, -1) ? fallback : luaL_checkboolean(L, -1);
    lua_pop(L, 1);
    return value;
}
} // namespace

bool LuaWindow::call(uint8_t key, const std::function<int(lua_State *)> &invoke)
{
    if (closed && key != LuaRealmManager::REG_CLOSED) return true;
    auto *L = realm->l();
    const int top = lua_gettop(L);
    lua_rawgetp(L, LUA_REGISTRYINDEX, this);
    if (lua_isnil(L, -1))
    {
        lua_settop(L, top);
        return true;
    }
    lua_getuservalue(L, -1);
    lua_rawgeti(L, -1, key);
    if (lua_isnil(L, -1))
    {
        lua_settop(L, top);
        return true;
    }
    const auto count = lua_rawlen(L, -1);
    lua_newtable(L);
    for (size_t i = 1; i <= count; ++i)
    {
        lua_rawgeti(L, -2, i);
        lua_rawseti(L, -2, i);
    }
    auto *previous = realm->active_renderer;
    realm->active_renderer = renderer ? renderer.get() : &realm->renderer;
    bool success = true;
    for (size_t i = 1; i <= count && (!closed || key == LuaRealmManager::REG_CLOSED); ++i)
    {
        lua_rawgeti(L, -1, i);
        if (invoke(L) == LUA_OK) continue;
        const char *error = lua_tostring(L, -1);
        const std::string message = error ? error : "Lua window callback failed";
        realm->print(realm, message + "\r\n");
        g_view_logger->info("Lua error: {}", message);
        success = false;
        break;
    }
    realm->active_renderer = previous;
    lua_settop(L, top);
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
    return call(LuaRealmManager::REG_CLOSED, [](lua_State *L) { return lua_pcall(L, 0, 0, 0); });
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
    static const luaL_Reg methods[] = {{"atpaint", atpaint}, {"atkey", atkey}, {"atmouse", atmouse}, {"closed", closed},
        {"resize", resize}, {"size", size}, {"mouse_position", mouse_position}, {nullptr, nullptr}};
    luaL_newmetatable(L, WINDOW_MT);
    luaL_setfuncs(L, methods, 0);
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    lua_pushliteral(L, "Window");
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);
}

int main(lua_State *L)
{
    auto *realm = LuaRealmManager::instance().get_by_state(L);
    if (!realm->main_window)
    {
        realm->main_window = std::make_unique<LuaWindow>();
        realm->main_window->realm = realm;
        realm->main_window->hwnd = g_main_ctx.hwnd;
    }
    push_window(L, realm->main_window.get());
    return 1;
}

int create(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "id");
    luaL_checktype(L, -1, LUA_TSTRING);
    size_t id_length{};
    const char *id = lua_tolstring(L, -1, &id_length);
    luaL_argcheck(L, id_length > 0 && strlen(id) == id_length, 1, "id must be nonempty and contain no NUL bytes");
    auto *realm = LuaRealmManager::instance().get_by_state(L);
    if (realm->is_stopping) return luaL_error(L, "cannot create windows while the script is stopping");
    for (const auto &window : realm->windows)
        if (window->id == id) return luaL_error(L, "window id already exists: %s", id);
    lua_getfield(L, 1, "anchor");
    const char *anchor = lua_isnil(L, -1) ? "" : luaL_checkstring(L, -1);
    const auto side = anchor_side(anchor);
    luaL_argcheck(
        L, !*anchor || side == "left" || side == "right" || side == "top" || side == "bottom", 1, "invalid anchor");
    lua_getfield(L, 1, "size");
    luaL_checktype(L, -1, LUA_TTABLE);
    lua_getfield(L, -1, "x");
    const auto width = std::clamp<lua_Integer>(luaL_checkinteger(L, -1), 1, 32767);
    lua_getfield(L, -2, "y");
    const auto height = std::clamp<lua_Integer>(luaL_checkinteger(L, -1), 1, 32767);

    const bool minimizable = window_option(L, "minimizable", true);
    const bool maximizable = window_option(L, "maximizable", false);
    const bool closable = window_option(L, "closable", true);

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
    if (!window->hwnd)
    {
        window.reset();
        return luaL_error(L, "failed to create Lua window");
    }
    auto *result = window.get();
    realm->windows.push_back(std::move(window));
    result->reposition();
    result->renderer->initialize(result->hwnd);
    push_window(L, result);
    LuaThread::on_ui([&] { ShowWindow(result->hwnd, SW_SHOWNOACTIVATE); });
    return 1;
}
} // namespace LuaCore::Window
