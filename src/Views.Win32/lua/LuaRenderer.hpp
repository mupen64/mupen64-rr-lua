/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <memory>
#include <mutex>
#include <stack>
#include <unordered_map>

#include <Common.Win32/Common.hpp>
#include <chrono>
#include <optional>
#include <d3d10.h>

struct LuaLayer
{
    HWND window{};
    D2D1_SIZE_U size{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> d2d;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> gdi;
};

namespace LuaCore::Painter::Detail
{
class TextLayoutCache;
class TextMeasurementCache;
class TextFactoryCache;
} // namespace LuaCore::Painter::Detail

/**
 * \brief Holds the rendering state for a Lua realm.
 */
class LuaRenderer
{
  public:
    LuaRenderer();

    LuaRenderer(const LuaRenderer &) = delete;
    LuaRenderer &operator=(const LuaRenderer &) = delete;
    LuaRenderer(LuaRenderer &&) = delete;
    LuaRenderer &operator=(LuaRenderer &&) = delete;

    class DrawLock
    {
      public:
        explicit DrawLock(const LuaRenderer &renderer);
        ~DrawLock();
        DrawLock(const DrawLock &) = delete;
        DrawLock &operator=(const DrawLock &) = delete;

      private:
        std::lock_guard<std::mutex> m_lock;
        Microsoft::WRL::ComPtr<ID3D10Multithread> m_multithread;
    };

    D2D1_SIZE_U dc_size{};

    HDC gdi_back_dc{};
    HBITMAP gdi_bmp{};

    std::shared_ptr<LuaCore::Painter::Detail::TextLayoutCache> painter_text_layouts;
    std::shared_ptr<LuaCore::Painter::Detail::TextMeasurementCache> painter_text_measurements;
    std::shared_ptr<LuaCore::Painter::Detail::TextFactoryCache> painter_text_factory;
    std::stack<ID2D1RenderTarget *> d2d_render_target_stack;

    // GDI+ images and drawing state
    std::unordered_map<size_t, Gdiplus::Bitmap *> image_pool{};
    size_t image_pool_index{};
    HDC loadscreen_dc{};
    HBITMAP loadscreen_bmp{};
    HBRUSH brush{};
    HPEN pen{};
    HFONT font{};
    COLORREF col, bkcol{};
    int bkmode{};

    void initialize(HWND parent = nullptr);
    void resize(uint32_t width, uint32_t height);
    void pre_shutdown();
    void shutdown();
    void mark_gdi_dirty();
    void begin_screen_paint() { m_painting = true; }
    void end_screen_paint();
    void ensure_d2d_renderer_created();
    void loadscreen_reset();
    void set_target_fps(std::optional<float> fps);
    const std::optional<float> &target_fps() const { return m_target_fps; }

    static constexpr uint32_t lua_gdi_color_mask = RGB(255, 0, 255);

  private:
    HWND m_parent{};
    bool m_ignore_create_renderer{};
    void *m_gdi_bits{};
    bool m_gdi_dirty{};
    bool m_d2d_dirty{};
    bool m_painting{};
    D2D1_SIZE_U m_pending_size{};
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D10Multithread> m_multithread;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> m_dc;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_target;
    Microsoft::WRL::ComPtr<IDXGISurface1> m_surface;

    friend class LuaRendererManager;
    LuaLayer m_layer;
    std::optional<float> m_target_fps;
    std::chrono::duration<double> m_next_paint{};
    bool m_due{};

    bool begin_paint(bool force);
    void publish();
    void sync_device();
    void create_target();
    void create_loadscreen();
    void destroy_loadscreen();
};
