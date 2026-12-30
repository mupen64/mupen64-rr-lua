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
 * \brief The `wgui` table.
 */
class Wgui : public Module
{
  public:
    void register_functions(sol::state_view lua) override;

    virtual void set_brush(sol::stack_object color);
    virtual void set_pen(sol::stack_object color, sol::stack_object pen_width);
    virtual void set_color(sol::stack_object color);
    virtual void set_bk(sol::stack_object color);
    virtual void set_font(lua_Number font_size, sol::stack_object family, sol::stack_object font_style);
    virtual void text(lua_Number x, lua_Number y, sol::stack_object value);
    virtual void draw_text(sol::stack_object value, sol::stack_object bounds, sol::stack_object options);
    virtual void draw_text_alt(sol::stack_object value, sol::stack_object flags, sol::stack_object left,
        sol::stack_object top, sol::stack_object right, sol::stack_object bottom);
    virtual sol::table get_text_extent(sol::this_state L, sol::stack_object value);
    virtual void rect(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom,
        sol::stack_object corner_width, sol::stack_object corner_height);
    virtual void fill_rect(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom, lua_Number red,
        lua_Number green, lua_Number blue);
    virtual void fill_rect_alpha(lua_Number x, lua_Number y, lua_Number w, lua_Number h, sol::stack_object color);
    virtual void fill_ellipse_alpha(lua_Number x, lua_Number y, lua_Number w, lua_Number h, sol::stack_object color);
    virtual void fill_polygon_alpha(sol::table points, sol::stack_object alpha, sol::stack_object red,
        sol::stack_object green, sol::stack_object blue);
    virtual lua_Integer load_image(sol::stack_object filename);
    virtual void delete_image(sol::stack_object index);
    virtual bool save_image(sol::stack_object index, sol::stack_object filename);
    virtual void draw_image(sol::this_state L, sol::stack_object index, sol::variadic_args arguments);
    virtual lua_Integer load_screen();
    virtual void load_screen_reset();
    virtual sol::table get_image_info(sol::this_state L, sol::stack_object index);
    virtual void ellipse(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom);
    virtual void polygon(sol::table points);
    virtual void line(lua_Number x1, lua_Number y1, lua_Number x2, lua_Number y2);
    virtual void set_clip(
        sol::stack_object left, sol::stack_object top, sol::stack_object width, sol::stack_object height);
    virtual void reset_clip();
};
} // namespace LuaCore
