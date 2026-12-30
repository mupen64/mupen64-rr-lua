/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Module.hpp>
#include <Common.Views/Lua/ScriptHost.hpp>

namespace LuaCore
{
/**
 * \brief The global functions, and the `os` functions which are replaced.
 */
class Global : public Module
{
  public:
    explicit Global(ScriptHost &host) : m_host(host) {}

    void register_functions(sol::state_view lua) override;

    virtual void print(sol::variadic_args args, sol::this_state state);
    virtual std::string tostringex(sol::variadic_args args, sol::this_state state);
    // The Lua `stop` function. `Module::stop` is unrelated.
    virtual void stop_script();
    virtual void exit();

  private:
    ScriptHost &m_host;
};
} // namespace LuaCore
