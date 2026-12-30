/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <cmath>
#include <string_view>
#include <variant>

#include <QTransform>

#include "LuaUtils.hpp"

#include <lua.hpp>
#include <sol/sol.hpp>

class PaintCommandBuffer;
class PaintSurface;

/** @brief A script's copy of a painter transform, in Direct2D's 3x2 layout. See `PainterMatrix3x2` in `api.lua`. */
struct LuaPainterMatrix
{
    double m11, m12, m21, m22, m31, m32;

    double dx() const { return m31; }
    double dy() const { return m32; }
    /** @brief X-axis scale, including any rotation. */
    double sx() const { return std::hypot(m11, m12); }
    /** @brief Y-axis scale, including any rotation. */
    double sy() const { return std::hypot(m21, m22); }

    static LuaPainterMatrix fromTransform(const QTransform &transform);
    QTransform toTransform() const;
};

/**
 * @brief A script's handle to one painter scope, recording into a PaintCommandBuffer. See `Painter` in `api.lua`.
 * @note Lua owns it by value, as scripts can keep it after its scope ends; it is then invalid rather than dangling.
 */
class LuaPainter
{
  public:
    LuaPainter(PaintCommandBuffer &buffer, const PaintSurface *surface) : m_buffer(&buffer), m_surface(surface) {}

    /** @brief The buffer to record into; throws unless this painter's scope is running and innermost. */
    PaintCommandBuffer &buffer(lua_State *L) const;
    /** @brief The surface the buffer's drawing ends up on, which images must belong to. */
    const PaintSurface *surface() const { return m_surface; }

    /** @brief The innermost running painter, or null outside any painter scope. */
    static LuaPainter *current(lua_State *L);
    /** @brief The innermost running painter's userdata, or nil outside any painter scope. */
    static sol::object currentObject(lua_State *L);

    /** @brief `painter.measure_text`. See `api.lua`. */
    static sol::table luaMeasureText(sol::this_state L, std::string_view text, const sol::stack_table &style,
        const LuaInternal::LuaOptional<sol::stack_table> &constraints);
    /** @brief `painter.hittest_text_position`. See `api.lua`. */
    static sol::table luaHitTestTextPosition(sol::this_state L, std::string_view text, double x, double y,
        const sol::stack_table &style, const LuaInternal::LuaOptional<sol::stack_table> &options);
    /** @brief `painter.hittest_text_index`. See `api.lua`. */
    static sol::table luaHitTestTextIndex(sol::this_state L, std::string_view text, lua_Integer index,
        const sol::stack_table &style, const LuaInternal::LuaOptional<sol::stack_table> &options);

    /** @brief Registers the `Painter` and `PainterMatrix3x2` types. */
    static void registerType(sol::state_view &lua);

    /** @brief Runs a painter scope: creates a painter over a buffer and makes it current until destroyed. */
    class Scope
    {
      public:
        Scope(lua_State *L, PaintCommandBuffer &buffer, const PaintSurface *surface);
        ~Scope();

        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;

        LuaPainter &painter() const { return *m_painter; }
        /** @brief Pushes the painter's userdata. */
        void push() const { m_userdata.push(m_state); }

      private:
        lua_State *m_state;
        LuaPainter *m_painter;
        sol::reference m_userdata;
        sol::reference m_previous;
    };

  private:
    // Null once the scope has ended.
    PaintCommandBuffer *m_buffer;
    const PaintSurface *m_surface;
};
