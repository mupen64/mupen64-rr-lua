/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <functional>
#include <type_traits>

namespace LuaCore
{
/**
 * \brief Runs work on the threads Lua modules interact with.
 * \remarks Must outlive all scripts, since native code can hold on to callbacks of a script that was already stopped.
 */
class Scheduler
{
  public:
    Scheduler() = default;
    virtual ~Scheduler() = default;

    Scheduler(const Scheduler &) = delete;
    Scheduler &operator=(const Scheduler &) = delete;
    Scheduler(Scheduler &&) = delete;
    Scheduler &operator=(Scheduler &&) = delete;

    /**
     * \brief Runs a function on the UI thread and waits for it. Must be called from the Lua thread.
     */
    virtual void invoke_ui(const std::function<void()> &func) = 0;

    /**
     * \brief Runs a function on the Lua thread and waits for it. Can be called from any thread, including the UI thread
     * while the Lua thread is waiting for it.
     */
    virtual void invoke_lua(const std::function<void()> &func) = 0;

    /**
     * \brief Queues a function to run on a background thread.
     */
    virtual void submit_task(const std::function<void()> &func) = 0;

    /**
     * \brief Like `invoke_ui`, but returns the function's result.
     */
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
};
} // namespace LuaCore
