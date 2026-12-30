/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <expected>
#include <memory>
#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/CallbackKey.hpp>

namespace LuaCore
{
/**
 * \brief The running script that a set of Lua modules belongs to.
 * \remarks Must only be used on the Lua thread, except for copying and destroying handles from `weak_host`.
 */
class ScriptHost
{
  public:
    ScriptHost() = default;
    virtual ~ScriptHost() = default;

    ScriptHost(const ScriptHost &) = delete;
    ScriptHost &operator=(const ScriptHost &) = delete;
    ScriptHost(ScriptHost &&) = delete;
    ScriptHost &operator=(ScriptHost &&) = delete;

    /**
     * \return A handle that keeps the script and its modules alive while locked. Must only be locked on the Lua thread.
     */
    virtual std::weak_ptr<ScriptHost> weak_host() = 0;

    /**
     * \return Whether the script is stopping or stopped.
     */
    virtual bool stopping() const = 0;

    /**
     * \brief Prints text to the script's console.
     */
    virtual void print(const std::string &text) = 0;

    /**
     * \brief Prints text to the script's console, followed by a line break.
     */
    virtual void print_line(const std::string &text) = 0;

    /**
     * \return The value of a hint. The hint must exist in `LUA_HINTS`.
     */
    virtual std::string query_hint(const std::string &name) = 0;

    /**
     * \brief Changes the value of a hint.
     * \return An error message if the hint or its value is invalid, otherwise nothing.
     */
    virtual std::expected<void, std::string> try_set_hint(const std::string &name, const std::string &value) = 0;

    /**
     * \brief Registers or unregisters a function for an event.
     * \throws sol::error if the function to unregister isn't registered.
     */
    virtual void subscribe(CallbackKey key, sol::main_protected_function function, bool unregister) = 0;
};
} // namespace LuaCore
