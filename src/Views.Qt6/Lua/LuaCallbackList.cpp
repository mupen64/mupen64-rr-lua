/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaCallbackList.hpp"

#include <algorithm>

void LuaCallbackList::add(lua_State *L, const sol::main_reference &func, const sol::reference &errorHandler)
{
    m_callbacks.emplace_back(L, func, errorHandler);
}

bool LuaCallbackList::remove(const sol::main_reference &func)
{
    auto match = std::ranges::find_if(m_callbacks, [&](const auto &callback) { return callback == func; });
    if (match == m_callbacks.end()) return false;

    m_callbacks.erase(match);
    return true;
}

bool LuaCallbackList::invoke(lua_State *L, int nargs, const ErrorHandler &onError)
{
    bool success = true;
    if (!m_callbacks.empty())
    {
        // refers to the arguments on the stack; each call pushes its own copy of them
        const sol::variadic_args args(L, lua_gettop(L) - nargs + 1);

        // iterate over a copy, because callbacks can register or unregister callbacks while they run
        const auto callbacks = m_callbacks;
        for (const auto &callback : callbacks)
        {
            sol::protected_function_result result = callback(args);
            if (result.valid()) continue;

            success = false;
            if (!onError(result.get<sol::error>())) break;
        }
    }

    sol::stack::remove(L, -nargs, nargs);
    return success;
}
