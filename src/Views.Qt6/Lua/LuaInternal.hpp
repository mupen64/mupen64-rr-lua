/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

// Private header shared by the Lua API modules (LuaGlobal, LuaEmu, LuaMemory).
// Not part of the public interface of the Lua library.

#include <initializer_list>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common/StrUtils.hpp>

#include "LuaInstance.hpp"

namespace LuaInternal
{

inline constexpr const char *INSTANCE_KEY = "__lua_instance";

/**
 * Retrieves the LuaInstance owning the given Lua state.
 */
LuaInstance *getInstance(lua_State *L);

/**
 * Registers the global functions.
 */
void registerGlobalAPIs(sol::state_view &lua);

/**
 * Registers the `emu` table.
 */
void registerEmuAPIs(sol::state_view &lua);

/**
 * Registers the `memory` table.
 */
void registerMemoryAPIs(sol::state_view &lua);

/**
 * Registers the `joypad` table.
 */
void registerJoypadAPIs(sol::state_view &state);

// UTILITY FUNCTIONS
// ==============================================

/** A `luaL_Reg` for `Fn`, wrapped by sol so that its arguments are checked and C++ exceptions become Lua errors. */
template <StrUtils::StringLiteral Name, auto Fn> inline constexpr luaL_Reg reg{Name, &sol::c_call<decltype(Fn), Fn>};

/** Like reg, but calls whichever of `Fns` matches the arguments. */
template <StrUtils::StringLiteral Name, auto... Fns>
inline constexpr luaL_Reg regOverload{Name, &sol::c_call<sol::wrap<decltype(Fns), Fns>...>};

/** Creates the global table `name` holding the given functions. */
inline void createNamedFunctionTable(sol::state_view &lua, const char *name, std::initializer_list<luaL_Reg> entries)
{
    lua_State *L = lua.lua_state();
    lua_createtable(L, 0, static_cast<int>(entries.size()));
    for (const auto &entry : entries)
    {
        lua_pushcfunction(L, entry.func);
        lua_setfield(L, -2, entry.name);
    }
    lua_setglobal(L, name);
}

/** Sets the given functions as globals. */
inline void setGlobalFunctions(sol::state_view &lua, std::initializer_list<luaL_Reg> entries)
{
    lua_State *L = lua.lua_state();
    for (const auto &entry : entries)
    {
        lua_pushcfunction(L, entry.func);
        lua_setglobal(L, entry.name);
    }
}

} // namespace LuaInternal
