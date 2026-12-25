/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaRealm.hpp"

#include <cstddef>
#include <format>
#include <cstdint>
#include <optional>
#include <utility>
#include <stdexcept>
#include <string>
#include <string_view>

#include <QAccessibilityHints>
#include <QColor>
#include <QGuiApplication>
#include <QPalette>
#include <QQuickWindow>
#include <QString>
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
bool add(sol::table params)
{
}
sol::stack_table remove(sol::this_state L, std::string_view filter)
{
}
bool associateHotkey(std::string_view path, sol::stack_table hotkey, std::optional<bool> overwrite_existing)
{
}
void beginBatchWork()
{
}
void endBatchWork()
{
}
void notifyDisplayNameChanged(std::string_view filter)
{
}
void notifyEnabledChanged(std::string_view filter)
{
}
void notifyActiveChanged(std::string_view filter)
{
}
QString getDisplayName(std::string_view filter, std::optional<bool> ignore_override)
{
}
bool getEnabled(std::string_view path)
{
}
bool getActive(std::string_view path)
{
}
bool getActivatability(std::string_view path)
{
}
sol::stack_table getParams(sol::this_state L, std::string_view path)
{
}
sol::stack_table getActionsMatchingFilter(sol::this_state L, std::string_view filter)
{
}
bool invoke(std::string_view path, std::optional<bool> up, std::optional<bool> release_on_repress,
    LuaOptional<sol::stack_table> params)
{
}
void lockHotkeys(bool lock, LuaOptional<sol::stack_table> hotkeys)
{
}
std::optional<sol::stack_table> getLockedHotkeys(sol::this_state L)
{
}
bool getHotkeysLocked()
{
}
} // namespace

void registerActionAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "action", {
        reg<"add", add>, 
        reg<"remove", remove>, 
        reg<"associate_hotkey", associateHotkey>, 
        reg<"begin_batch_work", beginBatchWork>, 
        reg<"end_batch_work", endBatchWork>, 
        reg<"notify_display_name_changed", notifyDisplayNameChanged>, 
        reg<"notify_enabled_changed", notifyEnabledChanged>, 
        reg<"notify_active_changed", notifyActiveChanged>, 
        reg<"get_display_name", getDisplayName>, 
        reg<"get_enabled", getEnabled>, 
        reg<"get_active", getActive>, 
        reg<"get_activatability", getActivatability>, 
        reg<"get_params", getParams>, 
        reg<"get_actions_matching_filter", getActionsMatchingFilter>, 
        reg<"invoke", invoke>, 
        reg<"lock_hotkeys", lockHotkeys>, 
        reg<"get_locked_hotkeys", getLockedHotkeys>, 
        reg<"get_hotkeys_locked", getHotkeysLocked>, 
    });
    // clang-format on
}
/*

*/
} // namespace LuaInternal