/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

// Private header shared by the `action` and `hotkey` Lua API modules.
// Not part of the public interface of the Lua library.

#include <memory>
#include <optional>

#include <QString>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common.Views/Hotkey.hpp>

#include <Models/EmuShortcut.hpp>

namespace LuaInternal
{

/**
 * @brief Reads a `Hotkey` table.
 * @throws std::runtime_error if the table isn't a valid hotkey, or is a `LegacyHotkey`, which Qt doesn't support.
 */
Hotkey readHotkey(const sol::table &table);

/** @brief Creates a `Hotkey` table. */
sol::table createHotkeyTable(lua_State *L, const Hotkey &hotkey);

/**
 * @brief Converts a hotkey to a shortcut.
 * @return An unset shortcut if the hotkey has no trigger, or one that can't be a shortcut in Qt.
 */
std::unique_ptr<EmuShortcut> toShortcut(const Hotkey &hotkey);

/**
 * @brief Converts a shortcut to a hotkey, which is unassigned if the shortcut is unset.
 * @note Drops the Meta modifier, which hotkeys can't represent.
 */
Hotkey fromShortcut(const EmuShortcut &shortcut);

/**
 * @brief Converts a recorded combo to a hotkey for the main window, or an empty hotkey if the combo is empty.
 * @param combo A combo in EmuShortcut's form.
 * @return Nothing if a hotkey can't represent the combo, e.g. because it uses Meta.
 */
std::optional<Hotkey> fromCombo(const QString &combo);

} // namespace LuaInternal
