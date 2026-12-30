/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/IOHelper.hpp>

/**
 * \brief The Win32 implementation of the `iohelper` table.
 */
class Win32IOHelper : public LuaCore::IOHelper
{
  public:
    std::string file_dialog(sol::stack_object value, int32_t type) override;
};
