/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/modules/Win32Clipboard.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <sol/sol.hpp>

#include <Common/IOUtils.hpp>
#include <Common.Views/Lua/Values.hpp>

#include "Main.hpp"

static const std::vector<std::pair<std::string, int32_t>> KNOWN_TYPES = {{"text", CF_UNICODETEXT}};

static int32_t validate_type(const std::string &type)
{
    const auto it = std::ranges::find_if(KNOWN_TYPES, [&](const auto &pair) { return pair.first == type; });
    if (it == KNOWN_TYPES.end())
    {
        throw sol::error("Unknown clipboard type: " + type);
    }
    return it->second;
}

sol::optional<std::string> Win32Clipboard::get(const std::string &type)
{
    const int32_t clipboard_type = validate_type(type);

    if (!IsClipboardFormatAvailable(clipboard_type))
    {
        return sol::nullopt;
    }

    if (!OpenClipboard(nullptr))
    {
        return sol::nullopt;
    }

    const HANDLE data = GetClipboardData(clipboard_type);
    if (!data)
    {
        CloseClipboard();
        return sol::nullopt;
    }

    const void *cb_data = GlobalLock(data);
    if (!cb_data)
    {
        CloseClipboard();
        return sol::nullopt;
    }

    const std::wstring_view buffer(static_cast<const wchar_t *>(cb_data), GlobalSize(data) / sizeof(wchar_t));
    const auto terminator = buffer.find(L'\0');
    const auto text = IOUtils::to_utf8_string(buffer.substr(0, terminator));

    GlobalUnlock(data);
    CloseClipboard();

    return text;
}

sol::optional<std::string> Win32Clipboard::get_content_type()
{
    for (const auto &[name, id] : KNOWN_TYPES)
    {
        if (!IsClipboardFormatAvailable(id))
        {
            continue;
        }

        return name;
    }

    return sol::nullopt;
}

bool Win32Clipboard::set(const std::string &type, sol::stack_object value)
{
    const std::string text = LuaCore::check_string(value);
    const int32_t clipboard_type = validate_type(type);

    const auto wide_text = IOUtils::to_wide_string(text);
    if (!text.empty() && wide_text.empty())
    {
        return false;
    }

    const size_t size = (wide_text.size() + 1) * sizeof(wchar_t);
    const HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!data)
    {
        return false;
    }

    void *buffer = GlobalLock(data);
    if (!buffer)
    {
        GlobalFree(data);
        return false;
    }

    std::memcpy(buffer, wide_text.c_str(), size);
    GlobalUnlock(data);

    if (!OpenClipboard(g_main_ctx.hwnd))
    {
        GlobalFree(data);
        return false;
    }

    const bool success = EmptyClipboard() && SetClipboardData(clipboard_type, data);
    CloseClipboard();

    if (!success) GlobalFree(data);
    return success;
}

bool Win32Clipboard::clear()
{
    if (!OpenClipboard(g_main_ctx.hwnd))
    {
        return false;
    }

    if (!EmptyClipboard())
    {
        CloseClipboard();
        return false;
    }

    CloseClipboard();

    return true;
}
