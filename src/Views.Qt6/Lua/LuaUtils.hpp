/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <initializer_list>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include <QAnyStringView>
#include <QByteArray>
#include <QString>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common/StrUtils.hpp>

// Private header shared by the Lua API modules (LuaGlobal, LuaEmu, LuaMemory).
// Not part of the public interface of the Lua library.

// sol finds these by argument-dependent lookup, so they must be in the global namespace.

/** @brief Checks that a Lua value can be read as a QAnyStringView. */
template <typename Handler>
// NOLINTNEXTLINE(readability-identifier-naming)
bool sol_lua_check(sol::types<QAnyStringView>, lua_State *L, int index, Handler &&handler, sol::stack::record &tracking)
{
    return sol::stack::check<std::string_view>(L, index, std::forward<Handler>(handler), tracking);
}

/**
 * @brief Views a Lua string as UTF-8, without copying it.
 * @return A view that is only valid while the string is on the Lua stack.
 */
// NOLINTNEXTLINE(readability-identifier-naming)
inline QAnyStringView sol_lua_get(sol::types<QAnyStringView>, lua_State *L, int index, sol::stack::record &tracking)
{
    const auto str = sol::stack::get<std::string_view>(L, index, tracking);
    return QUtf8StringView(str.data(), static_cast<qsizetype>(str.size()));
}

/** @brief Makes sol push non-const QString lvalues by value, not as userdata references. */
template <> struct sol::is_lua_primitive<QString> : std::true_type
{
};

/** @brief Pushes a QString as a UTF-8 Lua string. */
// NOLINTNEXTLINE(readability-identifier-naming)
inline int sol_lua_push(sol::types<QString>, lua_State *L, const QString &str)
{
    const QByteArray utf8 = str.toUtf8();
    lua_pushlstring(L, utf8.constData(), static_cast<size_t>(utf8.size()));
    return 1;
}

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

template <class T> using LuaOptional = std::variant<sol::lua_nil_t, T>;

} // namespace LuaInternal
