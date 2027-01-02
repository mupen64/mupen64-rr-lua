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
#include "3DMath.hpp"
#include "CRC.hpp"
#include "RSP.hpp"
#include "convert.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <smmintrin.h>
#include <utility>

Renderer renderer;
SPDrawState render_sp;
DPDrawState render_dp;
VIInfo render_vi{320, 240};
std::array<u64, 512> render_tmem;

namespace
{
struct RenderDepthBuffer
{
    u32 address;
    bool cleared;
};

struct RenderVertex
{
    DrawVertex vertex;
    u8 clip;
    bool widescreenAdjusted2D;
};

struct RenderGeomState
{
    f32 modelView[32][4][4];
    f32 projection[4][4];
    f32 combined[4][4];
    u32 modelViewi;
    u32 stackSize;
    u32 billboard;
    u32 changed;
    bool frameHas3D;

    struct alignas(16)
    {
        f32 color[4];
        f32 direction[4];
    } lights[LIGHT_8 + 1];
    s32 numLights;

    RenderVertex vertices[80];
};

std::vector<RenderDepthBuffer> depth_buffers;
size_t current_depth_idx = SIZE_MAX;
RenderGeomState geom;
bool sprite_projection = false;
} // namespace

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

static RenderDepthBuffer *current_depth()
{
    return current_depth_idx < depth_buffers.size() ? &depth_buffers[current_depth_idx] : nullptr;
}

static RenderDepthBuffer *find_depth_buffer(u32 address)
{
    for (auto &buf : depth_buffers)
    {
        if (buf.address == address) return &buf;
    }
    return nullptr;
}

static void set_depth_buffer(u32 address)
{
    for (size_t i = 0; i < depth_buffers.size(); ++i)
    {
        if (depth_buffers[i].address == address)
        {
            current_depth_idx = i;
            return;
        }
    }
    current_depth_idx = depth_buffers.size();
    depth_buffers.push_back({address, true});
}

static void reset_depth_buffers()
{
    depth_buffers.clear();
    current_depth_idx = SIZE_MAX;
}

static void update_palette_crcs(u32 begin_word, u32 end_word)
{
    if (end_word <= 256) return;
    const u32 first_pal = (std::max(begin_word, 256u) - 256u) >> 4;
    const u32 last_pal = (std::min(end_word, 512u) - 1u - 256u) >> 4;
    for (u32 pal = first_pal; pal <= last_pal; ++pal)
    {
        render_dp.paletteCRC16[pal] = CRC_CalculatePalette(0xFFFFFFFF, &render_tmem[256 + (pal << 4)], 16);
    }
    render_dp.paletteCRC256 = CRC_Calculate(0xFFFFFFFF, render_dp.paletteCRC16, 64);
    render_dp.changed |= CHANGED_TILE;
}

static void apply_raw_light(u8 index, const DrawRawLight &light)
{
    if (index >= LIGHT_8) return;
    auto &dst = geom.lights[index];
    dst.color[0] = light.r * 0.0039215689f;
    dst.color[1] = light.g * 0.0039215689f;
    dst.color[2] = light.b * 0.0039215689f;
    dst.color[3] = 0.0f;
    const auto direction = _mm_set_ps(0.0f, light.z, light.y, light.x);
    _mm_store_ps(dst.direction, vec_normalize(direction));
}

static void apply_scissor_override()
{
    auto &scissor = render_dp.scissor;
    if (OGL.ignoreScissor && scissor.ulx == 0 && scissor.uly == 8 && scissor.lrx == 320 && scissor.lry == 232)
    {
        scissor.uly = 0;
        scissor.lry = 240;
    }
}

static void light_render_vertex(DrawVertex &vertex, f32 x, f32 y, f32 z)
{
    const auto num_lights = geom.numLights;
    const bool texgen = (render_sp.geometryMode & G_TEXTURE_GEN) != 0;
    const auto &ambient = geom.lights[num_lights];
    if (num_lights == 0 && !texgen)
    {
        vertex.r = ambient.color[0];
        vertex.g = ambient.color[1];
        vertex.b = ambient.color[2];
        return;
    }

    auto normal = vec_normalize(vec_transform(_mm_set_ps(0.0f, z, y, x), geom.modelView[geom.modelViewi]));
    auto color = _mm_load_ps(ambient.color);
    for (int i = 0; i < num_lights; ++i)
    {
        const auto &light = geom.lights[i];
        const auto intensity = _mm_max_ss(_mm_setzero_ps(), dot_product(normal, _mm_load_ps(light.direction)));
        color = _mm_add_ps(color, _mm_mul_ps(_mm_load_ps(light.color), broadcast_lane<0>(intensity)));
    }
    store_vec3(&vertex.r, color);

    if (texgen)
    {
        normal = vec_normalize(vec_transform(normal, geom.projection));
        const auto nx = _mm_cvtss_f32(normal);
        const auto ny = _mm_cvtss_f32(broadcast_lane<1>(normal));

        // NOTE: The default LookAt basis for SM64 maps S to Y and T to X.
        if (render_sp.geometryMode & G_TEXTURE_GEN_LINEAR)
        {
            vertex.s = acosf(ny) * 325.94931f;
            vertex.t = acosf(nx) * 325.94931f;
        }
        else
        {
            vertex.s = (ny + 1.0f) * 512.0f;
            vertex.t = (nx + 1.0f) * 512.0f;
        }
    }
}

static void process(const DrawTask &task, const DrawLoadVertices &cmd)
{
    if (geom.changed & CHANGED_MATRIX)
    {
        mat_mul(geom.combined, geom.projection, geom.modelView[geom.modelViewi]);
        geom.changed &= ~CHANGED_MATRIX;
    }

    const auto &m = geom.combined;
    const bool orthographic = m[0][3] == 0.0f && m[1][3] == 0.0f && m[2][3] == 0.0f && m[3][3] == 1.0f;
    if (!orthographic) geom.frameHas3D = true;

    const bool billboard = geom.billboard != 0;
    const bool depth_enabled = (render_sp.geometryMode & G_ZBUFFER) != 0;
    const bool lighting_enabled = (render_sp.geometryMode & G_LIGHTING) != 0;
    const bool background = orthographic && !depth_enabled && !geom.frameHas3D;
    const bool widescreen_2d = orthographic && !depth_enabled && !billboard;

    const auto *vertices = reinterpret_cast<const Vertex *>(task.bytes.data() + cmd.bytes_offset);

    static constexpr auto clip_flags = [] {
        std::array<u8, 64> flags{};
        for (unsigned i = 0; i < flags.size(); ++i)
        {
            if (i & 1)
                flags[i] |= CLIP_LEFT;
            else if (i & 8)
                flags[i] |= CLIP_RIGHT;
            if (i & 2)
                flags[i] |= CLIP_BOTTOM;
            else if (i & 16)
                flags[i] |= CLIP_TOP;
            if (i & 4)
                flags[i] |= CLIP_NEAR;
            else if (i & 32)
                flags[i] |= CLIP_FAR;
        }
        return flags;
    }();

    for (u32 i = 0; i < cmd.count; ++i)
    {
        const auto &src = vertices[i];
        auto &dst_slot = geom.vertices[cmd.v0 + i];
        auto &dst = dst_slot.vertex;

        dst.s = _FIXED2FLOAT(src.s, 5);
        dst.t = _FIXED2FLOAT(src.t, 5);
        dst.background = background;
        dst.fullscreen = false;
        dst_slot.widescreenAdjusted2D = widescreen_2d;

        const auto *abgr = reinterpret_cast<const u8 *>(&src.color);
        if (!lighting_enabled)
        {
            const auto color = _mm_cvtepu8_epi32(_mm_loadu_si32(abgr));
            const auto rgba = _mm_shuffle_epi32(color, _MM_SHUFFLE(0, 1, 2, 3));
            _mm_storeu_ps(&dst.r, _mm_mul_ps(_mm_cvtepi32_ps(rgba), _mm_set1_ps(0.0039215689f)));
        }
        else
        {
            dst.a = abgr[0] * 0.0039215689f;
            light_render_vertex(dst, static_cast<s8>(abgr[3]), static_cast<s8>(abgr[2]), static_cast<s8>(abgr[1]));
        }

        const auto packed = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(&src));
        const auto xyz = _mm_shufflelo_epi16(packed, _MM_SHUFFLE(2, 3, 0, 1));
        auto position = vert_transform(_mm_cvtepi32_ps(_mm_cvtepi16_epi32(xyz)), geom.combined);

        if (billboard)
        {
            const auto offset = (cmd.v0 + i) == 0 ? position : _mm_loadu_ps(&geom.vertices[0].vertex.x);
            position = _mm_add_ps(position, offset);
        }

        const auto w_lane = broadcast_lane<3>(position);
        const f32 w = _mm_cvtss_f32(w_lane);
        if (depth_enabled)
        {
            const auto neg_w_lane = _mm_xor_ps(w_lane, _mm_set1_ps(-0.0f));
            const auto below = _mm_movemask_ps(_mm_cmplt_ps(position, neg_w_lane)) & 7;
            const auto above = _mm_movemask_ps(_mm_cmpgt_ps(position, w_lane));
            auto clip = clip_flags[below | (above << 3)];
            if (w <= 0.0f)
                clip = (clip & (CLIP_LEFT | CLIP_RIGHT | CLIP_BOTTOM | CLIP_TOP)) | CLIP_NEAR | CLIP_BEHIND_EYE;
            dst_slot.clip = clip;
        }
        else
        {
            const f32 neg_w = -w;
            const f32 x = _mm_cvtss_f32(position);
            const f32 y = _mm_cvtss_f32(broadcast_lane<1>(position));
            const u8 x_clip = x < neg_w ? CLIP_LEFT : x > w ? CLIP_RIGHT : 0;
            const u8 y_clip = y < neg_w ? CLIP_BOTTOM : y > w ? CLIP_TOP : 0;
            dst_slot.clip = x_clip | y_clip | (w <= 0.0f ? CLIP_NEAR | CLIP_BEHIND_EYE : 0);

            const auto zw = _mm_unpacklo_ps(_mm_set_ss(neg_w), w_lane);
            position = _mm_movelh_ps(position, zw);
        }
        _mm_storeu_ps(&dst.x, position);
    }
}

static bool is_fullscreen(const RenderVertex &a, const RenderVertex &b, const RenderVertex &c, const DrawTask &task)
{
    if ((render_sp.geometryMode & G_ZBUFFER) || !a.widescreenAdjusted2D || !b.widescreenAdjusted2D ||
        !c.widescreenAdjusted2D)
        return false;

    const auto [left, right] = std::minmax({a.vertex.x, b.vertex.x, c.vertex.x});
    const auto [bottom, top] = std::minmax({a.vertex.y, b.vertex.y, c.vertex.y});
    const auto is_corner = [&](const DrawVertex &v) {
        return (v.x == left || v.x == right) && (v.y == bottom || v.y == top);
    };
    if (!is_corner(a.vertex) || !is_corner(b.vertex) || !is_corner(c.vertex)) return false;

    const auto &viewport = render_sp.viewport;
    constexpr float tolerance = 1.0f;
    const float visible_left = viewport.x + (std::max(left, -1.0f) + 1.0f) * viewport.width * 0.5f;
    const float visible_right = viewport.x + (std::min(right, 1.0f) + 1.0f) * viewport.width * 0.5f;
    const float visible_top = viewport.y + (1.0f - std::min(top, 1.0f)) * viewport.height * 0.5f;
    const float visible_bottom = viewport.y + (1.0f - std::max(bottom, -1.0f)) * viewport.height * 0.5f;
    return visible_left <= tolerance && visible_right >= task.width - tolerance && visible_top <= tolerance &&
           visible_bottom >= task.height - tolerance;
}

static DrawVertex interpolate(const DrawVertex &a, const DrawVertex &b)
{
    const f32 percent = (-a.w - a.z) / ((b.z - a.z) + (b.w - a.w));
    const auto between = [percent](f32 first, f32 second) { return first + percent * (second - first); };
    return {between(a.x, b.x), between(a.y, b.y), between(a.z, b.z), between(a.w, b.w), between(a.r, b.r),
        between(a.g, b.g), between(a.b, b.b), between(a.a, b.a), between(a.s, b.s), between(a.t, b.t),
        a.background && b.background, false};
}

static void emit_gl_triangle(DrawVertex a, DrawVertex b, DrawVertex c, bool fullscreen = false)
{
    a.fullscreen = b.fullscreen = c.fullscreen = fullscreen;
    std::array<DrawVertex, 3> tri{a, b, c};
    if (!sprite_projection)
    {
        for (auto &vertex : tri)
        {
            if (!(OGL.stretchBackgrounds && vertex.background) && !(vertex.fullscreen && OGL.stretchFullscreenRects))
                vertex.x *= OGL.widescreenScale;
        }
    }
    OGL_AddTriangle(tri.data());
}

static void submit_render_triangle(const DrawTask &task, u8 v0, u8 v1, u8 v2, DrawTriangleMode mode)
{
    const auto &a = geom.vertices[v0];
    const auto &b = geom.vertices[v1];
    const auto &c = geom.vertices[v2];
    const u8 clip = a.clip & b.clip & c.clip;
    if (clip & (CLIP_BOTTOM | CLIP_TOP | CLIP_FAR | CLIP_BEHIND_EYE)) return;

    const bool a_near = (a.clip & CLIP_NEAR) != 0;
    const bool b_near = (b.clip & CLIP_NEAR) != 0;
    const bool c_near = (c.clip & CLIP_NEAR) != 0;
    if (mode != DrawTriangleMode::ClampNearPlane || !(a_near || b_near || c_near))
    {
        const bool fullscreen = mode != DrawTriangleMode::Sprite && is_fullscreen(a, b, c, task);
        emit_gl_triangle(a.vertex, b.vertex, c.vertex, fullscreen);
    }
    else
    {
        const std::array vertices{&a, &b, &c};
        const std::array outside{a_near, b_near, c_near};
        std::array<DrawVertex, 4> clipped_vertices{}, near_vertices{};
        size_t clipped_count = 0, near_count = 0;
        const auto append_near = [&](DrawVertex vertex) {
            vertex.z = -vertex.w;
            near_vertices[near_count++] = vertex;
        };
        for (size_t i = 0; i < vertices.size(); ++i)
        {
            const size_t next = (i + 1) % vertices.size();
            if (outside[i] != outside[next])
            {
                const auto edge = interpolate(vertices[i]->vertex, vertices[next]->vertex);
                clipped_vertices[clipped_count++] = edge;
                append_near(edge);
            }
            if (!outside[next])
                clipped_vertices[clipped_count++] = vertices[next]->vertex;
            else
                append_near(vertices[next]->vertex);
        }

        emit_gl_triangle(clipped_vertices[0], clipped_vertices[1], clipped_vertices[2]);
        if (clipped_count == 4) emit_gl_triangle(clipped_vertices[0], clipped_vertices[2], clipped_vertices[3]);
        flush();
        glDisable(GL_POLYGON_OFFSET_FILL);
        emit_gl_triangle(near_vertices[0], near_vertices[1], near_vertices[2]);
        if (near_count == 4) emit_gl_triangle(near_vertices[0], near_vertices[2], near_vertices[3]);
        if (render_dp.otherMode.depthMode == ZMODE_DEC)
        {
            flush();
            glEnable(GL_POLYGON_OFFSET_FILL);
        }
    }

    if (clip & (CLIP_LEFT | CLIP_RIGHT)) return;
    if (auto *depth = current_depth()) depth->cleared = false;
}

static void process(const DrawTask &task, const DrawLoadTile &cmd)
{
    flush();
    Draw_ReplayTmemOp(cmd, task.bytes.data(), render_tmem.data());
    render_dp.changed |= CHANGED_TMEM;
}

static void process(const DrawTask &task, const DrawLoadBlock &cmd)
{
    flush();
    Draw_ReplayTmemOp(cmd, task.bytes.data(), render_tmem.data());
    render_dp.changed |= CHANGED_TMEM;
}

static void process(const DrawTask &task, const DrawLoadTLUT &cmd)
{
    flush();
    Draw_ReplayTmemOp(cmd, task.bytes.data(), render_tmem.data());
    render_dp.changed |= CHANGED_TMEM;
    update_palette_crcs(cmd.tmem, cmd.tmem + cmd.count);
}

static void process(const DrawTask &task, const DrawBackground &cmd)
{
    flush();
    if (cmd.size)
    {
        renderer.background_buf.resize(cmd.size);
        unswap_copy(
            const_cast<u8 *>(task.bytes.data() + cmd.bytes_offset + cmd.pad), renderer.background_buf.data(), cmd.size);
        renderer.background = renderer.background_buf;
    }
    else
        renderer.background = {};
    render_sp.changed |= CHANGED_TEXTURE;
}

static void process(const DrawTask &task, const DrawMatrixOp &cmd)
{
    gSP_ApplyMatrixOp(geom.modelView, geom.projection, geom.combined, geom.modelViewi, geom.stackSize, geom.changed,
        geom.billboard, cmd.kind, cmd.param, cmd.index_or_count, cmd.data, task.bytes.data());
}

static void process(const DrawLightOp &cmd)
{
    switch (cmd.kind)
    {
    case LightOpKind::Light:
        apply_raw_light(cmd.index, {cmd.r, cmd.g, cmd.b, cmd.x, cmd.y, cmd.z});
        break;
    case LightOpKind::LightColor:
        if (cmd.index < LIGHT_8)
        {
            auto &color = geom.lights[cmd.index].color;
            color[0] = cmd.r * 0.0039215689f;
            color[1] = cmd.g * 0.0039215689f;
            color[2] = cmd.b * 0.0039215689f;
        }
        break;
    case LightOpKind::NumLights:
        geom.numLights = cmd.index;
        break;
    }
}

static void process(const DrawModifyVertex &cmd)
{
    auto &v = geom.vertices[cmd.vtx].vertex;
    if (cmd.where == G_MWO_POINT_RGBA)
    {
        v.r = _SHIFTR(cmd.val, 24, 8) * 0.0039215689f;
        v.g = _SHIFTR(cmd.val, 16, 8) * 0.0039215689f;
        v.b = _SHIFTR(cmd.val, 8, 8) * 0.0039215689f;
        v.a = _SHIFTR(cmd.val, 0, 8) * 0.0039215689f;
    }
    else if (cmd.where == G_MWO_POINT_ST)
    {
        v.s = _FIXED2FLOAT(static_cast<s16>(_SHIFTR(cmd.val, 16, 16)), 5);
        v.t = _FIXED2FLOAT(static_cast<s16>(_SHIFTR(cmd.val, 0, 16)), 5);
    }
}

static void process(const DrawTask &task, const DrawTriRun &run)
{
    const auto *tris = task.triangles.data() + run.first;
    for (u32 i = 0; i < run.count; ++i)
    {
        const auto &t = tris[i];
        submit_render_triangle(task, t.v0, t.v1, t.v2, static_cast<DrawTriangleMode>(t.mode));
    }
}

static void process(const DrawTask &task, const DrawDMATriangles &cmd)
{
    const auto *tris = reinterpret_cast<const DKRTriangle *>(task.bytes.data() + cmd.bytes_offset);
    const u32 cull_front = renderer.cull_both ^ renderer.cull_back;
    for (u16 i = 0; i < cmd.count; ++i)
    {
        const auto &t = tris[i];
        u32 next_mode = render_sp.geometryMode & ~renderer.cull_both;
        if (!(t.flag & 0x40)) next_mode |= (render_sp.viewport.vscale[0] > 0) ? renderer.cull_back : cull_front;

        if (next_mode != render_sp.geometryMode)
        {
            flush();
            render_sp.geometryMode = next_mode;
            render_sp.changed |= CHANGED_GEOMETRYMODE;
        }

        if (t.v0 < 80 && t.v1 < 80 && t.v2 < 80)
        {
            geom.vertices[t.v0].vertex.s = _FIXED2FLOAT(t.s0, 5);
            geom.vertices[t.v0].vertex.t = _FIXED2FLOAT(t.t0, 5);
            geom.vertices[t.v1].vertex.s = _FIXED2FLOAT(t.s1, 5);
            geom.vertices[t.v1].vertex.t = _FIXED2FLOAT(t.t1, 5);
            geom.vertices[t.v2].vertex.s = _FIXED2FLOAT(t.s2, 5);
            geom.vertices[t.v2].vertex.t = _FIXED2FLOAT(t.t2, 5);
            submit_render_triangle(task, t.v0, t.v1, t.v2, DrawTriangleMode::Normal);
        }
    }
}

static void process(const DrawInputLine &line)
{
    flush();
    std::array<DrawVertex, 2> vertices{geom.vertices[line.v0].vertex, geom.vertices[line.v1].vertex};
    for (auto &vertex : vertices)
    {
        if (!(OGL.stretchBackgrounds && vertex.background)) vertex.x *= OGL.widescreenScale;
    }
    OGL_DrawLine(vertices.data(), line.width);
}

static void process(const DrawTask &task, const DrawSpriteQuad &cmd)
{
    flush();
    sprite_projection = true;
    OGL_SetOrthoProjection(0, render_vi.width, render_vi.height, 0, 0, 32767);
    DrawVertex quad[4];
    std::memcpy(quad, task.bytes.data() + cmd.bytes_offset, sizeof(quad));
    emit_gl_triangle(quad[0], quad[1], quad[2]);
    emit_gl_triangle(quad[0], quad[2], quad[3]);
    flush();
    sprite_projection = false;
    OGL_SetIdentityProjection();
    if (auto *depth = current_depth()) depth->cleared = false;
}

static void process(const DrawFillRect &cmd)
{
    flush();
    s32 ulx = cmd.ulx, uly = cmd.uly, lrx = cmd.lrx, lry = cmd.lry;
    if (render_dp.otherMode.cycleType == G_CYC_FILL)
    {
        lrx++;
        lry++;
    }
    else if (lry == uly)
        ++lry;

    const u32 fill_color = static_cast<u32>(render_dp.fillColor.r) | (static_cast<u32>(render_dp.fillColor.g) << 8) |
                           (static_cast<u32>(render_dp.fillColor.b) << 16) |
                           (static_cast<u32>(render_dp.fillColor.a) << 24);

    if (render_dp.depthImageAddress == render_dp.colorImageAddress ||
        (render_dp.otherMode.cycleType == G_CYC_FILL && fill_color == 0x01010100))
    {
        OGL_ClearDepthBuffer();
        if (auto *buf = find_depth_buffer(render_dp.colorImageAddress)) buf->cleared = true;
        return;
    }

    if (OGL.ignoreScissor && ulx == 0 && lrx == 320)
    {
        if ((uly == 0 && lry == 8) || (uly == 232 && lry == 240))
        {
            if (auto *depth = current_depth()) depth->cleared = false;
            return;
        }
        if (uly == 8 && lry == 232 && render_dp.otherMode.cycleType == G_CYC_FILL)
        {
            uly = 0;
            lry = 240;
        }
    }

    OGL_DrawRect(ulx, uly, lrx, lry,
        (render_dp.otherMode.cycleType == G_CYC_FILL) ? &render_dp.fillColor.r : &render_dp.blendColor.r);
    if (auto *depth = current_depth()) depth->cleared = false;
}

static void process(const DrawTask &task, const DrawTexRect &cmd)
{
    flush();
    DrawTexRectPayload rect;
    std::memcpy(&rect, task.bytes.data() + cmd.bytes_offset, sizeof(rect));

    f32 ulx = rect.ulx, uly = rect.uly, lrx = rect.lrx, lry = rect.lry;
    f32 s = rect.s, t = rect.t, dsdx = rect.dsdx, dtdy = rect.dtdy;
    if (render_dp.otherMode.cycleType == G_CYC_COPY)
    {
        dsdx = 1.0f;
        lrx += 1.0f;
        lry += 1.0f;
    }

    render_sp.textureTile[0] = &render_dp.tiles[rect.tile];
    render_sp.textureTile[1] = &render_dp.tiles[rect.tile < 7 ? rect.tile + 1 : rect.tile];

    const f32 width = lrx - ulx;
    const f32 height = lry - uly;
    f32 lrs = s + ((rect.flip ? height : width) - 1) * dsdx;
    f32 lrt = t + ((rect.flip ? width : height) - 1) * dtdy;

    if (render_dp.textureMode == TEXTUREMODE_NORMAL) render_dp.textureMode = TEXTUREMODE_TEXRECT;
    render_dp.texRect.width = static_cast<u32>(std::max(lrs, s) + dsdx);
    render_dp.texRect.height = static_cast<u32>(std::max(lrt, t) + dtdy);
    render_sp.changed |= CHANGED_TEXTURE;

    if (lrs < s)
    {
        std::swap(s, lrs);
        if (rect.flip)
            std::swap(uly, lry);
        else
            std::swap(ulx, lrx);
    }
    if (lrt < t)
    {
        std::swap(t, lrt);
        if (rect.flip)
            std::swap(ulx, lrx);
        else
            std::swap(uly, lry);
    }

    OGL_DrawTexturedRect(ulx, uly, lrx, lry, s, t, lrs, lrt, rect.flip);

    render_sp.textureTile[0] = &render_dp.tiles[render_sp.texture.tile];
    render_sp.textureTile[1] =
        &render_dp.tiles[render_sp.texture.tile < 7 ? render_sp.texture.tile + 1 : render_sp.texture.tile];
    render_sp.changed |= CHANGED_TEXTURE;

    if (auto *depth = current_depth()) depth->cleared = false;
}

static void process(const DrawSetDepthImage &cmd)
{
    flush();
    render_dp.depthImageAddress = cmd.address;
    set_depth_buffer(cmd.address);
    if (auto *depth = current_depth(); depth && depth->cleared) OGL_ClearDepthBuffer();
}

static void process(const DrawSetColorImage &cmd)
{
    render_dp.colorImageAddress = cmd.address;
}

static void process(const DrawTask &task, const DrawStateDelta &d)
{
    switch (d.kind)
    {
    case StateDeltaKind::OtherMode: {
        const u32 old_lut = render_dp.otherMode.textureLUT;
        const u32 old_filt = render_dp.otherMode.textureFilter;
        if (render_dp.otherMode.h == d.w0 && render_dp.otherMode.l == d.w1) return;
        flush();
        render_dp.otherMode.h = d.w0;
        render_dp.otherMode.l = d.w1;
        render_dp.changed |= CHANGED_RENDERMODE | CHANGED_CYCLETYPE | CHANGED_ALPHACOMPARE;
        if (render_dp.otherMode.textureLUT != old_lut || render_dp.otherMode.textureFilter != old_filt)
            render_dp.changed |= CHANGED_TILE;
        break;
    }
    case StateDeltaKind::Combine:
        if (render_dp.combine.muxs0 == d.w0 && render_dp.combine.muxs1 == d.w1) return;
        flush();
        render_dp.combine.muxs0 = d.w0;
        render_dp.combine.muxs1 = d.w1;
        render_dp.changed |= CHANGED_COMBINE;
        break;
    case StateDeltaKind::EnvColor:
        flush();
        render_dp.envColor.r = _SHIFTR(d.w0, 24, 8) * 0.0039215689f;
        render_dp.envColor.g = _SHIFTR(d.w0, 16, 8) * 0.0039215689f;
        render_dp.envColor.b = _SHIFTR(d.w0, 8, 8) * 0.0039215689f;
        render_dp.envColor.a = _SHIFTR(d.w0, 0, 8) * 0.0039215689f;
        render_dp.changed |= CHANGED_COMBINE_COLORS;
        break;
    case StateDeltaKind::BlendColor:
        flush();
        render_dp.blendColor.r = _SHIFTR(d.w0, 24, 8) * 0.0039215689f;
        render_dp.blendColor.g = _SHIFTR(d.w0, 16, 8) * 0.0039215689f;
        render_dp.blendColor.b = _SHIFTR(d.w0, 8, 8) * 0.0039215689f;
        render_dp.blendColor.a = _SHIFTR(d.w0, 0, 8) * 0.0039215689f;
        render_dp.changed |= CHANGED_ALPHACOMPARE;
        break;
    case StateDeltaKind::FogColor:
        flush();
        render_dp.fogColor.r = _SHIFTR(d.w0, 24, 8) * 0.0039215689f;
        render_dp.fogColor.g = _SHIFTR(d.w0, 16, 8) * 0.0039215689f;
        render_dp.fogColor.b = _SHIFTR(d.w0, 8, 8) * 0.0039215689f;
        render_dp.fogColor.a = _SHIFTR(d.w0, 0, 8) * 0.0039215689f;
        render_dp.changed |= CHANGED_FOGCOLOR;
        break;
    case StateDeltaKind::FillColor:
        render_dp.fillColor.r = _SHIFTR(d.w0, 11, 5) * 0.032258064f;
        render_dp.fillColor.g = _SHIFTR(d.w0, 6, 5) * 0.032258064f;
        render_dp.fillColor.b = _SHIFTR(d.w0, 1, 5) * 0.032258064f;
        render_dp.fillColor.a = _SHIFTR(d.w0, 0, 1);
        render_dp.fillColor.z = _SHIFTR(d.w0, 2, 14);
        render_dp.fillColor.dz = _SHIFTR(d.w0, 0, 2);
        break;
    case StateDeltaKind::PrimColor:
        flush();
        render_dp.primColor.m = d.w1;
        render_dp.primColor.l = d.u16_val * 0.0039215689f;
        render_dp.primColor.r = _SHIFTR(d.w0, 24, 8) * 0.0039215689f;
        render_dp.primColor.g = _SHIFTR(d.w0, 16, 8) * 0.0039215689f;
        render_dp.primColor.b = _SHIFTR(d.w0, 8, 8) * 0.0039215689f;
        render_dp.primColor.a = _SHIFTR(d.w0, 0, 8) * 0.0039215689f;
        render_dp.changed |= CHANGED_COMBINE_COLORS;
        break;
    case StateDeltaKind::PrimDepth:
        render_dp.primDepth.z =
            std::min(1.0f, std::max(0.0f, (_FIXED2FLOAT(d.u16_val, 15) - render_sp.viewport.vtrans[2]) /
                                              render_sp.viewport.vscale[2]));
        render_dp.primDepth.deltaZ = d.w0;
        break;
    case StateDeltaKind::GeometryMode:
        if (render_sp.geometryMode == d.w0) return;
        flush();
        render_sp.geometryMode = d.w0;
        render_sp.changed |= CHANGED_GEOMETRYMODE;
        break;
    case StateDeltaKind::FogFactor:
        flush();
        render_sp.fog.multiplier = static_cast<s16>(d.w0 >> 16);
        render_sp.fog.offset = static_cast<s16>(d.w0 & 0xFFFF);
        break;
    case StateDeltaKind::Texture:
        flush();
        render_sp.texture.scales = std::bit_cast<f32>(d.w0);
        render_sp.texture.scalet = std::bit_cast<f32>(d.w1);
        render_sp.texture.level = static_cast<s8>(d.u16_val >> 8);
        render_sp.texture.on = d.u16_val & 0xFF;
        render_sp.texture.tile = d.index;
        render_sp.textureTile[0] = &render_dp.tiles[d.index];
        render_sp.textureTile[1] = &render_dp.tiles[d.index < 7 ? d.index + 1 : d.index];
        render_sp.changed |= CHANGED_TEXTURE;
        break;
    case StateDeltaKind::TextureImage:
        render_dp.textureImage.format = d.index >> 4;
        render_dp.textureImage.size = d.index & 0xF;
        render_dp.textureImage.width = d.u16_val;
        render_dp.textureImage.address = d.w0;
        render_dp.textureImage.bpl = d.w1;
        break;
    case StateDeltaKind::Tile: {
        flush();
        auto &t = render_dp.tiles[d.index];
        t.format = _SHIFTR(d.w0, 21, 3);
        t.size = _SHIFTR(d.w0, 19, 2);
        t.line = _SHIFTR(d.w0, 9, 9);
        t.tmem = _SHIFTR(d.w0, 0, 9);
        t.palette = _SHIFTR(d.w1, 20, 4);
        t.cmt = _SHIFTR(d.w1, 18, 2);
        t.maskt = _SHIFTR(d.w1, 14, 4);
        t.shiftt = _SHIFTR(d.w1, 10, 4);
        t.cms = _SHIFTR(d.w1, 8, 2);
        t.masks = _SHIFTR(d.w1, 4, 4);
        t.shifts = _SHIFTR(d.w1, 0, 4);
        if (!t.masks) t.clamps = 1;
        if (!t.maskt) t.clampt = 1;
        render_dp.changed |= CHANGED_TILE;
        break;
    }
    case StateDeltaKind::TileSize: {
        flush();
        auto &t = render_dp.tiles[d.index];
        const u32 uls = _SHIFTR(d.w0, 12, 12);
        const u32 ult = _SHIFTR(d.w0, 0, 12);
        const u32 lrs = _SHIFTR(d.w1, 12, 12);
        const u32 lrt = _SHIFTR(d.w1, 0, 12);
        t.uls = _SHIFTR(uls, 2, 10);
        t.ult = _SHIFTR(ult, 2, 10);
        t.lrs = _SHIFTR(lrs, 2, 10);
        t.lrt = _SHIFTR(lrt, 2, 10);
        t.fuls = _FIXED2FLOAT(uls, 2);
        t.fult = _FIXED2FLOAT(ult, 2);
        t.flrs = _FIXED2FLOAT(lrs, 2);
        t.flrt = _FIXED2FLOAT(lrt, 2);
        render_dp.changed |= CHANGED_TILE;
        break;
    }
    case StateDeltaKind::TextureMode:
        if (render_dp.textureMode == d.w0) return;
        flush();
        render_dp.textureMode = d.w0;
        render_sp.changed |= CHANGED_TEXTURE;
        break;
    case StateDeltaKind::LoadType:
        flush();
        render_dp.loadTile = &render_dp.tiles[d.index];
        render_dp.loadType = d.w0;
        if (render_dp.textureMode != d.w1)
        {
            render_dp.textureMode = d.w1;
            render_sp.changed |= CHANGED_TEXTURE;
        }
        break;
    case StateDeltaKind::CullFlags:
        if (renderer.cull_both == d.w0 && renderer.cull_back == d.w1) return;
        flush();
        renderer.cull_both = d.w0;
        renderer.cull_back = d.w1;
        render_sp.changed |= CHANGED_GEOMETRYMODE;
        break;
    case StateDeltaKind::Scissor:
        flush();
        std::memcpy(&render_dp.scissor, task.bytes.data() + d.w0, sizeof(render_dp.scissor));
        apply_scissor_override();
        render_dp.changed |= CHANGED_SCISSOR;
        break;
    case StateDeltaKind::Viewport:
        flush();
        std::memcpy(&render_sp.viewport, task.bytes.data() + d.w0, sizeof(render_sp.viewport));
        render_sp.changed |= CHANGED_VIEWPORT;
        break;
    case StateDeltaKind::BgImage:
        flush();
        std::memcpy(&render_sp.bgImage, task.bytes.data() + d.w0, sizeof(render_sp.bgImage));
        render_sp.changed |= CHANGED_TEXTURE;
        break;
    case StateDeltaKind::Convert:
        flush();
        std::memcpy(&render_dp.convert, task.bytes.data() + d.w0, sizeof(render_dp.convert));
        render_dp.changed |= CHANGED_COMBINE_COLORS;
        break;
    case StateDeltaKind::KeyR:
        flush();
        render_dp.key.center.r = _SHIFTR(d.w0, 16, 8) * 0.0039215689f;
        render_dp.key.scale.r = _SHIFTR(d.w0, 0, 8) * 0.0039215689f;
        render_dp.key.width.r = d.w1 * 0.0039215689f;
        render_dp.changed |= CHANGED_COMBINE_COLORS;
        break;
    case StateDeltaKind::KeyGB:
        flush();
        render_dp.key.center.g = _SHIFTR(d.w0, 24, 8) * 0.0039215689f;
        render_dp.key.scale.g = _SHIFTR(d.w0, 16, 8) * 0.0039215689f;
        render_dp.key.width.g = _SHIFTR(d.w1, 16, 16) * 0.0039215689f;
        render_dp.key.center.b = _SHIFTR(d.w0, 8, 8) * 0.0039215689f;
        render_dp.key.scale.b = _SHIFTR(d.w0, 0, 8) * 0.0039215689f;
        render_dp.key.width.b = _SHIFTR(d.w1, 0, 16) * 0.0039215689f;
        render_dp.changed |= CHANGED_COMBINE_COLORS;
        break;
    }
}

static void Render_Task(const DrawTask &task, bool first)
{
    render_vi = {task.width, task.height};
    renderer.list_number = task.number;
    sprite_projection = false;
    OGL_UpdateScale();
    if (first && OGL.clear_override) OGL_ClearFramebuffer(GL_COLOR_BUFFER_BIT);

    // Initialize pipeline & geometry state from the task's self-contained initial snapshot.
    const auto &init = task.initial;
    static_cast<DPPipelineState &>(render_dp) = init.dp;
    render_dp.colorImageAddress = init.color_image_address;
    render_dp.depthImageAddress = init.depth_image_address;
    render_dp.loadTile = &render_dp.tiles[init.loadTile];
    static_cast<SPPipelineState &>(render_sp) = init.sp;
    render_sp.textureTile[0] = &render_dp.tiles[init.tile0];
    render_sp.textureTile[1] = &render_dp.tiles[init.tile1];
    renderer.cull_both = init.cull_both;
    renderer.cull_back = init.cull_back;
    apply_scissor_override();
    render_dp.changed = ~0u;
    render_sp.changed = ~0u;

    geom.modelViewi = 0;
    geom.stackSize = init.stackSize;
    geom.billboard = init.billboard;
    geom.changed = CHANGED_MATRIX;
    geom.frameHas3D = false;
    static constexpr f32 identity[4][4] = {
        {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};
    mat_cpy(geom.modelView[0], identity);
    mat_cpy(geom.projection, init.projection);
    geom.numLights = init.numLights;
    for (u8 i = 0; i < LIGHT_8; ++i) apply_raw_light(i, init.lights[i]);

    // Replay any cross-frame carryover TMEM state before executing the task's commands.
    if (task.has_initial_folded_tmem)
    {
        render_tmem = task.initial_folded_tmem;
        render_dp.changed |= CHANGED_TMEM;
        update_palette_crcs(256, 512);
    }
    for (const auto &op : task.initial_tmem_ops)
    {
        Draw_ReplayTmemOp(op, task.initial_tmem_bytes.data(), render_tmem.data());
        render_dp.changed |= CHANGED_TMEM;
        if (const auto *tlut = std::get_if<DrawLoadTLUT>(&op))
            update_palette_crcs(tlut->tmem, tlut->tmem + tlut->count);
    }

    for (const auto &command : task.commands)
    {
        std::visit(
            [&task](const auto &value) {
                if constexpr (requires { process(task, value); })
                    process(task, value);
                else
                    process(value);
            },
            command);
    }

    flush();
    renderer.background = {};
}

static void Render_Frame(const DrawFrame &frame)
{
    if (!OGL.context_initialized) return;
    // Later tasks may build on earlier ones (e.g. by sampling what they rendered), so all of them are replayed.
    for (size_t i = 0; i < frame.size(); ++i) Render_Task(*frame[i], i == 0);
}

bool Render_SendMessage(u32 command, void *pixels)
{
    std::future<bool> completed;
    {
        std::lock_guard lock(renderer.mutex);
        auto &message = renderer.messages.emplace_back(command, pixels);
        completed = message.completed.get_future();
    }
    renderer.msg_available.notify_one();
    return completed.get();
}

static void recycle(DrawTask *task)
{
    // Enough for a few graphics tasks per frame across the pending, published and rendering frames.
    constexpr size_t max_pooled = 8;
    std::lock_guard lock(renderer.pool_mutex);
    if (renderer.pool.size() < max_pooled)
        renderer.pool.emplace_back(task);
    else
        delete task;
}

void Render_Submit(DrawTask &task)
{
    std::unique_ptr<DrawTask> next;
    {
        std::lock_guard lock(renderer.pool_mutex);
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
    std::weak_ptr<const DrawFrame> rendered;
    // Whether the textures and shaders exist, which RENDER_STOP destroys while keeping the context.
    bool started = false;

    while (true)
    {
        auto message = [] {
            std::unique_lock lock(renderer.mutex);
            renderer.msg_available.wait(lock, [] { return !renderer.messages.empty(); });
            auto message = std::move(renderer.messages.front());
            renderer.messages.pop_front();
            return message;
        }();

        const auto command = message.command;
        if (command == RENDER_STOP)
        {
            rendered.reset();
            renderer.latest.store(nullptr);
            reset_depth_buffers();
            if (started) OGL_Stop();
            started = false;
            // There's no video without a ROM.
            OGL.width = 0;
            OGL.height = 0;
            message.completed.set_value(true);
            continue;
        }
        if (command == RENDER_CLOSE || command == RENDER_RESTART)
        {
            const bool stopped = !started;
            rendered.reset();
            reset_depth_buffers();
            if (OGL.context_initialized)
            {
                if (started) OGL_Stop();
                OGL_DestroyContext();
            }
            started = false;
            if (command == RENDER_CLOSE)
            {
                renderer.latest.store(nullptr);
                message.completed.set_value(true);
                return;
            }
            // The next RENDER_START creates a context with the new settings.
            if (stopped)
            {
                message.completed.set_value(true);
                continue;
            }
        }

        if (command == RENDER_START)
        {
            renderer.latest.store(nullptr);
            reset_depth_buffers();
        }
        if (command == RENDER_START || command == RENDER_RESTART)
        {
            started = OGL_Start();
            if (started)
            {
                OGL_ResizeWindow();
                ++renderer.sequence;
            }
            message.completed.set_value(OGL.context_initialized);
            continue;
        }
        if (!started)
        {
            message.completed.set_value(false);
            continue;
        }

        switch (command)
        {
        case RENDER_DESTROYTEXTURES:
            Combiner_Destroy();
            FrameBuffer_Destroy();
            TextureCache_Destroy();
            break;
        case RENDER_INITTEXTURES:
            FrameBuffer_Init();
            TextureCache_Init();
            Combiner_Init();
            render_sp.changed = render_dp.changed = 0xFFFFFFFF;
            break;
        case RENDER_READPIXELS: {
            const auto frame = renderer.latest.load();
            if (frame && frame != rendered.lock())
            {
                Render_Frame(*frame);
                rendered = frame;
            }
            OGL_ReadPixels(message.pixels);
            break;
        }
        case RENDER_BLACKOUT:
            renderer.latest.store(nullptr);
            reset_depth_buffers();
            OGL_ClearFramebuffer(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            break;
        default:
            break;
        }
        if (command != RENDER_READPIXELS) ++renderer.sequence;
        message.completed.set_value(true);
    }
}
