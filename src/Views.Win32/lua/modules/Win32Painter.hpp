/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <optional>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Painter.hpp>

class LuaRealm;

/**
 * \brief The painter API, implemented with Direct2D and DirectWrite.
 */
class Win32Painter : public LuaCore::Painter
{
  public:
    explicit Win32Painter(LuaRealm &realm) : m_realm(realm) {}

    void stop() override { m_stopped = true; }

    /**
     * \brief Calls a paint callback with a painter for the current render target.
     * \param func The callback.
     * \return The result of the call, holding the callback's own error object if it failed.
     */
    sol::protected_function_result invoke_paint_callback(const sol::main_protected_function &func);

    sol::stack_count current(sol::this_state L) override;
    sol::stack_count new_image(sol::this_state L, lua_Number width, lua_Number height) override;
    sol::stack_count load_image(sol::this_state L, sol::object path) override;
    sol::stack_count decode_image(sol::this_state L, sol::stack_object bytes) override;
    sol::table image_formats(sol::this_state L) override;
    std::optional<float> get_target_fps(sol::this_state L) override;
    void set_target_fps(sol::this_state L, sol::stack_object fps) override;
    sol::table measure_text(sol::this_state L, sol::object text, sol::table style, sol::object limits) override;
    sol::table hittest_text_position(sol::this_state L, sol::object text, lua_Number point_x, lua_Number point_y,
        sol::table style, sol::object options) override;
    sol::table hittest_text_index(
        sol::this_state L, sol::object text, sol::object index, sol::table style, sol::object options) override;

    sol::stack_count image_paint(sol::this_state L) override;
    void image_close(sol::this_state L) override;
    void image_gc(sol::this_state L) override;
    sol::object image_index(sol::this_state L, sol::stack_object self, sol::stack_object name) override;

    void painter_clear(sol::stack_object self, sol::object color) override;
    void painter_begin_path(sol::this_state L) override;
    void painter_move_to(sol::stack_object self, lua_Number x, lua_Number y) override;
    void painter_line_to(sol::stack_object self, lua_Number x, lua_Number y) override;
    void painter_cubic_to(sol::stack_object self, lua_Number c1x, lua_Number c1y, lua_Number c2x, lua_Number c2y,
        lua_Number x, lua_Number y) override;
    void painter_quadratic_to(
        sol::stack_object self, lua_Number cx, lua_Number cy, lua_Number x, lua_Number y) override;
    void painter_arc(sol::stack_object self, lua_Number x, lua_Number y, lua_Number radius, lua_Number start_angle,
        lua_Number end_angle, sol::stack_object ccw) override;
    void painter_close_path(sol::this_state L) override;
    sol::stack_count painter_get_transform(sol::this_state L) override;
    void painter_set_transform(sol::this_state L) override;
    float painter_get_alpha(sol::this_state L) override;
    void painter_set_alpha(sol::stack_object self, lua_Number alpha) override;
    void painter_save(sol::this_state L) override;
    void painter_restore(sol::this_state L) override;
    void painter_clip(sol::stack_object self, sol::table bounds) override;
    void painter_translate(sol::stack_object self, lua_Number x, lua_Number y) override;
    void painter_rotate(sol::stack_object self, lua_Number angle) override;
    void painter_scale(sol::stack_object self, lua_Number x, lua_Number y) override;
    void painter_stroke(sol::stack_object self, sol::object paint, sol::object stroke) override;
    void painter_fill(sol::stack_object self, sol::object paint) override;
    void painter_text(sol::stack_object self, sol::object text, sol::table bounds, sol::table style) override;
    void painter_rect(sol::stack_object self, sol::table bounds) override;
    void painter_round_rect(sol::stack_object self, sol::table bounds, lua_Number radius) override;
    void painter_circle(sol::stack_object self, sol::table bounds) override;
    void painter_line(sol::stack_object self, lua_Number x1, lua_Number y1, lua_Number x2, lua_Number y2) override;
    void painter_polyline(sol::stack_object self, sol::table points) override;
    void painter_polygon(sol::stack_object self, sol::table points) override;
    void painter_image(
        sol::stack_object self, sol::stack_object image, sol::table bounds, sol::object options) override;
    void painter_gc(sol::this_state L) override;

    float matrix_dx(sol::this_state L) override;
    float matrix_dy(sol::this_state L) override;
    float matrix_sx(sol::this_state L) override;
    float matrix_sy(sol::this_state L) override;
    void matrix_gc(sol::this_state L) override;
    sol::object matrix_index(sol::this_state L, sol::stack_object self, sol::stack_object name) override;
    void matrix_newindex(sol::this_state L) override;

  private:
    static sol::stack_count screen_paint(sol::this_state L);

    // Null once the script has stopped and its renderer is going away.
    LuaRealm *active_realm() const { return m_stopped ? nullptr : &m_realm; }

    LuaRealm &m_realm;
    bool m_stopped{};
};
