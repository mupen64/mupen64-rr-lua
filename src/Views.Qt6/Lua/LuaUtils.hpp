/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <initializer_list>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common/StrUtils.hpp>

// Private header shared by the Lua API modules (LuaGlobal, LuaEmu, LuaMemory).
// Not part of the public interface of the Lua library.

namespace LuaInternal
{
/**
 * @brief A function registry entry with the given name for the given function.
 */
template <StrUtils::StringLiteral Name, auto Fn> inline constexpr luaL_Reg reg{Name, &sol::c_call<decltype(Fn), Fn>};

/**
 * @brief A function registry entry with the given name for the given set of overloaded functions.
 */
template <StrUtils::StringLiteral Name, auto... Fns>
inline constexpr luaL_Reg reg_overload{Name, &sol::c_call<sol::wrap<decltype(Fns), Fns>...>};

/** @brief Creates the global table `name` holding the given functions. */
inline void createNamedFunctionTable(sol::state_view &lua, const char *name, std::initializer_list<luaL_Reg> entries)
{
    sol::stack_table table(lua, sol::new_table{0, static_cast<int>(entries.size())});
    for (const auto &entry : entries) table.raw_set(entry.name, entry.func);
    lua.set(name, table);
    table.pop();
}

/** @brief Sets the given functions as globals. */
inline void setGlobalFunctions(sol::state_view &lua, std::initializer_list<luaL_Reg> entries)
{
    for (const auto &entry : entries) lua.set(entry.name, entry.func);
}

} // namespace LuaInternal
