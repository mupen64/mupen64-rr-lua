/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>
#include <string_view>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Emu.hpp>

/**
 * \brief The Win32 implementation of the `emu` table.
 */
class Win32Emu : public LuaCore::Emu
{
  public:
    using LuaCore::Emu::Emu;

    sol::object get_pref(std::string_view pref, sol::this_state state) override;
    std::string get_version(sol::object version_type) override;
    void screenshot(sol::stack_object value) override;
    sol::object play_sound(sol::stack_object value, sol::variadic_args args, sol::this_state state) override;
    bool is_main_window_in_foreground() override;
};
