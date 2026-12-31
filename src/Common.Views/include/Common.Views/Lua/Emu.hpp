/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>
#include <string_view>
#include <utility>

#include <sol/sol.hpp>

#include <Core/API.hpp>
#include <Common.Views/Lua/CallbackKey.hpp>
#include <Common.Views/Lua/ControllerState.hpp>
#include <Common.Views/Lua/Module.hpp>
#include <Common.Views/Lua/Notify.hpp>
#include <Common.Views/Lua/Scheduler.hpp>
#include <Common.Views/Lua/ScriptHost.hpp>

namespace LuaCore
{
/**
 * \brief The `emu` table, except for the window functions.
 */
class Emu : public Module
{
  public:
    Emu(Core::CoreCtx &core, Core::CoreCfg &config, ScriptHost &host, Scheduler &scheduler,
        ControllerState &controllers, NotifyFn notify)
        : m_core(core), m_config(config), m_host(host), m_scheduler(scheduler), m_controllers(controllers),
          m_notify(std::move(notify))
    {
    }

    void register_functions(sol::state_view lua) override;

    virtual void console(sol::stack_object value);
    virtual void statusbar(sol::stack_object value);
    virtual std::string get_hint(const char *hint);
    virtual void set_hint(const char *hint, sol::stack_object value);
    virtual sol::object get_pref(std::string_view pref, sol::this_state state);

    virtual void atvi(sol::main_protected_function callback, sol::object remove);
    virtual void atupdatescreen(sol::main_protected_function callback, sol::object remove);
    virtual void atinput(sol::main_protected_function callback, sol::object remove);
    virtual void atstop(sol::main_protected_function callback, sol::object remove);
    virtual void atwindowmessage(sol::main_protected_function callback, sol::object remove);
    virtual void atinterval(sol::main_protected_function callback, sol::object remove);
    virtual void atplaymovie(sol::main_protected_function callback, sol::object remove);
    virtual void atstopmovie(sol::main_protected_function callback, sol::object remove);
    virtual void atloadstate(sol::main_protected_function callback, sol::object remove);
    virtual void atsavestate(sol::main_protected_function callback, sol::object remove);
    virtual void atreset(sol::main_protected_function callback, sol::object remove);
    virtual void atseekcompleted(sol::main_protected_function callback, sol::object remove);
    virtual void atwarpmodifystatuschanged(sol::main_protected_function callback, sol::object remove);

    virtual lua_Integer frame_count();
    virtual lua_Integer sample_count();
    virtual lua_Integer input_count();
    virtual std::string get_version(sol::object version_type);
    virtual void pause(sol::object value);
    virtual bool get_pause();
    virtual lua_Integer get_speed();
    virtual lua_Integer get_speed_mode();
    virtual void set_speed_mode(lua_Integer mode);
    virtual void set_speed(lua_Integer speed);
    virtual void speed_mode(std::string_view mode);
    virtual lua_Integer get_address(sol::stack_object name);
    virtual void screenshot(sol::stack_object value);
    virtual sol::object play_sound(sol::stack_object value, sol::variadic_args args, sol::this_state state);
    virtual bool is_main_window_in_foreground();

  private:
    void subscribe(CallbackKey key, sol::main_protected_function callback, const sol::object &remove);

    Core::CoreCtx &m_core;
    Core::CoreCfg &m_config;
    ScriptHost &m_host;
    Scheduler &m_scheduler;
    ControllerState &m_controllers;
    NotifyFn m_notify;
};
} // namespace LuaCore
