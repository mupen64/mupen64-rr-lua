/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>

#include <Common.Views/Lua/Avi.hpp>

/**
 * \brief The Win32 implementation of the `avi` table.
 */
class Win32Avi : public LuaCore::Avi
{
  public:
    void start_capture(sol::stack_object value) override;
    void stop_capture() override;
};
