/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

// Private header shared by the Lua API modules (LuaGlobal, LuaEmu, LuaMemory).
// Not part of the public interface of the Lua library.

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common/StrUtils.hpp>

#include "LuaInstance.hpp"

namespace LuaInternal
{

inline constexpr const char *INSTANCE_KEY = "__lua_instance";

/**
 * @brief Retrieves the LuaInstance owning the given Lua state.
 */
LuaInstance *getInstance(lua_State *L);

/**
 * @brief Registers the global functions.
 */
void registerGlobalAPIs(sol::state_view &lua);

/**
 * @brief Registers the `emu` table.
 */
void registerEmuAPIs(sol::state_view &lua);

/**
 * @brief Registers the `memory` table.
 */
void registerMemoryAPIs(sol::state_view &lua);

/**
 * @brief Registers the `joypad` table.
 */
void registerJoypadAPIs(sol::state_view &state);

/**
 * @brief Registers the `debugger` table.
 */
void registerDebuggerAPIs(sol::state_view &lua);

/**
 * @brief Registers the `movie` table.
 */
void registerMovieAPIs(sol::state_view &lua);

/**
 * @brief Registers the `savestate` table.
 */
void registerSavestateAPIs(sol::state_view &lua);

/**
 * @brief Registers the `clipboard` table.
 */
void registerClipboardAPIs(sol::state_view &lua);

/**
 * @brief Registers the `painter` table.
 */
void registerPainterAPIs(sol::state_view &lua);

/**
 * @brief Registers the `input` table.
 */
void registerInputAPIs(sol::state_view &lua);

} // namespace LuaInternal
