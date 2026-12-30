/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <lua/LuaRealm.hpp>
#include <lua/LuaThread.hpp>
#include <memory>
#include <sol/sol.hpp>

// Only the Lua thread owns registry references. Native code can copy and destroy
// these handles on any thread, including after deregistration or realm shutdown.
struct LuaCallback
{
    std::weak_ptr<LuaRealm> owner;
    std::weak_ptr<sol::main_protected_function> function;

    template <typename F> void invoke(F &&call) const
    {
        LuaThread::invoke_reentrant([&] {
            auto realm = owner.lock();
            if (!realm || realm->is_stopping) return;
            if (auto fn = function.lock()) call(*realm, fn);
        });
    }
};
