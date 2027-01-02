/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <bit>
#include <cstdint>
#include <sol/sol.hpp>

#include <windows.h>

#include "Main.hpp"

namespace LuaCore::Memory
{
static ULONGLONG read_qword_table(const sol::table &value)
{
    const auto high = static_cast<DWORD>(value.get<double>(1));
    const auto low = static_cast<DWORD>(value.get<double>(2));
    return (static_cast<ULONGLONG>(high) << 32) | low;
}

static sol::table make_qword_table(sol::state_view lua, ULONGLONG value)
{
    return lua.create_table_with(
        1, static_cast<lua_Integer>(value >> 32), 2, static_cast<lua_Integer>(value & 0xFFFFFFFF));
}

template <typename T, bool n64_order = true> static T read_rdram(uint32_t addr)
{
    const auto result = Core::rdram_load<T, n64_order>(reinterpret_cast<uint8_t *>(g_main_ctx.core_ctx->rdram), addr);
    if (!result) throw sol::error("address out of bounds");
    return *result;
}

template <typename T, bool n64_order = true> static void write_rdram(uint32_t addr, T value)
{
    if (!Core::rdram_store<T, n64_order>(reinterpret_cast<uint8_t *>(g_main_ctx.core_ctx->rdram), addr, value))
        throw sol::error("address out of bounds");
}

static lua_Integer read_byte(lua_Integer addr)
{
    return read_rdram<UCHAR>(addr);
}

static lua_Integer read_byte_signed(lua_Integer addr)
{
    return read_rdram<CHAR>(addr);
}

static lua_Integer read_word(lua_Integer addr)
{
    return read_rdram<USHORT>(addr);
}

static lua_Integer read_word_signed(lua_Integer addr)
{
    return read_rdram<SHORT>(addr);
}

static lua_Integer read_dword(lua_Integer addr)
{
    return read_rdram<ULONG>(addr);
}

static lua_Integer read_dword_signed(lua_Integer addr)
{
    return read_rdram<LONG>(addr);
}

template <bool n64_order = true> static sol::table read_qword(lua_Integer addr, sol::this_state state)
{
    return make_qword_table(state, read_rdram<ULONGLONG, n64_order>(addr));
}

static sol::table read_qword_signed(lua_Integer addr, sol::this_state state)
{
    return make_qword_table(state, read_rdram<LONGLONG, false>(addr));
}

static float read_float(lua_Integer addr)
{
    return std::bit_cast<float>(read_rdram<ULONG>(addr));
}

template <bool n64_order = true> static double read_double(lua_Integer addr)
{
    return std::bit_cast<double>(read_rdram<ULONGLONG, n64_order>(addr));
}

static void write_byte(lua_Integer addr, lua_Integer value)
{
    write_rdram<UCHAR>(addr, value);
}

static void write_word(lua_Integer addr, lua_Integer value)
{
    write_rdram<USHORT>(addr, value);
}

static void write_dword(lua_Integer addr, lua_Integer value)
{
    write_rdram<ULONG>(addr, value);
}

template <bool n64_order = true> static void write_qword(lua_Integer addr, const sol::table &value)
{
    write_rdram<ULONGLONG, n64_order>(addr, read_qword_table(value));
}

static void write_float(lua_Integer addr, float value)
{
    write_rdram<ULONG>(addr, std::bit_cast<ULONG>(value));
}

template <bool n64_order = true> static void write_double(lua_Integer addr, double value)
{
    write_rdram<ULONGLONG, n64_order>(addr, std::bit_cast<ULONGLONG>(value));
}

static sol::object read_size(lua_Integer addr, int32_t size, sol::this_state state)
{
    switch (size)
    {
    case 1:
        return sol::make_object(state, read_byte(addr));
    case 2:
        return sol::make_object(state, read_word(addr));
    case 4:
        return sol::make_object(state, read_dword(addr));
    case 8:
        return read_qword<false>(addr, state);
    case -1:
        return sol::make_object(state, read_byte_signed(addr));
    case -2:
        return sol::make_object(state, read_word_signed(addr));
    case -4:
        return sol::make_object(state, read_dword_signed(addr));
    case -8:
        return read_qword_signed(addr, state);
    default:
        throw sol::error("size must be 1, 2, 4, 8, -1, -2, -4, -8");
    }
}

static void write_size(lua_Integer addr, int32_t size, const sol::object &value)
{
    switch (size)
    {
    case 1:
        write_byte(addr, value.as<lua_Integer>());
        break;
    case 2:
        write_word(addr, value.as<lua_Integer>());
        break;
    case 4:
        write_dword(addr, value.as<lua_Integer>());
        break;
    case 8:
        write_qword<false>(addr, value.as<sol::table>());
        break;
    case -1:
        write_rdram<CHAR>(addr, value.as<lua_Integer>());
        break;
    case -2:
        write_rdram<SHORT>(addr, value.as<lua_Integer>());
        break;
    case -4:
        write_rdram<LONG>(addr, value.as<lua_Integer>());
        break;
    case -8:
        write_rdram<LONGLONG, false>(addr, read_qword_table(value.as<sol::table>()));
        break;
    default:
        throw sol::error("size must be 1, 2, 4, 8, -1, -2, -4, -8");
    }
}

static float int_to_float(double value)
{
    return std::bit_cast<float>(static_cast<ULONG>(value));
}

static double int_to_double(const sol::table &value)
{
    return std::bit_cast<double>(read_qword_table(value));
}

static lua_Integer float_to_int(float value)
{
    return std::bit_cast<ULONG>(value);
}

static sol::table double_to_int(double value, sol::this_state state)
{
    return make_qword_table(state, std::bit_cast<ULONGLONG>(value));
}

static double qword_to_number(const sol::table &value)
{
    return static_cast<double>(read_qword_table(value));
}

static void recompile(lua_Integer addr)
{
    g_main_ctx.core_ctx->vr_recompile(addr);
}

static void recompile_all()
{
    g_main_ctx.core_ctx->vr_recompile(UINT32_MAX);
}
} // namespace LuaCore::Memory
