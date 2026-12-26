/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaHandlerList.hpp"

#include <algorithm>
#include <optional>

void LuaHandlerList::add(lua_State *L, const sol::main_reference &func, const sol::reference &messageHandler)
{
    m_handlers.emplace_back(L, func, messageHandler);
}

bool LuaHandlerList::remove(const sol::main_reference &func)
{
    auto match = std::ranges::find_if(m_handlers, [&](const auto &handler) { return handler == func; });
    if (match == m_handlers.end()) return false;

    m_handlers.erase(match);
    return true;
}

bool LuaHandlerList::invoke(lua_State *L, int nargs, const OnError &onError, const AroundEach &aroundEach)
{
    bool success = true;
    if (!m_handlers.empty())
    {
        // refers to the arguments on the stack; each call pushes its own copy of them
        const sol::variadic_args args(L, lua_gettop(L) - nargs + 1);

        // iterate over a copy, because handlers can add or remove handlers while they run
        const auto handlers = m_handlers;
        for (const auto &handler : handlers)
        {
            // errors are handled after the wrapper returns
            std::optional<sol::error> error;
            const auto call = [&] {
                const sol::protected_function_result result = handler(args);
                if (!result.valid()) error = result.get<sol::error>();
            };
            if (aroundEach)
                aroundEach(call);
            else
                call();
            if (!error) continue;

            success = false;
            if (!onError(*error)) break;
        }
    }

    sol::stack::remove(L, -nargs, nargs);
    return success;
}
