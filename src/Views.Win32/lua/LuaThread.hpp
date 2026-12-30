/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <functional>
#include <type_traits>

#include <Common.Views/Lua/Scheduler.hpp>

namespace LuaThread
{
void start();
void stop_async(const std::function<void()> &cleanup, const std::function<void()> &on_stopped);
bool is_current();

void post(const std::function<void()> &func);
void invoke(const std::function<void()> &func);

void invoke_reentrant(const std::function<void()> &func);
void invoke_ui(const std::function<void()> &func);

/**
 * \return The scheduler used by the Lua modules.
 */
LuaCore::Scheduler &scheduler();

template <typename F> auto on_ui(F &&func)
{
    using Result = std::invoke_result_t<F>;
    if constexpr (std::is_void_v<Result>)
    {
        invoke_ui(func);
    }
    else
    {
        Result result{};
        invoke_ui([&] { result = func(); });
        return result;
    }
}
} // namespace LuaThread
