/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"
#include "EmuContext.hpp"
#include "LuaUtils.hpp"
#include <Core/API.hpp>
#include <array>
#include <bit>
#include <cstdint>
#include <stdexcept>

#include <lua.hpp>

namespace LuaInternal
{

namespace
{

template <class T, bool n64Order = true> T readGeneric(uint32_t addr)
{
    auto *ctx = EmuContext::rawContext();
    if (!ctx || !ctx->rdram)
    {
        throw std::runtime_error("Core or RDRAM not available");
    }
    auto val = Core::rdram_load<T, n64Order>((uint8_t *)ctx->rdram, addr);
    if (!val.has_value())
    {
        throw std::runtime_error("address out of bounds");
    }
    return val.value();
}

template <class T, bool n64Order = true> void writeGeneric(uint32_t addr, T val)
{
    auto *ctx = EmuContext::rawContext();
    if (!ctx || !ctx->rdram)
    {
        throw std::runtime_error("Core or RDRAM not available");
    }
    bool ok = Core::rdram_store<T, n64Order>((uint8_t *)ctx->rdram, addr, val);
    if (!ok)
    {
        throw std::runtime_error("address out of bounds");
    }
}

using QwordTable = sol::as_table_t<std::array<uint32_t, 2>>;

/** @brief Qwords are {high, low} tables, as on Windows. */
QwordTable toQwordTable(uint64_t val)
{
    return std::array{static_cast<uint32_t>(val >> 32), static_cast<uint32_t>(val)};
}

uint64_t fromQwordTable(const QwordTable &table)
{
    const auto &halves = table.value();
    return (static_cast<uint64_t>(halves[0]) << 32) | halves[1];
}

template <bool n64Order = true> QwordTable readQword(uint32_t addr)
{
    return toQwordTable(readGeneric<uint64_t, n64Order>(addr));
}

template <bool n64Order = true> void writeQword(uint32_t addr, QwordTable val)
{
    writeGeneric<uint64_t, n64Order>(addr, fromQwordTable(val));
}

float intToFloat(lua_Integer n)
{
    return std::bit_cast<float>(static_cast<uint32_t>(n));
}

double intToDouble(QwordTable n)
{
    return std::bit_cast<double>(fromQwordTable(n));
}

uint32_t floatToInt(float n)
{
    return std::bit_cast<uint32_t>(n);
}

QwordTable doubleToInt(double n)
{
    return toQwordTable(std::bit_cast<uint64_t>(n));
}

double qwordToNumber(QwordTable n)
{
    return static_cast<double>(fromQwordTable(n));
}

sol::object readSize(sol::this_state L, uint32_t addr, int32_t size)
{
    sol::state_view lua(L);
    switch (size)
    {
    case 1:
        return sol::make_object(lua, readGeneric<uint8_t>(addr));
    case 2:
        return sol::make_object(lua, readGeneric<uint16_t>(addr));
    case 4:
        return sol::make_object(lua, readGeneric<uint32_t>(addr));
    case -1:
        return sol::make_object(lua, readGeneric<int8_t>(addr));
    case -2:
        return sol::make_object(lua, readGeneric<int16_t>(addr));
    case -4:
        return sol::make_object(lua, readGeneric<int32_t>(addr));
    // as on Windows, signed qwords are also returned as two unsigned halves
    case 8:
    case -8:
        return sol::make_object(lua, readQword<false>(addr));
    default:
        throw std::invalid_argument("size must be 1, 2, 4, 8, -1, -2, -4, -8");
    }
}

void writeSize(uint32_t addr, int32_t size, sol::object data)
{
    const auto integer = [&data] {
        if (!data.is<lua_Integer>()) throw std::invalid_argument("data must be an integer");
        return data.as<lua_Integer>();
    };

    // signedness doesn't matter when storing, so only the width is switched on
    switch (size)
    {
    case 1:
    case -1:
        writeGeneric<uint8_t>(addr, static_cast<uint8_t>(integer()));
        break;
    case 2:
    case -2:
        writeGeneric<uint16_t>(addr, static_cast<uint16_t>(integer()));
        break;
    case 4:
    case -4:
        writeGeneric<uint32_t>(addr, static_cast<uint32_t>(integer()));
        break;
    case 8:
    case -8:
        if (!data.is<sol::table>()) throw std::invalid_argument("data must be a qword table");
        writeQword<false>(addr, data.as<QwordTable>());
        break;
    default:
        throw std::invalid_argument("size must be 1, 2, 4, 8, -1, -2, -4, -8");
    }
}
void recompile(uint32_t addr)
{
    EmuContext::instance()->recompile(addr);
}

void recompileNextAll()
{
    EmuContext::instance()->recompile(UINT32_MAX);
}

} // namespace

void registerMemoryAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "memory", {
        reg<"inttofloat", intToFloat>,
        reg<"inttodouble", intToDouble>,
        reg<"floattoint", floatToInt>,
        reg<"doubletoint", doubleToInt>,
        reg<"qwordtonumber", qwordToNumber>,
        reg<"readbyte", readGeneric<uint8_t>>,
        reg<"readbytesigned", readGeneric<int8_t>>,
        reg<"readword", readGeneric<uint16_t>>,
        reg<"readwordsigned", readGeneric<int16_t>>,
        reg<"readdword", readGeneric<uint32_t>>,
        reg<"readdwordsigned", readGeneric<int32_t>>,
        reg<"readqword", readQword<false>>,
        reg<"readqwordsigned", readQword<false>>,
        reg<"readqword2", readQword<>>,
        reg<"readfloat", readGeneric<float>>,
        reg<"readdouble", readGeneric<double, false>>,
        reg<"readdouble2", readGeneric<double>>,
        reg<"readsize", readSize>,
        reg<"writebyte", writeGeneric<uint8_t>>,
        reg<"writeword", writeGeneric<uint16_t>>,
        reg<"writedword", writeGeneric<uint32_t>>,
        reg<"writeqword", writeQword<false>>,
        reg<"writeqword2", writeQword<>>,
        reg<"writefloat", writeGeneric<float>>,
        reg<"writedouble", writeGeneric<double, false>>,
        reg<"writedouble2", writeGeneric<double>>,
        reg<"writesize", writeSize>,
        reg<"recompile", recompile>,
        reg<"recompilenextall", recompileNextAll>,
    });
    // clang-format on
}

} // namespace LuaInternal
