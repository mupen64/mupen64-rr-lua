/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <vector>

#include <lua.hpp>
#include <sol/sol.hpp>
#include <std23/function_ref.h>

/**
 * @brief A list of Lua functions registered for one event.
 */
class LuaHandlerList
{
  public:
    /** @brief Called with each handler error; returns whether to keep invoking the remaining handlers. */
    using OnError = std::function<bool(const sol::error &)>;
    /** @brief Wraps each handler: must run `call`, which runs the handler, exactly once. */
    using AroundEach = std::function<void(std23::function_ref<void()> call)>;

    void add(lua_State *L, const sol::main_reference &func, const sol::reference &messageHandler);
    /** @brief Removes one registration of `func`; returns false if it was not registered. */
    bool remove(const sol::main_reference &func);
    void clear() { m_handlers.clear(); }
    bool empty() const { return m_handlers.empty(); }
    size_t size() const { return m_handlers.size(); }

    /**
     * @brief Calls each handler with the top `nargs` values on the Lua stack, then pops them.
     * @return false if any handler raised an error.
     */
    bool invoke(lua_State *L, int nargs, const OnError &onError, const AroundEach &aroundEach = {});

  private:
    std::vector<sol::main_protected_function> m_handlers;
};

/**
 * @brief One LuaHandlerList per value of `Key`, an enum ending in `NumKeys`.
 */
template <class Key> class LuaHandlerMap
{
  public:
    LuaHandlerList &operator[](Key key) { return m_lists[static_cast<size_t>(key)]; }

    void clear()
    {
        for (auto &list : m_lists) list.clear();
    }

  private:
    std::array<LuaHandlerList, static_cast<size_t>(Key::NumKeys)> m_lists;
};
