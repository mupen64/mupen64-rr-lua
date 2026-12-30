/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>
#include <plugin/Plugin.hpp>
#include <ThreadPool.hpp>
#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>
#include <Common.Views/Messages.hpp>
#include <CaptureManager.hpp>
#include <Common.Views/WinVFWEncoder.hpp>
#include <Common.Views/Encoder.hpp>
#include <Common.Views/WinFFmpegEncoder.hpp>
#include <components/Dispatcher.hpp>
#include <components/MGECompositor.hpp>
#include <lua/LuaRendererManager.hpp>
#include <lua/LuaThread.hpp>
#include <queue>

namespace CaptureManager
{
constexpr auto readscreen_missing_msg = "The current video plugin doesn't support the current capture method.\nTry "
                                        "using another video plugin or switching the capture mode.";

std::filesystem::path m_current_path;

std::atomic_size_t m_total_frames = 0;

// Video buffer, allocated once when recording starts and freed when it ends.
uint8_t *m_video_buf = nullptr;
int32_t m_video_width;
int32_t m_video_height;
static Encoder::Params m_encoder_params;

std::atomic m_capturing = false;
std::unique_ptr<Encoder> m_encoder;
std::recursive_mutex m_mutex;

HDC hy_dc = nullptr;
HBITMAP hy_bmp = nullptr;
void *hy_pixels = nullptr;

struct CaptureContext
{
    struct AudioBlock
    {
        size_t sample_count;
        uint32_t sample_rate;
    };

    size_t vis_since_last_input_poll{};
    bool started_at_vi{};
    bool write_failed{};
    std::vector<AudioBlock> audio_blocks;
    std::vector<int16_t> pcm;

    void clear_audio()
    {
        audio_blocks.clear();
        pcm.clear();
    }
};

static CaptureContext g_ctx{};

void readscreen_plugin(int32_t *width = nullptr, int32_t *height = nullptr)
{
    MGECompositor::update_screen();
    MGECompositor::copy_video(m_video_buf);
    MGECompositor::get_video_size(width, height);
}

void readscreen_window()
{
    g_main_ctx.dispatcher->invoke([] {
        HDC dc = GetDC(g_main_ctx.hwnd);
        HDC compat_dc = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, m_video_width, m_video_height);

        SelectObject(compat_dc, bitmap);

        BitBlt(compat_dc, 0, 0, m_video_width, m_video_height, dc, 0, 0, SRCCOPY);

        BITMAPINFO bmp_info{};
        bmp_info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmp_info.bmiHeader.biWidth = m_video_width;
        bmp_info.bmiHeader.biHeight = m_video_height;
        bmp_info.bmiHeader.biPlanes = 1;
        bmp_info.bmiHeader.biBitCount = 32;
        bmp_info.bmiHeader.biCompression = BI_RGB;

        GetDIBits(compat_dc, bitmap, 0, m_video_height, m_video_buf, &bmp_info, DIB_RGB_COLORS);
        for (int i = 3; i < m_video_width * m_video_height * 4; i += 4) m_video_buf[i] = 0xFF;

        SelectObject(compat_dc, nullptr);
        DeleteObject(bitmap);
        DeleteDC(compat_dc);
        ReleaseDC(g_main_ctx.hwnd, dc);
    });
}

void readscreen_desktop()
{
    g_main_ctx.dispatcher->invoke([] {
        POINT pt{};
        ClientToScreen(g_main_ctx.hwnd, &pt);

        HDC dc = GetDC(nullptr);
        HDC compat_dc = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, m_video_width, m_video_height);

        SelectObject(compat_dc, bitmap);

        BitBlt(compat_dc, 0, 0, m_video_width, m_video_height, dc, pt.x, pt.y, SRCCOPY);

        BITMAPINFO bmp_info{};
        bmp_info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmp_info.bmiHeader.biWidth = m_video_width;
        bmp_info.bmiHeader.biHeight = m_video_height;
        bmp_info.bmiHeader.biPlanes = 1;
        bmp_info.bmiHeader.biBitCount = 32;
        bmp_info.bmiHeader.biCompression = BI_RGB;

        GetDIBits(compat_dc, bitmap, 0, m_video_height, m_video_buf, &bmp_info, DIB_RGB_COLORS);
        for (int i = 3; i < m_video_width * m_video_height * 4; i += 4) m_video_buf[i] = 0xFF;

        SelectObject(compat_dc, nullptr);
        DeleteObject(bitmap);
        DeleteDC(compat_dc);
        ReleaseDC(nullptr, dc);
    });
}

void readscreen_hybrid()
{
    int32_t raw_video_width, raw_video_height;
    readscreen_plugin(&raw_video_width, &raw_video_height);

    LuaThread::invoke([&] {
        // Since atupdatescreen might not have occured for a long time, we force it now.
        // This avoids "outdated" visuals, which are otherwise acceptable during normal gameplay, being blitted to the
        // video stream.
        LuaRendererManager::instance().draw(true);

        GdiFlush();

        if (!hy_dc)
        {
            g_view_logger->trace("Creating hybrid capture resources...");
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biWidth = m_video_width;
            info.bmiHeader.biHeight = m_video_height;
            info.bmiHeader.biCompression = BI_RGB;

            hy_dc = CreateCompatibleDC(nullptr);
            hy_bmp = CreateDIBSection(hy_dc, &info, DIB_RGB_COLORS, &hy_pixels, nullptr, 0);
            if (!hy_dc || !hy_bmp)
            {
                DeleteDC(hy_dc);
                DeleteObject(hy_bmp);
                hy_dc = nullptr;
                hy_bmp = nullptr;
                hy_pixels = nullptr;
                return;
            }
            SelectObject(hy_dc, hy_bmp);
        }

        {
            BITMAPINFO bmp_info{};
            bmp_info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmp_info.bmiHeader.biPlanes = 1;
            bmp_info.bmiHeader.biBitCount = 32;
            bmp_info.bmiHeader.biWidth = raw_video_width;
            bmp_info.bmiHeader.biHeight = raw_video_height;
            bmp_info.bmiHeader.biCompression = BI_RGB;

            // Copy the raw readscreen output
            StretchDIBits(hy_dc, 0, 0, raw_video_width, raw_video_height, 0, 0, raw_video_width, raw_video_height,
                m_video_buf, &bmp_info, DIB_RGB_COLORS, SRCCOPY);
        }

        LuaRendererManager::instance().blit_all(hy_dc);

        GdiFlush();
        if (hy_pixels) std::memcpy(m_video_buf, hy_pixels, static_cast<size_t>(m_video_width) * m_video_height * 4);
        for (int i = 3; i < m_video_width * m_video_height * 4; i += 4) m_video_buf[i] = 0xFF;
    });
}

void read_screen()
{
    if (g_config.capture_mode == Config::CaptureMode::Plugin)
    {
        readscreen_plugin();
    }
    else if (g_config.capture_mode == Config::CaptureMode::Window)
    {
        readscreen_window();
    }
    else if (g_config.capture_mode == Config::CaptureMode::Screen)
    {
        readscreen_desktop();
    }
    else if (g_config.capture_mode == Config::CaptureMode::Hybrid)
    {
        readscreen_hybrid();
    }
    else
    {
        assert(false);
    }
}

/**
 * \brief Returns true if the readscreen functionality is available in the current capture mode. Shows an error dialog
 * if it is not available.
 */
static bool check_readscreen_available()
{
    if ((g_config.capture_mode == Config::CaptureMode::Plugin ||
            g_config.capture_mode == Config::CaptureMode::Hybrid) &&
        !PluginUtil::mge_available())
    {
        DialogService::show_dialog(readscreen_missing_msg, "Capture", Core::CoreMessageTone::Error);
        return false;
    }

    return true;
}

void get_video_dimensions(int32_t *width, int32_t *height)
{
    if (g_config.capture_mode == Config::CaptureMode::Plugin)
    {
        MGECompositor::get_video_size(width, height);
    }
    else if (g_config.capture_mode == Config::CaptureMode::Window ||
             g_config.capture_mode == Config::CaptureMode::Screen ||
             g_config.capture_mode == Config::CaptureMode::Hybrid)
    {
        const auto info = get_window_info();
        *width = info.width & ~3;
        *height = info.height & ~3;
    }
    else
    {
        assert(false);
    }
}

static bool append_pending_video()
{
    if (g_ctx.vis_since_last_input_poll == 0) return true;

    read_screen();
    while (g_ctx.vis_since_last_input_poll != 0)
    {
        if (!m_encoder->append_video(m_video_buf))
        {
            g_ctx.vis_since_last_input_poll = 0;
            DialogService::show_dialog("Failed to append frame to video.\nPerhaps you ran out of memory?", "Capture",
                Core::CoreMessageTone::Error);
            return false;
        }
        --g_ctx.vis_since_last_input_poll;
        ++m_total_frames;
    }
    return true;
}

bool stop_capture_impl()
{
    std::lock_guard lock(m_mutex);

    if (!is_capturing())
    {
        return true;
    }

    const bool video_ok = append_pending_video();
    if (!m_encoder->stop())
    {
        DialogService::show_dialog("Failed to stop capturing.", "Capture", Core::CoreMessageTone::Error);
        return false;
    }

    m_encoder.reset();
    g_ctx = {};

    LuaThread::invoke([] {
        DeleteDC(hy_dc);
        DeleteObject(hy_bmp);
        hy_dc = nullptr;
        hy_bmp = nullptr;
        hy_pixels = nullptr;
    });

    m_capturing = false;
    g_config.core.allow_ultra_fast_forward = true;
    g_main_ctx.core_ctx->vr_on_allow_ultra_fast_forward_changed();

    Messenger::broadcast<Messenger::Message::CapturingChanged>(false);

    g_view_logger->info("[CaptureManager]: Capture finished.");
    return video_ok;
}

bool start_capture_sync(
    const std::filesystem::path &path, Config::EncoderType encoder_type, const bool ask_for_capture_settings)
{
    if (!check_readscreen_available())
    {
        return false;
    }

    std::lock_guard lock(m_mutex);

    if (is_capturing())
    {
        if (!stop_capture_impl())
        {
            g_view_logger->info(
                "[CaptureManager]: Couldn't start capture because the previous capture couldn't be stopped.");
            return false;
        }
    }

    switch (encoder_type)
    {
    case Config::EncoderType::VFW:
        m_encoder = std::make_unique<WinVFWEncoder>();
        break;
    case Config::EncoderType::FFmpeg:
        m_encoder = std::make_unique<WinFFmpegEncoder>();
        break;
    default:
        assert(false);
    }

    m_current_path = path;
    m_current_path.replace_extension(m_encoder->get_desired_extension());

    g_ctx = {};
    m_total_frames = 0;

    free(m_video_buf);
    get_video_dimensions(&m_video_width, &m_video_height);
    m_video_buf = (uint8_t *)malloc(m_video_width * m_video_height * 4);

    m_encoder_params = Encoder::Params{
        .path = m_current_path,
        .width = (uint32_t)m_video_width,
        .height = (uint32_t)m_video_height,
        .fps = g_main_ctx.core_ctx->vr_get_vis_per_second(g_main_ctx.core_ctx->vr_get_rom_header()->Country_code),
        .ask_for_capture_settings = ask_for_capture_settings,
    };

    g_view_logger->info("[CaptureManager]: Starting capture at {} x {}...", m_video_width, m_video_height);
    const auto result = m_encoder->start(m_encoder_params);

    if (result.has_value())
    {
        const auto &str = result.value();
        if (!str.empty())
        {
            DialogService::show_dialog(str, "Capture", Core::CoreMessageTone::Error);
        }
        return false;
    }

    m_capturing = true;
    g_config.core.allow_ultra_fast_forward = false;
    g_main_ctx.core_ctx->vr_on_allow_ultra_fast_forward_changed();

    Messenger::broadcast<Messenger::Message::CapturingChanged>(true);

    return true;
}

static void queue_capture_request(std::function<bool()> operation, const std::function<void(bool)> &callback)
{
    static std::mutex queue_mutex;
    static std::queue<std::function<void()>> requests;

    std::lock_guard lock(queue_mutex);
    g_main_ctx.core_ctx->vr_wait_increment();
    requests.emplace([operation = std::move(operation), callback] {
        const auto result = operation();
        if (callback)
        {
            callback(result);
        }
        g_main_ctx.core_ctx->vr_wait_decrement();
    });

    if (requests.size() > 1) return;
    ThreadPool::submit_task([] {
        std::unique_lock queue_lock(queue_mutex);
        while (!requests.empty())
        {
            auto request = std::move(requests.front());
            queue_lock.unlock();
            request();
            queue_lock.lock();
            requests.pop();
        }
    });
}

void start_capture(std::filesystem::path path, Config::EncoderType encoder_type, const bool ask_for_capture_settings,
    const std::function<void(bool)> &callback)
{
    queue_capture_request([=] { return start_capture_sync(path, encoder_type, ask_for_capture_settings); }, callback);
}

void stop_capture(const std::function<void(bool)> &callback)
{
    queue_capture_request(stop_capture_impl, callback);
}

void vi()
{
    std::lock_guard lock(m_mutex);
    if (!m_capturing || g_ctx.write_failed) return;

    if (!g_ctx.started_at_vi)
    {
        g_ctx.started_at_vi = true;
        return;
    }

    std::span<const int16_t> pcm = g_ctx.pcm;
    for (const auto &block : g_ctx.audio_blocks)
    {
        if (!m_encoder->append_audio(pcm.first(block.sample_count), block.sample_rate))
        {
            g_ctx.write_failed = true;
            DialogService::show_dialog(
                "Failed to append audio data.\nCapture will be stopped.", "Capture", Core::CoreMessageTone::Error);
            stop_capture();
            return;
        }
        pcm = pcm.subspan(block.sample_count);
    }
    g_ctx.clear_audio();
    ++g_ctx.vis_since_last_input_poll;
}

void input()
{
    std::lock_guard lock(m_mutex);
    if (!m_capturing || g_ctx.write_failed || g_ctx.vis_since_last_input_poll == 0) return;

    if (g_config.capture_delay)
    {
        Sleep(g_config.capture_delay);
    }

    // Show the latest graphics for the amount of VIs since the last input poll.
    if (!append_pending_video())
    {
        g_ctx.write_failed = true;
        stop_capture();
    }
}

void new_audio_available(std::span<const int16_t> pcm, uint32_t sample_rate)
{
    if (!m_capturing) return;

    std::lock_guard lock(m_mutex);
    if (!m_capturing || !g_ctx.started_at_vi || g_ctx.write_failed) return;

    g_ctx.pcm.insert(g_ctx.pcm.end(), pcm.begin(), pcm.end());
    g_ctx.audio_blocks.push_back({pcm.size(), sample_rate});
}

void discard_pending_audio()
{
    std::lock_guard lock(m_mutex);
    g_ctx.clear_audio();
}

size_t get_video_frame()
{
    return m_total_frames;
}

std::filesystem::path get_current_path()
{
    return m_current_path;
}

bool is_capturing()
{
    return m_capturing;
}

void core_executing_changed(bool value)
{
    std::lock_guard lock(m_mutex);

    g_ctx.clear_audio();
    if (!value || !m_capturing) return;

    const auto vis = g_main_ctx.core_ctx->vr_get_vis_per_second(g_main_ctx.core_ctx->vr_get_rom_header()->Country_code);

    if (vis != m_encoder_params.fps)
    {
        DialogService::show_dialog(
            "Changed to a ROM from a different region during capture.\r\nThe capture will be stopped.", "Capture",
            Core::CoreMessageTone::Error);
        stop_capture();
    }
}

void init()
{
    Messenger::subscribe<Messenger::Message::CoreExecutingChanged>(core_executing_changed);
}
} // namespace CaptureManager
