/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <optional>
#include <string_view>

#include <QString>

#include <lua.hpp>
#include <sol/sol.hpp>

#include "LuaInternal.hpp"
#include "LuaUtils.hpp"

namespace LuaInternal
{
namespace
{
bool add(sol::table params)
{
    return false;
}
sol::stack_table remove(sol::this_state L, std::string_view filter)
{
    return sol::stack_table(L, sol::new_table{});
}
bool associateHotkey(std::string_view path, sol::stack_table hotkey, LuaOptional<bool> overwrite_existing)
{
    return false;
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
QString getDisplayName(std::string_view filter, LuaOptional<bool> ignore_override)
{
    return {};
}
bool getEnabled(std::string_view path)
{
    return false;
}
bool getActive(std::string_view path)
{
    return false;
}
bool getActivatability(std::string_view path)
{
    return false;
}
sol::stack_table getParams(sol::this_state L, std::string_view path)
{
    return sol::stack_table(L, sol::new_table{});
}
sol::stack_table getActionsMatchingFilter(sol::this_state L, std::string_view filter)
{
    return sol::stack_table(L, sol::new_table{});
}
void invoke(std::string_view path, LuaOptional<bool> up, LuaOptional<bool> release_on_repress,
    LuaOptional<sol::stack_table> params)
{
}
void lockHotkeys(bool lock, LuaOptional<sol::stack_table> hotkeys)
{
}
std::optional<sol::stack_table> getLockedHotkeys(sol::this_state L)
{
    return std::nullopt;
}
bool getHotkeysLocked()
{
    return false;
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