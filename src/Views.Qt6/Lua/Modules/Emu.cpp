/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstance.hpp"

#include <cstddef>
#include <stdexcept>

#include <QColor>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>

#include <lua.hpp>

#include "LuaInternal.hpp"
#include "LuaUtils.hpp"
#include "LuaWindow.hpp"
#include "EmuContext.hpp"

namespace LuaInternal
{

namespace
{

void handleCallbackImpl(
    sol::this_state L, LuaCallbackKey key, const sol::main_protected_function &f, bool unregister = false)
{
    auto *inst = getInstance(L);
    if (!inst) return;

    if (unregister)
    {
        if (!inst->unregisterCallback(key, f)) throw std::runtime_error("callback is not registered");
    }
    else
        inst->registerCallback(key, f);
}
template <LuaCallbackKey key>
void handleCallback(sol::this_state L, const sol::main_protected_function &f, std::optional<bool> unregisterIn)
{
    handleCallbackImpl(L, key, f, unregisterIn.value_or(false));
}

int32_t frameCount()
{
    return EmuContext::rawContext()->vcr_get_current_vi();
}

size_t sampleCount()
{
    return EmuContext::rawContext()->vcr_get_seek_info().current_sample;
}

uint64_t inputCount(sol::this_state L)
{
    auto *inst = getInstance(L);
    if (!inst) return 0;

    return inst->inputCount();
}

void pause(bool pause)
{
    // As stated in api.lua, inverted for compatibility.
    EmuContext::instance()->setPaused(!pause);
}

bool getPause()
{
    return EmuContext::instance()->isPaused();
}

void speed(int32_t speed)
{
    EmuContext::instance()->setSpeedModifier(speed);
}

int32_t getSpeed()
{
    return EmuContext::instance()->speedModifier();
}

int getSpeedMode()
{
    return EmuContext::instance()->speedMode();
}

void setSpeedMode(int32_t speed)
{
    EmuContext::instance()->setSpeedMode((QmlCoreSpeedMode::Value)speed);
}

std::optional<std::string> getHint(sol::this_state L, std::string_view key)
{
    auto *inst = getInstance(L);
    if (!inst) return std::nullopt;

    return inst->queryHint(key);
}

void setHint(sol::this_state L, std::string_view key, const std::optional<std::string_view> &value)
{
    using namespace std::literals;

    auto *inst = getInstance(L);
    if (!inst) return;

    inst->setHint(key, value.value_or(""s));
}

sol::object getPref(sol::this_state L, std::string_view pref)
{
    using namespace std::string_view_literals;
    if (!qGuiApp) throw std::runtime_error("Qt not initialized!");
    // TODO: simplify this somehow
    if (pref == "theme"sv)
    {
        bool isDark = qGuiApp->palette().color(QPalette::Window).lightness() < 128;
        return sol::make_object(L, isDark);
    }
    if (pref == "accent_color"sv)
    {
        QColor accent = qGuiApp->palette().color(QPalette::Highlight);
        sol::table result{L, sol::new_table{0, 4}};
        result.set("r", accent.redF(), "g", accent.greenF(), "b", accent.blueF(), "a", accent.alphaF());
        return result;
    }
    if (pref == "reduced_motion"sv)
    {
        return sol::make_object(L, false);
    }
    if (pref == "caret_blink_time"sv)
    {
        int blinkTime = qGuiApp->styleHints()->cursorFlashTime();
        return sol::make_object(L, blinkTime);
    }
    return sol::nil;
}

sol::object mainWindow(sol::this_state L)
{
    auto *inst = getInstance(L);
    auto *window = inst ? inst->mainWindow() : nullptr;
    if (!window) throw std::runtime_error("script is not running");

    window->push(L);
    return sol::stack::pop<sol::object>(L);
}

// static const luaL_Reg funcs[] = {
//     LuaInternal::reg<"atvi", handleCallback<LuaCallbackKey::VI>>,
//     {nullptr, nullptr}
// };

} // namespace

void registerEmuAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "emu", {
        reg<"atvi", handleCallback<LuaCallbackKey::VI>>,
        reg<"atupdatescreen", handleCallback<LuaCallbackKey::UpdateScreen>>,
        reg<"atinput", handleCallback<LuaCallbackKey::Input>>,
        reg<"atstop", handleCallback<LuaCallbackKey::Stop>>,
        reg<"atinterval", handleCallback<LuaCallbackKey::Interval>>,
        reg<"atreset", handleCallback<LuaCallbackKey::Reset>>,
        reg<"atsavestate", handleCallback<LuaCallbackKey::SaveState>>,
        reg<"atloadstate", handleCallback<LuaCallbackKey::LoadState>>,
        reg<"framecount", frameCount>,
        reg<"samplecount", sampleCount>,
        reg<"inputcount", inputCount>,
        reg<"pause", pause>,
        reg<"getpause", getPause>,
        reg<"speed", speed>,
        reg<"getspeed", getSpeed>,
        reg<"get_speed_mode", getSpeedMode>,
        reg<"set_speed_mode", setSpeedMode>,
        reg<"get_hint", getHint>,
        reg<"set_hint", setHint>,
        reg<"get_pref", getPref>,
        reg<"main_window", mainWindow>,
        reg<"create_window", &LuaWindow::luaCreate>,
    });
    // clang-format on
}

} // namespace LuaInternal
