/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <optional>

#include <sol/sol.hpp>

#include <Common.Views/Hotkey.hpp>
#include <Common.Views/Lua/Hotkey.hpp>

/**
 * \brief The Win32 implementation of the `hotkey` table.
 */
class Win32Hotkey : public LuaCore::Hotkey
{
  public:
    sol::variadic_results prompt(sol::this_state state, sol::stack_object value) override;

  protected:
    std::optional<::Hotkey::Trigger> vk_to_trigger(uint32_t vk) override;
};
