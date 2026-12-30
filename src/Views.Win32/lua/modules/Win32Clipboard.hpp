/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Clipboard.hpp>

/**
 * \brief The Win32 implementation of the `clipboard` table.
 */
class Win32Clipboard : public LuaCore::Clipboard
{
  public:
    sol::optional<std::string> get(const std::string &type) override;
    sol::optional<std::string> get_content_type() override;
    bool set(const std::string &type, sol::stack_object value) override;
    bool clear() override;
};
