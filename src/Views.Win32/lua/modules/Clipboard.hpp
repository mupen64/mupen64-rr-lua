/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <algorithm>
#include <cstring>
#include <lua.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <Common/IOUtils.hpp>
#include <Common.Views/LuaHelpers.hpp>

#include "Main.hpp"

namespace LuaCore::Clipboard
{
const std::vector<std::pair<std::string, int32_t>> KNOWN_TYPES = {{"text", CF_UNICODETEXT}};

static int32_t validate_type(lua_State *L, const std::string &type)
{
    const auto it = std::ranges::find_if(KNOWN_TYPES, [&](const auto &pair) { return pair.first == type; });
    if (it == KNOWN_TYPES.end())
    {
        luaL_error(L, "Unknown clipboard type: %s", type.c_str());
    }
    return it->second;
}

static int get(lua_State *L)
{
    const auto type = luaL_checkstlstring(L, 1);

    const int32_t clipboard_type = validate_type(L, type);

    if (!IsClipboardFormatAvailable(clipboard_type))
    {
        lua_pushnil(L);
        return 1;
    }

    if (!OpenClipboard(nullptr))
    {
        lua_pushnil(L);
        return 1;
    }

    const HANDLE data = GetClipboardData(clipboard_type);
    if (!data)
    {
        CloseClipboard();
        lua_pushnil(L);
        return 1;
    }

    const void *cb_data = GlobalLock(data);
    if (!cb_data)
    {
        CloseClipboard();
        lua_pushnil(L);
        return 1;
    }

    const std::wstring_view buffer(static_cast<const wchar_t *>(cb_data), GlobalSize(data) / sizeof(wchar_t));
    const auto terminator = buffer.find(L'\0');
    const auto text = IOUtils::to_utf8_string(buffer.substr(0, terminator));

    GlobalUnlock(data);
    CloseClipboard();

    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

static int get_content_type(lua_State *L)
{
    for (const auto &[name, id] : KNOWN_TYPES)
    {
        if (!IsClipboardFormatAvailable(id))
        {
            continue;
        }

        lua_pushstring(L, name.c_str());
        return 1;
    }

    lua_pushnil(L);
    return 1;
}

static int set(lua_State *L)
{
    const auto type = luaL_checkstlstring(L, 1);

    const int32_t clipboard_type = validate_type(L, type);

    const auto text = luaL_checkstlstring(L, 2);
    const auto wide_text = IOUtils::to_wide_string(text);
    if (!text.empty() && wide_text.empty())
    {
        lua_pushboolean(L, false);
        return 1;
    }

    const size_t size = (wide_text.size() + 1) * sizeof(wchar_t);
    const HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!data)
    {
        lua_pushboolean(L, false);
        return 1;
    }

    void *buffer = GlobalLock(data);
    if (!buffer)
    {
        GlobalFree(data);
        lua_pushboolean(L, false);
        return 1;
    }

    std::memcpy(buffer, wide_text.c_str(), size);
    GlobalUnlock(data);

    if (!OpenClipboard(g_main_ctx.hwnd))
    {
        GlobalFree(data);
        lua_pushboolean(L, false);
        return 1;
    }

    const bool success = EmptyClipboard() && SetClipboardData(clipboard_type, data);
    CloseClipboard();

    if (!success) GlobalFree(data);
    lua_pushboolean(L, success);
    return 1;
}

static int clear(lua_State *L)
{
    if (!OpenClipboard(g_main_ctx.hwnd))
    {
        lua_pushboolean(L, false);
        return 1;
    }

    if (!EmptyClipboard())
    {
        CloseClipboard();
        lua_pushboolean(L, false);
        return 1;
    }

    CloseClipboard();

    lua_pushboolean(L, true);
    return 1;
}

} // namespace LuaCore::Clipboard
