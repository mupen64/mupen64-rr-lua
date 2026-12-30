/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"
#include "LuaRealm.hpp"

#include <lua.hpp>

namespace LuaInternal
{

LuaRealm *getRealm(lua_State *L)
{
    lua_getfield(L, LUA_REGISTRYINDEX, REALM_KEY);
    auto *realm = static_cast<LuaRealm *>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return realm;
}

} // namespace LuaInternal
