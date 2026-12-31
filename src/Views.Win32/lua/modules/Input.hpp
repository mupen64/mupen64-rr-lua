/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>
#include <lua/LuaValues.hpp>
#include <string>

#include <SDL3/SDL_keyboard.h>
#include <array>

#include <components/TextEditDialog.hpp>
#include <lua/LuaRealmManager.hpp>
#include "Main.hpp"

#include <lua/LuaThread.hpp>

namespace LuaCore::Input
{
const char *KeyName[256] = {
    NULL,
    "leftclick",
    "rightclick",
    NULL,
    "middleclick",
    NULL,
    NULL,
    NULL,
    "backspace",
    "tab",
    NULL,
    NULL,
    NULL,
    "enter",
    NULL,
    NULL,
    "shift",
    "control",
    "alt",
    "pause", // 0x10
    "capslock",
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    "escape",
    NULL,
    NULL,
    NULL,
    NULL,
    "space",
    "pageup",
    "pagedown",
    "end", // 0x20
    "home",
    "left",
    "up",
    "right",
    "down",
    NULL,
    NULL,
    NULL,
    NULL,
    "insert",
    "delete",
    NULL,
    "0",
    "1",
    "2",
    "3",
    "4",
    "5",
    "6",
    "7",
    "8",
    "9",
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    "A",
    "B",
    "C",
    "D",
    "E",
    "F",
    "G",
    "H",
    "I",
    "J",
    "K",
    "L",
    "M",
    "N",
    "O",
    "P",
    "Q",
    "R",
    "S",
    "T",
    "U",
    "V",
    "W",
    "X",
    "Y",
    "Z",
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    "numpad0",
    "numpad1",
    "numpad2",
    "numpad3",
    "numpad4",
    "numpad5",
    "numpad6",
    "numpad7",
    "numpad8",
    "numpad9",
    "numpad*",
    "numpad+",
    NULL,
    "numpad-",
    "numpad.",
    "numpad/",
    "F1",
    "F2",
    "F3",
    "F4",
    "F5",
    "F6",
    "F7",
    "F8",
    "F9",
    "F10",
    "F11",
    "F12",
    "F13",
    "F14",
    "F15",
    "F16",
    "F17",
    "F18",
    "F19",
    "F20",
    "F21",
    "F22",
    "F23",
    "F24",
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    "numlock",
    "scrolllock",
    NULL, // 0x92
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL, // 0xB9
    "semicolon",
    "plus",
    "comma",
    "minus",
    "period",
    "slash",
    "tilde",
    NULL, // 0xC1
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL, // 0xDA
    "leftbracket",
    "backslash",
    "rightbracket",
    "quote",
};

static sol::table get_keys(sol::this_state state)
{
    auto keys = sol::state_view(state).create_table();
    const auto toggles = LuaThread::on_ui(
        [] { return std::array{GetKeyState(VK_CAPITAL), GetKeyState(VK_NUMLOCK), GetKeyState(VK_SCROLL)}; });
    for (int i = 1; i < 255; i++)
    {
        const char *name = KeyName[i];
        if (name)
        {
            int active;
            if (i == VK_CAPITAL)
                active = toggles[0] & 0x01;
            else if (i == VK_NUMLOCK)
                active = toggles[1] & 0x01;
            else if (i == VK_SCROLL)
                active = toggles[2] & 0x01;
            else
                active = GetAsyncKeyState(i) & 0x8000;
            if (active) keys[name] = true;
        }
    }

    POINT mouse;
    GetCursorPos(&mouse);
    ScreenToClient(g_main_ctx.hwnd, &mouse);
    keys["xmouse"] = mouse.x;
    keys["ymouse"] = mouse.y;
    const auto wheel = g_main_ctx.last_wheel_delta.load();
    keys["ywmouse"] = wheel > 0 ? 1 : (wheel < 0 ? -1 : 0);
    return keys;
}

/*
    local oinp
    emu.atvi(function()
        local inp = input.get()
        local dinp = input.diff(inp, oinp)
        ...
        oinp = inp
    end)
*/
static sol::table GetKeyDifference(const sol::object &current, const sol::object &previous_value)
{
    const auto previous = check_table(previous_value);
    auto difference = sol::state_view(previous.lua_state()).create_table();
    if (!current.valid()) return difference;
    for (const auto &[key, value] : check_table(current))
    {
        const sol::object old_value = previous[key];
        if (!old_value.valid()) difference[key] = true;
    }
    return difference;
}

static sol::optional<std::string> LuaGetKeyNameText(lua_Integer vk)
{
    TCHAR name[64]{};
    const auto length = LuaThread::on_ui([&] {
        UINT scan_code = MapVirtualKeyEx(vk, MAPVK_VK_TO_VSC, GetKeyboardLayout(0));

        switch (vk)
        {
        case VK_LEFT:
        case VK_UP:
        case VK_RIGHT:
        case VK_DOWN:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_END:
        case VK_HOME:
        case VK_INSERT:
        case VK_DELETE:
        case VK_DIVIDE:
        case VK_NUMLOCK:
            scan_code |= 0x100;
            break;
        default:
            break;
        }

        return GetKeyNameText(scan_code << 16, name, static_cast<int>(std::size(name)));
    });
    if (!length) return sol::nullopt;
    return std::string(name);
}

static sol::optional<std::string> prompt(const sol::object &caption, const sol::object &text)
{
    const auto initial_text = text.valid() ? check_string(text) : std::string{};
    const auto title = caption.valid() ? check_string(caption) : std::string("input:");
    auto result = LuaThread::on_ui(
        [&] { return TextEditDialog::show({.parent_hwnd = g_main_ctx.hwnd, .text = initial_text, .caption = title}); });

    if (!result) return sol::nullopt;

    // COMPAT: \r\n is replaced with \n. Not sure why, but we're keeping this old implementation detail.
    std::string::size_type position = 0;
    while ((position = result->find("\r\n", position)) != std::string::npos)
    {
        result->replace(position, 2, "\n");
        ++position;
    }

    return std::move(*result);
}
} // namespace LuaCore::Input
