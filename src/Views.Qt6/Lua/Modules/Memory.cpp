/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"
#include "EmuContext.hpp"
#include "LuaUtils.hpp"
#include <Core/API.hpp>
#include <cstdint>

#include <lua.hpp>

namespace LuaInternal
{

namespace
{

template <class T> T readGeneric(uint32_t addr)
{
    auto *ctx = EmuContext::rawContext();
    if (!ctx || !ctx->rdram)
    {
        throw std::runtime_error("Core or RDRAM not available");
    }
    auto val = core_rdram_load<T>((uint8_t *)ctx->rdram, addr);
    if (!val.has_value())
    {
        throw std::runtime_error("address out of bounds");
    }
    return val.value();
}

template <class T> void writeGeneric(uint32_t addr, T val)
{
    auto *ctx = EmuContext::rawContext();
    if (!ctx || !ctx->rdram)
    {
        throw std::runtime_error("Core or RDRAM not available");
    }
    bool ok = core_rdram_store<T>((uint8_t *)ctx->rdram, addr, val);
    if (!ok)
    {
        throw std::runtime_error("address out of bounds");
    }
}

sol::as_table_t<std::array<uint32_t, 2>> readQword(uint32_t addr)
{
    auto val = readGeneric<uint64_t>(addr);
    return std::array{static_cast<uint32_t>(val), static_cast<uint32_t>(val >> 32)};
}

void writeQword(uint32_t addr, sol::as_table_t<std::array<uint32_t, 2>> valTable)
{
    const auto &rawVal = valTable.value();
    uint64_t val = static_cast<uint64_t>(rawVal[0]) | (static_cast<uint64_t>(rawVal[1]) << 32);
    writeGeneric<uint64_t>(addr, val);
}
} // namespace

void registerMemoryAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "memory", {
        reg<"readbyte", readGeneric<uint8_t>>,
        reg<"readbytesigned", readGeneric<int8_t>>,
        reg<"readword", readGeneric<uint16_t>>,
        reg<"readwordsigned", readGeneric<int16_t>>,
        reg<"readdword", readGeneric<uint32_t>>,
        reg<"readdwordsigned", readGeneric<int32_t>>,
        reg<"readqword", readQword>,
        reg<"readqwordsigned", readQword>,
        reg<"readfloat", readGeneric<float>>,
        reg<"readdouble", readGeneric<double>>,
        reg<"writebyte", writeGeneric<uint8_t>>,
        reg<"writeword", writeGeneric<uint16_t>>,
        reg<"writedword", writeGeneric<uint32_t>>,
        reg<"writeqword", writeQword>,
        reg<"writefloat", writeGeneric<float>>,
        reg<"writedouble", writeGeneric<double>>,
    });
    // clang-format on
}

} // namespace LuaInternal
