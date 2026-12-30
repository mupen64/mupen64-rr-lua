/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <memory>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Scheduler.hpp>
#include <Common.Views/Lua/ScriptHost.hpp>

namespace LuaCore
{
/**
 * \brief A handle to a Lua function for use by native code.
 *
 * Only the Lua thread owns registry references. Native code can copy and destroy these handles on any thread, including
 * after deregistration or script shutdown. Callbacks still run while the script is stopping, since atstop handlers can
 * invoke the script's own actions. Asynchronous events have to check `ScriptHost::stopping` themselves.
 */
struct Callback
{
    using Function = std::shared_ptr<sol::main_protected_function>;

    Scheduler *scheduler{};
    std::weak_ptr<ScriptHost> owner;
    std::weak_ptr<sol::main_protected_function> function;

    /**
     * \brief Calls `call(host, function)` on the Lua thread, unless the function is gone. The script and its modules
     * are kept alive during the call.
     */
    template <typename F> void invoke(F &&call) const
    {
        scheduler->invoke_lua([&] {
            auto host = owner.lock();
            if (!host) return;
            if (auto fn = function.lock()) call(*host, fn);
        });
    }
};
} // namespace LuaCore
