/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Wgui.hpp>

#include <sol/sol.hpp>

namespace LuaCore
{
void Wgui::register_functions(sol::state_view lua)
{
    auto wgui = lua.create_named_table("wgui");
    wgui.set_function("setbrush", &Wgui::set_brush, this);
    wgui.set_function("setpen", &Wgui::set_pen, this);
    wgui.set_function("setcolor", &Wgui::set_color, this);
    wgui.set_function("setbk", &Wgui::set_bk, this);
    wgui.set_function("setfont", &Wgui::set_font, this);
    wgui.set_function("text", &Wgui::text, this);
    wgui.set_function("drawtext", &Wgui::draw_text, this);
    wgui.set_function("drawtextalt", &Wgui::draw_text_alt, this);
    wgui.set_function("gettextextent", &Wgui::get_text_extent, this);
    wgui.set_function("rect", &Wgui::rect, this);
    wgui.set_function("fillrect", &Wgui::fill_rect, this);
    wgui.set_function("fillrecta", &Wgui::fill_rect_alpha, this);
    wgui.set_function("fillellipsea", &Wgui::fill_ellipse_alpha, this);
    wgui.set_function("fillpolygona", &Wgui::fill_polygon_alpha, this);
    wgui.set_function("loadimage", &Wgui::load_image, this);
    wgui.set_function("deleteimage", &Wgui::delete_image, this);
    wgui.set_function("saveimage", &Wgui::save_image, this);
    wgui.set_function("drawimage", &Wgui::draw_image, this);
    wgui.set_function("loadscreen", &Wgui::load_screen, this);
    wgui.set_function("loadscreenreset", &Wgui::load_screen_reset, this);
    wgui.set_function("getimageinfo", &Wgui::get_image_info, this);
    wgui.set_function("ellipse", &Wgui::ellipse, this);
    wgui.set_function("polygon", &Wgui::polygon, this);
    wgui.set_function("line", &Wgui::line, this);
    wgui.set_function("setclip", &Wgui::set_clip, this);
    wgui.set_function("resetclip", &Wgui::reset_clip, this);
}

void Wgui::set_brush(sol::stack_object)
{
    unsupported("wgui.setbrush");
}

void Wgui::set_pen(sol::stack_object, sol::stack_object)
{
    unsupported("wgui.setpen");
}

void Wgui::set_color(sol::stack_object)
{
    unsupported("wgui.setcolor");
}

void Wgui::set_bk(sol::stack_object)
{
    unsupported("wgui.setbk");
}

void Wgui::set_font(lua_Number, sol::stack_object, sol::stack_object)
{
    unsupported("wgui.setfont");
}

void Wgui::text(lua_Number, lua_Number, sol::stack_object)
{
    unsupported("wgui.text");
}

void Wgui::draw_text(sol::stack_object, sol::stack_object, sol::stack_object)
{
    unsupported("wgui.drawtext");
}

void Wgui::draw_text_alt(
    sol::stack_object, sol::stack_object, sol::stack_object, sol::stack_object, sol::stack_object, sol::stack_object)
{
    unsupported("wgui.drawtextalt");
}

sol::table Wgui::get_text_extent(sol::this_state, sol::stack_object)
{
    unsupported("wgui.gettextextent");
}

void Wgui::rect(lua_Number, lua_Number, lua_Number, lua_Number, sol::stack_object, sol::stack_object)
{
    unsupported("wgui.rect");
}

void Wgui::fill_rect(lua_Number, lua_Number, lua_Number, lua_Number, lua_Number, lua_Number, lua_Number)
{
    unsupported("wgui.fillrect");
}

void Wgui::fill_rect_alpha(lua_Number, lua_Number, lua_Number, lua_Number, sol::stack_object)
{
    unsupported("wgui.fillrecta");
}

void Wgui::fill_ellipse_alpha(lua_Number, lua_Number, lua_Number, lua_Number, sol::stack_object)
{
    unsupported("wgui.fillellipsea");
}

void Wgui::fill_polygon_alpha(sol::table, sol::stack_object, sol::stack_object, sol::stack_object, sol::stack_object)
{
    unsupported("wgui.fillpolygona");
}

lua_Integer Wgui::load_image(sol::stack_object)
{
    unsupported("wgui.loadimage");
}

void Wgui::delete_image(sol::stack_object)
{
    unsupported("wgui.deleteimage");
}

bool Wgui::save_image(sol::stack_object, sol::stack_object)
{
    unsupported("wgui.saveimage");
}

void Wgui::draw_image(sol::this_state, sol::stack_object, sol::variadic_args)
{
    unsupported("wgui.drawimage");
}

lua_Integer Wgui::load_screen()
{
    unsupported("wgui.loadscreen");
}

void Wgui::load_screen_reset()
{
    unsupported("wgui.loadscreenreset");
}

sol::table Wgui::get_image_info(sol::this_state, sol::stack_object)
{
    unsupported("wgui.getimageinfo");
}

void Wgui::ellipse(lua_Number, lua_Number, lua_Number, lua_Number)
{
    unsupported("wgui.ellipse");
}

void Wgui::polygon(sol::table)
{
    unsupported("wgui.polygon");
}

void Wgui::line(lua_Number, lua_Number, lua_Number, lua_Number)
{
    unsupported("wgui.line");
}

void Wgui::set_clip(sol::stack_object, sol::stack_object, sol::stack_object, sol::stack_object)
{
    unsupported("wgui.setclip");
}

void Wgui::reset_clip()
{
    unsupported("wgui.resetclip");
}
} // namespace LuaCore
