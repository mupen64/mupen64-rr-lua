/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaRealm.hpp"

#include <cstddef>
#include <format>
#include <cstdint>
#include <utility>
#include <stdexcept>
#include <string>

#include <QAccessibilityHints>
#include <QColor>
#include <QGuiApplication>
#include <QPalette>
#include <QQuickWindow>
#include <QStyleHints>

#include <lua.hpp>

#include <Common.Views/LuaHints.hpp>
#include <Common/StrUtils.hpp>
#include <Common/VersionNameHelpers.hpp>

#include "LuaInternal.hpp"
#include "LuaUtils.hpp"
#include "Painter/LuaWindow.hpp"
#include "EmuContext.hpp"

namespace LuaInternal
{

namespace
{

void subscribeImpl(sol::this_state L, LuaEvent key, const sol::main_protected_function &f, bool unregister = false)
{
    auto *realm = getRealm(L);
    if (!realm) return;

    if (unregister)
    {
        if (!realm->removeHandler(key, f)) throw std::runtime_error("handler is not registered");
    }
    else
    {
        realm->addHandler(key, f);
    }
}
template <LuaEvent key>
void subscribe(sol::this_state L, const sol::main_protected_function &f, std::optional<bool> unregisterIn)
{
    subscribeImpl(L, key, f, unregisterIn.value_or(false));
}

/** @brief Reads an argument of `func` like luaL_checkstring: numbers are converted, other types are rejected. */
std::string_view checkString(sol::stack_object obj, std::string_view func)
{
    const sol::type type = obj.get_type();
    if (type != sol::type::string && type != sol::type::number)
        throw std::invalid_argument(std::format("bad argument #{} to '{}' (string expected)", obj.stack_index(), func));

    size_t len = 0;
    const char *data = lua_tolstring(obj.lua_state(), obj.stack_index(), &len);
    return {data, len};
}

void console(sol::stack_object obj)
{
    const auto text = checkString(obj, "console");

    auto *realm = getRealm(obj.lua_state());
    if (!realm) return;

    // Windows ends the message with a newline, despite what api.lua says
    realm->print(QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())) + u'\n');
}

int32_t frameCount()
{
    return EmuContext::rawContext()->vcr_get_current_vi();
}

int64_t sampleCount()
{
    return static_cast<int64_t>(EmuContext::rawContext()->vcr_get_seek_info().current_sample);
}

uint64_t inputCount(sol::this_state L)
{
    auto *realm = getRealm(L);
    if (!realm) return 0;

    return realm->inputCount();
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
    onGui([speed] { EmuContext::instance()->setSpeedModifier(speed); });
}

int32_t getSpeed()
{
    return onGui([] { return EmuContext::instance()->speedModifier(); });
}

int getSpeedMode()
{
    return EmuContext::instance()->speedMode();
}

void setSpeedMode(int32_t speed)
{
    onGui([speed] { EmuContext::instance()->setSpeedMode((QmlCoreSpeedMode::Value)speed); });
}

// deprecated emu.speedmode: sets the speed percentage, as on Windows (setSpeedModifier caps it at 1000)
void setSpeedModeLegacy(std::string_view mode)
{
    speed(mode == "normal" ? 100 : 10000);
}

std::optional<std::string> getHint(sol::this_state L, sol::stack_object keyObj)
{
    const auto key = checkString(keyObj, "get_hint");
    if (!LUA_HINTS.contains(key)) throw std::runtime_error(std::format("Unknown hint '{}'", key));

    auto *realm = getRealm(L);
    if (!realm) return std::nullopt;

    return realm->queryHint(key);
}

void setHint(sol::this_state L, sol::stack_object keyObj, sol::stack_object valueObj)
{
    const auto key = checkString(keyObj, "set_hint");
    const auto value = checkString(valueObj, "set_hint");
    if (auto result = lua_check_hint(key, value); !result) throw std::runtime_error(result.error());

    auto *realm = getRealm(L);
    if (!realm) return;

    realm->setHint(key, value);
}

sol::object getPref(sol::this_state L, std::string_view pref)
{
    using namespace std::string_view_literals;
    if (!qGuiApp) throw std::runtime_error("Qt not initialized!");

    if (pref == "theme"sv)
    {
        const bool isDark = onGui([] { return qGuiApp->palette().color(QPalette::Window).lightness() < 128; });
        return sol::make_object(L, isDark ? "dark"sv : "light"sv);
    }
    if (pref == "accent_color"sv)
    {
        // opaque, as on Windows
        const QColor accent = onGui([] { return qGuiApp->palette().color(QPalette::Accent); });
        sol::table result{L, sol::new_table{0, 4}};
        result.set("r", accent.redF(), "g", accent.greenF(), "b", accent.blueF(), "a", 1.0);
        return result;
    }
    if (pref == "lang"sv)
    {
        // only en_US is supported for now
        return sol::make_object(L, "en_US"sv);
    }
    if (pref == "reduced_motion"sv)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        const auto motion = onGui([] { return qGuiApp->styleHints()->accessibility()->motionPreference(); });
        return sol::make_object(L, motion == Qt::MotionPreference::ReducedMotion);
#else
        return sol::make_object(L, false);
#endif
    }
    if (pref == "high_contrast"sv)
    {
        const auto contrast = onGui([] { return qGuiApp->styleHints()->accessibility()->contrastPreference(); });
        return sol::make_object(L, contrast == Qt::ContrastPreference::HighContrast);
    }
    if (pref == "caret_blink_time"sv)
    {
        // Qt's flash time is a full on-off cycle; Windows' blink time is half of one
        const int flashTime = onGui([] { return qGuiApp->styleHints()->cursorFlashTime(); });
        if (flashTime <= 0) return sol::make_object(L, false);
        return sol::make_object(L, flashTime / 2);
    }
    throw std::runtime_error(std::format("Unknown preference '{}'", pref));
}

sol::object mainWindow(sol::this_state L)
{
    auto *realm = getRealm(L);
    auto *window = realm ? realm->mainWindow() : nullptr;
    if (!window) throw std::runtime_error("script is not running");

    window->push(L);
    return sol::stack::pop<sol::object>(L);
}

std::string getVersion(sol::optional<int> type)
{
    // 0 = name and version number, anything greater = version number only
    if (type.value_or(0) > 0) return MUPEN64RR_DISPLAY_VERSION;
    return "Mupen 64 " MUPEN64RR_DISPLAY_VERSION;
}

lua_Integer getAddress(const char *name)
{
    auto *ctx = EmuContext::rawContext();
    if (!ctx) throw std::runtime_error("Core not available");

    // the fields point at the core's memory, so their values (not their addresses) are returned
    const std::pair<const char *, const void *> list[] = {
        {"rdram", ctx->rdram},
        {"rdram_register", ctx->rdram_register},
        {"MI_register", ctx->mi_register},
        {"pi_register", ctx->pi_register},
        {"sp_register", ctx->sp_register},
        {"rsp_register", ctx->rsp_register},
        {"si_register", ctx->si_register},
        {"vi_register", ctx->vi_register},
        {"ri_register", ctx->ri_register},
        {"ai_register", ctx->ai_register},
        {"dpc_register", ctx->dpc_register},
        {"dps_register", ctx->dps_register},
        {"SP_DMEM", ctx->sp_dmem},
        {"PIF_RAM", ctx->pif_ram},
    };

    for (const auto &[entryName, pointer] : list)
    {
        if (StrUtils::c_icmp(entryName, name) == 0)
            return static_cast<lua_Integer>(reinterpret_cast<uintptr_t>(pointer));
    }
    throw std::invalid_argument(std::format("Invalid variable name. ({})", name));
}

bool isMainWindowInForeground(sol::this_state L)
{
    auto *realm = getRealm(L);
    if (!realm) return false;

    return onGui([realm] {
        auto *display = realm->mainDisplay();
        auto *window = display ? display->window() : nullptr;
        return window && window->isActive();
    });
}

} // namespace

void registerEmuAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "emu", {
        reg<"console", console>,
        reg<"atvi", subscribe<LuaEvent::VI>>,
        reg<"atupdatescreen", subscribe<LuaEvent::UpdateScreen>>,
        reg<"atinput", subscribe<LuaEvent::Input>>,
        reg<"atstop", subscribe<LuaEvent::Stop>>,
        reg<"atinterval", subscribe<LuaEvent::Interval>>,
        reg<"atreset", subscribe<LuaEvent::Reset>>,
        reg<"atplaymovie", subscribe<LuaEvent::PlayMovie>>,
        reg<"atstopmovie", subscribe<LuaEvent::StopMovie>>,
        reg<"atsavestate", subscribe<LuaEvent::SaveState>>,
        reg<"atloadstate", subscribe<LuaEvent::LoadState>>,
        reg<"framecount", frameCount>,
        reg<"samplecount", sampleCount>,
        reg<"inputcount", inputCount>,
        reg<"getversion", getVersion>,
        reg<"getaddress", getAddress>,
        reg<"ismainwindowinforeground", isMainWindowInForeground>,
        reg<"pause", pause>,
        reg<"getpause", getPause>,
        reg<"speed", speed>,
        reg<"getspeed", getSpeed>,
        reg<"get_speed_mode", getSpeedMode>,
        reg<"set_speed_mode", setSpeedMode>,
        reg<"speedmode", setSpeedModeLegacy>,
        reg<"get_hint", getHint>,
        reg<"set_hint", setHint>,
        reg<"get_pref", getPref>,
        reg<"main_window", mainWindow>,
        reg<"create_window", &LuaWindow::luaCreate>,
    });
    // clang-format on
}

} // namespace LuaInternal
