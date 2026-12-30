/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Module.hpp>

namespace LuaCore
{
/**
 * \brief The `iohelper` table.
 */
class IOHelper : public Module
{
  public:
    void register_functions(sol::state_view lua) override;

    virtual std::string file_dialog(sol::stack_object value, int32_t type);
};
} // namespace LuaCore
