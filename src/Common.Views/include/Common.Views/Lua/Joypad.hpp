/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>

#include <Common.Views/Lua/ControllerState.hpp>
#include <Common.Views/Lua/Module.hpp>

namespace LuaCore
{
/**
 * \brief The `joypad` table.
 */
class Joypad : public Module
{
  public:
    explicit Joypad(ControllerState &controllers) : m_controllers(controllers) {}

    void register_functions(sol::state_view lua) override;

    virtual sol::table get(sol::object port, sol::this_state state);
    virtual sol::table set(sol::object port_or_buttons, sol::optional<sol::table> buttons);
    virtual lua_Integer count();

  private:
    ControllerState &m_controllers;
};
} // namespace LuaCore
