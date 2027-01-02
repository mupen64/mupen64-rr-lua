/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// ReSharper disable CppCStyleCast

#include "Common.Views/App.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common/Assert.hpp"
#include "Core/Types.hpp"
#include "Loggers.hpp"
#include "Main.hpp"
#include "Views.Win32/ZESpec.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <memory>
#include <plugin/Plugin.hpp>

#include <atomic>

#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>

#include <plugin/M64RRPlugin.hpp>
#include <plugin/ZEPlugin.hpp>

#include <components/MGECompositor.hpp>

#include <BS_thread_pool.hpp>
#include <Common.Views/Messages.hpp>
#include <ranges>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

ZESpec::VideoPluginInfo gfx_info{};
ZESpec::AudioPluginInfo audio_info{};
ZESpec::InputPluginInfo control_info{};
ZESpec::RSPPluginInfo rsp_info{};

ZESpec::DLLABOUT dll_about{};
ZESpec::DLLCONFIG dll_config{};
ZESpec::DLLTEST dll_test{};

static std::shared_ptr<Plugin> video_plugin;
static std::shared_ptr<Plugin> audio_plugin;
static std::shared_ptr<Plugin> input_plugin;
static std::shared_ptr<Plugin> rsp_plugin;

static std::jthread g_audio_thread;

// These are embedded now, old ones are probably just stale and we want to ignore them.
static const std::vector<std::string> excluded_plugin_names = {
    "no-video",
    "no-audio",
    "no-input",
    "no-rsp",
    "novideo",
    "noaudio",
    "noinput",
    "norsp",
    "tasvideo",
    "tasaudio",
    "tasinput",
    "tasrsp",
};

static bool is_excluded_plugin(const std::filesystem::path &path)
{
    std::string stem = path.stem().string();
    std::transform(
        stem.begin(), stem.end(), stem.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return std::ranges::find(excluded_plugin_names, stem) != excluded_plugin_names.end();
}

ZESpecFuncs g_plugin_funcs{};

static void audio_thread_proc(std::stop_token st)
{
    while (!st.stop_requested())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        g_plugin_funcs.audio_ai_update(0);
    }
}

static void stop_audio_thread()
{
    if (!g_audio_thread.joinable()) return;
    g_audio_thread.request_stop();
    g_audio_thread = {};
}

static void start_audio_thread()
{
    // We can forego thread creation for plugins with no AiUpdate implementation because they do audio heartbeat
    // themselves
    if (!g_plugin_funcs.audio_ai_update)
    {
        g_view_logger->info("Skipping audio thread creation");
        return;
    }

    g_view_logger->info("Starting audio thread...");
    if (g_audio_thread.joinable()) stop_audio_thread();
    g_audio_thread = std::jthread(audio_thread_proc);
}

ZESpec::DLLCRTFREE PluginUtil::get_free_function_in_module(HMODULE module)
{
    auto dll_crt_free = (ZESpec::DLLCRTFREE)GetProcAddress(module, "DllCrtFree");
    if (dll_crt_free) return dll_crt_free;

    ULONG size;
    auto import_descriptor = (PIMAGE_IMPORT_DESCRIPTOR)ImageDirectoryEntryToDataEx(
        module, true, IMAGE_DIRECTORY_ENTRY_IMPORT, &size, nullptr);
    if (import_descriptor != nullptr)
    {
        while (import_descriptor->Characteristics && import_descriptor->Name)
        {
            auto importDllName = (LPCSTR)((PBYTE)module + import_descriptor->Name);
            auto importDllHandle = GetModuleHandle(importDllName);
            if (importDllHandle != nullptr)
            {
                dll_crt_free = (ZESpec::DLLCRTFREE)GetProcAddress(importDllHandle, "free");
                if (dll_crt_free != nullptr) return dll_crt_free;
            }

            import_descriptor++;
        }
    }

    return free;
}

void PluginUtil::get_video_size(int32_t *width, int32_t *height)
{
    g_plugin_funcs.video_get_video_size(width, height);
}

void PluginUtil::read_video(void *buffer)
{
    g_plugin_funcs.video_read_video(&buffer);
}

std::optional<uint64_t> PluginUtil::get_video_sequence()
{
    if (!g_plugin_funcs.video_get_video_sequence) return std::nullopt;
    return g_plugin_funcs.video_get_video_sequence();
}

// Whether the video is read on demand from the render thread rather than on VI. Only false for ZE video plugins.
static std::atomic<bool> g_video_on_demand{false};
// Held while reading the video on demand, so that the video plugin isn't stopped mid-read.
static std::mutex g_refresh_mutex;

bool PluginUtil::video_reads_on_demand()
{
    return g_video_on_demand;
}

void PluginUtil::refresh_screen()
{
    std::lock_guard lock(g_refresh_mutex);
    if (g_video_on_demand) MGECompositor::update_screen();
}

void PluginUtil::update_screen()
{
    if (g_plugin_funcs.video_vertical_interrupt) g_plugin_funcs.video_vertical_interrupt();

    if (g_video_on_demand) return;

    if (PluginUtil::mge_available())
        MGECompositor::update_screen();
    else
        g_plugin_funcs.video_update_screen();
}

void PluginUtil::key_down(uint32_t wParam, int32_t lParam)
{
    if (g_plugin_funcs.input_key_down && g_main_ctx.core_ctx->vr_get_launched())
        g_plugin_funcs.input_key_down(wParam, lParam);
}

void PluginUtil::key_up(uint32_t wParam, int32_t lParam)
{
    if (g_plugin_funcs.input_key_up && g_main_ctx.core_ctx->vr_get_launched())
        g_plugin_funcs.input_key_up(wParam, lParam);
}

void PluginUtil::move_screen(uint32_t wParam, int32_t lParam)
{
    if (g_main_ctx.core_ctx->vr_get_launched()) g_plugin_funcs.video_move_screen((int)wParam, lParam);
}

std::pair<std::string, std::unique_ptr<Plugin>> Plugin::create(std::filesystem::path path, Type type)
{
    if (path.empty()) return M64RRPlugin::create_builtin(type);

    if (path == "<builtin>/NoVideo") return M64RRPlugin::create_builtin(Type::Video, true);
    if (path == "<builtin>/NoAudio") return M64RRPlugin::create_builtin(Type::Audio, true);
    if (path == "<builtin>/NoInput") return M64RRPlugin::create_builtin(Type::Input, true);

    return create(std::move(path));
}

std::pair<std::string, std::unique_ptr<Plugin>> Plugin::create(std::filesystem::path path)
{
    if (is_excluded_plugin(path))
    {
        return std::make_pair(std::format("Outdated first-party plugin", path.string()), nullptr);
    }

    Main::init_sdl();

    const auto module = LoadLibrary(path.string().c_str());
    uint64_t last_error = GetLastError();

    if (module == nullptr)
    {
        return std::make_pair(std::format("LoadLibrary (code {})", last_error), nullptr);
    }

    auto result1 = ZEPlugin::create(module, path);
    auto result2 = M64RRPlugin::create(module, path);

    if (result1.first.empty()) return result1;
    if (result2.first.empty()) return result2;

    FreeLibrary(module);
    return std::make_pair("Incompatible with this version of Mupen64", nullptr);
}

Plugin::~Plugin()
{
    if (m_module && !FreeLibrary(m_module))
    {
        DialogService::show_dialog(
            std::format("Failed to free library {}.", (void *)m_module), "Core", Core::CoreMessageTone::Error);
    }
}

void Plugin::config(HWND hwnd)
{
}

void Plugin::test(HWND hwnd)
{
}

void Plugin::about(HWND hwnd)
{
}

void Plugin::initiate(ZESpecFuncs &funcs)
{
}

void Plugin::initiate_dummy()
{
}

void Plugin::deinitiate_dummy()
{
}

void PluginUtil::init()
{
    Messenger::subscribe<Messenger::Message::EmuStopping>([] { stop_audio_thread(); });
}

PluginDiscoveryResult PluginUtil::discover_plugins(const std::filesystem::path &directory)
{
    std::vector<std::unique_ptr<Plugin>> plugins;
    std::vector<std::pair<std::filesystem::path, std::string>> results;

    // this will fail to match files with the extension not lowercased, but I don't think this is a big deal.
    auto dll_files = std::filesystem::directory_iterator(directory) |
                     std::views::filter([](const std::filesystem::directory_entry &entry) {
                         return entry.is_regular_file() && entry.path().extension().compare(".dll") == 0;
                     }) |
                     std::views::transform([](const std::filesystem::directory_entry &entry) { return entry.path(); });

    for (const auto &file : dll_files)
    {
        g_view_logger->info("{}", file.stem().string());
        if (is_excluded_plugin(file)) continue;

        auto [result, plugin] = Plugin::create(file);

        results.emplace_back(file, result);
        if (!result.empty()) continue;

        plugins.emplace_back(std::move(plugin));
    }

    for (const auto type : {Plugin::Type::Video, Plugin::Type::Audio, Plugin::Type::Input})
    {
        auto [result, plugin] = M64RRPlugin::create_builtin(type, true);
        if (!result.empty())
        {
            results.emplace_back(std::filesystem::path{}, result);
            continue;
        }
        plugins.emplace_back(std::move(plugin));
    }

    for (const auto type : {Plugin::Type::Video, Plugin::Type::Audio, Plugin::Type::Input, Plugin::Type::RSP})
    {
        auto [result, plugin] = M64RRPlugin::create_builtin(type);
        if (!result.empty())
        {
            results.emplace_back(std::filesystem::path{}, result);
            continue;
        }
        plugins.emplace_back(std::move(plugin));
    }

    // Special case: plugins are present but not in the plugin directory
    for (const auto &file : {g_config.selected_video_plugin, g_config.selected_audio_plugin,
             g_config.selected_input_plugin, g_config.selected_rsp_plugin})
    {
        if (file.empty() || file.begin()->native() == L"<builtin>") continue;

        auto it = std::find_if(results.begin(), results.end(), [&](const auto &pair) {
            std::error_code ec;
            return std::filesystem::equivalent(pair.first, file, ec);
        });
        if (it != results.end()) continue;

        auto [result, plugin] = Plugin::create(file);

        results.emplace_back(file, result);
        if (!result.empty()) continue;

        plugins.emplace_back(std::move(plugin));
    }

    // Prioritize first-party plugins in the list
    const auto plugin_priority = [](const auto &plugin) {
        if (plugin->path().empty() && plugin->name().starts_with("TAS ")) return 0;
        if (plugin->path().string().starts_with("<builtin>/No")) return 1;
        return 2;
    };
    std::stable_sort(plugins.begin(), plugins.end(),
        [&](const auto &lhs, const auto &rhs) { return plugin_priority(lhs) < plugin_priority(rhs); });

    return PluginDiscoveryResult{
        .plugins = std::move(plugins),
        .results = results,
    };
}

bool PluginUtil::mge_available()
{
    return g_plugin_funcs.video_read_video && g_plugin_funcs.video_get_video_size;
}

void PluginUtil::start_plugins()
{
    g_main_ctx.core.video_process_rdp_list = g_plugin_funcs.video_process_rdp_list;
    g_main_ctx.core.video_show_cfb = g_plugin_funcs.video_show_cfb;
    g_main_ctx.core.video_vi_status_changed = g_plugin_funcs.video_vi_status_changed;
    g_main_ctx.core.video_vi_width_changed = g_plugin_funcs.video_vi_width_changed;
    g_main_ctx.core.video_get_video_size = g_plugin_funcs.video_get_video_size;
    g_main_ctx.core.video_fb_read = g_plugin_funcs.video_fb_read;
    g_main_ctx.core.video_fb_write = g_plugin_funcs.video_fb_write;
    g_main_ctx.core.video_fb_get_frame_buffer_info = [](Core::CoreFBInfo info[6]) {
        ZESpec::FBInfo z_fb[6]{};
        g_plugin_funcs.video_fb_get_frame_buffer_info(z_fb);

        for (size_t i = 0; i < 6; i++)
        {
            info[i].addr = z_fb[i].addr;
            info[i].size = z_fb[i].size;
            info[i].width = z_fb[i].width;
            info[i].height = z_fb[i].height;
        }
    };

    g_main_ctx.core.audio_ai_dacrate_changed = g_plugin_funcs.audio_ai_dacrate_changed;
    g_main_ctx.core.audio_ai_len_changed = g_plugin_funcs.audio_ai_len_changed;
    g_main_ctx.core.audio_ai_read_length = g_plugin_funcs.audio_ai_read_length;
    g_main_ctx.core.audio_process_alist = g_plugin_funcs.audio_process_alist;

    g_main_ctx.core.input_controller_command = g_plugin_funcs.input_controller_command;
    g_main_ctx.core.input_get_keys = [](int32_t controller, Core::CoreButtons *keys) {
        ZESpec::Buttons z_keys{};
        g_plugin_funcs.input_get_keys(controller, &z_keys);
        keys->value = z_keys.value;
    };
    g_main_ctx.core.input_set_keys = [](int32_t controller, Core::CoreButtons keys) {
        ZESpec::Buttons z_keys{keys.value};
        g_plugin_funcs.input_set_keys(controller, z_keys);
    };
    g_main_ctx.core.input_read_controller = g_plugin_funcs.input_read_controller;

    g_main_ctx.core.rsp_do_rsp_cycles = g_plugin_funcs.rsp_do_rsp_cycles;

    g_plugin_funcs.video_rom_open();
    g_plugin_funcs.input_rom_open();
    g_plugin_funcs.audio_rom_open();

    g_video_on_demand = mge_available() && g_plugin_funcs.video_reads_on_demand;

    start_audio_thread();
}

void PluginUtil::stop_plugins()
{
    {
        std::lock_guard lock(g_refresh_mutex);
        g_video_on_demand = false;
    }
    g_plugin_funcs.video_rom_closed();
    g_plugin_funcs.audio_rom_closed();
    g_plugin_funcs.input_rom_closed();
    g_plugin_funcs.rsp_rom_closed();
    g_plugin_funcs.video_close_dll();
    g_plugin_funcs.audio_close_dll_audio();
    g_plugin_funcs.input_close_dll();
    g_plugin_funcs.rsp_close_dll();
}

bool PluginUtil::is_loaded(const std::filesystem::path &path)
{
    for (const auto &plugin : {video_plugin.get(), audio_plugin.get(), input_plugin.get(), rsp_plugin.get()})
    {
        if (plugin && plugin->path() == path) return true;
    }
    return false;
}

void PluginUtil::shutdown_plugins()
{
    for (const auto &plugin : {video_plugin.get(), audio_plugin.get(), input_plugin.get(), rsp_plugin.get()})
    {
        if (plugin) plugin->shutdown();
    }
}

bool PluginUtil::load_plugins()
{
    if (video_plugin.get() && audio_plugin.get() && input_plugin.get() && rsp_plugin.get() &&
        video_plugin->path() == g_config.selected_video_plugin &&
        audio_plugin->path() == g_config.selected_audio_plugin &&
        input_plugin->path() == g_config.selected_input_plugin && rsp_plugin->path() == g_config.selected_rsp_plugin)
    {
        g_core_logger->info("[Core] Plugins unchanged, reusing...");
    }
    else
    {
        PluginUtil::shutdown_plugins();
        video_plugin.reset();
        audio_plugin.reset();
        input_plugin.reset();
        rsp_plugin.reset();

        g_view_logger->trace("Loading video plugin: {}", g_config.selected_video_plugin.string());
        g_view_logger->trace("Loading audio plugin: {}", g_config.selected_audio_plugin.string());
        g_view_logger->trace("Loading input plugin: {}", g_config.selected_input_plugin.string());
        g_view_logger->trace("Loading RSP plugin: {}", g_config.selected_rsp_plugin.string());

        Main::init_sdl();

        auto video_pl = Plugin::create(g_config.selected_video_plugin, Plugin::Type::Video);
        auto audio_pl = Plugin::create(g_config.selected_audio_plugin, Plugin::Type::Audio);
        auto input_pl = Plugin::create(g_config.selected_input_plugin, Plugin::Type::Input);
        auto rsp_pl = Plugin::create(g_config.selected_rsp_plugin, Plugin::Type::RSP);

        if (!video_pl.first.empty())
        {
            g_view_logger->error("Failed to load video plugin: {}", video_pl.first);
        }
        if (!audio_pl.first.empty())
        {
            g_view_logger->error("Failed to load audio plugin: {}", audio_pl.first);
        }
        if (!input_pl.first.empty())
        {
            g_view_logger->error("Failed to load input plugin: {}", input_pl.first);
        }
        if (!rsp_pl.first.empty())
        {
            g_view_logger->error("Failed to load rsp plugin: {}", rsp_pl.first);
        }

        if (video_pl.second == nullptr || audio_pl.second == nullptr || input_pl.second == nullptr ||
            rsp_pl.second == nullptr)
        {
            video_pl.second.reset();
            audio_pl.second.reset();
            input_pl.second.reset();
            rsp_pl.second.reset();
            return false;
        }

        video_plugin = std::move(video_pl.second);
        audio_plugin = std::move(audio_pl.second);
        input_plugin = std::move(input_pl.second);
        rsp_plugin = std::move(rsp_pl.second);
    }
    return true;
}

void PluginUtil::initiate_plugins()
{
    ScopeTimer timer("PluginUtil::initiate_plugins", g_view_logger.get());

    // Not ThreadPool: all of its threads can be busy waiting for the ROM to start, e.g. after repeated ROM loads, while
    // the start waits for this function.
    static BS::thread_pool pool(3);

    // RSP plugin depends on some exported functions :P
    auto video = pool.submit_task([] { video_plugin->initiate(g_plugin_funcs); });
    auto audio = pool.submit_task([] { audio_plugin->initiate(g_plugin_funcs); });
    auto input = pool.submit_task([] { input_plugin->initiate(g_plugin_funcs); });
    video.get();
    audio.get();
    input.get();

    rsp_plugin->initiate(g_plugin_funcs);
}

void PluginUtil::get_plugin_names(char *video, char *audio, char *input, char *rsp)
{
    const auto copy = [&](const std::shared_ptr<Plugin> &plugin, char *type) {
        need(plugin.get(), "Plugin not loaded");
        const auto result = strncpy_s(type, 64 - 1, plugin->name().c_str(), plugin->name().size());
        need(!result, "Plugin name copy failed");
    };

    copy(video_plugin, video);
    copy(audio_plugin, audio);
    copy(input_plugin, input);
    copy(rsp_plugin, rsp);
}

void PluginUtil::screenshot(const std::filesystem::path &path)
{
    const auto dir = std::filesystem::is_directory(path) ? path : path.parent_path();
    if (!std::filesystem::exists(dir)) std::filesystem::create_directories(dir);

    if (mge_available())
    {
        int32_t width{};
        int32_t height{};
        MGECompositor::get_video_size(&width, &height);

        std::vector<std::uint8_t> video(width * height * 4);
        MGECompositor::copy_video(video.data());

        BITMAPINFOHEADER ihdr;
        ihdr.biSize = sizeof(BITMAPINFOHEADER);
        ihdr.biWidth = width;
        ihdr.biHeight = height;
        ihdr.biPlanes = 1;
        ihdr.biBitCount = 32;
        ihdr.biCompression = BI_RGB;
        ihdr.biSizeImage = width * height * 4;
        ihdr.biXPelsPerMeter = 0;
        ihdr.biYPelsPerMeter = 0;
        ihdr.biClrUsed = 0;
        ihdr.biClrImportant = 0;

        BITMAPFILEHEADER bhdr;
        bhdr.bfType = 19778;
        bhdr.bfSize = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + ihdr.biSizeImage;
        bhdr.bfReserved1 = bhdr.bfReserved2 = 0;
        bhdr.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);

        const auto timestamp = time(nullptr);

        HANDLE hfile = INVALID_HANDLE_VALUE;
        for (size_t n = 1;; ++n)
        {
            const auto file_name =
                n == 1 ? std::format("screen{}.bmp", timestamp) : std::format("screen{}-{}.bmp", timestamp, n);
            const auto file_path = dir / file_name;

            hfile =
                CreateFile(file_path.string().c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hfile != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) break;
        }

        if (hfile == INVALID_HANDLE_VALUE)
        {
            g_view_logger->error("Failed to create screenshot file (code {})", GetLastError());
            return;
        }

        DWORD written;

        WriteFile(hfile, &bhdr, sizeof(BITMAPFILEHEADER), &written, NULL);
        WriteFile(hfile, &ihdr, sizeof(BITMAPINFOHEADER), &written, NULL);
        WriteFile(hfile, video.data(), ihdr.biSizeImage, &written, NULL);

        CloseHandle(hfile);
        return;
    }

    // Ensure trailing separator because some plugins are crap
    std::string dir_str = dir.string();
    if (!dir_str.empty() && dir_str.back() != std::filesystem::path::preferred_separator)
        dir_str += std::filesystem::path::preferred_separator;

    g_plugin_funcs.video_capture_screen(dir_str.data());
}
