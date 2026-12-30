/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>

#include <Common.Views/Lua/Module.hpp>

namespace LuaCore
{
/**
 * \brief The `avi` table.
 */
class Avi : public Module
{
  public:
    void register_functions(sol::state_view lua) override;

    virtual void start_capture(sol::stack_object value);
    virtual void stop_capture();
};
} // namespace LuaCore
