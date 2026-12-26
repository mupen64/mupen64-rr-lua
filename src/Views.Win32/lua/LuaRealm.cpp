/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Views/LuaHelpers.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Main.hpp"
#include <cstddef>
#include <expected>
#include <filesystem>
#include <lua.hpp>
#include <lua/LuaRealm.hpp>

#include <Common/Assert.hpp>

#include <Common.Views/ActionManager.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
#include <memory>
#include <string>
#include <utility>

static const std::string &mupen_api_lua_code()
{
    static const std::string code = load_resource_as_string(IDR_API_LUA_FILE, MAKEINTRESOURCE(TEXTFILE));
    return code;
}

static const std::string &inspect_lua_code()
{
    static const std::string code = load_resource_as_string(IDR_INSPECT_LUA_FILE, MAKEINTRESOURCE(TEXTFILE));
    return code;
}

static const std::string &sandbox_lua_code()
{
    static const std::string code = load_resource_as_string(IDR_SANDBOX_LUA_FILE, MAKEINTRESOURCE(TEXTFILE));
    return code;
}

LuaRealm::LuaRealm(const std::filesystem::path &path, LuaStoppingFn stopping, LuaPrintFn print)
    : m_l(luaL_newstate()), m_path(path), stopping(std::move(stopping)), print(std::move(print))
{
    need(LuaThread::is_current(), "LuaRealm constructor must be called on the Lua thread");
}

std::shared_ptr<LuaRealm> LuaRealm::create(const std::filesystem::path &path, LuaStoppingFn stopping, LuaPrintFn print)
{
    return std::shared_ptr<LuaRealm>(new LuaRealm(path, std::move(stopping), std::move(print)));
}

LuaRealm::~LuaRealm()
{
    need(LuaThread::is_current(), "LuaRealm destructor must be called on the Lua thread");
    if (m_l)
    {
        lua_freecallbacks(m_l);
        lua_close(m_l);
        m_l = nullptr;
    }
}

std::expected<void, std::string> LuaRealm::start(const bool trusted)
{
    const auto env = shared_from_this();

    if (env->m_started)
    {
        return std::unexpected("Lua realm already started");
    }

    m_trusted = trusted;

    // Register before executing user code so API calls can find this realm.
    LuaRealmManager::instance().add_realm(env);

    bool has_error = false;

    if (luaL_dostring(env->l(), mupen_api_lua_code().c_str()))
    {
        has_error = true;
        goto fail;
    }

    LuaRealmManager::instance().register_functions(env->l());

    if (luaL_dostring(env->l(), inspect_lua_code().c_str()))
    {
        has_error = true;
        goto fail;
    }

    lua_getglobal(env->l(), "__mupen_apply_shims");
    if (!lua_isfunction(env->l(), -1) || lua_pcall(env->l(), 0, 0, 0))
    {
        has_error = true;
        goto fail;
    }
    lua_pushnil(env->l());
    lua_setglobal(env->l(), "__mupen_apply_shims");

    if (!m_trusted && luaL_dostring(env->l(), sandbox_lua_code().c_str()))
    {
        has_error = true;
        goto fail;
    }

    // Do not run the user script if a prelude failed, as that could compromise the sandbox.
    if (luaL_dofile(env->l(), env->m_path.string().c_str()))
    {
        has_error = true;
    }

fail:
    if (has_error)
    {
        size_t message_len = 0;
        const char *message = lua_tolstring(env->l(), -1, &message_len);
        const std::string error = message ? std::string(message, message_len)
                                          : "(unknown error in script's global scope, not of type string or number)";
        env->stop();
        return std::unexpected(error);
    }

    env->m_started = true;
    return {};
}

void LuaRealm::stop()
{
    const auto env = shared_from_this();
    if (env->is_stopping) return;
    env->is_stopping = true;
    need(env->l(), "LuaRealm::stop: Lua realm is already stopped");

    LuaRealmManager::instance().call_by_key(env.get(), LuaRealmManager::REG_ATSTOP);

    for (const auto &window : env->windows) window->close();

    env->stopping(env.get());

    env->renderer.pre_shutdown();
    for (const auto &window : env->windows) window->renderer->pre_shutdown();

    const auto actions = env->registered_actions;
    LuaThread::on_ui([&] {
        ActionManager::begin_batch_work();
        for (const auto &[action, original] : actions)
        {
            ActionManager::remove(action);
        }
        ActionManager::end_batch_work();
    });

    for (const auto &pair : env->active_breakpoints)
    {
        g_main_ctx.core_ctx->dbg_remove_breakpoint(pair.first);
        lua_freecallback(env->l(), pair.second);
    }

    for (auto callback : env->step_callbacks)
    {
        lua_freecallback(env->l(), callback);
    }

    for (int key = LuaRealmManager::REG_LUACLASS; key < LuaRealmManager::_COUNT; ++key)
    {
        lua_rawgeti(env->l(), LUA_REGISTRYINDEX, key);
        if (lua_isnil(env->l(), -1))
        {
            lua_pop(env->l(), 1);
            continue;
        }

        const int n = luaL_len(env->l(), -1);
        g_view_logger->trace(L"Unsubscribing {} functions of key {}...", n, static_cast<int>(key));

        LuaRealmManager::instance().m_callback_counts[key] -= n;

        lua_newtable(env->l());
        lua_rawseti(env->l(), LUA_REGISTRYINDEX, key);

        lua_pop(env->l(), 1);
    }

    LuaRealmManager::instance().remove_realm(env.get());
    for (const auto &window : env->windows)
    {
        window->close();
        window->renderer->shutdown();
        LuaThread::on_ui([&] { DestroyWindow(window->hwnd); });
    }
    env->renderer.shutdown();

    g_view_logger->info("Lua destroyed");
}
