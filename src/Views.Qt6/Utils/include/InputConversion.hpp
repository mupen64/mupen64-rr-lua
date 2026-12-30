/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <array>
#include <optional>

#include <QKeyCombination>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointF>
#include <QWheelEvent>

#include <SDL3/SDL_keycode.h>

#include <Common.Views/LuaEventArgs.hpp>

/** @brief Conversions from Qt input events for the Lua API, matching the Win32 frontend. */
namespace InputConversion
{

/**
 * @brief Maps a key event to an SDL keycode.
 * @note Shifted symbols are mapped back through the US layout.
 */
std::optional<SDL_Keycode> qtKeyToSdl(const QKeyEvent &event);

/**
 * @brief Maps an SDL keycode to the Qt key that qtKeyToSdl() maps to it.
 * @return The key, with KeypadModifier if it is on the numeric keypad; nothing if Qt has no equivalent.
 */
std::optional<QKeyCombination> sdlKeyToQt(SDL_Keycode key);

/**
 * @brief Converts a key press or release for Lua.
 * @return Nothing for events Win32 doesn't send, such as auto-repeat releases.
 */
std::optional<LuaKeyEventArgs> keyEventArgs(const QKeyEvent &event);

/** @brief Converts a key press's typed text for Lua, as a separate event like Win32's WM_CHAR. */
std::optional<LuaKeyEventArgs> textEventArgs(const QKeyEvent &event);

/** @brief Maps a Qt mouse button to a Lua mouse button. */
std::optional<LuaMouseButton> luaMouseButton(Qt::MouseButton button);

/** @brief Converts a wheel event for Lua, in Win32 units and directions. */
std::optional<LuaMouseEventArgs> wheelEventArgs(const QWheelEvent &event);

/** @brief Converts mouse button events for Lua, counting double and triple clicks like Win32. */
class ClickTracker
{
  public:
    /** @brief Converts a button press or release. */
    std::optional<LuaMouseEventArgs> convert(const QMouseEvent &event);

    /** @brief Forgets any clicks in progress. */
    void reset();

  private:
    struct ButtonState
    {
        quint64 timestamp{};
        QPointF position;
        int count{};
    };

    std::array<ButtonState, 3> m_buttons{};
};

} // namespace InputConversion
