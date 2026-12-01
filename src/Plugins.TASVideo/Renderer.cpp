/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "Renderer.hpp"
#include "OpenGL.hpp"
#include "Combiner.hpp"
#include "FrameBuffer.hpp"
#include <algorithm>
#include <cstring>
#include <utility>

namespace
{
struct DrawTriangles
{
    u32 first, count;
};

using DrawCommand = std::variant<DrawUseState, DrawTmemWrite, DrawBackground, DrawControl, DrawTriangles, DrawLine,
    DrawRect, DrawTexturedRect>;

struct DrawList
{
    std::vector<DrawCommand> commands;
    std::vector<DrawVertex> vertices;
};
} // namespace

Renderer renderer;
SPDrawState renderSP;
gDPInfo renderDP;
VIInfo renderVI{320, 240};
std::array<u64, 512> renderTMEM;

Renderer::~Renderer()
{
    if (thread)
    {
        Render_SendMessage(RENDER_CLOSE);
        thread->join();
    }
}

static void flush()
{
    if (OGL.numTriangles) OGL_DrawTriangles();
}

template <typename T> static bool differs(const T &a, const T &b)
{
    return std::memcmp(&a, &b, sizeof(T)) != 0;
}

static const DrawPipelineState *currentState;

static void diff(const DrawPipelineState &previous, const DrawPipelineState &state, u32 &dpChanged, u32 &spChanged)
{
    const auto &a = previous.dp;
    const auto &b = state.dp;
    if (a.otherMode._u64 != b.otherMode._u64)
    {
        dpChanged |= CHANGED_RENDERMODE | CHANGED_CYCLETYPE | CHANGED_ALPHACOMPARE;
        if (a.otherMode.textureLUT != b.otherMode.textureLUT || a.otherMode.textureFilter != b.otherMode.textureFilter)
            dpChanged |= CHANGED_TILE;
    }
    if (a.combine.mux != b.combine.mux) dpChanged |= CHANGED_COMBINE;
    if (differs(a.tiles, b.tiles) || differs(a.paletteCRC16, b.paletteCRC16) || a.paletteCRC256 != b.paletteCRC256)
        dpChanged |= CHANGED_TILE;
    if (differs(a.fogColor, b.fogColor)) dpChanged |= CHANGED_FOGCOLOR;
    if (differs(a.blendColor, b.blendColor)) dpChanged |= CHANGED_ALPHACOMPARE;
    if (differs(a.envColor, b.envColor) || differs(a.primColor, b.primColor) || differs(a.key, b.key) ||
        differs(a.convert, b.convert))
        dpChanged |= CHANGED_COMBINE_COLORS;
    if (differs(a.scissor, b.scissor)) dpChanged |= CHANGED_SCISSOR;
    if (a.textureMode != b.textureMode || differs(a.texRect, b.texRect)) spChanged |= CHANGED_TEXTURE;

    const auto &c = previous.sp;
    const auto &d = state.sp;
    if (differs(c.texture, d.texture) || differs(c.bgImage, d.bgImage) || previous.tile0 != state.tile0 ||
        previous.tile1 != state.tile1)
        spChanged |= CHANGED_TEXTURE;
    if (differs(c.viewport, d.viewport)) spChanged |= CHANGED_VIEWPORT;
    if (c.geometryMode != d.geometryMode || previous.cullBoth != state.cullBoth || previous.cullBack != state.cullBack)
        spChanged |= CHANGED_GEOMETRYMODE;
}

static void process(const DrawPipelineState &state)
{
    const auto *previous = std::exchange(currentState, &state);
    u32 dpChanged = 0;
    u32 spChanged = 0;
    if (previous)
        diff(*previous, state, dpChanged, spChanged);
    else
        dpChanged = spChanged = ~0u;

    if (dpChanged || spChanged) flush();

    const bool tilesChanged = dpChanged & CHANGED_TILE;
    std::array<gDPTile, 8> tiles;
    if (!tilesChanged) std::ranges::copy(renderDP.tiles, tiles.begin());
    static_cast<DPPipelineState &>(renderDP) = state.dp;
    if (!tilesChanged) std::ranges::copy(tiles, renderDP.tiles);

    renderDP.loadTile = &renderDP.tiles[state.loadTile];
    renderSP.textureTile[0] = &renderDP.tiles[state.tile0];
    renderSP.textureTile[1] = &renderDP.tiles[state.tile1];
    static_cast<SPPipelineState &>(renderSP) = state.sp;
    renderer.cullBoth = state.cullBoth;
    renderer.cullBack = state.cullBack;
    auto &scissor = renderDP.scissor;
    if (OGL.ignoreScissor && scissor.ulx == 0 && scissor.uly == 8 && scissor.lrx == 320 && scissor.lry == 232)
    {
        scissor.uly = 0;
        scissor.lry = 240;
    }
    renderDP.changed |= dpChanged;
    renderSP.changed |= spChanged;
}
static void process(const DrawTask &task, const DrawTmemWrite &write)
{
    flush();
    std::copy_n(task.tmem.begin() + write.data, write.count, renderTMEM.begin() + write.offset);
    renderDP.changed |= CHANGED_TMEM;
}
static void process(const DrawTask &task, const DrawBackground &background)
{
    flush();
    renderer.background = std::span(task.bytes).subspan(background.offset, background.size);
    renderSP.changed |= CHANGED_TEXTURE;
}
static bool spriteProjection;
static void process(DrawControl control)
{
    flush();
    switch (control)
    {
    case DrawControl::ClearDepth:
        OGL_ClearDepthBuffer();
        break;
    case DrawControl::DisableOffset:
        glDisable(GL_POLYGON_OFFSET_FILL);
        break;
    case DrawControl::EnableOffset:
        glEnable(GL_POLYGON_OFFSET_FILL);
        break;
    case DrawControl::SpriteProjection:
        spriteProjection = true;
        OGL_SetOrthoProjection(0, renderVI.width, renderVI.height, 0, 0, 32767);
        break;
    case DrawControl::IdentityProjection:
        spriteProjection = false;
        OGL_SetIdentityProjection();
        break;
    }
}
static void process(const DrawList &list, const DrawTriangles &triangles)
{
    const bool scale2D = !spriteProjection;
    for (u32 i = 0; i < triangles.count; i += 3)
    {
        std::array<DrawVertex, 3> triangle;
        std::copy_n(list.vertices.begin() + triangles.first + i, 3, triangle.begin());
        for (auto &vertex : triangle)
            if (scale2D && !(OGL.stretchBackgrounds && vertex.background) &&
                !(vertex.fullscreen && OGL.stretchFullscreenRects))
                vertex.x *= OGL.widescreenScale;
        OGL_AddTriangle(triangle.data());
    }
}
static void process(const DrawList &list, const DrawLine &line)
{
    flush();
    std::array<DrawVertex, 2> vertices;
    std::copy_n(list.vertices.begin() + line.first, 2, vertices.begin());
    for (auto &vertex : vertices)
        if (!(OGL.stretchBackgrounds && vertex.background)) vertex.x *= OGL.widescreenScale;
    OGL_DrawLine(vertices.data(), line.width);
}
static void process(DrawRect rect)
{
    flush();
    if (OGL.ignoreScissor && rect.x0 == 0 && rect.x1 == 320)
    {
        if ((rect.y0 == 0 && rect.y1 == 8) || (rect.y0 == 232 && rect.y1 == 240)) return;
        if (rect.y0 == 8 && rect.y1 == 232 && renderDP.otherMode.cycleType == G_CYC_FILL)
        {
            rect.y0 = 0;
            rect.y1 = 240;
        }
    }
    OGL_DrawRect(rect.x0, rect.y0, rect.x1, rect.y1, rect.color.data());
}
static void process(const DrawTexturedRect &rect)
{
    flush();
    OGL_DrawTexturedRect(rect.x0, rect.y0, rect.x1, rect.y1, rect.s, rect.t, rect.lrs, rect.lrt, rect.flip);
}
static bool isFullscreen(const DrawInputVertex &a, const DrawInputVertex &b, const DrawInputVertex &c,
    const SPPipelineState &sp, const DrawTask &task)
{
    if ((sp.geometryMode & G_ZBUFFER) || !a.widescreenAdjusted2D || !b.widescreenAdjusted2D || !c.widescreenAdjusted2D)
        return false;

    const auto [left, right] = std::minmax({a.vertex.x, b.vertex.x, c.vertex.x});
    const auto [bottom, top] = std::minmax({a.vertex.y, b.vertex.y, c.vertex.y});
    const auto isCorner = [&](const DrawVertex &v) {
        return (v.x == left || v.x == right) && (v.y == bottom || v.y == top);
    };
    if (!isCorner(a.vertex) || !isCorner(b.vertex) || !isCorner(c.vertex)) return false;

    const auto &viewport = sp.viewport;
    constexpr float tolerance = 1.0f;
    const float visibleLeft = viewport.x + (std::max(left, -1.0f) + 1.0f) * viewport.width * 0.5f;
    const float visibleRight = viewport.x + (std::min(right, 1.0f) + 1.0f) * viewport.width * 0.5f;
    const float visibleTop = viewport.y + (1.0f - std::min(top, 1.0f)) * viewport.height * 0.5f;
    const float visibleBottom = viewport.y + (1.0f - std::max(bottom, -1.0f)) * viewport.height * 0.5f;
    return visibleLeft <= tolerance && visibleRight >= task.width - tolerance && visibleTop <= tolerance &&
           visibleBottom >= task.height - tolerance;
}

static DrawVertex interpolate(const DrawVertex &a, const DrawVertex &b)
{
    const f32 percent = (-a.w - a.z) / ((b.z - a.z) + (b.w - a.w));
    const auto between = [percent](f32 first, f32 second) { return first + percent * (second - first); };
    return {between(a.x, b.x), between(a.y, b.y), between(a.z, b.z), between(a.w, b.w), between(a.r, b.r),
        between(a.g, b.g), between(a.b, b.b), between(a.a, b.a), between(a.s, b.s), between(a.t, b.t),
        a.background && b.background, false};
}

static void appendTriangle(DrawList &list, DrawVertex a, DrawVertex b, DrawVertex c, bool fullscreen = false)
{
    const auto first = u32(list.vertices.size());
    a.fullscreen = b.fullscreen = c.fullscreen = fullscreen;
    list.vertices.push_back(a);
    list.vertices.push_back(b);
    list.vertices.push_back(c);
    if (auto *batch = list.commands.empty() ? nullptr : std::get_if<DrawTriangles>(&list.commands.back()))
        batch->count += 3;
    else
        list.commands.emplace_back(DrawTriangles{first, 3});
}

static void appendTriangle(
    DrawList &list, const DrawTask &task, const DrawInputTriangle &triangle, const DrawPipelineState &state)
{
    const auto vertices = std::span(task.vertices).subspan(triangle.first, 3);
    if (triangle.mode != DrawTriangleMode::ClampNearPlane ||
        std::ranges::none_of(vertices, [](const auto &v) { return v.zClip < 0.0f; }))
    {
        const auto &a = vertices[0];
        const auto &b = vertices[1];
        const auto &c = vertices[2];
        const bool fullscreen = triangle.mode != DrawTriangleMode::Sprite && isFullscreen(a, b, c, state.sp, task);
        appendTriangle(list, a.vertex, b.vertex, c.vertex, fullscreen);
        return;
    }

    std::array<DrawVertex, 4> clippedVertices{}, nearVertices{};
    size_t clippedCount = 0, nearCount = 0;
    const auto appendNear = [&](DrawVertex vertex) {
        vertex.z = -vertex.w;
        nearVertices[nearCount++] = vertex;
    };
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        const auto &a = vertices[i];
        const auto &b = vertices[(i + 1) % vertices.size()];
        if ((a.zClip < 0.0f && b.zClip >= 0.0f) || (a.zClip >= 0.0f && b.zClip < 0.0f))
        {
            const auto edge = interpolate(a.vertex, b.vertex);
            clippedVertices[clippedCount++] = edge;
            appendNear(edge);
        }
        if (b.zClip >= 0.0f && (a.zClip < 0.0f || a.zClip >= 0.0f))
            clippedVertices[clippedCount++] = b.vertex;
        else
            appendNear(b.vertex);
    }

    appendTriangle(list, clippedVertices[0], clippedVertices[1], clippedVertices[2]);
    if (clippedCount == 4) appendTriangle(list, clippedVertices[0], clippedVertices[2], clippedVertices[3]);
    list.commands.emplace_back(DrawControl::DisableOffset);
    appendTriangle(list, nearVertices[0], nearVertices[1], nearVertices[2]);
    if (nearCount == 4) appendTriangle(list, nearVertices[0], nearVertices[2], nearVertices[3]);
    if (state.dp.otherMode.depthMode == ZMODE_DEC) list.commands.emplace_back(DrawControl::EnableOffset);
}

static void Build_DrawList(const DrawTask &task, DrawList &list)
{
    list.commands.clear();
    list.vertices.clear();
    size_t stateIndex = 0;
    for (const auto &command : task.commands)
    {
        std::visit(
            [&](const auto &value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, DrawInputTriangle>)
                    appendTriangle(list, task, value, task.states[stateIndex]);
                else if constexpr (std::is_same_v<T, DrawLine>)
                {
                    const auto first = u32(list.vertices.size());
                    list.vertices.push_back(task.vertices[value.first].vertex);
                    list.vertices.push_back(task.vertices[value.first + 1].vertex);
                    list.commands.emplace_back(DrawLine{first, value.width});
                }
                else
                {
                    if constexpr (std::is_same_v<T, DrawUseState>) stateIndex = value.index;
                    list.commands.emplace_back(value);
                }
            },
            command);
    }
}

static void Render_List(const DrawTask &task, const DrawList &list, bool first)
{
    renderVI = {task.width, task.height};
    renderer.listNumber = task.number;
    currentState = nullptr;
    OGL_UpdateScale();
    if (first && OGL.clear_override) OGL_ClearFramebuffer(GL_COLOR_BUFFER_BIT);
    for (const auto &command : list.commands)
    {
        std::visit(
            [&task, &list](const auto &value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, DrawUseState>)
                    process(task.states[value.index]);
                else if constexpr (requires { process(task, value); })
                    process(task, value);
                else if constexpr (requires { process(list, value); })
                    process(list, value);
                else
                    process(value);
            },
            command);
    }
    flush();
    renderer.background = {};
}

static void Render_Frame(const DrawFrame &frame, DrawList &list)
{
    if (!OGL.context_initialized) return;
    // Later tasks may build on earlier ones (e.g. by sampling what they rendered), so all of them are replayed.
    for (size_t i = 0; i < frame.size(); ++i)
    {
        Build_DrawList(*frame[i], list);
        Render_List(*frame[i], list, i == 0);
    }
}

void Render_SendMessage(u32 command, void *pixels)
{
    std::future<void> completed;
    {
        std::lock_guard lock(renderer.mutex);
        auto &message = renderer.messages.emplace_back(command, pixels);
        completed = message.completed.get_future();
    }
    renderer.msg_available.notify_one();
    completed.wait();
}

static void recycle(DrawTask *task)
{
    // Enough for a few graphics tasks per frame across the pending, published and rendering frames.
    constexpr size_t max_pooled = 8;
    std::lock_guard lock(renderer.poolMutex);
    if (renderer.pool.size() < max_pooled)
        renderer.pool.emplace_back(task);
    else
        delete task;
}

void Render_Submit(DrawTask &task)
{
    std::unique_ptr<DrawTask> next;
    {
        std::lock_guard lock(renderer.poolMutex);
        if (!renderer.pool.empty())
        {
            next = std::move(renderer.pool.back());
            renderer.pool.pop_back();
        }
    }
    if (!next) next = std::make_unique<DrawTask>();

    std::swap(*next, task);
    renderer.pending.emplace_back(next.release(), recycle);

    constexpr size_t max_pending = 32;
    if (renderer.pending.size() >= max_pending) Render_VerticalInterrupt();
}

void Render_VerticalInterrupt()
{
    if (renderer.pending.empty()) return;
    renderer.latest.store(std::make_shared<const DrawFrame>(std::exchange(renderer.pending, {})));
    ++renderer.sequence;
}

void Render_ThreadProc()
{
    hqxInit();
    std::weak_ptr<const DrawFrame> rendered;
    DrawList list;

    while (true)
    {
        RenderMessage message;
        {
            std::unique_lock lock(renderer.mutex);
            renderer.msg_available.wait(lock, [] { return !renderer.messages.empty(); });
            message = std::move(renderer.messages.front());
            renderer.messages.pop_front();
        }

        const auto command = message.command;
        if (command == RENDER_CLOSE)
        {
            renderer.latest.store(nullptr);
            OGL_Stop();
            OGL_DestroyContext();
            message.completed.set_value();
            return;
        }

        switch (command)
        {
        case RENDER_START:
            renderer.latest.store(nullptr);
            OGL_Start();
            OGL_ResizeWindow();
            break;
        case RENDER_RESTART:
            rendered.reset();
            OGL_Stop();
            OGL_DestroyContext();
            OGL_Start();
            OGL_ResizeWindow();
            break;
        case RENDER_DESTROYTEXTURES:
            Combiner_Destroy();
            FrameBuffer_Destroy();
            TextureCache_Destroy();
            break;
        case RENDER_INITTEXTURES:
            FrameBuffer_Init();
            TextureCache_Init();
            Combiner_Init();
            renderSP.changed = renderDP.changed = 0xFFFFFFFF;
            break;
        case RENDER_READPIXELS: {
            const auto frame = renderer.latest.load();
            if (frame && frame != rendered.lock())
            {
                Render_Frame(*frame, list);
                rendered = frame;
            }
            OGL_ReadPixels(message.pixels);
            break;
        }
        case RENDER_BLACKOUT:
            renderer.latest.store(nullptr);
            OGL_ClearFramebuffer(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            break;
        default:
            break;
        }
        if (command != RENDER_READPIXELS) ++renderer.sequence;
        message.completed.set_value();
    }
}
