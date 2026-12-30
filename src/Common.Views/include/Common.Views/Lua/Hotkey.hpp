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
#include <Common.Views/Lua/Module.hpp>

namespace LuaCore
{
/**
 * \brief The `hotkey` table, and the conversion of hotkeys from and to Lua.
 */
class Hotkey : public Module
{
  public:
    void register_functions(sol::state_view lua) override;

    virtual sol::variadic_results prompt(sol::this_state state, sol::stack_object value);

    /**
     * \brief Converts a hotkey table to a hotkey.
     */
    ::Hotkey check_hotkey(const sol::table &options);

    /**
     * \brief Converts a hotkey to a hotkey table.
     */
    static sol::table make_hotkey(sol::state_view lua, const ::Hotkey &hotkey);

  protected:
    /**
     * \return The trigger for a Windows virtual keycode, or nothing if there is none.
     */
    virtual std::optional<::Hotkey::Trigger> vk_to_trigger(uint32_t vk);
};
} // namespace LuaCore
