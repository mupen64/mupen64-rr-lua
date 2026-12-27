/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <string_view>
#include <utility>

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

namespace LuaInternal
{
namespace
{
/**
 * @brief Asks the user for a hotkey and waits for the answer.
 * @return The hotkey twice, as the first result is a legacy hotkey on Windows; nil twice if cancelled.
 */
std::pair<LuaOptional<sol::table>, LuaOptional<sol::table>> prompt(sol::this_state L, std::string_view caption)
{
    // TODO: implement
    return {};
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