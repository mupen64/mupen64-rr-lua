/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <lua.hpp>
#include <sol/sol.hpp>

class PaintCommandBuffer;

/**
 * @brief A script's handle to one painter scope, recording into a PaintCommandBuffer. See `Painter` in `api.lua`.
 * @note Lua owns it by value, as scripts can keep it after its scope ends; it is then invalid rather than dangling.
 */
class LuaPainter
{
  public:
    explicit LuaPainter(PaintCommandBuffer &buffer) : m_buffer(&buffer) {}

    /** The buffer to record into; throws unless this painter's scope is running and innermost. */
    PaintCommandBuffer &buffer(lua_State *L) const;

    /** The innermost running painter, or null outside any painter scope. */
    static LuaPainter *current(lua_State *L);

    /** Registers the `Painter` type. */
    static void registerType(sol::state_view &lua);

    /** Runs a painter scope: creates a painter over a buffer and makes it current until destroyed. */
    class Scope
    {
      public:
        Scope(lua_State *L, PaintCommandBuffer &buffer);
        ~Scope();

        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;

        LuaPainter &painter() const { return *m_painter; }
        /** Pushes the painter's userdata. */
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
};
