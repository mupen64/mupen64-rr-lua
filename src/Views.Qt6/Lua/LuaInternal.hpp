/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

// Private header shared by the Lua API modules (LuaGlobal, LuaEmu, LuaMemory).
// Not part of the public interface of the Lua library.

#include <future>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common/StrUtils.hpp>

#include <EmuContext.hpp>

#include "LuaRealm.hpp"

namespace LuaInternal
{

inline constexpr const char *REALM_KEY = "__mupen_lua_realm";

/**
 * @brief Retrieves the LuaRealm owning the given Lua state.
 */
LuaRealm *getRealm(lua_State *L);

/**
 * @brief Runs `fn` on the GUI thread, waits for it, and returns its result or rethrows its exception.
 * @param fn Must not use the Lua state; return plain values and convert them afterwards.
 * @throws std::runtime_error if the application is closing; sol turns it into a Lua error.
 */
template <typename F> std::invoke_result_t<std::decay_t<F> &> onGui(F &&fn)
{
    using Result = std::invoke_result_t<std::decay_t<F> &>;

    // shared, as closing the application can release this thread before the GUI is done with the task
    auto task = std::make_shared<std::packaged_task<Result()>>(std::forward<F>(fn));
    auto future = task->get_future();

    EmuContext *context = EmuContext::instance();
    if (!context || !context->invokeOnGuiBlocking([task] { (*task)(); }))
        throw std::runtime_error("The application is closing");
    return future.get();
}

/**
 * @brief Registers the global functions.
 */
void registerGlobalAPIs(sol::state_view &lua);

/**
 * @brief Registers the `emu` table.
 */
void registerEmuAPIs(sol::state_view &lua);

/**
 * @brief Registers the `memory` table.
 */
void registerMemoryAPIs(sol::state_view &lua);

/**
 * @brief Registers the `joypad` table.
 */
void registerJoypadAPIs(sol::state_view &state);

/**
 * @brief Registers the `debugger` table.
 */
void registerDebuggerAPIs(sol::state_view &lua);

/**
 * @brief Registers the `movie` table.
 */
void registerMovieAPIs(sol::state_view &lua);

/**
 * @brief Registers the `savestate` table.
 */
void registerSavestateAPIs(sol::state_view &lua);

/**
 * @brief Registers the `clipboard` table.
 */
void registerClipboardAPIs(sol::state_view &lua);

/**
 * @brief Registers the `painter` table.
 */
void registerPainterAPIs(sol::state_view &lua);

/**
 * @brief Registers the `input` table.
 */
void registerInputAPIs(sol::state_view &lua);

/**
 * @brief Registers the `action` table.
 */
void registerActionAPIs(sol::state_view &lua);

/**
 * @brief Registers the `hotkey` table.
 */
void registerHotkeyAPIs(sol::state_view &lua);

} // namespace LuaInternal
