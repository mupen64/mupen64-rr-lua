/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"

#include <flat_map>

#include <QGuiApplication>

#include "LuaInstance.hpp"
#include "LuaUtils.hpp"

namespace LuaInternal
{
namespace
{
using namespace std::string_view_literals;
static const std::flat_map<SDL_Keycode, std::string_view> key_table{
    {SDLK_BACKSPACE, "backspace"sv},
    {SDLK_TAB, "tab"sv},
    {SDLK_RETURN, "enter"sv},
    // modifiers are tracked via global keyboard modifier trackers
    // {SDLK_LSHIFT, "shift"sv},
    // {SDLK_RSHIFT, "shift"sv},
    // {SDLK_LCTRL, "control"sv},
    // {SDLK_RCTRL, "control"sv},
    // {SDLK_LALT, "alt"sv},
    // {SDLK_RALT, "alt"sv},
    {SDLK_PAUSE, "pause"sv},
    {SDLK_CAPSLOCK, "capslock"sv},
    {SDLK_ESCAPE, "escape"sv},
    {SDLK_SPACE, "space"sv},
    {SDLK_PAGEUP, "pageup"sv},
    {SDLK_PAGEDOWN, "pagedown"sv},
    {SDLK_END, "end"sv},
    {SDLK_HOME, "home"sv},
    {SDLK_LEFT, "left"sv},
    {SDLK_UP, "up"sv},
    {SDLK_RIGHT, "right"sv},
    {SDLK_DOWN, "down"sv},
    {SDLK_INSERT, "insert"sv},
    {SDLK_DELETE, "delete"sv},
    {SDLK_0, "0"sv},
    {SDLK_1, "1"sv},
    {SDLK_2, "2"sv},
    {SDLK_3, "3"sv},
    {SDLK_4, "4"sv},
    {SDLK_5, "5"sv},
    {SDLK_6, "6"sv},
    {SDLK_7, "7"sv},
    {SDLK_8, "8"sv},
    {SDLK_9, "9"sv},
    {SDLK_A, "A"sv},
    {SDLK_B, "B"sv},
    {SDLK_C, "C"sv},
    {SDLK_D, "D"sv},
    {SDLK_E, "E"sv},
    {SDLK_F, "F"sv},
    {SDLK_G, "G"sv},
    {SDLK_H, "H"sv},
    {SDLK_I, "I"sv},
    {SDLK_J, "J"sv},
    {SDLK_K, "K"sv},
    {SDLK_L, "L"sv},
    {SDLK_M, "M"sv},
    {SDLK_N, "N"sv},
    {SDLK_O, "O"sv},
    {SDLK_P, "P"sv},
    {SDLK_Q, "Q"sv},
    {SDLK_R, "R"sv},
    {SDLK_S, "S"sv},
    {SDLK_T, "T"sv},
    {SDLK_U, "U"sv},
    {SDLK_V, "V"sv},
    {SDLK_W, "W"sv},
    {SDLK_X, "X"sv},
    {SDLK_Y, "Y"sv},
    {SDLK_Z, "Z"sv},
    {SDLK_KP_0, "numpad0"sv},
    {SDLK_KP_1, "numpad1"sv},
    {SDLK_KP_2, "numpad2"sv},
    {SDLK_KP_3, "numpad3"sv},
    {SDLK_KP_4, "numpad4"sv},
    {SDLK_KP_5, "numpad5"sv},
    {SDLK_KP_6, "numpad6"sv},
    {SDLK_KP_7, "numpad7"sv},
    {SDLK_KP_8, "numpad8"sv},
    {SDLK_KP_9, "numpad9"sv},
    {SDLK_KP_MULTIPLY, "numpad*"sv},
    {SDLK_KP_PLUS, "numpad+"sv},
    {SDLK_KP_MINUS, "numpad-"sv},
    {SDLK_KP_PERIOD, "numpad."sv},
    {SDLK_KP_DIVIDE, "numpad/"sv},
    {SDLK_F1, "F1"sv},
    {SDLK_F2, "F2"sv},
    {SDLK_F3, "F3"sv},
    {SDLK_F4, "F4"sv},
    {SDLK_F5, "F5"sv},
    {SDLK_F6, "F6"sv},
    {SDLK_F7, "F7"sv},
    {SDLK_F8, "F8"sv},
    {SDLK_F9, "F9"sv},
    {SDLK_F10, "F10"sv},
    {SDLK_F11, "F11"sv},
    {SDLK_F12, "F12"sv},
    {SDLK_F13, "F13"sv},
    {SDLK_F14, "F14"sv},
    {SDLK_F15, "F15"sv},
    {SDLK_F16, "F16"sv},
    {SDLK_F17, "F17"sv},
    {SDLK_F18, "F18"sv},
    {SDLK_F19, "F19"sv},
    {SDLK_F20, "F20"sv},
    {SDLK_F21, "F21"sv},
    {SDLK_F22, "F22"sv},
    {SDLK_F23, "F23"sv},
    {SDLK_F24, "F24"sv},
    {SDLK_NUMLOCKCLEAR, "numlock"sv},
    {SDLK_SCROLLLOCK, "scrolllock"sv},
    {SDLK_SEMICOLON, "semicolon"sv},
    {SDLK_PLUS, "plus"sv},
    {SDLK_COMMA, "comma"sv},
    {SDLK_MINUS, "minus"sv},
    {SDLK_PERIOD, "period"sv},
    {SDLK_SLASH, "slash"sv},
    {SDLK_TILDE, "tilde"sv},
    {SDLK_LEFTBRACKET, "leftbracket"sv},
    {SDLK_BACKSLASH, "backslash"sv},
    {SDLK_RIGHTBRACKET, "rightbracket"sv},
    {SDLK_APOSTROPHE, "quote"sv},
};

void pushKeyEntries(sol::stack_table &table, LuaInstance *inst)
{
    auto *display = inst->mainDisplay();
    if (!display) return;

    for (SDL_Keycode code : std::ranges::subrange{display->keysBegin(), display->keysEnd()})
    {
        auto match = key_table.find(code);
        if (match != key_table.end())
            table.set(match->second, true);
    }
}

sol::stack_table get(sol::this_state L)
{
    auto *inst = getInstance(L);

    sol::state_view lua{L};
    sol::stack_table result{lua, sol::new_table{}};

    if (!inst) return result;

    auto* display = inst->mainDisplay();
    if (!display) return result;

    // mouse buttons
    auto mouseButtons = QGuiApplication::mouseButtons();
    if (mouseButtons & Qt::LeftButton) result.set("leftclick", true);
    if (mouseButtons & Qt::RightButton) result.set("rightclick", true);
    if (mouseButtons & Qt::MiddleButton) result.set("middleclick", true);

    // keyboard modifiers
    auto keyMods = QGuiApplication::queryKeyboardModifiers();
    if (keyMods & Qt::ShiftModifier) result.set("shift", true);
    if (keyMods & Qt::ControlModifier) result.set("control", true);
    if (keyMods & Qt::AltModifier) result.set("alt", true);

    // mouse position
    auto mousePos = display->mousePosition();
    result.set("xmouse", mousePos.x(), "ymouse", mousePos.y());

    // mouse wheel
    auto lastWheelDelta = display->lastWheelDir();
    result.set("ywmouse", lastWheelDelta);

    // keyboard keys
    pushKeyEntries(result, inst);

    return result;
}

sol::stack_table diff(sol::this_state L, std::variant<sol::lua_nil_t, sol::stack_table> t1, sol::stack_table t2)
{
    sol::stack_table result{L, sol::new_table{}};
    if (auto* lhs = std::get_if<sol::stack_table>(&t1))
    {
        for (auto [key, value] : *lhs)
        {
            auto object = t2.get<sol::object>(key);
            if (object.get_type() == sol::type::lua_nil) result.set(key, true);
        }
    }

    return result;
}
} // namespace

void registerInputAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "input", {
        reg<"get", get>,
        reg<"diff", diff>,
    });
    // clang-format on
}
} // namespace LuaInternal
