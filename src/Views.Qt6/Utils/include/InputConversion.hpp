/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <array>
#include <optional>

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointF>
#include <QWheelEvent>

#include <SDL3/SDL_keycode.h>

#include <Common.Views/LuaEventArgs.hpp>

/**
 * Conversions from Qt input events to the representations used by the Lua API and the hotkey system.
 *
 * These mirror the Win32 frontend (see `handle_lua_window_events` and `HotkeyUtils`), quirks included, so that
 * scripts behave the same on both frontends.
 */
namespace InputConversion
{

/**
 * @brief Maps a key event to an SDL keycode.
 *
 * Printable keys map to their unshifted, lowercase character, like SDL keycodes. Qt reports the shifted symbol
 * instead (Shift+1 is Key_Exclam), so with Shift held, shifted symbols are mapped back through the US layout; this
 * is only exact on US-like layouts. Left and right modifiers are told apart through the event's native key data
 * where the platform provides it, and otherwise map to the left-hand key.
 *
 * @return The SDL keycode, or nothing if the key has no SDL equivalent.
 */
std::optional<SDL_Keycode> qtKeyToSdl(const QKeyEvent &event);

/**
 * @brief Converts a key press or release to the arguments of a Lua key event.
 *
 * `keycode` (the Windows virtual keycode) is never set. Like on Win32, the modifier flags include the key itself:
 * pressing Shift reports `shift = true`, and releasing it reports `shift = false`.
 *
 * @return The arguments, or nothing for events Win32 doesn't send: other event types, and the releases that some
 * platforms (X11, Wayland) send between auto-repeated presses.
 */
std::optional<LuaKeyEventArgs> keyEventArgs(const QKeyEvent &event);

/**
 * @brief Converts a key press to the arguments of a Lua text event, which Win32 sends separately (WM_CHAR) after
 * the key press.
 *
 * @return The arguments, or nothing if the event is not a press or produces no printable text.
 */
std::optional<LuaKeyEventArgs> textEventArgs(const QKeyEvent &event);

/**
 * @brief Maps a Qt mouse button to a Lua mouse button.
 * @return The Lua mouse button, or nothing for buttons the Lua API does not report.
 */
std::optional<LuaMouseButton> luaMouseButton(Qt::MouseButton button);

/**
 * @brief Converts a wheel event to the arguments of a Lua mouse event.
 *
 * The deltas use the Win32 convention: 120 per wheel notch, positive `y_wheel` when scrolling up and positive
 * `x_wheel` when scrolling right.
 *
 * @return The arguments, or nothing if the event does not scroll.
 */
std::optional<LuaMouseEventArgs> wheelEventArgs(const QWheelEvent &event);

/**
 * @brief Converts mouse button events to Lua mouse events, counting clicks the same way as Win32.
 *
 * Use one instance per window. Win32 reports the second click of a double click as a separate event, with
 * `double_click = true` but no `pressed` field, and a third click soon after as a press with `triple_click = true`.
 * This counts clicks itself from presses; Qt's own double-click events are ignored.
 */
class ClickTracker
{
  public:
    /**
     * @brief Converts a button press or release.
     * @return The arguments, or nothing if the event is not a press or release of a button the Lua API reports.
     */
    std::optional<LuaMouseEventArgs> convert(const QMouseEvent &event);

    /**
     * @brief Forgets any clicks in progress, so the next press counts as a first click.
     */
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
