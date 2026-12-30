/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Emu.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <sol/sol.hpp>

#include <Core/API.hpp>
#include <Core/Types.hpp>

#include <Common/MiscHelpers.hpp>

#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>
#include <Common.Views/LuaHints.hpp>
#include <Common.Views/Lua/Values.hpp>

namespace LuaCore
{
void Emu::register_functions(sol::state_view lua)
{
    auto emu = lua.create_named_table("emu");
    emu.set_function("console", &Emu::console, this);
    emu.set_function("statusbar", &Emu::statusbar, this);
    emu.set_function("get_hint", &Emu::get_hint, this);
    emu.set_function("set_hint", &Emu::set_hint, this);
    emu.set_function("get_pref", &Emu::get_pref, this);
    emu.set_function("atvi", &Emu::atvi, this);
    emu.set_function("atupdatescreen", &Emu::atupdatescreen, this);
    emu.set_function("atinput", &Emu::atinput, this);
    emu.set_function("atstop", &Emu::atstop, this);
    emu.set_function("atwindowmessage", &Emu::atwindowmessage, this);
    emu.set_function("atinterval", &Emu::atinterval, this);
    emu.set_function("atplaymovie", &Emu::atplaymovie, this);
    emu.set_function("atstopmovie", &Emu::atstopmovie, this);
    emu.set_function("atloadstate", &Emu::atloadstate, this);
    emu.set_function("atsavestate", &Emu::atsavestate, this);
    emu.set_function("atreset", &Emu::atreset, this);
    emu.set_function("atseekcompleted", &Emu::atseekcompleted, this);
    emu.set_function("atwarpmodifystatuschanged", &Emu::atwarpmodifystatuschanged, this);
    emu.set_function("framecount", &Emu::frame_count, this);
    emu.set_function("samplecount", &Emu::sample_count, this);
    emu.set_function("inputcount", &Emu::input_count, this);
    emu.set_function("getversion", &Emu::get_version, this);
    emu.set_function("pause", &Emu::pause, this);
    emu.set_function("getpause", &Emu::get_pause, this);
    emu.set_function("getspeed", &Emu::get_speed, this);
    emu.set_function("get_speed_mode", &Emu::get_speed_mode, this);
    emu.set_function("set_speed_mode", &Emu::set_speed_mode, this);
    emu.set_function("speed", &Emu::set_speed, this);
    emu.set_function("speedmode", &Emu::speed_mode, this);
    emu.set_function("getaddress", &Emu::get_address, this);
    emu.set_function("screenshot", &Emu::screenshot, this);
    emu.set_function("play_sound", &Emu::play_sound, this);
    emu.set_function("ismainwindowinforeground", &Emu::is_main_window_in_foreground, this);
}

void Emu::console(sol::stack_object value)
{
    m_host.print_line(check_string(value));
}

void Emu::statusbar(sol::stack_object value)
{
    const std::string text = check_string(value);
    m_scheduler.on_ui([&] {
        DialogService::show_notification(
            ViewNotificationId::lua_statusbar_message, text, std::nullopt, Core::CoreMessageTone::Info);
    });
}

std::string Emu::get_hint(const char *hint)
{
    if (!LUA_HINTS.contains(hint)) throw sol::error(std::string("Unknown hint '") + hint + "'");

    return m_host.query_hint(hint);
}

void Emu::set_hint(const char *hint, sol::stack_object value)
{
    const auto result = m_host.try_set_hint(hint, check_string(value));
    if (!result) throw sol::error(result.error());
}

sol::object Emu::get_pref(std::string_view, sol::this_state)
{
    unsupported("emu.get_pref");
}

void Emu::atvi(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATVI, std::move(callback), remove);
}

void Emu::atupdatescreen(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATUPDATESCREEN, std::move(callback), remove);
}

void Emu::atinput(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATINPUT, std::move(callback), remove);
}

void Emu::atstop(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATSTOP, std::move(callback), remove);
}

void Emu::atwindowmessage(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_WINDOWMESSAGE, std::move(callback), remove);
}

void Emu::atinterval(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATINTERVAL, std::move(callback), remove);
}

void Emu::atplaymovie(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATPLAYMOVIE, std::move(callback), remove);
}

void Emu::atstopmovie(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATSTOPMOVIE, std::move(callback), remove);
}

void Emu::atloadstate(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATLOADSTATE, std::move(callback), remove);
}

void Emu::atsavestate(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATSAVESTATE, std::move(callback), remove);
}

void Emu::atreset(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATRESET, std::move(callback), remove);
}

void Emu::atseekcompleted(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATSEEKCOMPLETED, std::move(callback), remove);
}

void Emu::atwarpmodifystatuschanged(sol::main_protected_function callback, sol::object remove)
{
    subscribe(REG_ATWARPMODIFYSTATUSCHANGED, std::move(callback), remove);
}

lua_Integer Emu::frame_count()
{
    return m_core.vcr_get_current_vi();
}

lua_Integer Emu::sample_count()
{
    return m_core.vcr_get_seek_info().current_sample;
}

lua_Integer Emu::input_count()
{
    return m_controllers.input_count;
}

std::string Emu::get_version(sol::object)
{
    unsupported("emu.getversion");
}

void Emu::pause(sol::object value)
{
    // COMPAT: Inverted for compatibility with older scripts
    const auto pause = !truthy(value);

    if (pause)
    {
        m_core.vr_pause_emu();
    }
    else
    {
        m_core.vr_resume_emu();
    }
}

bool Emu::get_pause()
{
    return m_core.vr_get_paused();
}

lua_Integer Emu::get_speed()
{
    return m_scheduler.on_ui([] { return g_config.core.fps_modifier; });
}

lua_Integer Emu::get_speed_mode()
{
    return static_cast<lua_Integer>(m_core.vr_get_speed_mode());
}

void Emu::set_speed_mode(lua_Integer mode)
{
    m_core.vr_set_speed_mode(static_cast<Core::CoreSpeedMode>(mode));
}

void Emu::set_speed(lua_Integer speed)
{
    m_scheduler.on_ui([&] {
        g_config.core.fps_modifier = speed;
        m_core.vr_on_speed_modifier_changed();
    });
}

void Emu::speed_mode(std::string_view mode)
{
    m_scheduler.on_ui([&] { g_config.core.fps_modifier = mode == "normal" ? 100 : 10000; });
}

lua_Integer Emu::get_address(sol::stack_object name)
{
    struct NameAndVariable
    {
        const char *name;
        void *pointer;
    };
#define A(x, n)                                                                                                        \
    {                                                                                                                  \
        x, &n                                                                                                          \
    }
#define B(x, n)                                                                                                        \
    {                                                                                                                  \
        x, n                                                                                                           \
    }
    const NameAndVariable list[] = {A("rdram", m_core.rdram), A("rdram_register", m_core.rdram_register),
        A("MI_register", m_core.mi_register), A("pi_register", m_core.pi_register),
        A("sp_register", m_core.sp_register), A("rsp_register", m_core.rsp_register),
        A("si_register", m_core.si_register), A("vi_register", m_core.vi_register),
        A("ri_register", m_core.ri_register), A("ai_register", m_core.ai_register),
        A("dpc_register", m_core.dpc_register), A("dps_register", m_core.dps_register), B("SP_DMEM", m_core.sp_dmem),
        B("PIF_RAM", m_core.pif_ram), {nullptr, nullptr}};
#undef A
#undef B
    // Preserve Lua's legacy string conversion for numeric arguments.
    const char *s = lua_tolstring(name.lua_state(), name.stack_index(), nullptr);
    for (const NameAndVariable *p = list; p->name; p++)
    {
        if (s && MiscHelpers::iequals(p->name, s))
        {
            return reinterpret_cast<lua_Integer>(p->pointer);
        }
    }
    throw sol::error(std::string("Invalid variable name. (") + (s ? s : "(null)") + ")");
}

void Emu::screenshot(sol::stack_object)
{
    unsupported("emu.screenshot");
}

sol::object Emu::play_sound(sol::stack_object, sol::variadic_args, sol::this_state)
{
    unsupported("emu.play_sound");
}

bool Emu::is_main_window_in_foreground()
{
    unsupported("emu.ismainwindowinforeground");
}

void Emu::subscribe(CallbackKey key, sol::main_protected_function callback, const sol::object &remove)
{
    const bool unregister = truthy(remove);

    // COMPAT: Registering nil has always been silently ignored, so scripts may rely on it not raising an error.
    // sol accepts nil for function parameters, and calling it later would stop the script.
    if (!unregister && !callback.valid()) return;

    m_host.subscribe(key, std::move(callback), unregister);
}
} // namespace LuaCore
