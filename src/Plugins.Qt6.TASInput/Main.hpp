/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once
#include <array>

#include <QLoggingCategory>

#include <Core/Plugin.hpp>

#include "PortInput.hpp"

namespace BuiltinTAS::TASInput_Qt6
{
/** @brief Messages from this plugin. */
Q_DECLARE_LOGGING_CATEGORY(lcTASInput)

extern M64RRSpec::PluginInit *g_plugin;
// Not owned by the UI manager, as the UI thread can delete that while the core is polling.
extern std::array<PortInput, 4> g_port_inputs;
} // namespace BuiltinTAS::TASInput_Qt6
