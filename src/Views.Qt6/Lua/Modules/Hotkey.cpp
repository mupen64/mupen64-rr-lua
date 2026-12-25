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
std::pair<std::optional<sol::stack_table>, std::optional<sol::stack_table>> prompt(
    sol::this_state L, std::string_view caption)
{
}
} // namespace

void registerHotkeyAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "hotkey", {
        reg<"prompt", prompt>,
    });
    // clang-format on
}
} // namespace LuaInternal