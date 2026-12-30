/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <optional>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Module.hpp>

namespace LuaCore
{
/**
 * \brief The `painter` table and the Painter, PainterImage and PainterMatrix3x2 objects.
 */
class Painter : public Module
{
  public:
    void register_functions(sol::state_view lua) override;

    virtual sol::stack_count current(sol::this_state L);
    virtual sol::stack_count new_image(sol::this_state L, lua_Number width, lua_Number height);
    virtual sol::stack_count load_image(sol::this_state L, sol::object path);
    virtual sol::stack_count decode_image(sol::this_state L, sol::stack_object bytes);
    virtual sol::table image_formats(sol::this_state L);
    virtual std::optional<float> get_target_fps(sol::this_state L);
    virtual void set_target_fps(sol::this_state L, sol::stack_object fps);
    virtual sol::table measure_text(sol::this_state L, sol::object text, sol::table style, sol::object limits);
    virtual sol::table hittest_text_position(sol::this_state L, sol::object text, lua_Number point_x,
        lua_Number point_y, sol::table style, sol::object options);
    virtual sol::table hittest_text_index(
        sol::this_state L, sol::object text, sol::object index, sol::table style, sol::object options);

    virtual sol::stack_count image_paint(sol::this_state L);
    virtual void image_close(sol::this_state L);
    virtual void image_gc(sol::this_state L);
    virtual sol::object image_index(sol::this_state L, sol::stack_object self, sol::stack_object name);

    virtual void painter_clear(sol::stack_object self, sol::object color);
    virtual void painter_begin_path(sol::this_state L);
    virtual void painter_move_to(sol::stack_object self, lua_Number x, lua_Number y);
    virtual void painter_line_to(sol::stack_object self, lua_Number x, lua_Number y);
    virtual void painter_cubic_to(sol::stack_object self, lua_Number c1x, lua_Number c1y, lua_Number c2x,
        lua_Number c2y, lua_Number x, lua_Number y);
    virtual void painter_quadratic_to(sol::stack_object self, lua_Number cx, lua_Number cy, lua_Number x, lua_Number y);
    virtual void painter_arc(sol::stack_object self, lua_Number x, lua_Number y, lua_Number radius,
        lua_Number start_angle, lua_Number end_angle, sol::stack_object ccw);
    virtual void painter_close_path(sol::this_state L);
    virtual sol::stack_count painter_get_transform(sol::this_state L);
    virtual void painter_set_transform(sol::this_state L);
    virtual float painter_get_alpha(sol::this_state L);
    virtual void painter_set_alpha(sol::stack_object self, lua_Number alpha);
    virtual void painter_save(sol::this_state L);
    virtual void painter_restore(sol::this_state L);
    virtual void painter_clip(sol::stack_object self, sol::table bounds);
    virtual void painter_translate(sol::stack_object self, lua_Number x, lua_Number y);
    virtual void painter_rotate(sol::stack_object self, lua_Number angle);
    virtual void painter_scale(sol::stack_object self, lua_Number x, lua_Number y);
    virtual void painter_stroke(sol::stack_object self, sol::object paint, sol::object stroke);
    virtual void painter_fill(sol::stack_object self, sol::object paint);
    virtual void painter_text(sol::stack_object self, sol::object text, sol::table bounds, sol::table style);
    virtual void painter_rect(sol::stack_object self, sol::table bounds);
    virtual void painter_round_rect(sol::stack_object self, sol::table bounds, lua_Number radius);
    virtual void painter_circle(sol::stack_object self, sol::table bounds);
    virtual void painter_line(sol::stack_object self, lua_Number x1, lua_Number y1, lua_Number x2, lua_Number y2);
    virtual void painter_polyline(sol::stack_object self, sol::table points);
    virtual void painter_polygon(sol::stack_object self, sol::table points);
    virtual void painter_image(sol::stack_object self, sol::stack_object image, sol::table bounds, sol::object options);
    virtual void painter_gc(sol::this_state L);

    virtual float matrix_dx(sol::this_state L);
    virtual float matrix_dy(sol::this_state L);
    virtual float matrix_sx(sol::this_state L);
    virtual float matrix_sy(sol::this_state L);
    virtual void matrix_gc(sol::this_state L);
    virtual sol::object matrix_index(sol::this_state L, sol::stack_object self, sol::stack_object name);
    virtual void matrix_newindex(sol::this_state L);

  protected:
    static constexpr const char *IMAGE_MT = "mupen64.PainterImage";
    static constexpr const char *PAINTER_MT = "mupen64.Painter";
    static constexpr const char *MATRIX_MT = "mupen64.PainterMatrix3x2";
};
} // namespace LuaCore
