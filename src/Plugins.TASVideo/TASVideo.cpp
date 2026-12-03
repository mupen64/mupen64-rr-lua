/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "TASVideo.hpp"
#include "Core/Graphics.hpp"
#include "Core/Plugin.hpp"
#include "OpenGL.hpp"
#include "RSP.hpp"
#include "Config.hpp"
#include "FrameBuffer.hpp"
#include <cstdint>
#include <cwchar>
#include <format>
#include <memory>
#include <thread>

namespace BuiltinTAS::TASVideo
{

TASVideoContext g_tas_ctx{};

static void log_shim(const wchar_t *str)
{
    wprintf(str);
}

M64RRSpec::PluginInit *g_plugin;
const M64RRSpec::WindowingAPI *g_wsi;

EXPORT void CALL M64RRGetMetadata(M64RRSpec::PluginMetadata *metadata)
{
    metadata->type = M64RRSpec::PluginType::Video;

    const auto name = PLUGIN_NAME;
    const auto description = "Built-in plugin for Mupen64."
                             "\n\n"
                             "https://mupen64.com";

    auto result = std::format_to_n(metadata->name, sizeof(metadata->name) - 1, "{}", name);
    metadata->name[result.size] = '\0';

    result = std::format_to_n(metadata->description, sizeof(metadata->description) - 1, "{}", description);
    metadata->description[result.size] = '\0';
}

EXPORT void CALL M64RRProcessEvent(M64RRSpec::Event event)
{
    static int8_t init_count = 0;

    switch (event.type)
    {
    case M64RRSpec::Event::Type::Initiate:
        init_count++;

        g_plugin = event.initiate.init;

        Config_LoadConfig();
        break;
    case M64RRSpec::Event::Type::InitializeDisplay:
        g_wsi = event.initialize_display.wsi;
        break;
    case M64RRSpec::Event::Type::Shutdown:
        init_count--;
        if (init_count > 0) break;

        RSP_StopWorker();
        break;
    case M64RRSpec::Event::Type::RomOpened:
        Config_LoadConfig();
        RSP_StartWorker(framebuffer_emulation);
        break;
    case M64RRSpec::Event::Type::RomClosed:
        RSP_SendMessage(RSPMSG_BLACKOUT);
        break;
    case M64RRSpec::Event::Type::RdramRestored:
        if (FrameBuffer_Enabled()) RSP_SendMessage(RSPMSG_RESTORE);
        break;
    case M64RRSpec::Event::Type::Present:
        if (FrameBuffer_Enabled()) RSP_SendMessage(RSPMSG_PRESENT);
        break;
    default:
        break;
    }
}

EXPORT void CALL M64RRProcessDList(void)
{
    RSP_SendMessage(RSPMSG_PROCESSDLIST);
}

EXPORT void CALL M64RRReadVideo(void *buffer, int32_t *width, int32_t *height)
{
    if (width) *width = OGL.width;
    if (height) *height = OGL.height;
    if (buffer) RSP_SendMessage(RSPReadPixels{buffer});
}

EXPORT void CALL M64RRFBRead(uint32_t address)
{
    if (FrameBuffer_Enabled()) RSP_SendMessage(RSPFramebufferRead{address});
}

EXPORT void CALL M64RRFBWrite(uint32_t address, uint32_t size)
{
    if (FrameBuffer_Enabled()) RSP_SendMessage(RSPFramebufferWrite{address, size});
}

EXPORT void CALL M64RRFBGetFrameBufferInfo(CoreFBInfo info[6])
{
    FrameBuffer_GetInfo(info);
}

#ifndef _WIN32
EXPORT void CALL M64RRShowConfig(M64RRSpec::WindowHandle)
{
}
#endif
} // namespace BuiltinTAS::TASVideo
