/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Module.hpp>

namespace LuaCore
{
/**
 * \brief The `input` table.
 */
class Input : public Module
{
  public:
    void register_functions(sol::state_view lua) override;

    virtual sol::table get(sol::this_state state);
    virtual sol::table diff(const sol::object &current, const sol::object &previous_value);
    virtual sol::optional<std::string> prompt(const sol::object &caption, const sol::object &text);
    virtual sol::optional<std::string> get_key_name_text(lua_Integer vk);
};
} // namespace LuaCore
