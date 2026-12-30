/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <lua.hpp>
#include <Common.Views/LuaHelpers.hpp>

#include "Main.hpp"
#include <lua/LuaRenderer.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>

namespace LuaCore::Debugger
{

static void push_cpu_state(lua_State *L, const Core::CoreDbgCPUState &state)
{
    lua_newtable(L);
    lua_pushinteger(L, state.address);
    lua_setfield(L, -2, "address");
    lua_pushinteger(L, state.opcode);
    lua_setfield(L, -2, "opcode");
}

static int add_breakpoint(lua_State *L)
{
    const auto env = LuaRealmManager::instance().get_by_state(L);

    const uintptr_t address = luaL_checkinteger(L, 1);
    const auto callback = lua_optcallback(L, 2);

    const auto id = std::make_shared<Core::CoreBreakpointId>();
    *id = g_main_ctx.core_ctx->dbg_add_breakpoint(
        address, [owner = env->weak_from_this(), id, callback](const Core::CoreDbgCPUState &state) {
            if (!callback) return;
            LuaThread::invoke([&] {
                const auto realm = owner.lock();
                if (!realm || realm->is_stopping) return;
                const auto entry = std::ranges::find(
                    realm->active_breakpoints, *id, &std::pair<Core::CoreBreakpointId, uintptr_t *>::first);
                if (entry == realm->active_breakpoints.end()) return;

                auto *L = realm->l();
                lua_pushcallback(L, callback, false);
                push_cpu_state(L, state);
                if (lua_pcall(L, 1, 0, 0) != LUA_OK) lua_pop(L, 1);
            });
        });

    env->active_breakpoints.emplace_back(*id, callback);

    lua_pushinteger(L, *id);
    return 1;
}

static int remove_breakpoint(lua_State *L)
{
    const auto env = LuaRealmManager::instance().get_by_state(L);

    const Core::CoreBreakpointId id = luaL_checkinteger(L, 1);

    g_main_ctx.core_ctx->dbg_remove_breakpoint(id);

    const auto it = std::find_if(env->active_breakpoints.begin(), env->active_breakpoints.end(),
        [&](const std::pair<Core::CoreBreakpointId, uintptr_t *> &v) { return v.first == id; });
    if (it != env->active_breakpoints.end())
    {
        lua_freecallback(L, it->second);
        env->active_breakpoints.erase(it);
    }

    return 0;
}

static int disassemble(lua_State *L)
{
    lua_getfield(L, 1, "address");
    const uintptr_t address = luaL_checkinteger(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 1, "opcode");
    const uint32_t opcode = luaL_checkinteger(L, -1);
    lua_pop(L, 1);

    const auto str = g_main_ctx.core_ctx->dbg_disassemble({address, opcode});

    lua_pushstring(L, str.c_str());
    return 1;
}

} // namespace LuaCore::Debugger
