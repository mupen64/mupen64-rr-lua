/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include <Common.Views/Config.hpp>
#include <Common.Views/Messages.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <memory>
#include <plugin/M64RRPlugin.hpp>

#include <Common/Assert.hpp>

#include "BuiltinTAS.hpp"
#include "Common/IOUtils.hpp"
#include "Core/Plugin.hpp"
#include "Core/Types.hpp"
#include "Loggers.hpp"
#include "Main.hpp"
#include "Views.Win32/ZESpec.h"
#include <Common.Views/IDialogService.hpp>
#include <plugin/Plugin.hpp>
#include <plugin/Windowing.hpp>
#include <string>
#include <utility>
#include <vector>

static M64RRSpec::PtrProcessEvent g_mupenrr_video_event_fn = nullptr;
static M64RRSpec::PtrGetWindows g_mupenrr_video_get_windows_fn = nullptr;
static M64RRSpec::PtrProcessRDPList g_mupenrr_process_rdplist_fn = nullptr;
static M64RRSpec::PtrReadVideo g_mupenrr_read_video_fn = nullptr;
static M64RRSpec::PtrGetVideoSequence g_mupenrr_get_video_sequence_fn = nullptr;
static M64RRSpec::PtrVerticalInterrupt g_mupenrr_vertical_interrupt_fn = nullptr;
static M64RRSpec::PtrFBGetFrameBufferInfo g_mupenrr_fb_info_fn = nullptr;

static M64RRSpec::PtrProcessEvent g_mupenrr_audio_event_fn = nullptr;
static M64RRSpec::PtrGetWindows g_mupenrr_audio_get_windows_fn = nullptr;
static M64RRSpec::PtrAIDacrateChanged g_mupenrr_ai_dacrate_changed_fn = nullptr;
static M64RRSpec::PtrAILenChanged g_mupenrr_ai_len_changed_fn = nullptr;

static M64RRSpec::PtrProcessEvent g_mupenrr_input_event_fn = nullptr;
static M64RRSpec::PtrGetWindows g_mupenrr_input_get_windows_fn = nullptr;
static M64RRSpec::PtrGetKeys g_mupenrr_get_keys_fn = nullptr;
static M64RRSpec::PtrSetKeys g_mupenrr_set_keys_fn = nullptr;
static M64RRSpec::PtrReadController g_mupenrr_read_controller_fn = nullptr;

static M64RRSpec::PtrProcessEvent g_mupenrr_rsp_event_fn = nullptr;
static M64RRSpec::PtrGetWindows g_mupenrr_rsp_get_windows_fn = nullptr;
static M64RRSpec::PtrDoRSPCycles g_mupenrr_do_rsp_cycles_fn = nullptr;

#define LOOKUP_MUPENRR_FN(mupenrr_ptr, mupenrr_type, export_name) mupenrr_ptr = (mupenrr_type)get_proc(export_name);

static void process_event_on_gui_thread(M64RRSpec::PtrProcessEvent event_fn, M64RRSpec::Event event)
{
    if (!event_fn) return;

    g_main_ctx.dispatcher->invoke([&] { event_fn(event); });
}

static size_t get_config_path(char *data, size_t size)
{
    static const std::u8string config_path = std::filesystem::absolute(IOUtils::config_path()).u8string();

    if (data == nullptr) return config_path.size() + 1;
    if (size < config_path.size() + 1) return 0;

    memcpy(data, config_path.c_str(), config_path.size() + 1);
    return size + 1;
}

std::pair<std::string, std::unique_ptr<Plugin>> M64RRPlugin::create(HMODULE module, std::filesystem::path path)
{
    const auto get_metadata = (M64RRSpec::PtrGetMetadata)GetProcAddress(module, "M64RRGetMetadata");

    if (!get_metadata)
    {
        return std::make_pair("M64RRGetMetadata missing", nullptr);
    }

    M64RRSpec::PluginMetadata metadata{};
    get_metadata(&metadata);

    const size_t plugin_name_len = strlen(metadata.name);
    while (plugin_name_len > 0 && metadata.name[plugin_name_len - 1] == ' ')
    {
        metadata.name[plugin_name_len - 1] = '\0';
    }

    auto plugin = std::make_unique<M64RRPlugin>();

    plugin->m_path = path;
    plugin->m_name = metadata.name;
    switch (metadata.type)
    {
    case M64RRSpec::PluginType::Video:
        plugin->m_type = Plugin::Type::Video;
        break;
    case M64RRSpec::PluginType::Audio:
        plugin->m_type = Plugin::Type::Audio;
        break;
    case M64RRSpec::PluginType::Input:
        plugin->m_type = Plugin::Type::Input;
        break;
    case M64RRSpec::PluginType::RSP:
        plugin->m_type = Plugin::Type::RSP;
        break;
    }
    plugin->m_module = module;
    plugin->m_meta = metadata;

    g_view_logger->info("[Plugin] Created plugin {}", plugin->m_name);
    return std::make_pair("", std::move(plugin));
}

FARPROC M64RRPlugin::get_proc(const char *name) const
{
    if (m_builtin)
    {
        const auto it = m_builtin_procs.find(name);
        return it == m_builtin_procs.end() ? nullptr : it->second;
    }

    return GetProcAddress(m_module, name);
}

std::pair<std::string, std::unique_ptr<Plugin>> M64RRPlugin::create_builtin(Type type, bool dummy)
{
    Main::init_sdl();

    auto plugin = std::make_unique<M64RRPlugin>();
    plugin->m_builtin = true;
    plugin->m_module = nullptr;
    plugin->m_type = type;
    if (!dummy)
        plugin->m_path.clear();
    else
    {
        switch (type)
        {
        case Plugin::Type::Video:
            plugin->m_path = "<builtin>/NoVideo";
            break;
        case Plugin::Type::Audio:
            plugin->m_path = "<builtin>/NoAudio";
            break;
        case Plugin::Type::Input:
            plugin->m_path = "<builtin>/NoInput";
            break;
        case Plugin::Type::RSP:
            break;
        }
    }

    auto add = [&](const char *name, FARPROC function) { plugin->m_builtin_procs.emplace(name, function); };

    switch (type)
    {
    case Plugin::Type::Video:
        if (dummy)
        {
            add("M64RRGetMetadata", reinterpret_cast<FARPROC>(BuiltinTAS::DummyVideo::M64RRGetMetadata));
            break;
        }
        add("M64RRGetMetadata", reinterpret_cast<FARPROC>(BuiltinTAS::TASVideo::M64RRGetMetadata));
        add("M64RRProcessEvent", reinterpret_cast<FARPROC>(BuiltinTAS::TASVideo::M64RRProcessEvent));
        add("M64RRReadVideo", reinterpret_cast<FARPROC>(BuiltinTAS::TASVideo::M64RRReadVideo));
        add("M64RRGetVideoSequence", reinterpret_cast<FARPROC>(BuiltinTAS::TASVideo::M64RRGetVideoSequence));
        add("M64RRVerticalInterrupt", reinterpret_cast<FARPROC>(BuiltinTAS::TASVideo::M64RRVerticalInterrupt));
        add("M64RRShowConfig", reinterpret_cast<FARPROC>(BuiltinTAS::TASVideo::M64RRShowConfig));
        break;
    case Plugin::Type::Audio:
        if (dummy)
        {
            add("M64RRGetMetadata", reinterpret_cast<FARPROC>(BuiltinTAS::DummyAudio::M64RRGetMetadata));
            break;
        }
        add("M64RRGetMetadata", reinterpret_cast<FARPROC>(BuiltinTAS::TASAudio::M64RRGetMetadata));
        add("M64RRProcessEvent", reinterpret_cast<FARPROC>(BuiltinTAS::TASAudio::M64RRProcessEvent));
        add("M64RRAIDacrateChanged", reinterpret_cast<FARPROC>(BuiltinTAS::TASAudio::M64RRAIDacrateChanged));
        add("M64RRAILenChanged", reinterpret_cast<FARPROC>(BuiltinTAS::TASAudio::M64RRAILenChanged));
        add("M64RRShowConfig", reinterpret_cast<FARPROC>(BuiltinTAS::TASAudio::M64RRShowConfig));
        break;
    case Plugin::Type::Input:
        if (dummy)
        {
            add("M64RRGetMetadata", reinterpret_cast<FARPROC>(BuiltinTAS::DummyInput::M64RRGetMetadata));
            add("M64RRProcessEvent", reinterpret_cast<FARPROC>(BuiltinTAS::DummyInput::M64RRProcessEvent));
            break;
        }
        add("M64RRGetMetadata", reinterpret_cast<FARPROC>(BuiltinTAS::TASInput::M64RRGetMetadata));
        add("M64RRProcessEvent", reinterpret_cast<FARPROC>(BuiltinTAS::TASInput::M64RRProcessEvent));
        add("M64RRReadController", reinterpret_cast<FARPROC>(BuiltinTAS::TASInput::M64RRReadController));
        add("M64RRShowConfig", reinterpret_cast<FARPROC>(BuiltinTAS::TASInput::M64RRShowConfig));
        add("M64RRGetKeys", reinterpret_cast<FARPROC>(BuiltinTAS::TASInput::M64RRGetKeys));
        add("M64RRSetKeys", reinterpret_cast<FARPROC>(BuiltinTAS::TASInput::M64RRSetKeys));
        break;
    case Plugin::Type::RSP:
        add("M64RRGetMetadata", reinterpret_cast<FARPROC>(BuiltinTAS::TASRSP::M64RRGetMetadata));
        add("M64RRProcessEvent", reinterpret_cast<FARPROC>(BuiltinTAS::TASRSP::M64RRProcessEvent));
        add("M64RRDoRSPCycles", reinterpret_cast<FARPROC>(BuiltinTAS::TASRSP::M64RRDoRSPCycles));
        break;
    }

    const auto get_metadata = reinterpret_cast<M64RRSpec::PtrGetMetadata>(plugin->get_proc("M64RRGetMetadata"));
    if (!get_metadata) return std::make_pair("Built-in plugin metadata missing", nullptr);

    get_metadata(&plugin->m_meta);
    plugin->m_name = std::format("{} (built-in)", plugin->m_meta.name);
    g_view_logger->info("[Plugin] Created built-in plugin {}", plugin->m_name);
    return std::make_pair("", std::move(plugin));
}

void M64RRPlugin::config(HWND hwnd)
{
    const bool prev_initiated = m_initialized;
    initiate(g_plugin_funcs);
    const bool newly_initiated = m_initialized && !prev_initiated;

    const auto show_config = (M64RRSpec::PtrShowConfig)get_proc("M64RRShowConfig");

    if (show_config)
    {
        g_view_logger->trace("Calling M64RRShowConfig for {}...", m_name);
        show_config(hwnd);
        g_view_logger->trace("M64RRShowConfig returned for {}.", m_name);
    }
    else
    {
        DialogService::show_dialog(
            std::format("'{}' has no configuration.", this->name()), "Plugin", Core::CoreMessageTone::Error, hwnd);
    }

    // A loaded DLL shares its state with this instance, so shutting down here would shut the loaded plugin down too.
    // Built-in plugins count their initiations instead.
    if (newly_initiated && (m_builtin || !PluginUtil::is_loaded(m_path))) shutdown();
}

void M64RRPlugin::shutdown()
{
    if (!m_initialized) return;

    process_event_on_gui_thread((M64RRSpec::PtrProcessEvent)get_proc("M64RRProcessEvent"),
        M64RRSpec::Event{.type = M64RRSpec::Event::Type::Shutdown});
    m_initialized = false;
}

void M64RRPlugin::test(HWND hwnd)
{
}

void M64RRPlugin::about(HWND hwnd)
{
    MessageBox(hwnd, m_meta.description, "About", MB_ICONINFORMATION | MB_OK);
}

void M64RRPlugin::initiate(ZESpecFuncs &funcs)
{
    auto event_fn = (M64RRSpec::PtrProcessEvent)get_proc("M64RRProcessEvent");
    if (!event_fn) event_fn = [](auto) {};

    M64RRSpec::PluginInit *init;
    switch (m_type)
    {

    case Plugin::Type::Video:
        init = &funcs.video_init;
        break;
    case Plugin::Type::Audio:
        init = &funcs.audio_init;
        break;
    case Plugin::Type::Input:
        init = &funcs.input_init;
        break;
    case Plugin::Type::RSP:
        init = &funcs.rsp_init;
        break;
    }
    init->platform = M64RRSpec::Platform::Windows;
    init->main_window = M64RRSpec::WindowHandle(g_main_ctx.hwnd);
    init->rom = g_main_ctx.core_ctx->rom;
    init->rdram = (uint8_t *)g_main_ctx.core_ctx->rdram;
    init->dmem = (uint8_t *)g_main_ctx.core_ctx->sp_dmem;
    init->imem = (uint8_t *)g_main_ctx.core_ctx->sp_imem;

    init->rdram_register = g_main_ctx.core_ctx->rdram_register;
    init->mi_register = g_main_ctx.core_ctx->mi_register;
    init->pi_register = g_main_ctx.core_ctx->pi_register;
    init->sp_register = g_main_ctx.core_ctx->sp_register;
    init->rsp_register = g_main_ctx.core_ctx->rsp_register;
    init->si_register = g_main_ctx.core_ctx->si_register;
    init->vi_register = g_main_ctx.core_ctx->vi_register;
    init->ri_register = g_main_ctx.core_ctx->ri_register;
    init->ai_register = g_main_ctx.core_ctx->ai_register;
    init->dpc_register = g_main_ctx.core_ctx->dpc_register;
    init->dps_register = g_main_ctx.core_ctx->dps_register;

    init->get_effective_speed_mode = [](void) { return g_main_ctx.core_ctx->vr_get_effective_speed_mode(); };
    init->config_path = get_config_path;
    init->rcp_counter = g_main_ctx.core_ctx->rcp_counter;
    init->request_size = Main::request_size;
    init->apply_input = [](uint8_t controller_index, Core::CoreButtons buttons) {
        Messenger::broadcast<Messenger::Message::InputApplied>({controller_index, buttons});
    };

    switch (m_type)
    {
    case Plugin::Type::Video:
        init->log_trace = [](const char *str) { g_video_logger->trace(str); };
        init->log_info = [](const char *str) { g_video_logger->info(str); };
        init->log_warn = [](const char *str) { g_video_logger->warn(str); };
        init->log_error = [](const char *str) { g_video_logger->error(str); };
        break;
    case Plugin::Type::Audio:
        init->log_trace = [](const char *str) { g_audio_logger->trace(str); };
        init->log_info = [](const char *str) { g_audio_logger->info(str); };
        init->log_warn = [](const char *str) { g_audio_logger->warn(str); };
        init->log_error = [](const char *str) { g_audio_logger->error(str); };
        break;
    case Plugin::Type::Input:
        init->log_trace = [](const char *str) { g_input_logger->trace(str); };
        init->log_info = [](const char *str) { g_input_logger->info(str); };
        init->log_warn = [](const char *str) { g_input_logger->warn(str); };
        init->log_error = [](const char *str) { g_input_logger->error(str); };
        break;
    case Plugin::Type::RSP:
        init->log_trace = [](const char *str) { g_rsp_logger->trace(str); };
        init->log_info = [](const char *str) { g_rsp_logger->info(str); };
        init->log_warn = [](const char *str) { g_rsp_logger->warn(str); };
        init->log_error = [](const char *str) { g_rsp_logger->error(str); };
        break;
    }

    // The plugin stays initiated until shutdown(). It keeps the init pointer, so the changes to it above reach it.
    if (!m_initialized)
    {
        process_event_on_gui_thread(event_fn, M64RRSpec::Event{.initiate = {
                                                                   .type = M64RRSpec::Event::Type::Initiate,
                                                                   .init = init,
                                                               }});
    }

    switch (m_type)
    {
    case Plugin::Type::Video: {
        g_view_logger->trace("Initiating video plugin (MupenRR)...");

        process_event_on_gui_thread(event_fn, M64RRSpec::Event{.initialize_display = {
                                                                   .type = M64RRSpec::Event::Type::InitializeDisplay,
                                                                   .wsi = &SDLWindowAPI::functions(),
                                                               }});

        LOOKUP_MUPENRR_FN(g_mupenrr_video_event_fn, M64RRSpec::PtrProcessEvent, "M64RRProcessEvent");
        LOOKUP_MUPENRR_FN(g_mupenrr_video_get_windows_fn, M64RRSpec::PtrGetWindows, "M64RRGetWindows");
        LOOKUP_MUPENRR_FN(g_mupenrr_read_video_fn, M64RRSpec::PtrReadVideo, "M64RRReadVideo");
        LOOKUP_MUPENRR_FN(g_mupenrr_get_video_sequence_fn, M64RRSpec::PtrGetVideoSequence, "M64RRGetVideoSequence");
        LOOKUP_MUPENRR_FN(g_mupenrr_vertical_interrupt_fn, M64RRSpec::PtrVerticalInterrupt, "M64RRVerticalInterrupt");

        funcs.video_rom_open = []() {
            process_event_on_gui_thread(
                g_mupenrr_video_event_fn, M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomOpened});
        };
        funcs.video_rom_closed = []() {
            process_event_on_gui_thread(
                g_mupenrr_video_event_fn, M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomClosed});
        };
        funcs.video_close_dll = []() {};     // Shutdown is only sent before unloading, in shutdown().
        funcs.video_process_dlist = []() {}; // Zilmar RSP plugins require a callable ProcessDlistList.
        funcs.video_process_rdp_list = []() {
            if (g_mupenrr_process_rdplist_fn) g_mupenrr_process_rdplist_fn();
        };
        funcs.video_show_cfb = [](const auto &...) {};
        funcs.video_vi_status_changed = [](const auto &...) {};
        funcs.video_vi_width_changed = [](const auto &...) {};
        if (g_mupenrr_read_video_fn)
        {
            funcs.video_get_video_size = [](int32_t *width, int32_t *height) {
                g_mupenrr_read_video_fn(nullptr, width, height);
            };
            funcs.video_read_video = [](void **buffer) { g_mupenrr_read_video_fn(*buffer, nullptr, nullptr); };
        }
        else
        {
            // Left over from the previous plugin otherwise.
            funcs.video_get_video_size = nullptr;
            funcs.video_read_video = nullptr;
        }
        funcs.video_get_video_sequence = g_mupenrr_get_video_sequence_fn;
        funcs.video_vertical_interrupt = g_mupenrr_vertical_interrupt_fn;
        funcs.video_reads_on_demand = true;
        funcs.video_change_window = [](const auto &...) {};
        funcs.video_update_screen = [](const auto &...) {};
        funcs.video_move_screen = [](int32_t, int32_t) {};
        funcs.video_capture_screen = [](char *) {};
        funcs.video_read_screen = nullptr;
        const auto fb_read = reinterpret_cast<M64RRSpec::PtrFBRead>(get_proc("M64RRFBRead"));
        const auto fb_write = reinterpret_cast<M64RRSpec::PtrFBWrite>(get_proc("M64RRFBWrite"));
        LOOKUP_MUPENRR_FN(g_mupenrr_fb_info_fn, M64RRSpec::PtrFBGetFrameBufferInfo, "M64RRFBGetFrameBufferInfo");
        funcs.video_fb_read = fb_read ? fb_read : +[](uint32_t) {};
        funcs.video_fb_write = fb_write ? fb_write : +[](uint32_t, uint32_t) {};
        funcs.video_fb_get_frame_buffer_info = [](ZESpec::FBInfo *info) {
            if (!g_mupenrr_fb_info_fn) return;

            Core::CoreFBInfo buffers[6]{};
            g_mupenrr_fb_info_fn(buffers);
            for (size_t i = 0; i < 6; ++i)
                info[i] = {buffers[i].addr, buffers[i].size, buffers[i].width, buffers[i].height};
        };
        if (!fb_read || !fb_write) g_mupenrr_fb_info_fn = nullptr;
        funcs.video_dll_crt_free = PluginUtil::get_free_function_in_module(m_module);

        break;
    }
    case Plugin::Type::Audio: {
        g_view_logger->trace("Initiating audio plugin (MupenRR)...");

        LOOKUP_MUPENRR_FN(g_mupenrr_audio_event_fn, M64RRSpec::PtrProcessEvent, "M64RRProcessEvent");
        LOOKUP_MUPENRR_FN(g_mupenrr_audio_get_windows_fn, M64RRSpec::PtrGetWindows, "M64RRGetWindows");
        LOOKUP_MUPENRR_FN(g_mupenrr_ai_dacrate_changed_fn, M64RRSpec::PtrAIDacrateChanged, "M64RRAIDacrateChanged");
        LOOKUP_MUPENRR_FN(g_mupenrr_ai_len_changed_fn, M64RRSpec::PtrAILenChanged, "M64RRAILenChanged");

        funcs.audio_rom_open = []() {
            process_event_on_gui_thread(
                g_mupenrr_audio_event_fn, M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomOpened});
        };
        funcs.audio_rom_closed = []() {
            process_event_on_gui_thread(
                g_mupenrr_audio_event_fn, M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomClosed});
        };
        funcs.audio_close_dll_audio = []() {}; // Shutdown is only sent before unloading, in shutdown().
        funcs.audio_ai_dacrate_changed = [](Core::CoreSystemType system_type) {
            if (g_mupenrr_ai_dacrate_changed_fn) g_mupenrr_ai_dacrate_changed_fn(system_type);
        };
        funcs.audio_ai_len_changed = []() {
            if (g_mupenrr_ai_len_changed_fn) g_mupenrr_ai_len_changed_fn();
        };
        funcs.audio_ai_read_length = []() { return 0u; };
        funcs.audio_process_alist = [](const auto &...) {};
        funcs.audio_ai_update = nullptr;

        break;
    }
    case Plugin::Type::Input: {
        g_view_logger->trace("Initiating input plugin (MupenRR)...");

        process_event_on_gui_thread(
            event_fn, M64RRSpec::Event{.initialize_controllers = {
                                           .type = M64RRSpec::Event::Type::InitializeControllers,
                                           .controllers = g_main_ctx.core.controls,
                                       }});

        LOOKUP_MUPENRR_FN(g_mupenrr_input_event_fn, M64RRSpec::PtrProcessEvent, "M64RRProcessEvent");
        LOOKUP_MUPENRR_FN(g_mupenrr_input_get_windows_fn, M64RRSpec::PtrGetWindows, "M64RRGetWindows");
        LOOKUP_MUPENRR_FN(g_mupenrr_get_keys_fn, M64RRSpec::PtrGetKeys, "M64RRGetKeys");
        LOOKUP_MUPENRR_FN(g_mupenrr_set_keys_fn, M64RRSpec::PtrSetKeys, "M64RRSetKeys");
        LOOKUP_MUPENRR_FN(g_mupenrr_read_controller_fn, M64RRSpec::PtrReadController, "M64RRReadController");

        funcs.input_rom_open = []() {
            process_event_on_gui_thread(
                g_mupenrr_input_event_fn, M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomOpened});
        };
        funcs.input_rom_closed = []() {
            process_event_on_gui_thread(
                g_mupenrr_input_event_fn, M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomClosed});
        };
        funcs.input_close_dll = []() {}; // Shutdown is only sent before unloading, in shutdown().
        funcs.input_controller_command = [](int32_t, uint8_t *) {};
        funcs.input_get_keys = [](int32_t controller, ZESpec::Buttons *keys) {
            Core::CoreButtons buttons{keys->value};
            if (g_mupenrr_get_keys_fn) g_mupenrr_get_keys_fn(controller, &buttons);
            keys->value = buttons.value;
        };
        funcs.input_set_keys = [](int32_t controller, ZESpec::Buttons keys) {
            Core::CoreButtons buttons{keys.value};
            if (g_mupenrr_set_keys_fn) g_mupenrr_set_keys_fn(controller, buttons);
        };
        funcs.input_read_controller = [](int32_t controller, unsigned char *command) {
            if (g_mupenrr_read_controller_fn) g_mupenrr_read_controller_fn(controller, command);
        };
        funcs.input_key_down = [](uint32_t, int32_t) {};
        funcs.input_key_up = [](uint32_t, int32_t) {};

        break;
    }
    case Plugin::Type::RSP: {
        g_view_logger->trace("Initiating RSP plugin (MupenRR)...");

        LOOKUP_MUPENRR_FN(g_mupenrr_rsp_event_fn, M64RRSpec::PtrProcessEvent, "M64RRProcessEvent");
        LOOKUP_MUPENRR_FN(g_mupenrr_rsp_get_windows_fn, M64RRSpec::PtrGetWindows, "M64RRGetWindows");
        LOOKUP_MUPENRR_FN(g_mupenrr_do_rsp_cycles_fn, M64RRSpec::PtrDoRSPCycles, "M64RRDoRSPCycles");

        // FIXME: add rsp_rom_opened
        funcs.rsp_rom_closed = []() {
            process_event_on_gui_thread(
                g_mupenrr_rsp_event_fn, M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomClosed});
        };
        funcs.rsp_close_dll = []() {}; // Shutdown is only sent before unloading, in shutdown().
        funcs.rsp_do_rsp_cycles = [](uint32_t cycles) {
            if (g_mupenrr_do_rsp_cycles_fn)
            {
                return g_mupenrr_do_rsp_cycles_fn(cycles);
            }
            return cycles;
        };

        break;
    }
    default:
        need(false, "Unsupported plugin type");
        break;
    }

    m_initialized = true;
}

std::vector<HWND> PluginUtil::get_all_plugin_windows()
{
    std::vector<HWND> windows;

    const std::array<M64RRSpec::PtrGetWindows, 4> get_windows_functions = {
        g_mupenrr_video_get_windows_fn,
        g_mupenrr_audio_get_windows_fn,
        g_mupenrr_input_get_windows_fn,
        g_mupenrr_rsp_get_windows_fn,
    };

    for (const auto get_windows : get_windows_functions)
    {
        if (!get_windows) continue;

        size_t count = 0;
        get_windows(nullptr, &count);
        if (count == 0) continue;

        std::vector<M64RRSpec::WindowHandle> plugin_windows(count);
        get_windows(plugin_windows.data(), &count);

        windows.reserve(windows.size() + count);
        for (const auto &window : plugin_windows)
        {
            if (const auto hwnd = window.hwnd()) windows.push_back(hwnd);
        }
    }

    return windows;
}

#undef LOOKUP_MUPENRR_FN
