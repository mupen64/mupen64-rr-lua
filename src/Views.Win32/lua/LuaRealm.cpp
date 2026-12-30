/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include <sol/sol.hpp>
#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Main.hpp"
#include <expected>
#include <filesystem>
#include <lua/LuaRealm.hpp>

#include <Common/Assert.hpp>

#include <Common.Views/ActionManager.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
#include <lua/LuaValues.hpp>
#include <memory>
#include <string>
#include <utility>
#include <vector>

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
    : m_path(path), stopping(std::move(stopping)), print(std::move(print))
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
}

std::expected<void, std::string> LuaRealm::start(const bool trusted)
{
    const auto env = shared_from_this();

    if (env->m_started)
    {
        return std::unexpected("Lua realm already started");
    }

    // Register before executing user code so API calls can find this realm.
    LuaRealmManager::instance().add_realm(env);

    const auto fail = [&](const sol::protected_function_result &result) {
        auto message = LuaCore::error_message(result);
        env->stop();
        return std::unexpected(std::move(message));
    };

    m_l.open_libraries();
    if (auto result = m_l.safe_script(mupen_api_lua_code(), sol::script_pass_on_error); !result.valid())
        return fail(result);

    LuaRealmManager::instance().register_functions(l());

    if (auto result = m_l.safe_script(inspect_lua_code(), sol::script_pass_on_error); !result.valid())
        return fail(result);

    const sol::protected_function apply_shims = m_l["__mupen_apply_shims"];
    if (auto result = apply_shims(); !result.valid()) return fail(result);
    m_l["__mupen_apply_shims"] = sol::nil;

    // A failed prelude must never allow an untrusted script to run.
    if (!trusted)
    {
        if (auto result = m_l.safe_script(sandbox_lua_code(), sol::script_pass_on_error); !result.valid())
            return fail(result);
    }

    if (auto result = m_l.safe_script_file(m_path.string(), sol::script_pass_on_error); !result.valid())
        return fail(result);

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

    // Removal reenters the Lua thread and erases each registration.
    std::vector<std::string> paths;
    for (const auto &[path, registration] : registered_actions) paths.push_back(path);
    LuaThread::on_ui([&] {
        ActionManager::begin_batch_work();
        for (const auto &path : paths) ActionManager::remove(path);
        ActionManager::end_batch_work();
    });

    for (const auto &[id, callback] : active_breakpoints) g_main_ctx.core_ctx->dbg_remove_breakpoint(id);
    active_breakpoints.clear();
    pending_callbacks.clear();

    for (const auto &[key, handlers] : m_handlers)
        LuaRealmManager::instance().m_callback_counts[key] -= handlers.size();
    m_handlers.clear();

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
