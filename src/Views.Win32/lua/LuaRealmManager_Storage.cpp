/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Core/Types.hpp"
#include "Main.hpp"
#include <sol/sol.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>

#include <Common/Assert.hpp>

#include <Common.Views/IDialogService.hpp>
#include <memory>
#include <utility>
#include <vector>

LuaRealmManager &LuaRealmManager::instance()
{
    static LuaRealmManager host;
    return host;
}

const std::vector<std::shared_ptr<LuaRealm>> &LuaRealmManager::realms() const
{
    need(LuaThread::is_current(), "not on Lua thread");
    return m_realms;
}

void LuaRealmManager::add_realm(std::shared_ptr<LuaRealm> env)
{
    m_realms.push_back(std::move(env));
    m_has_realms.store(!m_realms.empty());
}

void LuaRealmManager::remove_realm(const LuaRealm *env)
{
    std::erase_if(m_realms, [env](const auto &active) { return active.get() == env; });
    m_has_realms.store(!m_realms.empty());
}

void LuaRealmManager::add(const std::shared_ptr<LuaRealm> &env)
{
    need(LuaThread::is_current(), "not on Lua thread");
    need(env != nullptr, "cannot add a null Lua realm");

    lua_atpanic(env->l(), [](lua_State *L) {
        const char *raw_msg = lua_tostring(L, -1);
        const std::string_view message = raw_msg ? raw_msg : "";
        LuaThread::on_ui([&] { DialogService::show_dialog(message, "Lua", Core::CoreMessageTone::Error); });
        return 0;
    });
    env->renderer.initialize();
}
