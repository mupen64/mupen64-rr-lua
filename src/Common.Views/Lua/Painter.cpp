/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Painter.hpp>

#include <optional>

#include <sol/sol.hpp>

namespace LuaCore
{
void Painter::register_functions(sol::state_view lua)
{
    auto registry = lua.registry();
    const auto create_metatable = [&](const char *name) {
        auto table = lua.create_table();
        table["__name"] = name;
        registry[name] = table;
        return table;
    };

    auto image = create_metatable(IMAGE_MT);
    image.set_function("paint", &Painter::image_paint, this);
    image.set_function("close", &Painter::image_close, this);
    image.set_function("__gc", &Painter::image_gc, this);
    image.set_function("__index", &Painter::image_index, this);

    auto painter = create_metatable(PAINTER_MT);
    painter.set_function("clear", &Painter::painter_clear, this);
    painter.set_function("begin_path", &Painter::painter_begin_path, this);
    painter.set_function("move_to", &Painter::painter_move_to, this);
    painter.set_function("line_to", &Painter::painter_line_to, this);
    painter.set_function("cubic_to", &Painter::painter_cubic_to, this);
    painter.set_function("quadratic_to", &Painter::painter_quadratic_to, this);
    painter.set_function("arc", &Painter::painter_arc, this);
    painter.set_function("close_path", &Painter::painter_close_path, this);
    painter.set_function("get_transform", &Painter::painter_get_transform, this);
    painter.set_function("set_transform", &Painter::painter_set_transform, this);
    painter.set_function("get_alpha", &Painter::painter_get_alpha, this);
    painter.set_function("set_alpha", &Painter::painter_set_alpha, this);
    painter.set_function("save", &Painter::painter_save, this);
    painter.set_function("restore", &Painter::painter_restore, this);
    painter.set_function("clip", &Painter::painter_clip, this);
    painter.set_function("translate", &Painter::painter_translate, this);
    painter.set_function("rotate", &Painter::painter_rotate, this);
    painter.set_function("scale", &Painter::painter_scale, this);
    painter.set_function("stroke", &Painter::painter_stroke, this);
    painter.set_function("fill", &Painter::painter_fill, this);
    painter.set_function("text", &Painter::painter_text, this);
    painter.set_function("rect", &Painter::painter_rect, this);
    painter.set_function("round_rect", &Painter::painter_round_rect, this);
    painter.set_function("circle", &Painter::painter_circle, this);
    painter.set_function("line", &Painter::painter_line, this);
    painter.set_function("polyline", &Painter::painter_polyline, this);
    painter.set_function("polygon", &Painter::painter_polygon, this);
    painter.set_function("image", &Painter::painter_image, this);
    painter.set_function("__gc", &Painter::painter_gc, this);
    painter["__index"] = painter;

    auto matrix = create_metatable(MATRIX_MT);
    matrix.set_function("dx", &Painter::matrix_dx, this);
    matrix.set_function("dy", &Painter::matrix_dy, this);
    matrix.set_function("sx", &Painter::matrix_sx, this);
    matrix.set_function("sy", &Painter::matrix_sy, this);
    matrix.set_function("__gc", &Painter::matrix_gc, this);
    matrix.set_function("__index", &Painter::matrix_index, this);
    matrix.set_function("__newindex", &Painter::matrix_newindex, this);

    auto functions = lua.create_named_table("painter");
    functions.set_function("current", &Painter::current, this);
    functions.set_function("new_image", &Painter::new_image, this);
    functions.set_function("load_image", &Painter::load_image, this);
    functions.set_function("decode_image", &Painter::decode_image, this);
    functions.set_function("image_formats", &Painter::image_formats, this);
    functions.set_function("get_target_fps", &Painter::get_target_fps, this);
    functions.set_function("set_target_fps", &Painter::set_target_fps, this);
    functions.set_function("measure_text", &Painter::measure_text, this);
    functions.set_function("hittest_text_position", &Painter::hittest_text_position, this);
    functions.set_function("hittest_text_index", &Painter::hittest_text_index, this);
    functions["hitest_text_index"] = functions["hittest_text_index"];
}

sol::stack_count Painter::current(sol::this_state)
{
    unsupported("painter.current");
}

sol::stack_count Painter::new_image(sol::this_state, lua_Number, lua_Number)
{
    unsupported("painter.new_image");
}

sol::stack_count Painter::load_image(sol::this_state, sol::object)
{
    unsupported("painter.load_image");
}

sol::stack_count Painter::decode_image(sol::this_state, sol::stack_object)
{
    unsupported("painter.decode_image");
}

sol::table Painter::image_formats(sol::this_state)
{
    unsupported("painter.image_formats");
}

std::optional<float> Painter::get_target_fps(sol::this_state)
{
    unsupported("painter.get_target_fps");
}

void Painter::set_target_fps(sol::this_state, sol::stack_object)
{
    unsupported("painter.set_target_fps");
}

sol::table Painter::measure_text(sol::this_state, sol::object, sol::table, sol::object)
{
    unsupported("painter.measure_text");
}

sol::table Painter::hittest_text_position(sol::this_state, sol::object, lua_Number, lua_Number, sol::table, sol::object)
{
    unsupported("painter.hittest_text_position");
}

sol::table Painter::hittest_text_index(sol::this_state, sol::object, sol::object, sol::table, sol::object)
{
    unsupported("painter.hittest_text_index");
}

sol::stack_count Painter::image_paint(sol::this_state)
{
    unsupported("PainterImage:paint");
}

void Painter::image_close(sol::this_state)
{
    unsupported("PainterImage:close");
}

void Painter::image_gc(sol::this_state)
{
    // Finalizers must not raise.
}

sol::object Painter::image_index(sol::this_state, sol::stack_object, sol::stack_object)
{
    unsupported("PainterImage:__index");
}

void Painter::painter_clear(sol::stack_object, sol::object)
{
    unsupported("Painter:clear");
}

void Painter::painter_begin_path(sol::this_state)
{
    unsupported("Painter:begin_path");
}

void Painter::painter_move_to(sol::stack_object, lua_Number, lua_Number)
{
    unsupported("Painter:move_to");
}

void Painter::painter_line_to(sol::stack_object, lua_Number, lua_Number)
{
    unsupported("Painter:line_to");
}

void Painter::painter_cubic_to(
    sol::stack_object, lua_Number, lua_Number, lua_Number, lua_Number, lua_Number, lua_Number)
{
    unsupported("Painter:cubic_to");
}

void Painter::painter_quadratic_to(sol::stack_object, lua_Number, lua_Number, lua_Number, lua_Number)
{
    unsupported("Painter:quadratic_to");
}

void Painter::painter_arc(
    sol::stack_object, lua_Number, lua_Number, lua_Number, lua_Number, lua_Number, sol::stack_object)
{
    unsupported("Painter:arc");
}

void Painter::painter_close_path(sol::this_state)
{
    unsupported("Painter:close_path");
}

sol::stack_count Painter::painter_get_transform(sol::this_state)
{
    unsupported("Painter:get_transform");
}

void Painter::painter_set_transform(sol::this_state)
{
    unsupported("Painter:set_transform");
}

float Painter::painter_get_alpha(sol::this_state)
{
    unsupported("Painter:get_alpha");
}

void Painter::painter_set_alpha(sol::stack_object, lua_Number)
{
    unsupported("Painter:set_alpha");
}

void Painter::painter_save(sol::this_state)
{
    unsupported("Painter:save");
}

void Painter::painter_restore(sol::this_state)
{
    unsupported("Painter:restore");
}

void Painter::painter_clip(sol::stack_object, sol::table)
{
    unsupported("Painter:clip");
}

void Painter::painter_translate(sol::stack_object, lua_Number, lua_Number)
{
    unsupported("Painter:translate");
}

void Painter::painter_rotate(sol::stack_object, lua_Number)
{
    unsupported("Painter:rotate");
}

void Painter::painter_scale(sol::stack_object, lua_Number, lua_Number)
{
    unsupported("Painter:scale");
}

void Painter::painter_stroke(sol::stack_object, sol::object, sol::object)
{
    unsupported("Painter:stroke");
}

void Painter::painter_fill(sol::stack_object, sol::object)
{
    unsupported("Painter:fill");
}

void Painter::painter_text(sol::stack_object, sol::object, sol::table, sol::table)
{
    unsupported("Painter:text");
}

void Painter::painter_rect(sol::stack_object, sol::table)
{
    unsupported("Painter:rect");
}

void Painter::painter_round_rect(sol::stack_object, sol::table, lua_Number)
{
    unsupported("Painter:round_rect");
}

void Painter::painter_circle(sol::stack_object, sol::table)
{
    unsupported("Painter:circle");
}

void Painter::painter_line(sol::stack_object, lua_Number, lua_Number, lua_Number, lua_Number)
{
    unsupported("Painter:line");
}

void Painter::painter_polyline(sol::stack_object, sol::table)
{
    unsupported("Painter:polyline");
}

void Painter::painter_polygon(sol::stack_object, sol::table)
{
    unsupported("Painter:polygon");
}

void Painter::painter_image(sol::stack_object, sol::stack_object, sol::table, sol::object)
{
    unsupported("Painter:image");
}

void Painter::painter_gc(sol::this_state)
{
    // Finalizers must not raise.
}

float Painter::matrix_dx(sol::this_state)
{
    unsupported("PainterMatrix3x2:dx");
}

float Painter::matrix_dy(sol::this_state)
{
    unsupported("PainterMatrix3x2:dy");
}

float Painter::matrix_sx(sol::this_state)
{
    unsupported("PainterMatrix3x2:sx");
}

float Painter::matrix_sy(sol::this_state)
{
    unsupported("PainterMatrix3x2:sy");
}

void Painter::matrix_gc(sol::this_state)
{
    // Finalizers must not raise.
}

sol::object Painter::matrix_index(sol::this_state, sol::stack_object, sol::stack_object)
{
    unsupported("PainterMatrix3x2:__index");
}

void Painter::matrix_newindex(sol::this_state)
{
    unsupported("PainterMatrix3x2:__newindex");
}
} // namespace LuaCore
