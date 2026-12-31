/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include <Core/Types.hpp>

namespace LuaCore
{
/**
 * \brief Shows a notification to the user. Takes the same arguments as `DialogService::show_notification`, and is
 * called on the UI thread.
 */
using NotifyFn = std::function<void(std::string_view id, std::string text, std::optional<std::string> title,
    Core::CoreMessageTone tone, std::optional<std::string> subtitle)>;
} // namespace LuaCore
