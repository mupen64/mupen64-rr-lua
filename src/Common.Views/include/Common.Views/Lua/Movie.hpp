/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>

#include <functional>
#include <utility>

#include <sol/sol.hpp>

#include <Core/API.hpp>
#include <Common.Views/Lua/Module.hpp>
#include <Common.Views/Lua/Scheduler.hpp>

namespace LuaCore
{
/**
 * \brief The `movie` table.
 */
class Movie : public Module
{
  public:
    /**
     * \param readonly_changed Called on the Lua thread after a script sets the read-only flag.
     */
    Movie(Core::CoreCtx &core, Core::CoreCfg &config, Scheduler &scheduler, std::function<void(bool)> readonly_changed)
        : m_core(core), m_config(config), m_scheduler(scheduler), m_readonly_changed(std::move(readonly_changed))
    {
    }

    void register_functions(sol::state_view lua) override;

    virtual lua_Integer play(sol::stack_object filename);
    // The Lua `movie.stop` function. `Module::stop` is unrelated.
    virtual lua_Integer stop_movie();
    virtual std::string get_filename();
    virtual bool get_readonly();
    virtual void set_readonly(sol::object value);
    virtual lua_Integer begin_seek(sol::stack_object value, sol::object pause);
    virtual void stop_seek();
    virtual bool is_seeking();
    virtual sol::table get_seek_completion(sol::this_state state);

    /**
     * Begins a warp modify operation with a table of inputs, each of which is a table of buttons and stick axes.
     * Unspecified inputs default to zero.
     */
    virtual lua_Integer begin_warp_modify(const sol::object &samples);

  private:
    void update_readonly(bool value);

    Core::CoreCtx &m_core;
    Core::CoreCfg &m_config;
    Scheduler &m_scheduler;
    std::function<void(bool)> m_readonly_changed;
};
} // namespace LuaCore
