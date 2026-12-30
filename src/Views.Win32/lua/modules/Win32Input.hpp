/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Input.hpp>

/**
 * \brief The Win32 implementation of the `input` table.
 */
class Win32Input : public LuaCore::Input
{
  public:
    sol::table get(sol::this_state state) override;
    sol::optional<std::string> prompt(const sol::object &caption, const sol::object &text) override;
    sol::optional<std::string> get_key_name_text(lua_Integer vk) override;
};
