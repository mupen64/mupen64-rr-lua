/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

// Private header shared by the `action` and `hotkey` Lua API modules.
// Not part of the public interface of the Lua library.

#include <memory>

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

} // namespace LuaInternal
