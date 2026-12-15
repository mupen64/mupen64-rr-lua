/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaPainter.hpp"

#include <stdexcept>

#include <PaintCommandBuffer.hpp>

namespace
{
// Registry slot holding the innermost running painter's userdata, or nil.
constexpr const char *current_painter_key = "__lua_current_painter";
} // namespace

PaintCommandBuffer &LuaPainter::buffer(lua_State *L) const
{
    // same messages as Windows
    if (!m_buffer) throw std::runtime_error("Painter is no longer valid (painters are callback-scoped)");
    if (current(L) != this) throw std::runtime_error("Painter target is no longer active");
    return *m_buffer;
}

LuaPainter *LuaPainter::current(lua_State *L)
{
    lua_getfield(L, LUA_REGISTRYINDEX, current_painter_key);
    LuaPainter *painter = lua_isnil(L, -1) ? nullptr : sol::stack::get<LuaPainter *>(L, -1);
    lua_pop(L, 1);
    return painter;
}

void LuaPainter::registerType(sol::state_view &lua)
{
    lua.new_usertype<LuaPainter>("Painter", sol::no_constructor);

    // the metatable stays in the registry; scripts shouldn't see the type as a global
    lua.set("Painter", sol::lua_nil);
}

LuaPainter::Scope::Scope(lua_State *L, PaintCommandBuffer &buffer) : m_state(L)
{
    sol::stack::push(L, LuaPainter(buffer));
    m_painter = sol::stack::get<LuaPainter *>(L, -1);
    m_userdata = sol::reference(L, -1);
    lua_pop(L, 1);

    // scopes nest, e.g. painting an image inside atpaint, so the outer painter comes back afterwards
    lua_getfield(L, LUA_REGISTRYINDEX, current_painter_key);
    m_previous = sol::reference(L, -1);
    lua_pop(L, 1);

    m_userdata.push(L);
    lua_setfield(L, LUA_REGISTRYINDEX, current_painter_key);
}

LuaPainter::Scope::~Scope()
{
    m_painter->m_buffer = nullptr;

    m_previous.push(m_state);
    lua_setfield(m_state, LUA_REGISTRYINDEX, current_painter_key);
}
