/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include <Common/Assert.hpp>
#include <Common.Views/Messages.hpp>
#include <components/MGECompositor.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaRendererManager.hpp>
#include <lua/LuaThread.hpp>
#include <lua/modules/Win32Painter.hpp>
#include <algorithm>
#include <cmath>
#include <ranges>
#include <utility>

LRESULT CALLBACK LuaRendererManager::main_window_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR data)
{
    switch (msg)
    {
    case WM_MOVE:
    case WM_SIZE:
        if (LuaRealmManager::instance().has_realms())
            LuaThread::post([] {
                for (const auto &realm : LuaRealmManager::instance().realms())
                    for (const auto &window : realm->windows) window->reposition();
            });
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, main_window_subclass_proc, id);
        break;
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

std::vector<LuaLayer> LuaRendererManager::schedule(std::chrono::steady_clock::time_point now)
{
    std::vector<LuaLayer> layers;
    bool post_repaint = false;
    {
        std::lock_guard lock(m_mutex);
        if (m_stopped) return layers;

        bool repaint = false;
        ComPtr<ID3D11Device> device;
        const std::chrono::duration<double> time = now.time_since_epoch();
        for (auto *renderer : m_renderers)
        {
            const auto &layer = renderer->m_layer;
            if (renderer->m_device)
            {
                if (!device) device = MGECompositor::device();
                if (renderer->m_device.Get() != device.Get())
                    renderer->m_due = true;
                else if (layer.d2d || layer.gdi)
                    layers.push_back(layer);
            }

            auto &next = renderer->m_next_paint;
            if (time + std::chrono::microseconds(1) >= next)
            {
                if (renderer->m_target_fps)
                {
                    const std::chrono::duration<double> period(1.0 / *renderer->m_target_fps);
                    if (next.count() == 0 || next + period <= time) next = time;
                    next += period;
                }
                renderer->m_due = true;
            }
            repaint |= renderer->m_due;
        }
        if (repaint && !m_pending)
        {
            m_pending = true;
            post_repaint = true;
        }
    }
    if (post_repaint)
    {
        LuaThread::post([] {
            auto &manager = instance();
            bool stopped{};
            {
                std::lock_guard lock(manager.m_mutex);
                stopped = manager.m_stopped;
            }
            if (!stopped) manager.draw();
            std::lock_guard lock(manager.m_mutex);
            manager.m_pending = false;
        });
    }
    return layers;
}

bool LuaRenderer::begin_paint(bool force)
{
    {
        std::lock_guard lock(LuaRendererManager::instance().m_mutex);
        if (!std::exchange(m_due, false) && !force) return false;
    }
    if (m_device) sync_device();
    return true;
}

void LuaRendererManager::draw(bool force)
{
    need(LuaThread::is_current(), "not on Lua thread");
    const auto realms = LuaRealmManager::instance().realms();
    for (const auto &lua : realms)
    {
        if (lua->is_stopping) continue;
        bool success = true;
        if (lua->renderer.begin_paint(force))
        {
            if (lua->main_window)
                success &= lua->main_window->call(LuaRealmManager::REG_ATPAINT,
                    [&](const auto &fn) { return lua->painter->invoke_paint_callback(fn); });
            success &= LuaRealmManager::instance().call_by_key(lua.get(), LuaRealmManager::REG_ATUPDATESCREEN);
            lua->renderer.publish();
        }

        std::vector<LuaWindow *> windows;
        for (const auto &window : lua->windows) windows.push_back(window.get());
        for (auto *window : windows)
        {
            if (window->closed || !window->renderer->begin_paint(force)) continue;
            success &= window->call(
                LuaRealmManager::REG_ATPAINT, [&](const auto &fn) { return lua->painter->invoke_paint_callback(fn); });
            if (!window->closed) window->renderer->publish();
        }
        if (!success) lua->stop();
    }
}

void LuaRendererManager::init()
{
    SetWindowSubclass(g_main_ctx.hwnd, main_window_subclass_proc, 0, 0);
    Messenger::subscribe<Messenger::Message::SizeChanged>([](const auto &) { instance().resize_main_window(); });
    Messenger::subscribe<Messenger::Message::StatusbarVisibilityChanged>([](bool) { instance().resize_main_window(); });
}

void LuaRendererManager::stop()
{
    std::lock_guard lock(m_mutex);
    m_stopped = true;
}

void LuaRendererManager::resize_main_window()
{
    if (!LuaRealmManager::instance().has_realms()) return;
    g_main_ctx.dispatcher->invoke([] {
        const auto info = get_window_info();
        LuaThread::post([info] {
            const auto width = static_cast<uint32_t>(std::max(1L, info.width));
            const auto height = static_cast<uint32_t>(std::max(1L, info.height));
            for (const auto &lua : LuaRealmManager::instance().realms())
                if (!lua->is_stopping) lua->renderer.resize(width, height);
        });
    });
}

LuaRendererManager &LuaRendererManager::instance()
{
    static LuaRendererManager manager;
    return manager;
}

LuaRenderer::LuaRenderer()
{
    brush = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    pen = static_cast<HPEN>(GetStockObject(BLACK_PEN));
    font = static_cast<HFONT>(GetStockObject(SYSTEM_FONT));
    col = bkcol = 0;
    bkmode = TRANSPARENT;
}

LuaRenderer::DrawLock::DrawLock(const LuaRenderer &renderer)
    : m_lock(MGECompositor::draw_mutex()), m_multithread(renderer.m_multithread)
{
    m_multithread->Enter();
}

LuaRenderer::DrawLock::~DrawLock()
{
    m_multithread->Leave();
}

void LuaRenderer::initialize(HWND parent)
{
    if (gdi_back_dc || m_ignore_create_renderer) return;
    m_parent = parent ? parent : g_main_ctx.hwnd;
    m_layer.window = parent;
    image_pool_index = 1;
    gdi_back_dc = CreateCompatibleDC(nullptr);
    need(gdi_back_dc, "CreateCompatibleDC");
    if (parent)
    {
        RECT rect{};
        GetClientRect(parent, &rect);
        resize(rect.right, rect.bottom);
    }
    else
    {
        const auto info = LuaThread::on_ui(get_window_info);
        resize(std::max(1L, info.width), std::max(1L, info.height));
    }

    auto &manager = LuaRendererManager::instance();
    std::lock_guard lock(manager.m_mutex);
    manager.m_renderers.push_back(this);
}

void LuaRenderer::resize(uint32_t width, uint32_t height)
{
    if (!gdi_back_dc || m_ignore_create_renderer) return;
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (m_painting)
    {
        m_pending_size = {width, height};
        return;
    }
    if (dc_size.width == width && dc_size.height == height) return;

    dc_size = {width, height};
    if (gdi_bmp)
    {
        DeleteDC(gdi_back_dc);
        DeleteObject(gdi_bmp);
        gdi_back_dc = CreateCompatibleDC(nullptr);
        gdi_bmp = nullptr;
        m_gdi_bits = nullptr;
        m_gdi_dirty = false;
    }
    if (loadscreen_dc) loadscreen_reset();
    if (m_dc) sync_device();
    if (m_dc) create_target();

    std::lock_guard lock(LuaRendererManager::instance().m_mutex);
    m_layer = {.window = m_layer.window, .size = dc_size};
    m_next_paint = {};
}

void LuaRenderer::mark_gdi_dirty()
{
    if (!gdi_bmp)
    {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = dc_size.width;
        info.bmiHeader.biHeight = -static_cast<LONG>(dc_size.height);
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        gdi_bmp = CreateDIBSection(gdi_back_dc, &info, DIB_RGB_COLORS, &m_gdi_bits, nullptr, 0);
        need(gdi_bmp, "CreateDIBSection");
        SelectObject(gdi_back_dc, gdi_bmp);
        std::fill_n(static_cast<uint32_t *>(m_gdi_bits), size_t(dc_size.width) * dc_size.height, lua_gdi_color_mask);
    }
    m_gdi_dirty = true;
}

static D3D11_TEXTURE2D_DESC texture_desc(D2D1_SIZE_U size, UINT bind)
{
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = bind;
    return desc;
}

void LuaRenderer::sync_device()
{
    if (m_painting || d2d_render_target_stack.size() > 1) return;
    auto device = MGECompositor::device();
    if (device.Get() == m_device.Get()) return;

    d2d_render_target_stack = {};
    m_dc.Reset();
    m_multithread.Reset();
    m_surface.Reset();
    m_target.Reset();
    m_d2d_dirty = false;
    m_gdi_dirty = gdi_bmp != nullptr;
    std::lock_guard lock(LuaRendererManager::instance().m_mutex);
    m_layer = {.window = m_layer.window, .size = dc_size};
    m_device = std::move(device);
}

void LuaRenderer::create_target()
{
    m_dc->SetTarget(nullptr);
    auto desc = texture_desc(dc_size, D3D11_BIND_RENDER_TARGET);
    desc.MiscFlags = D3D11_RESOURCE_MISC_GDI_COMPATIBLE;
    need(m_device->CreateTexture2D(&desc, nullptr, &m_target), "Create Lua render target");
    need(m_target.As(&m_surface), "Query Lua DXGI surface");

    const auto dpi = static_cast<float>(GetDpiForWindow(m_parent));
    const auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(desc.Format, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi, dpi);
    ComPtr<ID2D1Bitmap1> bitmap;
    need(m_dc->CreateBitmapFromDxgiSurface(m_surface.Get(), props, &bitmap), "Create Lua bitmap");
    const DrawLock lock(*this);
    m_dc->SetTarget(bitmap.Get());
    m_dc->BeginDraw();
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    need(m_dc->EndDraw(), "Clear Lua bitmap");
    m_d2d_dirty = false;
}

void LuaRenderer::ensure_d2d_renderer_created()
{
    if (m_ignore_create_renderer) return;
    sync_device();
    if (m_dc) return;
    ComPtr<ID3D11DeviceContext> context;
    m_device->GetImmediateContext(&context);
    need(context.As(&m_multithread), "Query Lua D3D multithread protection");
    ComPtr<IDXGIDevice> dxgi;
    need(m_device->QueryInterface(IID_PPV_ARGS(&dxgi)), "Query DXGI device");
    ComPtr<ID2D1Device> device;
    ComPtr<ID2D1Factory1> factory;
    need(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, {}, factory.GetAddressOf()), "Create Lua D2D factory");
    need(factory->CreateDevice(dxgi.Get(), &device), "Create Lua D2D device");
    need(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_dc), "Create Lua D2D context");
    create_target();
    d2d_render_target_stack.push(m_dc.Get());
}

void LuaRenderer::end_screen_paint()
{
    m_painting = false;
    m_d2d_dirty = true;
    if (m_pending_size.width)
    {
        const auto size = std::exchange(m_pending_size, D2D1_SIZE_U{});
        resize(size.width, size.height);
    }
}

void LuaRenderer::publish()
{
    if (m_ignore_create_renderer || (!m_d2d_dirty && !m_gdi_dirty)) return;
    sync_device();
    auto *device = m_device.Get();
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);

    auto layer = m_layer;
    const auto texture = [&](ComPtr<ID3D11ShaderResourceView> &view) {
        ComPtr<ID3D11Resource> resource;
        if (!view)
        {
            const auto desc = texture_desc(dc_size, D3D11_BIND_SHADER_RESOURCE);
            ComPtr<ID3D11Texture2D> texture;
            need(device->CreateTexture2D(&desc, nullptr, &texture), "Create Lua texture");
            need(device->CreateShaderResourceView(texture.Get(), nullptr, &view), "Create Lua texture view");
        }
        view->GetResource(&resource);
        return resource;
    };
    std::unique_lock draw_lock(MGECompositor::draw_mutex());
    if (std::exchange(m_d2d_dirty, false)) context->CopyResource(texture(layer.d2d).Get(), m_target.Get());
    if (std::exchange(m_gdi_dirty, false))
    {
        GdiFlush();
        context->UpdateSubresource(texture(layer.gdi).Get(), 0, nullptr, m_gdi_bits, dc_size.width * 4, 0);
    }
    draw_lock.unlock();
    std::lock_guard lock(LuaRendererManager::instance().m_mutex);
    m_layer = std::move(layer);
}

void LuaRenderer::pre_shutdown()
{
    m_ignore_create_renderer = true;
    auto &manager = LuaRendererManager::instance();
    std::lock_guard lock(manager.m_mutex);
    std::erase(manager.m_renderers, this);
    m_layer = {};
}

void LuaRenderer::shutdown()
{
    d2d_render_target_stack = {};
    m_dc.Reset();
    m_multithread.Reset();
    m_surface.Reset();
    m_target.Reset();
    m_device.Reset();
    painter_text_layouts.reset();
    painter_text_measurements.reset();
    painter_text_factory.reset();
    for (const auto bmp : image_pool | std::views::values) delete bmp;
    image_pool.clear();
    destroy_loadscreen();
    DeleteDC(gdi_back_dc);
    gdi_back_dc = nullptr;
    DeleteObject(gdi_bmp);
    DeleteObject(brush);
    DeleteObject(pen);
    DeleteObject(font);
}

void LuaRenderer::set_target_fps(std::optional<float> fps)
{
    if (m_target_fps == fps || (fps && (!std::isfinite(*fps) || *fps <= 0.0f))) return;
    std::lock_guard lock(LuaRendererManager::instance().m_mutex);
    m_target_fps = fps;
    m_next_paint = {};
}

void LuaRenderer::create_loadscreen()
{
    if (loadscreen_dc)
    {
        return;
    }
    auto gdi_dc = GetDC(m_parent);
    loadscreen_dc = CreateCompatibleDC(gdi_dc);
    loadscreen_bmp = CreateCompatibleBitmap(gdi_dc, dc_size.width, dc_size.height);
    SelectObject(loadscreen_dc, loadscreen_bmp);
    ReleaseDC(m_parent, gdi_dc);
}

void LuaRenderer::destroy_loadscreen()
{
    if (!loadscreen_dc)
    {
        return;
    }
    DeleteDC(loadscreen_dc);
    DeleteObject(loadscreen_bmp);
    loadscreen_dc = nullptr;
}

void LuaRenderer::loadscreen_reset()
{
    destroy_loadscreen();
    create_loadscreen();
}

void LuaRendererManager::blit_all(HDC hdc)
{
    need(LuaThread::is_current(), "not on Lua thread");
    for (const auto &lua : LuaRealmManager::instance().realms())
    {
        auto &renderer = lua->renderer;
        const auto [width, height] = renderer.dc_size;
        if (renderer.gdi_bmp)
            TransparentBlt(
                hdc, 0, 0, width, height, renderer.gdi_back_dc, 0, 0, width, height, LuaRenderer::lua_gdi_color_mask);

        HDC source{};
        if (!renderer.m_surface || FAILED(renderer.m_surface->GetDC(false, &source))) continue;
        AlphaBlend(hdc, 0, 0, width, height, source, 0, 0, width, height, {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
        renderer.m_surface->ReleaseDC(nullptr);
    }
}
