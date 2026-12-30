/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <lua.hpp>
#include <Common.Views/LuaHelpers.hpp>

#include <Main.hpp>
#include <ThreadPool.hpp>
#include <lua/LuaRealmManager.hpp>

#include <lua/LuaThread.hpp>

namespace LuaCore::Savestate
{
static Core::CoreSTJob lua_to_savestate_job(lua_State *l, const int i)
{
    const std::string str = lua_tostring(l, i);
    return str == "save" ? Core::CoreSTJob::Save : Core::CoreSTJob::Load;
}

static auto make_callback(lua_State *L)
{
    const auto owner = LuaRealmManager::instance().get_by_state(L)->weak_from_this();
    const auto callback = lua_tocallback(L, 3);
    return [owner, callback](const Core::CoreSTCallbackInfo &info, const std::vector<uint8_t> &buf) {
        LuaThread::invoke([&] {
            const auto realm = owner.lock();
            if (!realm || realm->is_stopping) return;

            auto *L = realm->l();
            lua_pushcallback(L, callback);
            lua_pushinteger(L, static_cast<lua_Integer>(info.result));
            lua_pushlstring(L, reinterpret_cast<const char *>(buf.data()), buf.size());
            if (lua_pcall(L, 2, 0, 0) != LUA_OK) lua_pop(L, 1);
        });
    };
}

static int do_file(lua_State *L)
{
    const std::filesystem::path path = lua_tostring(L, 1);
    const auto job = lua_to_savestate_job(L, 2);
    const auto callback = make_callback(L);
    const bool ignore_warnings = lua_toboolean(L, 4);

    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([=] {
        g_main_ctx.core_ctx->st_do_file(path, job, callback, ignore_warnings);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
    return 0;
}

static int do_slot(lua_State *L)
{
    const auto slot = lua_tointeger(L, 1) - 1;
    const auto job = lua_to_savestate_job(L, 2);
    const auto callback = make_callback(L);
    const bool ignore_warnings = lua_toboolean(L, 4);
    const auto path = LuaThread::on_ui([&] { return get_st_with_slot_path(slot); });

    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([=] {
        g_main_ctx.core_ctx->st_do_file(path, job, callback, ignore_warnings);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
    return 0;
}

static int do_memory(lua_State *L)
{
    size_t buffer_len{};
    const auto buffer_str = lua_tolstring(L, 1, &buffer_len);
    const auto job = lua_to_savestate_job(L, 2);
    const auto callback = make_callback(L);
    const bool ignore_warnings = lua_toboolean(L, 4);
    std::vector<uint8_t> buffer;
    if (buffer_str) buffer.assign(buffer_str, buffer_str + buffer_len);

    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([buffer = std::move(buffer), job, callback, ignore_warnings] {
        g_main_ctx.core_ctx->st_do_memory(buffer, job, callback, ignore_warnings);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
    return 0;
}
} // namespace LuaCore::Savestate
