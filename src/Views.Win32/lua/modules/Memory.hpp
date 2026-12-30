/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <lua.hpp>

#include <windows.h>

#include "Main.hpp"

namespace LuaCore::Memory
{
static DWORD LuaCheckIntegerU(lua_State *L, int i = -1)
{
    return (DWORD)luaL_checknumber(L, i);
}

static ULONGLONG LuaCheckQWord(lua_State *L, int i)
{
    lua_pushinteger(L, 1);
    lua_gettable(L, i);
    ULONGLONG n = (ULONGLONG)LuaCheckIntegerU(L) << 32;
    lua_pop(L, 1);
    lua_pushinteger(L, 2);
    lua_gettable(L, i);
    n |= LuaCheckIntegerU(L);
    return n;
}

static void LuaPushQword(lua_State *L, ULONGLONG x)
{
    lua_newtable(L);
    lua_pushinteger(L, 1);
    lua_pushinteger(L, x >> 32);
    lua_settable(L, -3);
    lua_pushinteger(L, 2);
    lua_pushinteger(L, x & 0xFFFFFFFF);
    lua_settable(L, -3);
}

// Read functions

static int read_byte(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<UCHAR>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    lua_pushinteger(L, result.value());
    return 1;
}

static int read_byte_signed(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<CHAR>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    lua_pushinteger(L, result.value());
    return 1;
}

static int read_word(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<USHORT>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    lua_pushinteger(L, result.value());
    return 1;
}

static int read_word_signed(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<SHORT>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    lua_pushinteger(L, result.value());
    return 1;
}

static int read_dword(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<ULONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    lua_pushinteger(L, result.value());
    return 1;
}

static int read_dword_signed(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<LONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    lua_pushinteger(L, result.value());
    return 1;
}

template <bool n64_order = true> static int read_qword(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<ULONGLONG, n64_order>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    LuaPushQword(L, result.value());
    return 1;
}

static int read_qword_signed(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<LONGLONG, false>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    LuaPushQword(L, result.value());
    return 1;
}

static int read_float(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<ULONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    const auto value = std::bit_cast<FLOAT>(result.value());
    lua_pushnumber(L, value);
    return 1;
}

template <bool n64_order = true> static int read_double(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto result = Core::rdram_load<ULONGLONG, n64_order>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
    if (!result.has_value()) luaL_error(L, "address out of bounds");
    lua_pushnumber(L, std::bit_cast<DOUBLE>(result.value()));
    return 1;
}

// Write functions

static int write_byte(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto value = luaL_checkinteger(L, 2);
    if (!Core::rdram_store<UCHAR>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, value))
        luaL_error(L, "address out of bounds");
    return 0;
}

static int write_word(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto value = luaL_checkinteger(L, 2);
    if (!Core::rdram_store<USHORT>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, value))
        luaL_error(L, "address out of bounds");
    return 0;
}

static int write_dword(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto value = luaL_checkinteger(L, 2);
    if (!Core::rdram_store<ULONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, value))
        luaL_error(L, "address out of bounds");
    return 0;
}

template <bool n64_order = true> static int write_qword(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const auto value = LuaCheckQWord(L, 2);
    if (!Core::rdram_store<ULONGLONG, n64_order>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, value))
        luaL_error(L, "address out of bounds");
    return 0;
}

static int write_float(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const FLOAT value = luaL_checknumber(L, 2);
    if (!Core::rdram_store<ULONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, std::bit_cast<ULONG>(value)))
        luaL_error(L, "address out of bounds");
    return 0;
}

template <bool n64_order = true> static int write_double(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const DOUBLE value = luaL_checknumber(L, 2);
    if (!Core::rdram_store<ULONGLONG, n64_order>(
            (uint8_t *)g_main_ctx.core_ctx->rdram, addr, std::bit_cast<ULONGLONG>(value)))
        luaL_error(L, "address out of bounds");
    return 0;
}

static int read_size(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const int32_t size = luaL_checkinteger(L, 2);
    switch (size)
    {
    case 1: {
        const auto result = Core::rdram_load<UCHAR>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
        if (!result.has_value()) luaL_error(L, "address out of bounds");
        lua_pushinteger(L, result.value());
        break;
    }
    case 2: {
        const auto result = Core::rdram_load<USHORT>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
        if (!result.has_value()) luaL_error(L, "address out of bounds");
        lua_pushinteger(L, result.value());
        break;
    }
    case 4: {
        const auto result = Core::rdram_load<ULONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
        if (!result.has_value()) luaL_error(L, "address out of bounds");
        lua_pushinteger(L, result.value());
        break;
    }
    case 8: {
        const auto result = Core::rdram_load<ULONGLONG, false>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
        if (!result.has_value()) luaL_error(L, "address out of bounds");
        LuaPushQword(L, result.value());
        break;
    }
    case -1: {
        const auto result = Core::rdram_load<CHAR>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
        if (!result.has_value()) luaL_error(L, "address out of bounds");
        lua_pushinteger(L, result.value());
        break;
    }
    case -2: {
        const auto result = Core::rdram_load<SHORT>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
        if (!result.has_value()) luaL_error(L, "address out of bounds");
        lua_pushinteger(L, result.value());
        break;
    }
    case -4: {
        const auto result = Core::rdram_load<LONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
        if (!result.has_value()) luaL_error(L, "address out of bounds");
        lua_pushinteger(L, result.value());
        break;
    }
    case -8: {
        const auto result = Core::rdram_load<LONGLONG, false>((uint8_t *)g_main_ctx.core_ctx->rdram, addr);
        if (!result.has_value()) luaL_error(L, "address out of bounds");
        LuaPushQword(L, result.value());
        break;
    }
    default:
        luaL_error(L, "size must be 1, 2, 4, 8, -1, -2, -4, -8");
    }
    return 1;
}

static int write_size(lua_State *L)
{
    const uint32_t addr = luaL_checkinteger(L, 1);
    const int32_t size = luaL_checkinteger(L, 2);
    bool result{};
    switch (size)
    {
    case 1:
        result = Core::rdram_store<UCHAR>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, luaL_checkinteger(L, 3));
        break;
    case 2:
        result = Core::rdram_store<USHORT>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, luaL_checkinteger(L, 3));
        break;
    case 4:
        result = Core::rdram_store<ULONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, luaL_checkinteger(L, 3));
        break;
    case 8:
        result = Core::rdram_store<ULONGLONG, false>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, LuaCheckQWord(L, 3));
        break;
    case -1:
        result = Core::rdram_store<CHAR>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, luaL_checkinteger(L, 3));
        break;
    case -2:
        result = Core::rdram_store<SHORT>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, luaL_checkinteger(L, 3));
        break;
    case -4:
        result = Core::rdram_store<LONG>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, luaL_checkinteger(L, 3));
        break;
    case -8:
        result = Core::rdram_store<LONGLONG, false>((uint8_t *)g_main_ctx.core_ctx->rdram, addr, LuaCheckQWord(L, 3));
        break;
    default:
        luaL_error(L, "size must be 1, 2, 4, 8, -1, -2, -4, -8");
    }
    if (!result) luaL_error(L, "address out of bounds");
    return 0;
}

static int int_to_float(lua_State *L)
{
    const ULONG n = luaL_checknumber(L, 1);
    lua_pushnumber(L, std::bit_cast<FLOAT>(n));
    return 1;
}

static int int_to_double(lua_State *L)
{
    const ULONGLONG n = LuaCheckQWord(L, 1);
    lua_pushnumber(L, std::bit_cast<DOUBLE>(n));
    return 1;
}

static int float_to_int(lua_State *L)
{
    const FLOAT n = luaL_checknumber(L, 1);
    lua_pushinteger(L, std::bit_cast<ULONG>(n));
    return 1;
}

static int double_to_int(lua_State *L)
{
    const DOUBLE n = luaL_checknumber(L, 1);
    LuaPushQword(L, std::bit_cast<ULONGLONG>(n));
    return 1;
}

static int qword_to_number(lua_State *L)
{
    const ULONGLONG n = LuaCheckQWord(L, 1);
    lua_pushnumber(L, n);
    return 1;
}

static int recompile(lua_State *L)
{
    g_main_ctx.core_ctx->vr_recompile(luaL_checkinteger(L, 1));
    return 0;
}

static int recompile_all(lua_State *L)
{
    g_main_ctx.core_ctx->vr_recompile(UINT32_MAX);
    return 0;
}
} // namespace LuaCore::Memory
