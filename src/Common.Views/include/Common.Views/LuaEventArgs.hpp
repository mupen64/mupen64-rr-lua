/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <SDL3/SDL_keycode.h>

/**
 * \brief Represents the arguments for a key event callback. See `KeyEventArgs` in `api.lua`.
 */
struct LuaKeyEventArgs
{
    std::optional<uint64_t> keycode;
    std::optional<SDL_Keycode> keycode2;
    bool ctrl{};
    bool alt{};
    bool shift{};
    bool meta{};
    std::optional<bool> pressed;
    std::optional<std::string> text;
    bool repeat{};
};

/**
 * \brief A mouse button as seen by Lua: 0 = left, 1 = right, 2 = middle. See `MouseButton` in `api.lua`.
 */
using LuaMouseButton = uint32_t;

/**
 * \brief Represents the arguments for a mouse event callback. See `MouseEventArgs` in `api.lua`.
 */
struct LuaMouseEventArgs
{
    int32_t x{};
    int32_t y{};
    bool ctrl{};
    bool alt{};
    bool shift{};
    bool meta{};
    std::optional<int32_t> x_wheel;
    std::optional<int32_t> y_wheel;
    std::optional<LuaMouseButton> button;
    std::optional<bool> pressed;
    std::optional<bool> double_click;
    std::optional<bool> triple_click;
};
