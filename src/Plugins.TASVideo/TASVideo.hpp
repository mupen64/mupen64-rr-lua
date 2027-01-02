/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common/VersionNameHelpers.hpp>
#include <Core/Plugin.hpp>

struct TASVideoContext
{
};

namespace BuiltinTAS::TASVideo
{
extern TASVideoContext g_tas_ctx;
extern M64RRSpec::PluginInit *g_plugin;
extern const M64RRSpec::WindowingAPI *g_wsi;

#ifdef MUPEN64RR_BUILD_WIN32
void show_renderer_error(M64RRSpec::WindowHandle parent);
#endif
} // namespace BuiltinTAS::TASVideo

#define PLUGIN_NAME VERSION_NAME_HELPER_GEN_NAME("TAS Video")
