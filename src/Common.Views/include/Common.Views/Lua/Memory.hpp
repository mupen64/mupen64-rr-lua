/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

#include <sol/sol.hpp>

#include <Core/API.hpp>

#include <Common.Views/Lua/Module.hpp>

namespace LuaCore
{
/**
 * \brief The `memory` table.
 */
class Memory : public Module
{
  public:
    explicit Memory(Core::CoreCtx &core) : m_core(core) {}

    void register_functions(sol::state_view lua) override;

    virtual float int_to_float(double value);
    virtual double int_to_double(const sol::table &value);
    virtual lua_Integer float_to_int(float value);
    virtual sol::table double_to_int(double value, sol::this_state state);
    virtual double qword_to_number(const sol::table &value);

    virtual lua_Integer read_byte(lua_Integer addr);
    virtual lua_Integer read_byte_signed(lua_Integer addr);
    virtual lua_Integer read_word(lua_Integer addr);
    virtual lua_Integer read_word_signed(lua_Integer addr);
    virtual lua_Integer read_dword(lua_Integer addr);
    virtual lua_Integer read_dword_signed(lua_Integer addr);
    virtual sol::table read_qword(lua_Integer addr, sol::this_state state);
    virtual sol::table read_qword_signed(lua_Integer addr, sol::this_state state);
    virtual sol::table read_qword2(lua_Integer addr, sol::this_state state);
    virtual float read_float(lua_Integer addr);
    virtual double read_double(lua_Integer addr);
    virtual double read_double2(lua_Integer addr);
    virtual sol::object read_size(lua_Integer addr, int32_t size, sol::this_state state);

    virtual void write_byte(lua_Integer addr, lua_Integer value);
    virtual void write_word(lua_Integer addr, lua_Integer value);
    virtual void write_dword(lua_Integer addr, lua_Integer value);
    virtual void write_qword(lua_Integer addr, const sol::table &value);
    virtual void write_qword2(lua_Integer addr, const sol::table &value);
    virtual void write_float(lua_Integer addr, float value);
    virtual void write_double(lua_Integer addr, double value);
    virtual void write_double2(lua_Integer addr, double value);
    virtual void write_size(lua_Integer addr, int32_t size, const sol::object &value);

    virtual void recompile(lua_Integer addr);
    virtual void recompile_all();

  private:
    template <typename T, bool n64_order = true> T read_rdram(uint32_t addr) const;
    template <typename T, bool n64_order = true> void write_rdram(uint32_t addr, T value);

    Core::CoreCtx &m_core;
};
} // namespace LuaCore
