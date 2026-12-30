/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string_view>

#include <sol/sol.hpp>

namespace LuaCore
{
/**
 * \brief A part of the Lua API. Every script has its own instance of each module.
 *
 * Modules have one virtual method per Lua function. Methods that depend on the frontend call `unsupported` until a
 * frontend overrides them.
 *
 * Modules must outlive the Lua state, since finalizers can call into them while it's being closed. Because of that,
 * they have to release their references into the state in `stop`.
 */
class Module
{
  public:
    Module() = default;
    virtual ~Module() = default;

    Module(const Module &) = delete;
    Module &operator=(const Module &) = delete;
    Module(Module &&) = delete;
    Module &operator=(Module &&) = delete;

    /**
     * \brief Adds the module's functions to a Lua state.
     */
    virtual void register_functions(sol::state_view lua) = 0;

    /**
     * \brief Releases everything the script registered. Called on the Lua thread after the script's atstop handlers.
     */
    virtual void stop() {}

  protected:
    /**
     * \brief Raises an error for a function that the current frontend doesn't implement.
     * \param function The full name of the Lua function, e.g. "wgui.text".
     */
    [[noreturn]] static void unsupported(std::string_view function);
};
} // namespace LuaCore
