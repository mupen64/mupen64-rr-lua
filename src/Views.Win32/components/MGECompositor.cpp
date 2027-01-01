/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include <components/MGECompositor.hpp>

#include <Common/Assert.hpp>

#include <lua/LuaRenderer.hpp>
#include <lua/LuaRendererManager.hpp>
#include <lua/LuaThread.hpp>
#include <d3d10.h>
#include <algorithm>
#include <atomic>
#include <unordered_map>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <plugin/Plugin.hpp>
#include <Common.Views/Messages.hpp>
#include <string>
#include <utility>

constexpr auto control_class_name = "game_control";

constexpr DXGI_FORMAT texture_format = DXGI_FORMAT_B8G8R8A8_UNORM;

const std::string VERTEX_SHADER = R"(
    struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
    VSOut main(uint vid : SV_VertexID)
    {
        // 6 vertices to form two triangles covering the screen
        float2 pos[6] = {
            float2(-1.0,  1.0),
            float2( 1.0,  1.0),
            float2(-1.0, -1.0),

            float2(-1.0, -1.0),
            float2( 1.0,  1.0),
            float2( 1.0, -1.0)
        };
        float2 uv[6] = {
            float2(0.0, 1.0),
            float2(1.0, 1.0),
            float2(0.0, 0.0),

            float2(0.0, 0.0),
            float2(1.0, 1.0),
            float2(1.0, 0.0)
        };
        VSOut o;
        o.pos = float4(pos[vid], 0.0, 1.0);
        o.uv = uv[vid];
        return o;
    }
    )";

const std::string FRAGMENT_SHADER = R"(
    Texture2D tex : register(t0);
    SamplerState samp : register(s0);
    struct PSIn { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
    float4 game(PSIn input) : SV_TARGET
    {
        return float4(tex.Sample(samp, input.uv).rgb, 1);
    }
    float4 overlay(PSIn input) : SV_TARGET
    {
        return tex.Sample(samp, float2(input.uv.x, 1 - input.uv.y));
    }
    float4 gdi(PSIn input) : SV_TARGET
    {
        float3 rgb = overlay(input).rgb;
        return all(rgb == float3(1, 0, 1)) ? float4(0, 0, 0, 0) : float4(rgb, 1);
    }
    )";

struct MgeFrame
{
    int32_t width{};
    int32_t height{};
    std::shared_ptr<void> buffer;
    uint64_t revision{};
};

struct Output
{
    D2D1_SIZE_U size{};
    ComPtr<IDXGISwapChain1> swapchain;
    ComPtr<IDXGISurface1> surface;
    ComPtr<ID3D11RenderTargetView> rtv;
};

struct MgeGpu
{
    ComPtr<ID3D11Device> device;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> game_ps, overlay_ps, gdi_ps;

    int32_t width{};
    int32_t height{};
    uint64_t uploaded_revision{};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;

    Output main;
    Output transparent;
    std::unordered_map<HWND, Output> windows;
};

struct MgeContext
{
    HWND hwnd{};
    HWND transparent{};
    std::atomic_bool enabled{};
    std::mutex device_mutex;
    ComPtr<ID3D11Device> device;
    std::mutex frame_mutex;
    MgeFrame frame;
    std::optional<uint64_t> video_sequence;
};

// The resources of sync_and_read_back, which draws on the Lua thread and so can't share the render thread's.
struct ReadBack
{
    MgeGpu gpu;
    D2D1_SIZE_U size{};
    ComPtr<ID3D11Texture2D> target;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11Texture2D> staging;
};

static MgeContext mge_context{};
static MgeGpu mge_gpu;
static ReadBack mge_read_back;

static ComPtr<ID3D11Device> create_device()
{
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(_DEBUG)
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    need(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &device,
             nullptr, &context),
        "D3D11CreateDevice");

    ComPtr<ID3D10Multithread> multithread;
    need(context.As(&multithread), "Query D3D multithread protection");
    multithread->SetMultithreadProtected(TRUE);
    return device;
}

ComPtr<ID3D11Device> MGECompositor::device()
{
    std::lock_guard lock(mge_context.device_mutex);
    if (!mge_context.device) mge_context.device = create_device();
    return mge_context.device;
}

// Replaces the device, unless another thread has done so already.
static void replace_device(const ID3D11Device *lost)
{
    auto replacement = create_device();
    std::lock_guard lock(mge_context.device_mutex);
    if (mge_context.device.Get() == lost) mge_context.device = std::move(replacement);
}

std::mutex &MGECompositor::draw_mutex()
{
    static std::mutex mutex;
    return mutex;
}

struct DeviceLost
{
    const char *operation;
    HRESULT error;
    HRESULT reason;
};

static void check_device(const MgeGpu &gpu, HRESULT hr, const char *operation)
{
    if (SUCCEEDED(hr)) return;
    const auto reason = gpu.device->GetDeviceRemovedReason();
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG ||
        FAILED(reason))
        throw DeviceLost{operation, hr, reason};
}

static void require_resource(const MgeGpu &gpu, HRESULT hr, const char *operation)
{
    check_device(gpu, hr, operation);
    need(hr, operation);
}

static void create_pipeline(MgeGpu &gpu)
{
    gpu.device = MGECompositor::device();
    auto *device = gpu.device.Get();
    device->GetImmediateContext(&gpu.context);
    ComPtr<IDXGIDevice> dxgi_device;
    need(device->QueryInterface(IID_PPV_ARGS(&dxgi_device)), "Get IDXGIDevice");
    ComPtr<IDXGIAdapter> adapter;
    need(dxgi_device->GetAdapter(&adapter), "GetAdapter");
    need(adapter->GetParent(IID_PPV_ARGS(&gpu.factory)), "GetParent IDXGIFactory2");

    // Point sampler for nearest-neighbour scaling
    D3D11_SAMPLER_DESC sampdesc = {};
    sampdesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampdesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampdesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampdesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampdesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampdesc.MinLOD = 0;
    sampdesc.MaxLOD = D3D11_FLOAT32_MAX;
    require_resource(gpu, device->CreateSamplerState(&sampdesc, &gpu.sampler), "CreateSamplerState");

    D3D11_BLEND_DESC blend{};
    auto &target = blend.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    require_resource(gpu, device->CreateBlendState(&blend, &gpu.blend), "CreateBlendState");

    ComPtr<ID3DBlob> vs;
    need(D3DCompile(VERTEX_SHADER.data(), VERTEX_SHADER.size(), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vs,
             nullptr),
        "Compile vertex shader");
    require_resource(gpu, device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &gpu.vs),
        "CreateVertexShader");
    const auto pixel_shader = [&](const char *entry, ID3D11PixelShader **shader) {
        ComPtr<ID3DBlob> ps;
        need(D3DCompile(FRAGMENT_SHADER.data(), FRAGMENT_SHADER.size(), nullptr, nullptr, nullptr, entry, "ps_4_0", 0,
                 0, &ps, nullptr),
            entry);
        require_resource(gpu, device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, shader),
            "CreatePixelShader");
    };
    pixel_shader("game", &gpu.game_ps);
    pixel_shader("overlay", &gpu.overlay_ps);
    pixel_shader("gdi", &gpu.gdi_ps);
}

static void upload_game(MgeGpu &gpu, const MgeFrame &frame)
{
    if (!frame.buffer || frame.revision == gpu.uploaded_revision) return;
    if (frame.width != gpu.width || frame.height != gpu.height)
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = frame.width;
        desc.Height = frame.height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = texture_format;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        require_resource(gpu, gpu.device->CreateTexture2D(&desc, nullptr, &gpu.texture), "Create game texture");
        require_resource(gpu, gpu.device->CreateShaderResourceView(gpu.texture.Get(), nullptr, &gpu.srv),
            "Create game texture view");
        gpu.width = frame.width;
        gpu.height = frame.height;
    }
    std::lock_guard lock(MGECompositor::draw_mutex());
    gpu.context->UpdateSubresource(gpu.texture.Get(), 0, nullptr, frame.buffer.get(), frame.width * 4, 0);
    gpu.uploaded_revision = frame.revision;
}

// Doesn't wait while a frame is being read, so that presentation isn't stalled.
static void upload_latest_game(MgeGpu &gpu)
{
    MgeFrame frame;
    {
        const std::unique_lock lock(mge_context.frame_mutex, std::try_to_lock);
        if (!lock) return;
        frame = mge_context.frame;
    }
    upload_game(gpu, frame);
}

static void reset_output(MgeGpu &gpu, Output &output, const char *operation, HRESULT hr)
{
    check_device(gpu, hr, operation);
    g_view_logger->warn("MGE {} failed ({:#x}), recreating swap chain", operation, static_cast<UINT>(hr));
    output = {};
    std::lock_guard lock(MGECompositor::draw_mutex());
    gpu.context->Flush();
}

static bool prepare_output(MgeGpu &gpu, Output &output, HWND hwnd, D2D1_SIZE_U size)
{
    if (output.rtv && size.width == output.size.width && size.height == output.size.height) return true;
    output.rtv.Reset();
    auto *device = gpu.device.Get();
    ComPtr<ID3D11Texture2D> buffer;
    if (hwnd == mge_context.transparent)
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = size.width;
        desc.Height = size.height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = texture_format;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags = D3D11_RESOURCE_MISC_GDI_COMPATIBLE;
        require_resource(gpu, device->CreateTexture2D(&desc, nullptr, &buffer), "Create transparent output");
        need(buffer.As(&output.surface), "Query transparent surface");
    }
    else
    {
        if (!output.swapchain)
        {
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = size.width;
            desc.Height = size.height;
            desc.Format = texture_format;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.Scaling = DXGI_SCALING_STRETCH;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            const auto hr =
                gpu.factory->CreateSwapChainForHwnd(device, hwnd, &desc, nullptr, nullptr, &output.swapchain);
            check_device(gpu, hr, "CreateSwapChainForHwnd");
            if (FAILED(hr)) return false;
            gpu.factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        }
        else
        {
            {
                std::lock_guard lock(MGECompositor::draw_mutex());
                gpu.context->ClearState();
                gpu.context->Flush();
            }
            const auto hr = output.swapchain->ResizeBuffers(0, size.width, size.height, DXGI_FORMAT_UNKNOWN, 0);
            if (FAILED(hr))
            {
                reset_output(gpu, output, "ResizeBuffers", hr);
                return false;
            }
        }
        const auto hr = output.swapchain->GetBuffer(0, IID_PPV_ARGS(&buffer));
        if (FAILED(hr))
        {
            reset_output(gpu, output, "GetBuffer", hr);
            return false;
        }
    }
    require_resource(gpu, device->CreateRenderTargetView(buffer.Get(), nullptr, &output.rtv), "CreateRenderTargetView");
    output.size = size;
    return true;
}

static void draw_quad(MgeGpu &gpu, ID3D11ShaderResourceView *view, ID3D11PixelShader *shader, UINT width, UINT height)
{
    auto *context = gpu.context.Get();
    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(width);
    viewport.Height = static_cast<float>(height);
    viewport.MaxDepth = 1.0f;
    context->RSSetViewports(1, &viewport);
    context->PSSetShader(shader, nullptr, 0);
    context->PSSetShaderResources(0, 1, &view);
    context->Draw(6, 0);
}

// Clears the target, binds it and draws the game into it if wanted. The draw mutex must be held until end_scene.
static void begin_scene(MgeGpu &gpu, ID3D11RenderTargetView *rtv, const float (&clear)[4], bool game)
{
    auto *context = gpu.context.Get();
    context->OMSetRenderTargets(1, &rtv, nullptr);
    context->ClearRenderTargetView(rtv, clear);
    context->VSSetShader(gpu.vs.Get(), nullptr, 0);
    context->PSSetSamplers(0, 1, gpu.sampler.GetAddressOf());
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    if (game && gpu.srv)
    {
        context->OMSetBlendState(nullptr, nullptr, UINT_MAX);
        draw_quad(gpu, gpu.srv.Get(), gpu.game_ps.Get(), gpu.width, gpu.height);
    }
    context->OMSetBlendState(gpu.blend.Get(), nullptr, UINT_MAX);
}

static void draw_layer(MgeGpu &gpu, const LuaLayer &layer)
{
    if (layer.gdi) draw_quad(gpu, layer.gdi.Get(), gpu.gdi_ps.Get(), layer.size.width, layer.size.height);
    if (layer.d2d) draw_quad(gpu, layer.d2d.Get(), gpu.overlay_ps.Get(), layer.size.width, layer.size.height);
}

static void end_scene(MgeGpu &gpu)
{
    ID3D11ShaderResourceView *none{};
    gpu.context->PSSetShaderResources(0, 1, &none);
    gpu.context->OMSetRenderTargets(0, nullptr, nullptr);
}

static void compose(MgeGpu &gpu, Output &output, HWND hwnd, D2D1_SIZE_U size, std::span<const LuaLayer> layers)
{
    if (!prepare_output(gpu, output, hwnd, size)) return;
    std::unique_lock lock(MGECompositor::draw_mutex());
    constexpr float clear[4]{};
    begin_scene(gpu, output.rtv.Get(), clear, hwnd == mge_context.hwnd);
    for (const auto &layer : layers)
    {
        if (layer.window && layer.window != hwnd) continue;
        if (layer.size.width != size.width || layer.size.height != size.height) continue;
        draw_layer(gpu, layer);
    }
    end_scene(gpu);
    lock.unlock();

    if (output.swapchain)
    {
        const auto hr = output.swapchain->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
        if (FAILED(hr) && hr != DXGI_ERROR_WAS_STILL_DRAWING) reset_output(gpu, output, "Present", hr);
        return;
    }
    HDC dc{};
    const auto hr = output.surface->GetDC(false, &dc);
    check_device(gpu, hr, "GetDC");
    if (FAILED(hr)) return;
    POINT origin{};
    SIZE extent{static_cast<LONG>(size.width), static_cast<LONG>(size.height)};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, nullptr, nullptr, &extent, dc, &origin, 0, &blend, ULW_ALPHA);
    check_device(gpu, output.surface->ReleaseDC(nullptr), "ReleaseDC");
}

void MGECompositor::present(std::span<const LuaLayer> layers)
try
{
    auto &gpu = mge_gpu;
    const bool game = mge_context.enabled;
    const auto main = std::ranges::find(layers, nullptr, &LuaLayer::window);
    const bool transparent = !game && main != layers.end();
    if (!transparent && gpu.transparent.rtv)
    {
        ShowWindowAsync(mge_context.transparent, SW_HIDE);
        gpu.transparent = {};
    }
    std::erase_if(gpu.windows,
        [&](const auto &entry) { return std::ranges::find(layers, entry.first, &LuaLayer::window) == layers.end(); });
    if (!game && layers.empty()) return;
    if (!gpu.context) create_pipeline(gpu);
    if (game)
    {
        upload_latest_game(gpu);
        RECT rect{};
        GetClientRect(mge_context.hwnd, &rect);
        if (rect.right > 0 && rect.bottom > 0)
            compose(gpu, gpu.main, mge_context.hwnd, {static_cast<UINT>(rect.right), static_cast<UINT>(rect.bottom)},
                layers);
    }
    else if (transparent)
    {
        const bool show = !gpu.transparent.rtv;
        compose(gpu, gpu.transparent, mge_context.transparent, main->size, layers);
        if (show) ShowWindowAsync(mge_context.transparent, SW_SHOWNOACTIVATE);
    }
    for (const auto &layer : layers)
    {
        if (!layer.window || !IsWindowVisible(layer.window) || IsIconic(layer.window)) continue;
        compose(gpu, gpu.windows[layer.window], layer.window, layer.size, {&layer, 1});
    }
}
catch (const DeviceLost &error)
{
    g_view_logger->warn("MGE {} failed ({:#x}), device removal reason {:#x}, recreating D3D11 device", error.operation,
        static_cast<UINT>(error.error), static_cast<UINT>(error.reason));
    if (mge_gpu.transparent.rtv) ShowWindowAsync(mge_context.transparent, SW_HIDE);
    const auto lost = mge_gpu.device;
    release_render_resources();
    replace_device(lost.Get());
}

void MGECompositor::release_render_resources()
{
    mge_gpu = {};
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg)
    {
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SIZE:
        return 0;
    default:
        break;
    }
    return DefWindowProc(hwnd, msg, wparam, lparam);
}

static void resize_control()
{
    const auto info = get_window_info();
    MoveWindow(mge_context.hwnd, 0, 0, std::max(1L, info.width), std::max(1L, info.height), TRUE);
}

void MGECompositor::create(HWND hwnd)
{
    mge_context.hwnd = CreateWindowEx(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, control_class_name, "",
        WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, hwnd, nullptr, g_main_ctx.hinst, nullptr);
    mge_context.transparent = CreateWindowEx(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, control_class_name,
        "", WS_CHILD, 0, 0, 1, 1, hwnd, nullptr, g_main_ctx.hinst, nullptr);
    resize_control();
    Messenger::subscribe<Messenger::Message::SizeChanged>([](const auto &) { resize_control(); });
    Messenger::subscribe<Messenger::Message::StatusbarVisibilityChanged>([](bool) { resize_control(); });
}

void MGECompositor::init()
{
    WNDCLASS wndclass = {0};
    wndclass.style = CS_GLOBALCLASS | CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wndclass.lpfnWndProc = (WNDPROC)wndproc;
    wndclass.hInstance = g_main_ctx.hinst;
    wndclass.hCursor = LoadCursor(NULL, IDC_ARROW);
    wndclass.lpszClassName = control_class_name;
    RegisterClass(&wndclass);

    Messenger::subscribe<Messenger::Message::EmuLaunchedChanged>([](bool value) {
        mge_context.enabled = value && PluginUtil::mge_available();
        if (mge_context.enabled)
            SetWindowPos(
                mge_context.hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else
            ShowWindow(mge_context.hwnd, SW_HIDE);
    });
}

static size_t frame_size(const MgeFrame &frame)
{
    return static_cast<size_t>(frame.width) * frame.height * 4;
}

static void make_frame_writable(MgeFrame &frame, const bool resized)
{
    if (!resized && frame.buffer.use_count() == 1) return;

    auto *buffer = _aligned_malloc(frame_size(frame), 16);
    need(buffer, "Failed to allocate MGE buffers");
    ZeroMemory(buffer, frame_size(frame));
    frame.buffer = std::shared_ptr<void>(buffer, _aligned_free);
}

void MGECompositor::update_screen()
{
    std::lock_guard lock(mge_context.frame_mutex);
    int32_t width{};
    int32_t height{};
    PluginUtil::get_video_size(&width, &height);
    if (width <= 0 || height <= 0) return;

    auto &frame = mge_context.frame;
    const bool resized = width != frame.width || height != frame.height;

    const auto sequence = PluginUtil::get_video_sequence();
    if (!resized && sequence && sequence == mge_context.video_sequence) return;

    frame.width = width;
    frame.height = height;
    make_frame_writable(frame, resized);
    PluginUtil::read_video(frame.buffer.get());
    mge_context.video_sequence = sequence;
    ++frame.revision;
}

HWND MGECompositor::hwnd()
{
    return mge_context.hwnd;
}

void MGECompositor::get_video_size(int32_t *width, int32_t *height)
{
    std::lock_guard lock(mge_context.frame_mutex);
    if (width)
    {
        *width = mge_context.frame.width;
    }
    if (height)
    {
        *height = mge_context.frame.height;
    }
}

void MGECompositor::copy_video(void *buffer)
{
    std::lock_guard lock(mge_context.frame_mutex);
    const auto &frame = mge_context.frame;
    if (!frame.buffer) return;
    memcpy(buffer, frame.buffer.get(), frame_size(frame));
}

void MGECompositor::load_screen(void *data)
{
    std::lock_guard lock(mge_context.frame_mutex);
    auto &frame = mge_context.frame;
    if (!frame.buffer) return;

    make_frame_writable(frame, false);
    memcpy(frame.buffer.get(), data, frame_size(frame));
    mge_context.video_sequence = PluginUtil::get_video_sequence();
    ++frame.revision;
}

static void prepare_read_back(ReadBack &read_back, const ID3D11Device *device, D2D1_SIZE_U size)
{
    auto &gpu = read_back.gpu;
    if (gpu.device.Get() != device) read_back = {};
    if (!gpu.context) create_pipeline(gpu);
    if (read_back.staging && size.width == read_back.size.width && size.height == read_back.size.height) return;

    read_back.staging.Reset();
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = texture_format;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    require_resource(gpu, gpu.device->CreateTexture2D(&desc, nullptr, &read_back.target), "Create read-back target");
    require_resource(gpu, gpu.device->CreateRenderTargetView(read_back.target.Get(), nullptr, &read_back.rtv),
        "Create read-back target view");
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    require_resource(gpu, gpu.device->CreateTexture2D(&desc, nullptr, &read_back.staging), "Create staging texture");
    read_back.size = size;
}

// Composes the latest game frame and the layers, and copies the result into a bottom-up buffer.
static void compose_and_read(
    ReadBack &read_back, std::span<const LuaLayer> layers, D2D1_SIZE_U size, std::uint8_t *buffer)
{
    auto &gpu = read_back.gpu;
    {
        MgeFrame frame;
        {
            std::lock_guard lock(mge_context.frame_mutex);
            frame = mge_context.frame;
        }
        upload_game(gpu, frame);
    }

    auto *context = gpu.context.Get();
    {
        std::lock_guard lock(MGECompositor::draw_mutex());
        constexpr float opaque_black[4]{0.0f, 0.0f, 0.0f, 1.0f};
        begin_scene(gpu, read_back.rtv.Get(), opaque_black, true);
        for (const auto &layer : layers) draw_layer(gpu, layer);
        end_scene(gpu);
        context->CopyResource(read_back.staging.Get(), read_back.target.Get());
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    require_resource(gpu, context->Map(read_back.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map staging texture");
    const size_t row_size = static_cast<size_t>(size.width) * 4;
    const auto *pixels = static_cast<const std::uint8_t *>(mapped.pData);
    for (size_t y = 0; y < size.height; ++y)
        std::memcpy(buffer + (size.height - 1 - y) * row_size, pixels + y * mapped.RowPitch, row_size);
    context->Unmap(read_back.staging.Get(), 0);
}

void MGECompositor::sync_and_read_back(void *buffer, int32_t width, int32_t height)
{
    update_screen();

    LuaThread::invoke([=] {
        const D2D1_SIZE_U size{static_cast<UINT32>(width), static_cast<UINT32>(height)};
        // Losing the device takes a second attempt, as the Lua visuals have to be redrawn with the new one.
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            const auto device = MGECompositor::device();
            // atupdatescreen might not have occurred for a long time. Outdated visuals are fine on screen, but not
            // here.
            LuaRendererManager::instance().draw(true);
            if (device != MGECompositor::device()) continue;

            try
            {
                prepare_read_back(mge_read_back, device.Get(), size);
                compose_and_read(mge_read_back, LuaRendererManager::instance().main_layers(device.Get()), size,
                    static_cast<std::uint8_t *>(buffer));
                return;
            }
            catch (const DeviceLost &error)
            {
                g_view_logger->warn("MGE {} failed ({:#x}), device removal reason {:#x}, recreating D3D11 device",
                    error.operation, static_cast<UINT>(error.error), static_cast<UINT>(error.reason));
                mge_read_back = {};
                replace_device(device.Get());
            }
        }
        g_view_logger->warn("MGE read-back failed, keeping the previous frame");
    });
}

void MGECompositor::release_read_back_resources()
{
    LuaThread::invoke([] { mge_read_back = {}; });
}
