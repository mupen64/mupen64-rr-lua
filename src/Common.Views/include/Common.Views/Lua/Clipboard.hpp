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
 * \brief The `clipboard` table.
 */
class Clipboard : public Module
{
  public:
    void register_functions(sol::state_view lua) override;

    virtual sol::optional<std::string> get(const std::string &type);
    virtual sol::optional<std::string> get_content_type();
    virtual bool set(const std::string &type, sol::stack_object value);
    virtual bool clear();
};
} // namespace LuaCore
