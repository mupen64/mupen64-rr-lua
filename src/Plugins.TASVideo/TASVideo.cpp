/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "TASVideo.hpp"
#include "Core/Graphics.hpp"
#include "Core/Plugin.hpp"
#include "OpenGL.hpp"
#include "Renderer.hpp"
#include "Config.hpp"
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

// See set_keep_renderer.
static bool g_keep_renderer{};

static void close_renderer()
{
    draw_sink = nullptr;
    Render_SendMessage(RENDER_CLOSE);
    renderer.thread->join();
    renderer.thread.reset();
}

void set_keep_renderer(bool keep)
{
    g_keep_renderer = keep;
    if (!keep && renderer.thread) close_renderer();
}

static bool start_renderer()
{
    if (!renderer.thread) renderer.thread = std::make_unique<std::jthread>(Render_ThreadProc);
    if (Render_SendMessage(RENDER_START)) return true;

    close_renderer();
    return false;
}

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

        if (!renderer.thread) break;
        if (g_keep_renderer)
        {
            draw_sink = nullptr;
            Render_SendMessage(RENDER_STOP);
        }
        else
            close_renderer();
        break;
    case M64RRSpec::Event::Type::RomOpened:
        renderer.pending.clear();
        draw_sink = nullptr;
        if (start_renderer())
        {
            draw_sink = Render_Submit;
        }
#ifdef MUPEN64RR_BUILD_WIN32
        else
        {
            show_renderer_error(g_plugin->main_window);
        }
#endif
        break;
    case M64RRSpec::Event::Type::RomClosed:
        draw_sink = nullptr;
        renderer.pending.clear();
        if (renderer.thread) Render_SendMessage(RENDER_BLACKOUT);
        break;
    default:
        break;
    }
}

EXPORT void CALL M64RRReadVideo(void *buffer, int32_t *width, int32_t *height)
{
    if (width) *width = OGL.width;
    if (height) *height = OGL.height;
    if (buffer && renderer.thread) Render_SendMessage(RENDER_READPIXELS, buffer);
}

EXPORT uint64_t CALL M64RRGetVideoSequence()
{
    return renderer.sequence.load();
}

EXPORT void CALL M64RRVerticalInterrupt()
{
    Render_VerticalInterrupt();
}

#ifndef _WIN32
EXPORT void CALL M64RRShowConfig(M64RRSpec::WindowHandle)
{
}
#endif
} // namespace BuiltinTAS::TASVideo
