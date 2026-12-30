/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Debugger.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include <sol/sol.hpp>

#include <Core/API.hpp>
#include <Core/Types.hpp>

namespace LuaCore
{
void Debugger::register_functions(sol::state_view lua)
{
    auto debugger = lua.create_named_table("debugger");
    debugger.set_function("add_breakpoint", &Debugger::add_breakpoint, this);
    debugger.set_function("remove_breakpoint", &Debugger::remove_breakpoint, this);
    debugger.set_function("disassemble", &Debugger::disassemble, this);
}

void Debugger::stop()
{
    m_stopped = true;
    for (const auto &[id, callback] : m_active_breakpoints) m_core.dbg_remove_breakpoint(id);
    m_active_breakpoints.clear();
}

Core::CoreBreakpointId Debugger::add_breakpoint(lua_Integer address, sol::object handler)
{
    if (m_stopped) throw sol::error("the script has stopped");

    Callback::Function fn;
    if (handler.get_type() == sol::type::function) fn = std::make_shared<sol::main_protected_function>(handler);

    const Callback callback{&m_scheduler, m_host.weak_host(), fn};
    const auto id = m_core.dbg_add_breakpoint(address, [callback](const Core::CoreDbgCPUState &cpu) {
        if (callback.function.expired()) return;
        callback.invoke([&](ScriptHost &host, const auto &fn) {
            if (host.stopping()) return;
            sol::state_view lua(fn->lua_state());
            (*fn)(lua.create_table_with("address", cpu.address, "opcode", cpu.opcode));
        });
    });
    m_active_breakpoints.emplace(id, std::move(fn));
    return id;
}

void Debugger::remove_breakpoint(Core::CoreBreakpointId id)
{
    m_core.dbg_remove_breakpoint(id);
    m_active_breakpoints.erase(id);
}

std::string Debugger::disassemble(const sol::table &cpu)
{
    const auto address = cpu.get<lua_Integer>("address");
    const auto opcode = cpu.get<lua_Integer>("opcode");
    return m_core.dbg_disassemble({static_cast<uintptr_t>(address), static_cast<uint32_t>(opcode)});
}
} // namespace LuaCore
