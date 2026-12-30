/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Main.hpp"
#include <lua/LuaCallback.hpp>
#include <lua/LuaRealmManager.hpp>
#include <sol/sol.hpp>

namespace LuaCore::Debugger
{
static Core::CoreBreakpointId add_breakpoint(sol::this_state state, lua_Integer address, sol::object handler)
{
    auto *realm = LuaRealmManager::instance().get_by_state(state);
    LuaRealm::Callback fn;
    if (handler.get_type() == sol::type::function) fn = std::make_shared<sol::main_protected_function>(handler);

    const LuaCallback callback{realm->weak_from_this(), fn};
    const auto id = g_main_ctx.core_ctx->dbg_add_breakpoint(address, [callback](const Core::CoreDbgCPUState &cpu) {
        if (callback.function.expired()) return;
        callback.invoke([&](LuaRealm &owner, const auto &fn) {
            if (owner.is_stopping) return;
            sol::state_view lua(owner.l());
            (*fn)(lua.create_table_with("address", cpu.address, "opcode", cpu.opcode));
        });
    });
    realm->active_breakpoints.emplace(id, std::move(fn));
    return id;
}

static void remove_breakpoint(sol::this_state state, Core::CoreBreakpointId id)
{
    auto *realm = LuaRealmManager::instance().get_by_state(state);
    g_main_ctx.core_ctx->dbg_remove_breakpoint(id);
    realm->active_breakpoints.erase(id);
}

static std::string disassemble(const sol::table &cpu)
{
    const auto address = cpu.get<lua_Integer>("address");
    const auto opcode = cpu.get<lua_Integer>("opcode");
    return g_main_ctx.core_ctx->dbg_disassemble({static_cast<uintptr_t>(address), static_cast<uint32_t>(opcode)});
}
} // namespace LuaCore::Debugger
