/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "InputConversion.hpp"

#include <optional>

#include <QChar>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QHash>
#include <QLineF>
#include <QMetaEnum>
#include <QStyleHints>
#include <QtGlobal>

namespace InputConversion
{

namespace
{

// keys below this are Unicode code points
constexpr int special_key_base = 0x01000000;

/** @brief Whether Qt swaps Control and Meta (macOS). */
bool controlMetaSwapped()
{
#ifdef Q_OS_MACOS
    return !QCoreApplication::testAttribute(Qt::AA_MacDontSwapCtrlAndMeta);
#else
    return false;
#endif
}

/** @brief Fills the modifier flags of event arguments from the physical keys held. */
template <class Args> void fillModifiers(Args &args, Qt::KeyboardModifiers modifiers)
{
    const bool swapped = controlMetaSwapped();
    args.ctrl = modifiers.testFlag(swapped ? Qt::MetaModifier : Qt::ControlModifier);
    args.meta = modifiers.testFlag(swapped ? Qt::ControlModifier : Qt::MetaModifier);
    args.alt = modifiers.testFlag(Qt::AltModifier);
    args.shift = modifiers.testFlag(Qt::ShiftModifier);
}

/** @brief Whether a key is a modifier. */
bool isModifierKey(int key)
{
    switch (key)
    {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R:
        return true;
    default:
        return false;
    }
}

/** @brief Identifies a modifier key and its side from native key data. */
std::optional<SDL_Keycode> nativeModifierKey(const QKeyEvent &event)
{
#ifdef Q_OS_WIN
    // Qt's scan codes include the extended-key flag (0x100), which marks the right-hand keys.
    switch (event.nativeScanCode())
    {
    case 0x02A:
        return SDLK_LSHIFT;
    case 0x036:
        return SDLK_RSHIFT;
    case 0x01D:
        return SDLK_LCTRL;
    case 0x11D:
        return SDLK_RCTRL;
    case 0x038:
        return SDLK_LALT;
    case 0x138:
        return SDLK_RALT;
    case 0x15B:
        return SDLK_LGUI;
    case 0x15C:
        return SDLK_RGUI;
    default:
        return std::nullopt;
    }
#elifdef Q_OS_MACOS
    // Carbon virtual keycodes (kVK_*).
    switch (event.nativeVirtualKey())
    {
    case 0x38:
        return SDLK_LSHIFT;
    case 0x3C:
        return SDLK_RSHIFT;
    case 0x3B:
        return SDLK_LCTRL;
    case 0x3E:
        return SDLK_RCTRL;
    case 0x3A:
        return SDLK_LALT;
    case 0x3D:
        return SDLK_RALT;
    case 0x37:
        return SDLK_LGUI;
    case 0x36:
        return SDLK_RGUI;
    default:
        return std::nullopt;
    }
#else
    // X11 and Wayland report XKB keycodes, which are evdev keycodes plus 8.
    // TODO: pull in xkbcommon specifically to use its values
    switch (event.nativeScanCode())
    {
    case 50: // KEY_LEFTSHIFT
        return SDLK_LSHIFT;
    case 62: // KEY_RIGHTSHIFT
        return SDLK_RSHIFT;
    case 37: // KEY_LEFTCTRL
        return SDLK_LCTRL;
    case 105: // KEY_RIGHTCTRL
        return SDLK_RCTRL;
    case 64: // KEY_LEFTALT
        return SDLK_LALT;
    case 108: // KEY_RIGHTALT (AltGr on many layouts)
        return SDLK_RALT;
    case 133: // KEY_LEFTMETA
        return SDLK_LGUI;
    case 134: // KEY_RIGHTMETA
        return SDLK_RGUI;
    default:
        return std::nullopt;
    }
#endif
}

/** @brief Maps keys on the numeric keypad, which Qt marks with KeypadModifier. */
std::optional<SDL_Keycode> keypadKey(int key)
{
    // SDL orders the keypad digits 1-9, then 0
    if (key >= Qt::Key_1 && key <= Qt::Key_9) return SDLK_KP_1 + (key - Qt::Key_1);
    switch (key)
    {
    case Qt::Key_0:
        return SDLK_KP_0;
    case Qt::Key_Asterisk:
        return SDLK_KP_MULTIPLY;
    case Qt::Key_Plus:
        return SDLK_KP_PLUS;
    case Qt::Key_Minus:
        return SDLK_KP_MINUS;
    // the decimal key types a comma in some locales; Win32 maps VK_DECIMAL to KP_PERIOD either way
    case Qt::Key_Period:
    case Qt::Key_Comma:
        return SDLK_KP_PERIOD;
    case Qt::Key_Slash:
        return SDLK_KP_DIVIDE;
    case Qt::Key_Equal:
        return SDLK_KP_EQUALS;
    case Qt::Key_Enter:
        return SDLK_KP_ENTER;
    default:
        return std::nullopt;
    }
}

/** @brief Maps a shifted symbol back to the key it is typed with on a US layout. */
std::optional<SDL_Keycode> unshiftedUsKey(int key)
{
    switch (key)
    {
    case Qt::Key_Exclam:
        return SDLK_1;
    case Qt::Key_At:
        return SDLK_2;
    case Qt::Key_NumberSign:
        return SDLK_3;
    case Qt::Key_Dollar:
        return SDLK_4;
    case Qt::Key_Percent:
        return SDLK_5;
    case Qt::Key_AsciiCircum:
        return SDLK_6;
    case Qt::Key_Ampersand:
        return SDLK_7;
    case Qt::Key_Asterisk:
        return SDLK_8;
    case Qt::Key_ParenLeft:
        return SDLK_9;
    case Qt::Key_ParenRight:
        return SDLK_0;
    case Qt::Key_Underscore:
        return SDLK_MINUS;
    case Qt::Key_Plus:
        return SDLK_EQUALS;
    case Qt::Key_BraceLeft:
        return SDLK_LEFTBRACKET;
    case Qt::Key_BraceRight:
        return SDLK_RIGHTBRACKET;
    case Qt::Key_Bar:
        return SDLK_BACKSLASH;
    case Qt::Key_Colon:
        return SDLK_SEMICOLON;
    case Qt::Key_QuoteDbl:
        return SDLK_APOSTROPHE;
    case Qt::Key_Less:
        return SDLK_COMMA;
    case Qt::Key_Greater:
        return SDLK_PERIOD;
    case Qt::Key_Question:
        return SDLK_SLASH;
    case Qt::Key_AsciiTilde:
        return SDLK_GRAVE;
    default:
        return std::nullopt;
    }
}

/** @brief Maps Qt's non-printable keys. */
std::optional<SDL_Keycode> specialKey(int key)
{
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12) return SDLK_F1 + (key - Qt::Key_F1);
    if (key >= Qt::Key_F13 && key <= Qt::Key_F24) return SDLK_F13 + (key - Qt::Key_F13);

    const bool swapped = controlMetaSwapped();
    switch (key)
    {
    case Qt::Key_Escape:
        return SDLK_ESCAPE;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        return SDLK_TAB;
    case Qt::Key_Backspace:
        return SDLK_BACKSPACE;
    case Qt::Key_Return:
        return SDLK_RETURN;
    case Qt::Key_Enter:
        return SDLK_KP_ENTER;
    case Qt::Key_Insert:
        return SDLK_INSERT;
    case Qt::Key_Delete:
        return SDLK_DELETE;
    case Qt::Key_Pause:
        return SDLK_PAUSE;
    case Qt::Key_Print:
        return SDLK_PRINTSCREEN;
    case Qt::Key_SysReq:
        return SDLK_SYSREQ;
    case Qt::Key_Clear:
        return SDLK_CLEAR;
    case Qt::Key_Home:
        return SDLK_HOME;
    case Qt::Key_End:
        return SDLK_END;
    case Qt::Key_Left:
        return SDLK_LEFT;
    case Qt::Key_Up:
        return SDLK_UP;
    case Qt::Key_Right:
        return SDLK_RIGHT;
    case Qt::Key_Down:
        return SDLK_DOWN;
    case Qt::Key_PageUp:
        return SDLK_PAGEUP;
    case Qt::Key_PageDown:
        return SDLK_PAGEDOWN;
    case Qt::Key_Shift:
        return SDLK_LSHIFT;
    case Qt::Key_Control:
        return swapped ? SDLK_LGUI : SDLK_LCTRL;
    case Qt::Key_Meta:
        return swapped ? SDLK_LCTRL : SDLK_LGUI;
    case Qt::Key_Alt:
        return SDLK_LALT;
    case Qt::Key_AltGr:
        return SDLK_RALT;
    case Qt::Key_Super_L:
        return SDLK_LGUI;
    case Qt::Key_Super_R:
        return SDLK_RGUI;
    case Qt::Key_CapsLock:
        return SDLK_CAPSLOCK;
    case Qt::Key_NumLock:
        return SDLK_NUMLOCKCLEAR;
    case Qt::Key_ScrollLock:
        return SDLK_SCROLLLOCK;
    case Qt::Key_Menu:
        return SDLK_APPLICATION;
    case Qt::Key_Help:
        return SDLK_HELP;
    case Qt::Key_Sleep:
        return SDLK_SLEEP;
    case Qt::Key_Select:
        return SDLK_SELECT;
    case Qt::Key_Execute:
        return SDLK_EXECUTE;
    case Qt::Key_Cancel:
        return SDLK_CANCEL;
    case Qt::Key_Undo:
        return SDLK_UNDO;
    case Qt::Key_VolumeMute:
        return SDLK_MUTE;
    case Qt::Key_VolumeDown:
        return SDLK_VOLUMEDOWN;
    case Qt::Key_VolumeUp:
        return SDLK_VOLUMEUP;
    case Qt::Key_MediaPlay:
        return SDLK_MEDIA_PLAY;
    case Qt::Key_MediaPause:
        return SDLK_MEDIA_PAUSE;
    case Qt::Key_MediaTogglePlayPause:
        return SDLK_MEDIA_PLAY_PAUSE;
    case Qt::Key_MediaStop:
        return SDLK_MEDIA_STOP;
    case Qt::Key_MediaNext:
        return SDLK_MEDIA_NEXT_TRACK;
    case Qt::Key_MediaPrevious:
        return SDLK_MEDIA_PREVIOUS_TRACK;
    case Qt::Key_Back:
        return SDLK_AC_BACK;
    case Qt::Key_Forward:
        return SDLK_AC_FORWARD;
    case Qt::Key_Refresh:
        return SDLK_AC_REFRESH;
    case Qt::Key_Stop:
        return SDLK_AC_STOP;
    case Qt::Key_Search:
        return SDLK_AC_SEARCH;
    case Qt::Key_HomePage:
        return SDLK_AC_HOME;
    case Qt::Key_Favorites:
        return SDLK_AC_BOOKMARKS;
    default:
        return std::nullopt;
    }
}

/** @brief Inverts keypadKey() and specialKey(). */
QHash<SDL_Keycode, QKeyCombination> invertKeyMaps()
{
    QHash<SDL_Keycode, QKeyCombination> result;
    const auto keys = QMetaEnum::fromType<Qt::Key>();

    // the last match wins, preferring the period to the comma for the decimal key
    for (int i = 0; i < keys.keyCount(); ++i)
    {
        const auto key = static_cast<Qt::Key>(keys.value(i));
        if (const auto sdl = keypadKey(key)) result.insert(*sdl, Qt::KeypadModifier | key);
    }
    // the first match wins, preferring Tab to Backtab
    for (int i = 0; i < keys.keyCount(); ++i)
    {
        const auto key = static_cast<Qt::Key>(keys.value(i));
        const auto sdl = specialKey(key);
        if (sdl && !result.contains(*sdl)) result.insert(*sdl, key);
    }
    return result;
}

} // namespace

std::optional<SDL_Keycode> qtKeyToSdl(const QKeyEvent &event)
{
    const int key = event.key();
    const auto modifiers = event.modifiers();

    if (isModifierKey(key))
    {
        if (const auto native = nativeModifierKey(event)) return native;
    }
    if (modifiers.testFlag(Qt::KeypadModifier))
    {
        if (const auto keypad = keypadKey(key)) return keypad;
    }

    if (key >= special_key_base) return specialKey(key);

    if (modifiers.testFlag(Qt::ShiftModifier))
    {
        if (const auto unshifted = unshiftedUsKey(key)) return unshifted;
    }
    // printable keys are code points, uppercase for letters; SDL keycodes are lowercase code points
    const char32_t lower = QChar::toLower(static_cast<char32_t>(key));
    if (lower < 0x20 || lower == 0x7F || QChar::isSurrogate(lower)) return std::nullopt;
    return static_cast<SDL_Keycode>(lower);
}

std::optional<QKeyCombination> sdlKeyToQt(SDL_Keycode key)
{
    static const auto mapped = invertKeyMaps();
    if (const auto it = mapped.constFind(key); it != mapped.cend()) return *it;

    // the rest are code points, lowercase in SDL and uppercase in Qt
    if (key < 0x20 || key == 0x7F || key > QChar::LastValidCodePoint || QChar::isSurrogate(key)) return std::nullopt;
    return static_cast<Qt::Key>(QChar::toUpper(static_cast<char32_t>(key)));
}

std::optional<LuaKeyEventArgs> keyEventArgs(const QKeyEvent &event)
{
    const bool pressed = event.type() == QEvent::KeyPress;
    if (!pressed && event.type() != QEvent::KeyRelease) return std::nullopt;
    // Win32 only repeats WM_KEYDOWN, while X11 and Wayland send a release before each repeated press
    if (!pressed && event.isAutoRepeat()) return std::nullopt;

    LuaKeyEventArgs args;
    fillModifiers(args, event.modifiers());
    args.keycode2 = qtKeyToSdl(event);
    args.pressed = pressed;
    args.repeat = pressed && event.isAutoRepeat();

    // Win32 includes a modifier key in its own event's flags
    switch (args.keycode2.value_or(SDLK_UNKNOWN))
    {
    case SDLK_LSHIFT:
    case SDLK_RSHIFT:
        args.shift = pressed;
        break;
    case SDLK_LCTRL:
    case SDLK_RCTRL:
        args.ctrl = pressed;
        break;
    case SDLK_LALT:
    case SDLK_RALT:
        args.alt = pressed;
        break;
    case SDLK_LGUI:
    case SDLK_RGUI:
        args.meta = pressed;
        break;
    default:
        break;
    }
    return args;
}

std::optional<LuaKeyEventArgs> textEventArgs(const QKeyEvent &event)
{
    if (event.type() != QEvent::KeyPress) return std::nullopt;

    // Win32 sends WM_SYSCHAR rather than WM_CHAR while Alt is held, unless Ctrl is also held (AltGr)
    const auto modifiers = event.modifiers();
    if (modifiers.testFlag(Qt::AltModifier) && !modifiers.testFlag(Qt::ControlModifier)) return std::nullopt;

    const QString text = event.text();
    if (text.isEmpty()) return std::nullopt;
    for (const QChar c : text)
    {
        if (c.category() == QChar::Other_Control) return std::nullopt;
    }

    LuaKeyEventArgs args;
    fillModifiers(args, modifiers);
    args.text = text.toStdString();
    args.repeat = event.isAutoRepeat();
    return args;
}

std::optional<LuaMouseButton> luaMouseButton(Qt::MouseButton button)
{
    switch (button)
    {
    case Qt::LeftButton:
        return 0;
    case Qt::RightButton:
        return 1;
    case Qt::MiddleButton:
        return 2;
    default:
        return std::nullopt;
    }
}

std::optional<LuaMouseEventArgs> wheelEventArgs(const QWheelEvent &event)
{
    // same units as Win32; Qt's horizontal axis is reversed
    const QPoint delta = event.angleDelta();
    if (delta.isNull()) return std::nullopt;

    LuaMouseEventArgs args;
    const QPoint position = event.position().toPoint();
    args.x = position.x();
    args.y = position.y();
    fillModifiers(args, event.modifiers());
    if (delta.x() != 0) args.x_wheel = -delta.x();
    if (delta.y() != 0) args.y_wheel = delta.y();
    return args;
}

std::optional<LuaMouseEventArgs> ClickTracker::convert(const QMouseEvent &event)
{
    const bool pressed = event.type() == QEvent::MouseButtonPress;
    if (!pressed && event.type() != QEvent::MouseButtonRelease) return std::nullopt;

    const auto button = luaMouseButton(event.button());
    if (!button) return std::nullopt;

    LuaMouseEventArgs args;
    const QPoint position = event.position().toPoint();
    args.x = position.x();
    args.y = position.y();
    fillModifiers(args, event.modifiers());
    args.button = button;

    if (!pressed)
    {
        args.pressed = false;
        return args;
    }

    const QStyleHints *hints = qGuiApp ? QGuiApplication::styleHints() : nullptr;
    const quint64 interval = hints ? hints->mouseDoubleClickInterval() : 400;
    const qreal distance = hints ? hints->mouseDoubleClickDistance() : 5;

    // like Windows, pressing another button interrupts a click sequence
    for (size_t i = 0; i < m_buttons.size(); ++i)
    {
        if (i != *button) m_buttons[i].count = 0;
    }

    auto &state = m_buttons[*button];
    const quint64 timestamp = event.timestamp();
    const bool continues = state.count > 0 && timestamp - state.timestamp <= interval &&
                           QLineF(state.position, event.globalPosition()).length() <= distance;
    state.count = continues ? state.count + 1 : 1;
    state.timestamp = timestamp;
    state.position = event.globalPosition();

    // emulate Windows click counting
    if (state.count == 2)
    {
        // Win32 reports the second click as WM_xBUTTONDBLCLK, which does not set `pressed`
        args.double_click = true;
    }
    else
    {
        args.pressed = true;
        if (state.count == 3)
        {
            args.triple_click = true;
            // the third click starts a new pair, as Windows pairs it with a fourth click
            state.count = 1;
        }
    }
    return args;
}

void ClickTracker::reset()
{
    m_buttons = {};
}

} // namespace InputConversion
