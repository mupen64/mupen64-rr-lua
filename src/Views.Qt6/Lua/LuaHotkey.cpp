/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaHotkey.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

#include <QKeyCombination>
#include <QKeyEvent>
#include <QString>
#include <QStringList>

#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>

#include <InputConversion.hpp>

namespace LuaInternal
{
namespace
{
/** @brief Maps an SDL button index (not a mask), as Windows hotkeys use, to a Qt button that can be a shortcut. */
std::optional<Qt::MouseButton> sdlButtonToQt(SDL_MouseButtonFlags button)
{
    // TODO: api.lua only offers SDL button masks, whose X1 (8) and X2 (16) values are not accepted here.
    switch (button)
    {
    case SDL_BUTTON_MIDDLE:
        return Qt::MiddleButton;
    case SDL_BUTTON_X1:
        return Qt::BackButton;
    case SDL_BUTTON_X2:
        return Qt::ForwardButton;
    default:
        return std::nullopt;
    }
}

/** @brief Maps a Qt mouse button that can be a shortcut to an SDL button index. */
std::optional<SDL_MouseButtonFlags> qtButtonToSdl(Qt::MouseButton button)
{
    switch (button)
    {
    case Qt::MiddleButton:
        return SDL_BUTTON_MIDDLE;
    case Qt::BackButton:
        return SDL_BUTTON_X1;
    case Qt::ForwardButton:
        return SDL_BUTTON_X2;
    default:
        return std::nullopt;
    }
}

/** @brief Whether a key is a modifier or lock key, which can't be a shortcut on its own. */
bool isModifierOrLock(Qt::Key key)
{
    return (key >= Qt::Key_Shift && key <= Qt::Key_ScrollLock) || key == Qt::Key_AltGr;
}

/** @brief Reads a field as a string; nothing if it is nil. */
std::optional<std::string> readString(const sol::table &table, const char *field)
{
    const auto value = table.get<sol::object>(field);
    if (value.get_type() == sol::type::lua_nil) return std::nullopt;
    if (value.get_type() != sol::type::string)
        throw std::runtime_error(std::string("Expected hotkey field '") + field + "' to be a string");
    return value.as<std::string>();
}

/** @brief Reads a field by its truthiness, as on Windows. */
bool readFlag(const sol::table &table, const char *field)
{
    const auto value = table.get<sol::object>(field);
    if (value.get_type() == sol::type::boolean) return value.as<bool>();
    return value.get_type() != sol::type::lua_nil;
}

Hotkey::Trigger readTrigger(const sol::table &table)
{
    const auto type = readString(table, "type");
    if (!type) throw std::runtime_error("Expected a hotkey trigger type");
    if (*type == "none") return std::monostate{};
    if (*type != "keycode" && *type != "mousebutton") throw std::runtime_error("Unknown hotkey trigger type: " + *type);

    lua_State *L = table.lua_state();
    table.get<sol::object>("value").push(L);
    int isInteger = 0;
    const lua_Integer value = lua_tointegerx(L, -1, &isInteger);
    lua_pop(L, 1);
    if (!isInteger) throw std::runtime_error("Expected hotkey trigger value to be an integer");

    if (*type == "keycode") return Hotkey::KeyCode(static_cast<SDL_Keycode>(value));
    return Hotkey::MouseButton(static_cast<SDL_MouseButtonFlags>(value));
}
} // namespace

Hotkey readHotkey(const sol::table &table)
{
    if (table.get<sol::object>("key").get_type() != sol::type::lua_nil)
        throw std::runtime_error("Hotkey field 'key' is not supported in this frontend; use 'trigger' instead");

    const auto trigger = table.get<sol::object>("trigger");
    if (trigger.get_type() != sol::type::table)
        throw std::runtime_error("Expected hotkey field 'trigger' to be a table");

    Hotkey hotkey(readTrigger(trigger.as<sol::table>()), readFlag(table, "ctrl"), readFlag(table, "shift"),
        readFlag(table, "alt"));
    if (auto context = readString(table, "context")) hotkey.context = std::move(*context);
    return hotkey;
}

sol::table createHotkeyTable(lua_State *L, const Hotkey &hotkey)
{
    sol::table trigger(L, sol::new_table{0, 2});
    if (const auto *key = std::get_if<Hotkey::KeyCode>(&hotkey.trigger))
    {
        trigger["type"] = "keycode";
        trigger["value"] = key->get();
    }
    else if (const auto *button = std::get_if<Hotkey::MouseButton>(&hotkey.trigger))
    {
        trigger["type"] = "mousebutton";
        trigger["value"] = button->get();
    }
    else
    {
        trigger["type"] = "none";
    }

    sol::table result(L, sol::new_table{0, 5});
    result["trigger"] = trigger;
    result["ctrl"] = hotkey.ctrl;
    result["shift"] = hotkey.shift;
    result["alt"] = hotkey.alt;
    result["context"] = hotkey.context;
    return result;
}

std::unique_ptr<EmuShortcut> toShortcut(const Hotkey &hotkey)
{
    auto shortcut = std::make_unique<EmuShortcut>();

    QStringList contexts;
    for (const QString &context : QString::fromStdString(hotkey.context).split(u'|'))
    {
        if (const QString trimmed = context.trimmed(); !trimmed.isEmpty()) contexts.append(trimmed);
    }
    shortcut->setContexts(contexts);

    Qt::KeyboardModifiers modifiers;
    modifiers.setFlag(Qt::ControlModifier, hotkey.ctrl);
    modifiers.setFlag(Qt::ShiftModifier, hotkey.shift);
    modifiers.setFlag(Qt::AltModifier, hotkey.alt);

    if (const auto *keycode = std::get_if<Hotkey::KeyCode>(&hotkey.trigger))
    {
        const auto key = InputConversion::sdlKeyToQt(keycode->get());
        if (key && !isModifierOrLock(key->key()))
            shortcut->setTrigger(key->key(), modifiers | key->keyboardModifiers());
    }
    else if (const auto *index = std::get_if<Hotkey::MouseButton>(&hotkey.trigger))
    {
        if (const auto button = sdlButtonToQt(index->get())) shortcut->setTrigger(*button, modifiers);
    }
    return shortcut;
}

Hotkey fromShortcut(const EmuShortcut &shortcut)
{
    const auto modifiers = shortcut.modifiers();
    Hotkey hotkey(std::monostate{}, modifiers.testFlag(Qt::ControlModifier), modifiers.testFlag(Qt::ShiftModifier),
        modifiers.testFlag(Qt::AltModifier), shortcut.contexts().join(u'|').toStdString());
    if (!shortcut.isSet()) return hotkey;

    const auto trigger = shortcut.trigger();
    if (const auto *key = std::get_if<Qt::Key>(&trigger))
    {
        const QKeyEvent event(QEvent::KeyPress, *key, modifiers);
        if (const auto keycode = InputConversion::qtKeyToSdl(event)) hotkey.trigger = Hotkey::KeyCode(*keycode);
    }
    else if (const auto index = qtButtonToSdl(std::get<Qt::MouseButton>(trigger)))
    {
        hotkey.trigger = Hotkey::MouseButton(*index);
    }
    return hotkey;
}

std::optional<Hotkey> fromCombo(const QString &combo)
{
    if (combo.isEmpty()) return Hotkey::make_empty();

    EmuShortcut shortcut;
    shortcut.setCombo(combo);
    shortcut.setContexts({QStringLiteral("window.builtin.main")});
    if (shortcut.modifiers().testFlag(Qt::MetaModifier)) return std::nullopt;

    const Hotkey hotkey = fromShortcut(shortcut);
    if (!hotkey.is_assigned()) return std::nullopt;
    return hotkey;
}

} // namespace LuaInternal
