/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Memory.hpp>

#include <bit>
#include <cstdint>

#include <sol/sol.hpp>

#include <Core/API.hpp>

namespace LuaCore
{
static uint64_t read_qword_table(const sol::table &value)
{
    const auto high = static_cast<uint32_t>(value.get<double>(1));
    const auto low = static_cast<uint32_t>(value.get<double>(2));
    return (static_cast<uint64_t>(high) << 32) | low;
}

static sol::table make_qword_table(sol::state_view lua, uint64_t value)
{
    return lua.create_table_with(
        1, static_cast<lua_Integer>(value >> 32), 2, static_cast<lua_Integer>(value & 0xFFFFFFFF));
}

template <typename T, bool n64_order> T Memory::read_rdram(uint32_t addr) const
{
    const auto result = Core::rdram_load<T, n64_order>(reinterpret_cast<uint8_t *>(m_core.rdram), addr);
    if (!result) throw sol::error("address out of bounds");
    return *result;
}

template <typename T, bool n64_order> void Memory::write_rdram(uint32_t addr, T value)
{
    if (!Core::rdram_store<T, n64_order>(reinterpret_cast<uint8_t *>(m_core.rdram), addr, value))
        throw sol::error("address out of bounds");
}

void Memory::register_functions(sol::state_view lua)
{
    auto memory = lua.create_named_table("memory");
    memory.set_function("inttofloat", &Memory::int_to_float, this);
    memory.set_function("inttodouble", &Memory::int_to_double, this);
    memory.set_function("floattoint", &Memory::float_to_int, this);
    memory.set_function("doubletoint", &Memory::double_to_int, this);
    memory.set_function("qwordtonumber", &Memory::qword_to_number, this);
    memory.set_function("readbyte", &Memory::read_byte, this);
    memory.set_function("readbytesigned", &Memory::read_byte_signed, this);
    memory.set_function("readword", &Memory::read_word, this);
    memory.set_function("readwordsigned", &Memory::read_word_signed, this);
    memory.set_function("readdword", &Memory::read_dword, this);
    memory.set_function("readdwordsigned", &Memory::read_dword_signed, this);
    memory.set_function("readqword", &Memory::read_qword, this);
    memory.set_function("readqwordsigned", &Memory::read_qword_signed, this);
    memory.set_function("readqword2", &Memory::read_qword2, this);
    memory.set_function("readfloat", &Memory::read_float, this);
    memory.set_function("readdouble", &Memory::read_double, this);
    memory.set_function("readdouble2", &Memory::read_double2, this);
    memory.set_function("readsize", &Memory::read_size, this);
    memory.set_function("writebyte", &Memory::write_byte, this);
    memory.set_function("writeword", &Memory::write_word, this);
    memory.set_function("writedword", &Memory::write_dword, this);
    memory.set_function("writeqword", &Memory::write_qword, this);
    memory.set_function("writeqword2", &Memory::write_qword2, this);
    memory.set_function("writefloat", &Memory::write_float, this);
    memory.set_function("writedouble", &Memory::write_double, this);
    memory.set_function("writedouble2", &Memory::write_double2, this);
    memory.set_function("writesize", &Memory::write_size, this);
    memory.set_function("recompile", &Memory::recompile, this);
    memory.set_function("recompilenextall", &Memory::recompile_all, this);
}

float Memory::int_to_float(double value)
{
    return std::bit_cast<float>(static_cast<uint32_t>(value));
}

double Memory::int_to_double(const sol::table &value)
{
    return std::bit_cast<double>(read_qword_table(value));
}

lua_Integer Memory::float_to_int(float value)
{
    return std::bit_cast<uint32_t>(value);
}

sol::table Memory::double_to_int(double value, sol::this_state state)
{
    return make_qword_table(state, std::bit_cast<uint64_t>(value));
}

double Memory::qword_to_number(const sol::table &value)
{
    return static_cast<double>(read_qword_table(value));
}

lua_Integer Memory::read_byte(lua_Integer addr)
{
    return read_rdram<uint8_t>(addr);
}

lua_Integer Memory::read_byte_signed(lua_Integer addr)
{
    return read_rdram<int8_t>(addr);
}

lua_Integer Memory::read_word(lua_Integer addr)
{
    return read_rdram<uint16_t>(addr);
}

lua_Integer Memory::read_word_signed(lua_Integer addr)
{
    return read_rdram<int16_t>(addr);
}

lua_Integer Memory::read_dword(lua_Integer addr)
{
    return read_rdram<uint32_t>(addr);
}

lua_Integer Memory::read_dword_signed(lua_Integer addr)
{
    return read_rdram<int32_t>(addr);
}

sol::table Memory::read_qword(lua_Integer addr, sol::this_state state)
{
    return make_qword_table(state, read_rdram<uint64_t, false>(addr));
}

sol::table Memory::read_qword_signed(lua_Integer addr, sol::this_state state)
{
    return make_qword_table(state, read_rdram<int64_t, false>(addr));
}

sol::table Memory::read_qword2(lua_Integer addr, sol::this_state state)
{
    return make_qword_table(state, read_rdram<uint64_t>(addr));
}

float Memory::read_float(lua_Integer addr)
{
    return std::bit_cast<float>(read_rdram<uint32_t>(addr));
}

double Memory::read_double(lua_Integer addr)
{
    return std::bit_cast<double>(read_rdram<uint64_t, false>(addr));
}

double Memory::read_double2(lua_Integer addr)
{
    return std::bit_cast<double>(read_rdram<uint64_t>(addr));
}

sol::object Memory::read_size(lua_Integer addr, int32_t size, sol::this_state state)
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
        return read_qword(addr, state);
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

void Memory::write_byte(lua_Integer addr, lua_Integer value)
{
    write_rdram<uint8_t>(addr, value);
}

void Memory::write_word(lua_Integer addr, lua_Integer value)
{
    write_rdram<uint16_t>(addr, value);
}

void Memory::write_dword(lua_Integer addr, lua_Integer value)
{
    write_rdram<uint32_t>(addr, value);
}

void Memory::write_qword(lua_Integer addr, const sol::table &value)
{
    write_rdram<uint64_t, false>(addr, read_qword_table(value));
}

void Memory::write_qword2(lua_Integer addr, const sol::table &value)
{
    write_rdram<uint64_t>(addr, read_qword_table(value));
}

void Memory::write_float(lua_Integer addr, float value)
{
    write_rdram<uint32_t>(addr, std::bit_cast<uint32_t>(value));
}

void Memory::write_double(lua_Integer addr, double value)
{
    write_rdram<uint64_t, false>(addr, std::bit_cast<uint64_t>(value));
}

void Memory::write_double2(lua_Integer addr, double value)
{
    write_rdram<uint64_t>(addr, std::bit_cast<uint64_t>(value));
}

void Memory::write_size(lua_Integer addr, int32_t size, const sol::object &value)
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
        write_qword(addr, value.as<sol::table>());
        break;
    case -1:
        write_rdram<int8_t>(addr, value.as<lua_Integer>());
        break;
    case -2:
        write_rdram<int16_t>(addr, value.as<lua_Integer>());
        break;
    case -4:
        write_rdram<int32_t>(addr, value.as<lua_Integer>());
        break;
    case -8:
        write_rdram<int64_t, false>(addr, static_cast<int64_t>(read_qword_table(value.as<sol::table>())));
        break;
    default:
        throw sol::error("size must be 1, 2, 4, 8, -1, -2, -4, -8");
    }
}

void Memory::recompile(lua_Integer addr)
{
    m_core.vr_recompile(addr);
}

void Memory::recompile_all()
{
    m_core.vr_recompile(UINT32_MAX);
}
} // namespace LuaCore
