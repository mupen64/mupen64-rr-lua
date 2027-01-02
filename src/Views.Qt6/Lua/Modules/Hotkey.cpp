/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <future>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include <QString>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Common.Views/Hotkey.hpp>

#include "LuaHotkey.hpp"
#include "LuaInternal.hpp"
#include "LuaRealm.hpp"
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
    auto answer = std::make_shared<LuaHotkeyPromise>();
    auto future = answer->get_future();
    onGui([realm = getRealm(L), caption = QString::fromUtf8(caption.data(), static_cast<qsizetype>(caption.size())),
              answer = std::move(answer)] { realm->hotkeyPromptRequested(caption, answer); });

    std::optional<Hotkey> hotkey;
    try
    {
        hotkey = future.get();
    }
    catch (const std::future_error &)
    {
        // the promise was dropped, as the script has been stopped or removed
    }
    if (!hotkey) return {};
    return {createHotkeyTable(L, *hotkey), createHotkeyTable(L, *hotkey)};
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