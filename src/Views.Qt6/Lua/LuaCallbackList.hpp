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

/**
 * @brief A list of Lua functions registered for one event.
 */
class LuaCallbackList
{
  public:
    /** Called with each callback error; returns whether to keep invoking the remaining callbacks. */
    using ErrorHandler = std::function<bool(const sol::error &)>;

    void add(lua_State *L, const sol::main_reference &func, const sol::reference &errorHandler);
    /** Removes one registration of `func`; returns false if it was not registered. */
    bool remove(const sol::main_reference &func);
    void clear() { m_callbacks.clear(); }
    bool empty() const { return m_callbacks.empty(); }

    /**
     * @brief Calls each callback with the top `nargs` values on the Lua stack, then pops them.
     * @return false if any callback raised an error.
     */
    bool invoke(lua_State *L, int nargs, const ErrorHandler &onError);

  private:
    std::vector<sol::main_protected_function> m_callbacks;
};

/**
 * @brief One LuaCallbackList per value of `Key`, an enum ending in `NumKeys`.
 */
template <class Key> class LuaCallbackMap
{
  public:
    LuaCallbackList &operator[](Key key) { return m_lists[static_cast<size_t>(key)]; }

    void clear()
    {
        for (auto &list : m_lists) list.clear();
    }

  private:
    std::array<LuaCallbackList, static_cast<size_t>(Key::NumKeys)> m_lists;
};
