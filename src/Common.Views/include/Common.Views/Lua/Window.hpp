/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>

#include <Common.Views/Lua/Module.hpp>

namespace LuaCore
{
/**
 * \brief The Window type, along with `emu.create_window` and `emu.main_window`.
 * \remarks Must be registered after the module that creates the `emu` table.
 */
class Window : public Module
{
  public:
    void register_functions(sol::state_view lua) override;

    virtual sol::object create(const sol::table &options);
    virtual sol::object main(sol::this_state state);

    virtual void atpaint(const sol::object &self, const sol::function &callback, const sol::object &remove);
    virtual void atkey(const sol::object &self, const sol::function &callback, const sol::object &remove);
    virtual void atmouse(const sol::object &self, const sol::function &callback, const sol::object &remove);
    virtual void closed(const sol::object &self, const sol::function &callback, const sol::object &remove);
    virtual void resize(const sol::object &self, lua_Integer requested_width, lua_Integer requested_height);
    virtual sol::table size(const sol::object &self);
    virtual sol::table mouse_position(const sol::object &self);

  protected:
    static constexpr const char *WINDOW_MT = "Mupen.Window";
};
} // namespace LuaCore
