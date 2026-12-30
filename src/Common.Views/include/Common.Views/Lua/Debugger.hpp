/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>
#include <unordered_map>

#include <sol/sol.hpp>

#include <Core/API.hpp>
#include <Core/Types.hpp>
#include <Common.Views/Lua/Callback.hpp>
#include <Common.Views/Lua/Module.hpp>
#include <Common.Views/Lua/Scheduler.hpp>
#include <Common.Views/Lua/ScriptHost.hpp>

namespace LuaCore
{
/**
 * \brief The `debugger` table.
 */
class Debugger : public Module
{
  public:
    Debugger(Core::CoreCtx &core, ScriptHost &host, Scheduler &scheduler)
        : m_core(core), m_host(host), m_scheduler(scheduler)
    {
    }

    void register_functions(sol::state_view lua) override;
    void stop() override;

    virtual Core::CoreBreakpointId add_breakpoint(lua_Integer address, sol::object handler);
    virtual void remove_breakpoint(Core::CoreBreakpointId id);
    virtual std::string disassemble(const sol::table &cpu);

  private:
    Core::CoreCtx &m_core;
    ScriptHost &m_host;
    Scheduler &m_scheduler;
    std::unordered_map<Core::CoreBreakpointId, Callback::Function> m_active_breakpoints;
    bool m_stopped{};
};
} // namespace LuaCore
