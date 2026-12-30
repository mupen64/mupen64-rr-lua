/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common.Views/Lua/Global.hpp>

/**
 * \brief The Win32 implementation of the global functions.
 */
class Win32Global : public LuaCore::Global
{
  public:
    using LuaCore::Global::Global;

    void exit() override;
};
