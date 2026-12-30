/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>

#include <Common.Views/Lua/Wgui.hpp>

class LuaRealm;
class LuaRenderer;

/**
 * \brief The `wgui` table, drawing with GDI and GDI+ onto the script's renderer.
 */
class Win32Wgui : public LuaCore::Wgui
{
  public:
    explicit Win32Wgui(LuaRealm &realm);

    void stop() override;

    void set_brush(sol::stack_object color) override;
    void set_pen(sol::stack_object color, sol::stack_object pen_width) override;
    void set_color(sol::stack_object color) override;
    void set_bk(sol::stack_object color) override;
    void set_font(lua_Number font_size, sol::stack_object family, sol::stack_object font_style) override;
    void text(lua_Number x, lua_Number y, sol::stack_object value) override;
    void draw_text(sol::stack_object value, sol::stack_object bounds, sol::stack_object options) override;
    void draw_text_alt(sol::stack_object value, sol::stack_object flags, sol::stack_object left, sol::stack_object top,
        sol::stack_object right, sol::stack_object bottom) override;
    sol::table get_text_extent(sol::this_state L, sol::stack_object value) override;
    void rect(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom, sol::stack_object corner_width,
        sol::stack_object corner_height) override;
    void fill_rect(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom, lua_Number red,
        lua_Number green, lua_Number blue) override;
    void fill_rect_alpha(lua_Number x, lua_Number y, lua_Number w, lua_Number h, sol::stack_object color) override;
    void fill_ellipse_alpha(lua_Number x, lua_Number y, lua_Number w, lua_Number h, sol::stack_object color) override;
    void fill_polygon_alpha(sol::table points, sol::stack_object alpha, sol::stack_object red, sol::stack_object green,
        sol::stack_object blue) override;
    lua_Integer load_image(sol::stack_object filename) override;
    void delete_image(sol::stack_object index) override;
    bool save_image(sol::stack_object index, sol::stack_object filename) override;
    void draw_image(sol::this_state L, sol::stack_object index, sol::variadic_args arguments) override;
    lua_Integer load_screen() override;
    void load_screen_reset() override;
    sol::table get_image_info(sol::this_state L, sol::stack_object index) override;
    void ellipse(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom) override;
    void polygon(sol::table points) override;
    void line(lua_Number x1, lua_Number y1, lua_Number x2, lua_Number y2) override;
    void set_clip(
        sol::stack_object left, sol::stack_object top, sol::stack_object width, sol::stack_object height) override;
    void reset_clip() override;

  private:
    LuaRenderer &renderer();

    LuaRealm &m_realm;
    bool m_stopped{};
};
