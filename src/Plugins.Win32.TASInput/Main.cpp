/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "Core/Plugin.hpp"
#include <Main.hpp>

HINSTANCE g_inst;

namespace BuiltinTAS::TASInput
{
M64RRSpec::PluginInit *g_plugin;
}
