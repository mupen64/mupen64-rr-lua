/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "gSP.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <smmintrin.h>

#include "Common.hpp"
#include "N64.hpp"
#include "Types.hpp"
#include "RSP.hpp"
#include "GBI.hpp"
#include "gDP.hpp"
#include "3DMath.hpp"
#include "DrawList.hpp"
#include "S2DEX.hpp"
#include "DepthBuffer.hpp"

gSPInfo gSP;

f32 identityMatrix[4][4] = {
    {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};

void gSPLoadUcodeEx(u32 uc_start, u32 uc_dstart, u16 uc_dsize)
{
    RSP.PCi = 0;
    gSP.matrix.modelViewi = 0;
    gSP.changed |= CHANGED_MATRIX;
    gSP.status[0] = gSP.status[1] = gSP.status[2] = gSP.status[3] = 0;

    if ((((uc_start & 0x1FFFFFFF) + 4096) > RDRAMSize) ||
        (((uc_dstart & 0x1FFFFFFF) + std::max<u32>(2048, uc_dsize)) > RDRAMSize))
    {
        RSP.halt = TRUE;
        DebugMsg(L"// Attempting to load ucode out of invalid address\n");
        DebugMsg(L"gSPLoadUcodeEx( 0x%08X, 0x%08X, %i );\n", uc_start, uc_dstart, uc_dsize);
        return;
    }

    MicrocodeInfo *ucode = GBI_DetectMicrocode(uc_start, uc_dstart, uc_dsize);

    if (ucode->type != NONE)
        GBI_MakeCurrent(ucode);
    else
        RSP.halt = TRUE;

    DebugMsg(L"gSPLoadUcodeEx( 0x%08X, 0x%08X, %i );\n", uc_start, uc_dstart, uc_dsize);
}

void gSPCombineMatrices()
{
    mat_cpy(gSP.matrix.combined, gSP.matrix.projection);
    mat_mul(gSP.matrix.combined, gSP.matrix.modelView[gSP.matrix.modelViewi]);

    gSP.changed &= ~CHANGED_MATRIX;
}

struct VertexBatch
{
    bool billboard;
    bool depthEnabled;
    bool background;
    bool widescreenAdjusted2D;
    bool lightingEnabled;
    bool applyLighting;
};

static VertexBatch begin_vertex_batch(u32 first, u32 count)
{
    const bool recording = DrawList_IsRecording();
    if (recording) DrawList_VerticesChanged(first, count);
    if (gSP.changed & CHANGED_MATRIX) gSPCombineMatrices();

    const auto &m = gSP.matrix.combined;
    const bool orthographic = m[0][3] == 0.0f && m[1][3] == 0.0f && m[2][3] == 0.0f && m[3][3] == 1.0f;
    if (!orthographic) RSP.frameHas3D = true;

    const bool billboard = gSP.matrix.billboard;
    const bool depth_enabled = gSP.geometryMode & G_ZBUFFER;
    const bool lighting_enabled = gSP.geometryMode & G_LIGHTING;
    return {billboard, depth_enabled, orthographic && !depth_enabled && !RSP.frameHas3D,
        orthographic && !depth_enabled && !billboard, lighting_enabled, lighting_enabled && recording};
}

static void light_vertex(SPVertex &vertex, f32 x, f32 y, f32 z)
{
    const auto num_lights = gSP.numLights;
    const bool texgen = gSP.geometryMode & G_TEXTURE_GEN;
    const auto &ambient = gSP.lights[num_lights];
    if (num_lights == 0 && !texgen)
    {
        vertex.r = ambient.color[0];
        vertex.g = ambient.color[1];
        vertex.b = ambient.color[2];
        return;
    }

    auto normal = vec_normalize(vec_transform(_mm_set_ps(0.0f, z, y, x), gSP.matrix.modelView[gSP.matrix.modelViewi]));
    auto color = _mm_load_ps(ambient.color);
    for (int i = 0; i < num_lights; ++i)
    {
        const auto &light = gSP.lights[i];
        const auto intensity = _mm_max_ss(_mm_setzero_ps(), dot_product(normal, _mm_load_ps(light.direction)));
        color = _mm_add_ps(color, _mm_mul_ps(_mm_load_ps(light.color), broadcast_lane<0>(intensity)));
    }
    store_vec3(&vertex.r, color);

    if (texgen)
    {
        normal = vec_normalize(vec_transform(normal, gSP.matrix.projection));
        const auto nx = _mm_cvtss_f32(normal);
        const auto ny = _mm_cvtss_f32(broadcast_lane<1>(normal));

        if (gSP.geometryMode & G_TEXTURE_GEN_LINEAR)
        {
            vertex.s = acosf(nx) * 325.94931f;
            vertex.t = acosf(ny) * 325.94931f;
        }
        else
        {
            vertex.s = (nx + 1.0f) * 512.0f;
            vertex.t = (ny + 1.0f) * 512.0f;
        }
    }
}

template <bool DepthEnabled>
static inline void gSPProcessVertex(SPVertex &vertex, __m128 position, const VertexBatch &batch)
{
    position = vert_transform(position, gSP.matrix.combined);

    vertex.background = batch.background;
    vertex.widescreenAdjusted2D = batch.widescreenAdjusted2D;
    if (batch.billboard)
    {
        const auto offset = &vertex == &gSP.vertices[0] ? position : _mm_loadu_ps(&gSP.vertices[0].x);
        position = _mm_add_ps(position, offset);
    }

    const auto w_lane = broadcast_lane<3>(position);
    const f32 w = _mm_cvtss_f32(w_lane);
    if constexpr (DepthEnabled)
    {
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

        const auto neg_w_lane = _mm_xor_ps(w_lane, _mm_set1_ps(-0.0f));
        const auto below = _mm_movemask_ps(_mm_cmplt_ps(position, neg_w_lane)) & 7;
        // The w lane is compared with itself here and can never be greater.
        const auto above = _mm_movemask_ps(_mm_cmpgt_ps(position, w_lane));
        auto clip = clip_flags[below | (above << 3)];
        if (w <= 0.0f) clip = (clip & (CLIP_LEFT | CLIP_RIGHT | CLIP_BOTTOM | CLIP_TOP)) | CLIP_NEAR | CLIP_BEHIND_EYE;
        vertex.clip = clip;
    }
    else
    {
        const f32 neg_w = -w;
        const f32 x = _mm_cvtss_f32(position);
        const f32 y = _mm_cvtss_f32(broadcast_lane<1>(position));
        const u8 x_clip = x < neg_w ? CLIP_LEFT : x > w ? CLIP_RIGHT : 0;
        const u8 y_clip = y < neg_w ? CLIP_BOTTOM : y > w ? CLIP_TOP : 0;
        vertex.clip = x_clip | y_clip | (w <= 0.0f ? CLIP_NEAR | CLIP_BEHIND_EYE : 0);

        const auto zw = _mm_unpacklo_ps(_mm_set_ss(neg_w), w_lane);
        position = _mm_movelh_ps(position, zw);
    }
    _mm_storeu_ps(&vertex.x, position);
}

static void load_vertex_batch(u32 first, u32 count, const auto &load_vertex)
{
    const auto batch = begin_vertex_batch(first, count);
    const auto load = [&]<bool DepthEnabled>() {
        for (u32 i = 0; i < count; ++i)
        {
            auto &dst = gSP.vertices[first + i];
            const auto position = load_vertex(dst, i, batch);
            gSPProcessVertex<DepthEnabled>(dst, position, batch);
        }
    };

    if (batch.depthEnabled)
        load.template operator()<true>();
    else
        load.template operator()<false>();
}

void gSPNoOp()
{
    DebugMsg(L"gSPNoOp();\n");
}

void gSPMatrix(u32 matrix, u8 param)
{
    f32 mtx[4][4];
    u32 address = RSP_SegmentToPhysical(matrix);

    if (address + 64 > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load matrix from invalid address\n");
        DebugMsg(L"gSPMatrix( 0x%08X, %s | %s | %s );\n", matrix,
            (param & G_MTX_PROJECTION) ? "G_MTX_PROJECTION" : "G_MTX_MODELVIEW",
            (param & G_MTX_LOAD) ? "G_MTX_LOAD" : "G_MTX_MUL", (param & G_MTX_PUSH) ? "G_MTX_PUSH" : "G_MTX_NOPUSH");
        return;
    }

    RSP_LoadMatrix(mtx, address);

    if (param & G_MTX_PROJECTION)
    {
        if (param & G_MTX_LOAD)
            mat_cpy(gSP.matrix.projection, mtx);
        else
            mat_mul(gSP.matrix.projection, mtx);
    }
    else
    {
        if ((param & G_MTX_PUSH) && (gSP.matrix.modelViewi < (gSP.matrix.stackSize - 1)))
        {
            mat_cpy(gSP.matrix.modelView[gSP.matrix.modelViewi + 1], gSP.matrix.modelView[gSP.matrix.modelViewi]);
            gSP.matrix.modelViewi++;
        }
        else
        {
            DebugMsg(L"// Modelview stack overflow\n");
        }

        if (param & G_MTX_LOAD)
            mat_cpy(gSP.matrix.modelView[gSP.matrix.modelViewi], mtx);
        else
            mat_mul(gSP.matrix.modelView[gSP.matrix.modelViewi], mtx);
    }

    gSP.changed |= CHANGED_MATRIX;

    DebugMsg(L"// %12.6f %12.6f %12.6f %12.6f\n", mtx[0][0], mtx[0][1], mtx[0][2], mtx[0][3]);
    DebugMsg(L"// %12.6f %12.6f %12.6f %12.6f\n", mtx[1][0], mtx[1][1], mtx[1][2], mtx[1][3]);
    DebugMsg(L"// %12.6f %12.6f %12.6f %12.6f\n", mtx[2][0], mtx[2][1], mtx[2][2], mtx[2][3]);
    DebugMsg(L"// %12.6f %12.6f %12.6f %12.6f\n", mtx[3][0], mtx[3][1], mtx[3][2], mtx[3][3]);
    DebugMsg(L"gSPMatrix( 0x%08X, %s | %s | %s );\n", matrix,
        (param & G_MTX_PROJECTION) ? "G_MTX_PROJECTION" : "G_MTX_MODELVIEW",
        (param & G_MTX_LOAD) ? "G_MTX_LOAD" : "G_MTX_MUL", (param & G_MTX_PUSH) ? "G_MTX_PUSH" : "G_MTX_NOPUSH");
}

void gSPDMAMatrix(u32 matrix, u8 index, u8 multiply)
{
    f32 mtx[4][4];
    u32 address = gSP.DMAOffsets.mtx + RSP_SegmentToPhysical(matrix);

    if (address + 64 > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load matrix from invalid address\n");
        DebugMsg(L"gSPDMAMatrix( 0x%08X, %i, %s );\n", matrix, index, multiply ? "TRUE" : "FALSE");
        return;
    }

    RSP_LoadMatrix(mtx, address);

    gSP.matrix.modelViewi = index;

    if (multiply)
    {
        mat_cpy(gSP.matrix.modelView[gSP.matrix.modelViewi], gSP.matrix.modelView[0]);
        mat_mul(gSP.matrix.modelView[gSP.matrix.modelViewi], mtx);
    }
    else
        mat_cpy(gSP.matrix.modelView[gSP.matrix.modelViewi], mtx);

    mat_cpy(gSP.matrix.projection, identityMatrix);

    gSP.changed |= CHANGED_MATRIX;

    DebugMsg(L"// %12.6f %12.6f %12.6f %12.6f\n", mtx[0][0], mtx[0][1], mtx[0][2], mtx[0][3]);
    DebugMsg(L"// %12.6f %12.6f %12.6f %12.6f\n", mtx[1][0], mtx[1][1], mtx[1][2], mtx[1][3]);
    DebugMsg(L"// %12.6f %12.6f %12.6f %12.6f\n", mtx[2][0], mtx[2][1], mtx[2][2], mtx[2][3]);
    DebugMsg(L"// %12.6f %12.6f %12.6f %12.6f\n", mtx[3][0], mtx[3][1], mtx[3][2], mtx[3][3]);
    DebugMsg(L"gSPDMAMatrix( 0x%08X, %i, %s );\n", matrix, index, multiply ? "TRUE" : "FALSE");
}

void gSPViewport(u32 v)
{
    DrawList_StateChanged();
    u32 address = RSP_SegmentToPhysical(v);

    if ((address + 16) > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load viewport from invalid address\n");
        DebugMsg(L"gSPViewport( 0x%08X );\n", v);
        return;
    }

    gSP.viewport.vscale[0] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 2], 2);
    gSP.viewport.vscale[1] = _FIXED2FLOAT(*(s16 *)&RDRAM[address], 2);
    gSP.viewport.vscale[2] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 6], 10); // * 0.00097847357f;
    gSP.viewport.vscale[3] = *(s16 *)&RDRAM[address + 4];
    gSP.viewport.vtrans[0] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 10], 2);
    gSP.viewport.vtrans[1] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 8], 2);
    gSP.viewport.vtrans[2] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 14], 10); // * 0.00097847357f;
    gSP.viewport.vtrans[3] = *(s16 *)&RDRAM[address + 12];

    gSP.viewport.x = gSP.viewport.vtrans[0] - gSP.viewport.vscale[0];
    gSP.viewport.y = gSP.viewport.vtrans[1] - gSP.viewport.vscale[1];
    gSP.viewport.width = gSP.viewport.vscale[0] * 2;
    gSP.viewport.height = gSP.viewport.vscale[1] * 2;
    gSP.viewport.nearz = gSP.viewport.vtrans[2] - gSP.viewport.vscale[2];
    gSP.viewport.farz = (gSP.viewport.vtrans[2] + gSP.viewport.vscale[2]);

    gSP.changed |= CHANGED_VIEWPORT;

    DebugMsg(L"gSPViewport( 0x%08X );\n", v);
}

void gSPForceMatrix(u32 mptr)
{
    u32 address = RSP_SegmentToPhysical(mptr);

    if (address + 64 > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load from invalid address");
        DebugMsg(L"gSPForceMatrix( 0x%08X );\n", mptr);
        return;
    }

    RSP_LoadMatrix(gSP.matrix.combined, RSP_SegmentToPhysical(mptr));

    gSP.changed &= ~CHANGED_MATRIX;

    DebugMsg(L"gSPForceMatrix( 0x%08X );\n", mptr);
}

void gSPLight(u32 l, s32 n)
{
    n--;
    u32 address = RSP_SegmentToPhysical(l);

    if ((address + sizeof(Light)) > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load light from invalid address\n");
        DebugMsg(L"gSPLight( 0x%08X, LIGHT_%i );\n", l, n);
        return;
    }

    auto light = (Light *)&RDRAM[address];

    if (n >= 0 && n < LIGHT_8)
    {
        auto &dst = gSP.lights[n];
        dst.color[0] = light->r * 0.0039215689f;
        dst.color[1] = light->g * 0.0039215689f;
        dst.color[2] = light->b * 0.0039215689f;

        const auto direction = _mm_set_ps(0.0f, light->z, light->y, light->x);
        _mm_store_ps(dst.direction, vec_normalize(direction));
    }

    DebugMsg(L"// x = %2.6f    y = %2.6f    z = %2.6f\n", _FIXED2FLOAT(light->x, 7), _FIXED2FLOAT(light->y, 7),
        _FIXED2FLOAT(light->z, 7));
    DebugMsg(L"// r = %3i    g = %3i   b = %3i\n", light->r, light->g, light->b);
    DebugMsg(L"gSPLight( 0x%08X, LIGHT_%i );\n", l, n);
}

void gSPLookAt(u32 l)
{
}

static __m128 decode_vertex(SPVertex &dst, const auto *vertex, const u8 *abgr, const VertexBatch &batch)
{
    dst.s = _FIXED2FLOAT(vertex->s, 5);
    dst.t = _FIXED2FLOAT(vertex->t, 5);

    if (!batch.lightingEnabled)
    {
        const auto color = _mm_cvtepu8_epi32(_mm_loadu_si32(abgr));
        const auto rgba = _mm_shuffle_epi32(color, _MM_SHUFFLE(0, 1, 2, 3));
        _mm_storeu_ps(&dst.r, _mm_mul_ps(_mm_cvtepi32_ps(rgba), _mm_set1_ps(0.0039215689f)));
    }
    else
    {
        dst.a = abgr[0] * 0.0039215689f;
        if (batch.applyLighting)
            light_vertex(dst, static_cast<s8>(abgr[3]), static_cast<s8>(abgr[2]), static_cast<s8>(abgr[1]));
    }

    // Both vertex formats start with y, x, flag/index, z. The transform consumes only xyz.
    const auto packed = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(vertex));
    const auto xyz = _mm_shufflelo_epi16(packed, _MM_SHUFFLE(2, 3, 0, 1));
    return _mm_cvtepi32_ps(_mm_cvtepi16_epi32(xyz));
}

void gSPVertex(u32 v, u32 n, u32 v0)
{
    u32 address = RSP_SegmentToPhysical(v);

    if ((address + sizeof(Vertex) * n) > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load vertices from invalid address\n");
        DebugMsg(L"gSPVertex( 0x%08X, %i, %i );\n", v, n, v0);
        return;
    }

    const auto *vertices = reinterpret_cast<const Vertex *>(&RDRAM[address]);

    if (v0 < 80 && n < 80 - v0)
    {
        if (!n) return;
        load_vertex_batch(v0, n, [vertices](SPVertex &dst, u32 i, const VertexBatch &batch) {
            const auto *vertex = &vertices[i];
            dst.flag = vertex->flag;

            DebugMsg(L"// x = %6i    y = %6i    z = %6i \n", vertex->x, vertex->y, vertex->z);
            DebugMsg(L"// s = %5.5f    t = %5.5f    flag = %i \n", vertex->s, vertex->t, vertex->flag);

            if (batch.lightingEnabled)
            {
                DebugMsg(L"// nx = %2.6f    ny = %2.6f    nz = %2.6f\n", _FIXED2FLOAT(vertex->normal.x, 7),
                    _FIXED2FLOAT(vertex->normal.y, 7), _FIXED2FLOAT(vertex->normal.z, 7));
            }
            else
            {
                DebugMsg(L"// r = %3u    g = %3u    b = %3u    a = %3u\n", vertex->color.r, vertex->color.g,
                    vertex->color.b, vertex->color.a);
            }

            return decode_vertex(dst, vertex, reinterpret_cast<const u8 *>(&vertex->color), batch);
        });
    }
    else
        DebugMsg(L"// Attempting to load vertices past vertex buffer size\n");

    DebugMsg(L"gSPVertex( 0x%08X, %i, %i );\n", v, n, v0);
}

void gSPCIVertex(u32 v, u32 n, u32 v0)
{
    u32 address = RSP_SegmentToPhysical(v);

    if ((address + sizeof(PDVertex) * n) > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load vertices from invalid address\n");
        DebugMsg(L"gSPCIVertex( 0x%08X, %i, %i );\n", v, n, v0);
        return;
    }

    const auto *vertices = reinterpret_cast<const PDVertex *>(&RDRAM[address]);

    if (v0 < 80 && n < 80 - v0)
    {
        if (!n) return;
        load_vertex_batch(v0, n, [vertices](SPVertex &dst, u32 i, const VertexBatch &batch) {
            const auto *vertex = &vertices[i];
            dst.flag = 0;
            const u8 *color = &RDRAM[gSP.vertexColorBase + (vertex->ci & 0xff)];
            return decode_vertex(dst, vertex, color, batch);
        });
    }
    else
        DebugMsg(L"// Attempting to load vertices past vertex buffer size\n");

    DebugMsg(L"gSPCIVertex( 0x%08X, %i, %i );\n", v, n, v0);
}

void gSPDMAVertex(u32 v, u32 n, u32 v0)
{
    u32 address = gSP.DMAOffsets.vtx + RSP_SegmentToPhysical(v);

    if ((address + 10 * n) > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load vertices from invalid address\n");
        DebugMsg(L"gSPDMAVertex( 0x%08X, %i, %i );\n", v, n, v0);
        return;
    }

    if (v0 < 80 && n < 80 - v0)
    {
        if (!n) return;
        load_vertex_batch(v0, n, [address](SPVertex &dst, u32 i, const VertexBatch &batch) {
            const u32 src = address + 10 * i;

            dst.a = RDRAM[(src + 9) ^ 3] * 0.0039215689f;

            if (!batch.lightingEnabled)
            {
                dst.r = RDRAM[(src + 6) ^ 3] * 0.0039215689f;
                dst.g = RDRAM[(src + 7) ^ 3] * 0.0039215689f;
                dst.b = RDRAM[(src + 8) ^ 3] * 0.0039215689f;
            }
            else if (batch.applyLighting)
                light_vertex(
                    dst, *(s8 *)&RDRAM[(src + 6) ^ 3], *(s8 *)&RDRAM[(src + 7) ^ 3], *(s8 *)&RDRAM[(src + 8) ^ 3]);

            return _mm_set_ps(
                0.0f, *(s16 *)&RDRAM[(src + 4) ^ 2], *(s16 *)&RDRAM[(src + 2) ^ 2], *(s16 *)&RDRAM[src ^ 2]);
        });
    }
    else
        DebugMsg(L"// Attempting to load vertices past vertex buffer size\n");

    DebugMsg(L"gSPDMAVertex( 0x%08X, %i, %i );\n", v, n, v0);
}

void gSPDisplayList(u32 dl)
{
    u32 address = RSP_SegmentToPhysical(dl);

    if ((address + 8) > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load display list from invalid address\n");
        DebugMsg(L"gSPDisplayList( 0x%08X );\n", dl);
        return;
    }

    if (RSP.PCi < (GBI.PCStackSize - 1))
    {
        DebugMsg(L"\n");
        DebugMsg(L"gSPDisplayList( 0x%08X );\n", dl);
        RSP.PCi++;
        RSP.PC[RSP.PCi] = address;
    }
    else
    {
        DebugMsg(L"// PC stack overflow\n");
        DebugMsg(L"gSPDisplayList( 0x%08X );\n", dl);
    }
}

void gSPDMADisplayList(u32 dl, u32 n)
{
    if ((dl + (n << 3)) > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load display list from invalid address\n");
        DebugMsg(L"gSPDMADisplayList( 0x%08X, %i );\n", dl, n);
        return;
    }

    u32 curDL = RSP.PC[RSP.PCi];

    RSP.PC[RSP.PCi] = RSP_SegmentToPhysical(dl);

    while ((RSP.PC[RSP.PCi] - dl) < (n << 3))
    {
        if ((RSP.PC[RSP.PCi] + 8) > RDRAMSize)
        {
            DebugMsg(L"ATTEMPTING TO EXECUTE RSP COMMAND AT INVALID RDRAM LOCATION\n");
            break;
        }

        u32 w0 = *(u32 *)&RDRAM[RSP.PC[RSP.PCi]];
        u32 w1 = *(u32 *)&RDRAM[RSP.PC[RSP.PCi] + 4];

        DebugMsg(L"0x%08lX: CMD=0x%02lX W0=0x%08lX W1=0x%08lX\n", RSP.PC[RSP.PCi], _SHIFTR(w0, 24, 8), w0, w1);

        RSP.PC[RSP.PCi] += 8;

        GBI.cmd[_SHIFTR(w0, 24, 8)](w0, w1);
    }

    RSP.PC[RSP.PCi] = curDL;

    DebugMsg(L"gSPDMADisplayList( 0x%08X, %i );\n", dl, n);
}

void gSPBranchList(u32 dl)
{
    u32 address = RSP_SegmentToPhysical(dl);

    if ((address + 8) > RDRAMSize)
    {
        DebugMsg(L"// Attempting to branch to display list at invalid address\n");
        DebugMsg(L"gSPBranchList( 0x%08X );\n", dl);
        return;
    }

    DebugMsg(L"gSPBranchList( 0x%08X );\n", dl);

    RSP.PC[RSP.PCi] = address;
}

void gSPBranchLessZ(u32 branchdl, u32 vtx, f32 zval)
{
    u32 address = RSP_SegmentToPhysical(branchdl);

    if ((address + 8) > RDRAMSize)
    {
        DebugMsg(L"// Specified display list at invalid address\n");
        DebugMsg(L"gSPBranchLessZ( 0x%08X, %i, %i );\n", branchdl, vtx, zval);
        return;
    }

    if (gSP.vertices[vtx].z <= zval) RSP.PC[RSP.PCi] = address;

    DebugMsg(L"gSPBranchLessZ( 0x%08X, %i, %i );\n", branchdl, vtx, zval);
}

void gSPSetDMAOffsets(u32 mtxoffset, u32 vtxoffset)
{
    gSP.DMAOffsets.mtx = mtxoffset;
    gSP.DMAOffsets.vtx = vtxoffset;

    DebugMsg(L"gSPSetDMAOffsets( 0x%08X, 0x%08X );\n", mtxoffset, vtxoffset);
}

void gSPSetVertexColorBase(u32 base)
{
    gSP.vertexColorBase = RSP_SegmentToPhysical(base);

    DebugMsg(L"gSPSetVertexColorBase( 0x%08X );\n", base);
}

void gSPSprite2DBase(u32 base)
{
}

template <bool Recording> static void submit_triangle(s32 v0, s32 v1, s32 v2)
{
    auto *const depth = depthBuffer.current;
    if constexpr (!Recording)
    {
        if (!depth || !depth->cleared) return;
    }

    if (u32(v0) < 80 && u32(v1) < 80 && u32(v2) < 80)
    {
        const auto clip = gSP.vertices[v0].clip & gSP.vertices[v1].clip & gSP.vertices[v2].clip;
        if (clip & (CLIP_BOTTOM | CLIP_TOP | CLIP_FAR | CLIP_BEHIND_EYE)) return;

        if constexpr (Recording)
        {
            const auto mode = GBI.current->NoN ? DrawTriangleMode::ClampNearPlane : DrawTriangleMode::Normal;
            Draw_RecordTriangle(v0, v1, v2, mode);
        }

        if (clip & (CLIP_LEFT | CLIP_RIGHT)) return;
    }
    else
        DebugMsg(L"// Vertex index out of range\n");

    if (depth) depth->cleared = FALSE;
}

SPTriangleHandler gSPSelectTriangleHandler()
{
    return DrawList_IsRecording() ? submit_triangle<true> : submit_triangle<false>;
}

template <size_t Count> static void submit_triangles(const s32 (&triangles)[Count][3])
{
    const auto submit = [&]<bool Recording>() {
        for (const auto &v : triangles) submit_triangle<Recording>(v[0], v[1], v[2]);
    };

    if (DrawList_IsRecording())
        submit.template operator()<true>();
    else
        submit.template operator()<false>();
}

void gSP1Triangle(s32 v0, s32 v1, s32 v2, s32 flag)
{
    submit_triangles({{v0, v1, v2}});

    DebugMsg(L"gSP1Triangle( %i, %i, %i, %i );\n", v0, v1, v2, flag);
}

void gSP2Triangles(s32 v00, s32 v01, s32 v02, s32 flag0, s32 v10, s32 v11, s32 v12, s32 flag1)
{
    submit_triangles({{v00, v01, v02}, {v10, v11, v12}});

    DebugMsg(L"gSP2Triangles( %i, %i, %i, %i,\n", v00, v01, v02, flag0);
    DebugMsg(L"               %i, %i, %i, %i );\n", v10, v11, v12, flag1);
}

void gSP4Triangles(
    s32 v00, s32 v01, s32 v02, s32 v10, s32 v11, s32 v12, s32 v20, s32 v21, s32 v22, s32 v30, s32 v31, s32 v32)
{
    submit_triangles({{v00, v01, v02}, {v10, v11, v12}, {v20, v21, v22}, {v30, v31, v32}});

    DebugMsg(L"gSP4Triangles( %i, %i, %i,\n", v00, v01, v02);
    DebugMsg(L"               %i, %i, %i,\n", v10, v11, v12);
    DebugMsg(L"               %i, %i, %i,\n", v20, v21, v22);
    DebugMsg(L"               %i, %i, %i );\n", v30, v31, v32);
}

void gSPDMATriangles(u32 tris, u32 n)
{
    u32 address = RSP_SegmentToPhysical(tris);

    if (address + sizeof(DKRTriangle) * n > RDRAMSize)
    {
        DebugMsg(L"// Attempting to load triangles from invalid address\n");
        DebugMsg(L"gSPDMATriangles( 0x%08X, %i );\n");
        return;
    }

    auto triangles = (DKRTriangle *)&RDRAM[address];
    const auto submit = gSPSelectTriangleHandler();

    for (u32 i = 0; i < n; i++)
    {
        DrawList_StateChanged();
        gSP.geometryMode &= ~G_CULL_BOTH;

        if (!(triangles->flag & 0x40))
        {
            if (gSP.viewport.vscale[0] > 0)
                gSP.geometryMode |= G_CULL_BACK;
            else
                gSP.geometryMode |= G_CULL_FRONT;
        }
        gSP.changed |= CHANGED_GEOMETRYMODE;

        DrawList_VerticesChanged(triangles->v0);
        gSP.vertices[triangles->v0].s = _FIXED2FLOAT(triangles->s0, 5);
        gSP.vertices[triangles->v0].t = _FIXED2FLOAT(triangles->t0, 5);

        DrawList_VerticesChanged(triangles->v1);
        gSP.vertices[triangles->v1].s = _FIXED2FLOAT(triangles->s1, 5);
        gSP.vertices[triangles->v1].t = _FIXED2FLOAT(triangles->t1, 5);

        DrawList_VerticesChanged(triangles->v2);
        gSP.vertices[triangles->v2].s = _FIXED2FLOAT(triangles->s2, 5);
        gSP.vertices[triangles->v2].t = _FIXED2FLOAT(triangles->t2, 5);

        submit(triangles->v0, triangles->v1, triangles->v2);

        triangles++;
    }

    DebugMsg(L"gSPDMATriangles( 0x%08X, %i );\n", tris, n);
}

void gSP1Quadrangle(s32 v0, s32 v1, s32 v2, s32 v3)
{
    submit_triangles({{v0, v1, v2}, {v0, v2, v3}});

    DebugMsg(L"gSP1Quadrangle( %i, %i, %i, %i );\n", v0, v1, v2, v3);
}

bool gSPCullVertices(u32 v0, u32 vn)
{
    const u32 vertex_count = sizeof(gSP.vertices) / sizeof(gSP.vertices[0]);
    if (v0 >= vertex_count || vn >= vertex_count || v0 > vn) return FALSE;

    u8 common_clip = CLIP_LEFT | CLIP_RIGHT | CLIP_BOTTOM | CLIP_TOP | CLIP_NEAR | CLIP_FAR;
    for (u32 i = v0; i <= vn; ++i)
    {
        common_clip &= gSP.vertices[i].clip;
        if (!(common_clip & (CLIP_LEFT | CLIP_RIGHT)) || !(common_clip & (CLIP_BOTTOM | CLIP_TOP)) ||
            !(common_clip & (CLIP_NEAR | CLIP_FAR)))
            return FALSE;
    }
    return TRUE;
}

void gSPCullDisplayList(u32 v0, u32 vn)
{
    if (gSPCullVertices(v0, vn))
    {
        if (RSP.PCi > 0)
            RSP.PCi--;
        else
        {
            DebugMsg(L"// End of display list, halting execution\n");
            RSP.halt = TRUE;
        }
        DebugMsg(L"// Culling display list\n");
        DebugMsg(L"gSPCullDisplayList( %i, %i );\n\n", v0, vn);
    }
    else
    {
        DebugMsg(L"// Not culling display list\n");
        DebugMsg(L"gSPCullDisplayList( %i, %i );\n", v0, vn);
    }
}

void gSPPopMatrixN(u32 param, u32 num)
{
    if (gSP.matrix.modelViewi > num - 1)
    {
        gSP.matrix.modelViewi -= num;

        gSP.changed |= CHANGED_MATRIX;
    }
    else
        DebugMsg(L"// Attempting to pop matrix stack below 0\n");

    DebugMsg(L"gSPPopMatrixN( %s, %i );\n",
        (param == G_MTX_MODELVIEW)    ? "G_MTX_MODELVIEW"
        : (param == G_MTX_PROJECTION) ? "G_MTX_PROJECTION"
                                      : "G_MTX_INVALID",
        num);
}

void gSPPopMatrix(u32 param)
{
    if (gSP.matrix.modelViewi > 0)
    {
        gSP.matrix.modelViewi--;

        gSP.changed |= CHANGED_MATRIX;
    }
    else
        DebugMsg(L"// Attempting to pop matrix stack below 0\n");

    DebugMsg(L"gSPPopMatrix( %s );\n", (param == G_MTX_MODELVIEW)    ? "G_MTX_MODELVIEW"
                                       : (param == G_MTX_PROJECTION) ? "G_MTX_PROJECTION"
                                                                     : "G_MTX_INVALID");
}

void gSPSegment(s32 seg, s32 base)
{
    if (seg > 0xF)
    {
        DebugMsg(L"// Attempting to load address into invalid segment\n", SegmentText[seg], base);
        DebugMsg(L"gSPSegment( %s, 0x%08X );\n", SegmentText[seg], base);
        return;
    }

    if (base > RDRAMSize - 1)
    {
        DebugMsg(L"// Attempting to load invalid address into segment array\n", SegmentText[seg], base);
        DebugMsg(L"gSPSegment( %s, 0x%08X );\n", SegmentText[seg], base);
        return;
    }

    gSP.segment[seg] = base;

    DebugMsg(L"gSPSegment( %s, 0x%08X );\n", SegmentText[seg], base);
}

void gSPClipRatio(u32 r)
{
}

void gSPInsertMatrix(u32 where, u32 num)
{
    f32 fraction, integer;

    if (gSP.changed & CHANGED_MATRIX) gSPCombineMatrices();

    if ((where & 0x3) || (where > 0x3C))
    {
        DebugMsg(L"// Invalid matrix elements\n");
        DebugMsg(L"gSPInsertMatrix( 0x%02X, %i );\n", where, num);
        return;
    }

    if (where < 0x20)
    {
        fraction = modff(gSP.matrix.combined[0][where >> 1], &integer);
        gSP.matrix.combined[0][where >> 1] = (s16)_SHIFTR(num, 16, 16) + fabs(fraction);

        fraction = modff(gSP.matrix.combined[0][(where >> 1) + 1], &integer);
        gSP.matrix.combined[0][(where >> 1) + 1] = (s16)_SHIFTR(num, 0, 16) + fabs(fraction);
    }
    else
    {
        f32 newValue;

        fraction = modff(gSP.matrix.combined[0][(where - 0x20) >> 1], &integer);
        newValue = integer + _FIXED2FLOAT(_SHIFTR(num, 16, 16), 16);

        // Make sure the sign isn't lost
        if ((integer == 0.0f) && (fraction != 0.0f)) newValue = newValue * (fraction / fabs(fraction));

        gSP.matrix.combined[0][(where - 0x20) >> 1] = newValue;

        fraction = modff(gSP.matrix.combined[0][((where - 0x20) >> 1) + 1], &integer);
        newValue = integer + _FIXED2FLOAT(_SHIFTR(num, 0, 16), 16);

        // Make sure the sign isn't lost
        if ((integer == 0.0f) && (fraction != 0.0f)) newValue = newValue * (fraction / fabs(fraction));

        gSP.matrix.combined[0][((where - 0x20) >> 1) + 1] = newValue;
    }

    DebugMsg(L"gSPInsertMatrix( %s, %i );\n", MWOMatrixText[where >> 2], num);
}

void gSPModifyVertex(u32 vtx, u32 where, u32 val)
{
    switch (where)
    {
    case G_MWO_POINT_RGBA:
        DrawList_VerticesChanged(vtx);
        gSP.vertices[vtx].r = _SHIFTR(val, 24, 8) * 0.0039215689f;
        gSP.vertices[vtx].g = _SHIFTR(val, 16, 8) * 0.0039215689f;
        gSP.vertices[vtx].b = _SHIFTR(val, 8, 8) * 0.0039215689f;
        gSP.vertices[vtx].a = _SHIFTR(val, 0, 8) * 0.0039215689f;
        DebugMsg(L"gSPModifyVertex( %i, %s, 0x%08X );\n", vtx, MWOPointText[(where - 0x10) >> 2], val);
        break;
    case G_MWO_POINT_ST:
        DrawList_VerticesChanged(vtx);
        gSP.vertices[vtx].s = _FIXED2FLOAT((s16)_SHIFTR(val, 16, 16), 5);
        gSP.vertices[vtx].t = _FIXED2FLOAT((s16)_SHIFTR(val, 0, 16), 5);
        DebugMsg(L"gSPModifyVertex( %i, %s, 0x%08X );\n", vtx, MWOPointText[(where - 0x10) >> 2], val);
        break;
    case G_MWO_POINT_XYSCREEN:
        DebugMsg(L"gSPModifyVertex( %i, %s, 0x%08X );\n", vtx, MWOPointText[(where - 0x10) >> 2], val);
        break;
    case G_MWO_POINT_ZSCREEN:
        DebugMsg(L"gSPModifyVertex( %i, %s, 0x%08X );\n", vtx, MWOPointText[(where - 0x10) >> 2], val);
        break;
    }
}

void gSPNumLights(s32 n)
{
    if (n >= 0 && n <= LIGHT_8)
        gSP.numLights = n;
    else
        DebugMsg(L"// Setting an invalid number of lights\n");

    DebugMsg(L"gSPNumLights( %i );\n", n);
}

void gSPLightColor(u32 lightNum, u32 packedColor)
{
    lightNum--;

    if (lightNum < LIGHT_8)
    {
        auto &color = gSP.lights[lightNum].color;
        color[0] = _SHIFTR(packedColor, 24, 8) * 0.0039215689f;
        color[1] = _SHIFTR(packedColor, 16, 8) * 0.0039215689f;
        color[2] = _SHIFTR(packedColor, 8, 8) * 0.0039215689f;
    }
    DebugMsg(L"gSPLightColor( %i, 0x%08X );\n", lightNum, packedColor);
}

void gSPFogFactor(s16 fm, s16 fo)
{
    DrawList_StateChanged();
    gSP.fog.multiplier = fm;
    gSP.fog.offset = fo;

    gSP.changed |= CHANGED_FOGPOSITION;
    DebugMsg(L"gSPFogFactor( %i, %i );\n", fm, fo);
}

void gSPPerspNormalize(u16 scale)
{
    DebugMsg(L"gSPPerspNormalize( %i );\n", scale);
}

void gSPTexture(f32 sc, f32 tc, s32 level, s32 tile, s32 on)
{
    DrawList_StateChanged();
    gSP.texture.scales = sc;
    gSP.texture.scalet = tc;

    if (gSP.texture.scales == 0.0f) gSP.texture.scales = 1.0f;
    if (gSP.texture.scalet == 0.0f) gSP.texture.scalet = 1.0f;

    gSP.texture.level = level;
    gSP.texture.on = on;

    gSP.texture.tile = tile;
    gSP.textureTile[0] = &gDP.tiles[tile];
    gSP.textureTile[1] = &gDP.tiles[(tile < 7) ? (tile + 1) : tile];

    gSP.changed |= CHANGED_TEXTURE;

    DebugMsg(L"gSPTexture( %f, %f, %i, %i, %i );\n", sc, tc, level, tile, on);
}

void gSPEndDisplayList()
{
    if (RSP.PCi > 0)
        RSP.PCi--;
    else
    {
        DebugMsg(L"// End of display list, halting execution\n");
        RSP.halt = TRUE;
    }

    DebugMsg(L"gSPEndDisplayList();\n\n");
}

void gSPGeometryMode(u32 clear, u32 set)
{
    DrawList_StateChanged();
    gSP.geometryMode = (gSP.geometryMode & ~clear) | set;

    gSP.changed |= CHANGED_GEOMETRYMODE;

    DebugMsg(L"gSPGeometryMode( %s%s%s%s%s%s%s%s%s%s, %s%s%s%s%s%s%s%s%s%s );\n", clear & G_SHADE ? "G_SHADE | " : "",
        clear & G_LIGHTING ? "G_LIGHTING | " : "", clear & G_SHADING_SMOOTH ? "G_SHADING_SMOOTH | " : "",
        clear & G_ZBUFFER ? "G_ZBUFFER | " : "", clear & G_TEXTURE_GEN ? "G_TEXTURE_GEN | " : "",
        clear & G_TEXTURE_GEN_LINEAR ? "G_TEXTURE_GEN_LINEAR | " : "", clear & G_CULL_FRONT ? "G_CULL_FRONT | " : "",
        clear & G_CULL_BACK ? "G_CULL_BACK | " : "", clear & G_FOG ? "G_FOG | " : "",
        clear & G_CLIPPING ? "G_CLIPPING" : "", set & G_SHADE ? "G_SHADE | " : "",
        set & G_LIGHTING ? "G_LIGHTING | " : "", set & G_SHADING_SMOOTH ? "G_SHADING_SMOOTH | " : "",
        set & G_ZBUFFER ? "G_ZBUFFER | " : "", set & G_TEXTURE_GEN ? "G_TEXTURE_GEN | " : "",
        set & G_TEXTURE_GEN_LINEAR ? "G_TEXTURE_GEN_LINEAR | " : "", set & G_CULL_FRONT ? "G_CULL_FRONT | " : "",
        set & G_CULL_BACK ? "G_CULL_BACK | " : "", set & G_FOG ? "G_FOG | " : "", set & G_CLIPPING ? "G_CLIPPING" : "");
}

void gSPSetGeometryMode(u32 mode)
{
    DrawList_StateChanged();
    gSP.geometryMode |= mode;

    gSP.changed |= CHANGED_GEOMETRYMODE;
    DebugMsg(L"gSPSetGeometryMode( %s%s%s%s%s%s%s%s%s%s );\n", mode & G_SHADE ? "G_SHADE | " : "",
        mode & G_LIGHTING ? "G_LIGHTING | " : "", mode & G_SHADING_SMOOTH ? "G_SHADING_SMOOTH | " : "",
        mode & G_ZBUFFER ? "G_ZBUFFER | " : "", mode & G_TEXTURE_GEN ? "G_TEXTURE_GEN | " : "",
        mode & G_TEXTURE_GEN_LINEAR ? "G_TEXTURE_GEN_LINEAR | " : "", mode & G_CULL_FRONT ? "G_CULL_FRONT | " : "",
        mode & G_CULL_BACK ? "G_CULL_BACK | " : "", mode & G_FOG ? "G_FOG | " : "",
        mode & G_CLIPPING ? "G_CLIPPING" : "");
}

void gSPClearGeometryMode(u32 mode)
{
    DrawList_StateChanged();
    gSP.geometryMode &= ~mode;

    gSP.changed |= CHANGED_GEOMETRYMODE;

    DebugMsg(L"gSPClearGeometryMode( %s%s%s%s%s%s%s%s%s%s );\n", mode & G_SHADE ? "G_SHADE | " : "",
        mode & G_LIGHTING ? "G_LIGHTING | " : "", mode & G_SHADING_SMOOTH ? "G_SHADING_SMOOTH | " : "",
        mode & G_ZBUFFER ? "G_ZBUFFER | " : "", mode & G_TEXTURE_GEN ? "G_TEXTURE_GEN | " : "",
        mode & G_TEXTURE_GEN_LINEAR ? "G_TEXTURE_GEN_LINEAR | " : "", mode & G_CULL_FRONT ? "G_CULL_FRONT | " : "",
        mode & G_CULL_BACK ? "G_CULL_BACK | " : "", mode & G_FOG ? "G_FOG | " : "",
        mode & G_CLIPPING ? "G_CLIPPING" : "");
}

void gSPLine3D(s32 v0, s32 v1, s32 flag)
{
    Draw_Line(v0, v1, 1.5f);

    DebugMsg(L"gSPLine3D( %i, %i, %i );\n", v0, v1, flag);
}

void gSPLineW3D(s32 v0, s32 v1, s32 wd, s32 flag)
{
    Draw_Line(v0, v1, 1.5f + wd * 0.5f);
    DebugMsg(L"gSPLineW3D( %i, %i, %i, %i );\n", v0, v1, wd, flag);
}

void gSPBgRect1Cyc(u32 bg)
{
    u32 address = RSP_SegmentToPhysical(bg);
    auto objScaleBg = (uObjScaleBg *)&RDRAM[address];

    DrawList_StateChanged();
    gSP.bgImage.address = RSP_SegmentToPhysical(objScaleBg->imagePtr);
    gSP.bgImage.width = objScaleBg->imageW >> 2;
    gSP.bgImage.height = objScaleBg->imageH >> 2;
    gSP.bgImage.format = objScaleBg->imageFmt;
    gSP.bgImage.size = objScaleBg->imageSiz;
    gSP.bgImage.palette = objScaleBg->imagePal;
    gDP.textureMode = TEXTUREMODE_BGIMAGE;

    f32 imageX = _FIXED2FLOAT(objScaleBg->imageX, 5);
    f32 imageY = _FIXED2FLOAT(objScaleBg->imageY, 5);
    f32 imageW = objScaleBg->imageW >> 2;
    f32 imageH = objScaleBg->imageH >> 2;

    f32 frameX = _FIXED2FLOAT(objScaleBg->frameX, 2);
    f32 frameY = _FIXED2FLOAT(objScaleBg->frameY, 2);
    f32 frameW = _FIXED2FLOAT(objScaleBg->frameW, 2);
    f32 frameH = _FIXED2FLOAT(objScaleBg->frameH, 2);
    f32 scaleW = _FIXED2FLOAT(objScaleBg->scaleW, 10);
    f32 scaleH = _FIXED2FLOAT(objScaleBg->scaleH, 10);

    f32 frameX0 = frameX;
    f32 frameY0 = frameY;
    f32 frameS0 = imageX;
    f32 frameT0 = imageY;

    f32 frameX1 = frameX + std::min((imageW - imageX) / scaleW, frameW);
    f32 frameY1 = frameY + std::min((imageH - imageY) / scaleH, frameH);
    f32 frameS1 = imageX + std::min((imageW - imageX) * scaleW, frameW * scaleW);
    f32 frameT1 = imageY + std::min((imageH - imageY) * scaleH, frameH * scaleH);

    gDP.otherMode.cycleType = G_CYC_1CYCLE;
    gSPTexture(1.0f, 1.0f, 0, 0, TRUE);
    gDPTextureRectangle(frameX0, frameY0, frameX1 - 1, frameY1 - 1, 0, frameS0 - 1, frameT0 - 1, scaleW, scaleH);

    if ((frameX1 - frameX0) < frameW)
    {
        f32 frameX2 = frameW - (frameX1 - frameX0) + frameX1;
        gDPTextureRectangle(frameX1, frameY0, frameX2 - 1, frameY1 - 1, 0, 0, frameT0, scaleW, scaleH);
    }

    if ((frameY1 - frameY0) < frameH)
    {
        f32 frameY2 = frameH - (frameY1 - frameY0) + frameY1;
        gDPTextureRectangle(frameX0, frameY1, frameX1 - 1, frameY2 - 1, 0, frameS0, 0, scaleW, scaleH);
    }

    gDPTextureRectangle(0, 0, 319, 239, 0, 0, 0, scaleW, scaleH);
    /*	u32 line = (u32)(frameS1 - frameS0 + 1) << objScaleBg->imageSiz >> 4;
        u16 loadHeight;
        if (objScaleBg->imageFmt == G_IM_FMT_CI)
            loadHeight = 256 / line;
        else
            loadHeight = 512 / line;

        gDPSetTile( objScaleBg->imageFmt, objScaleBg->imageSiz, line, 0, 7, objScaleBg->imagePal, G_TX_CLAMP,
    G_TX_CLAMP, 0, 0, 0, 0 ); gDPSetTile( objScaleBg->imageFmt, objScaleBg->imageSiz, line, 0, 0, objScaleBg->imagePal,
    G_TX_CLAMP, G_TX_CLAMP, 0, 0, 0, 0 ); gDPSetTileSize( 0, 0, 0, frameS1 * 4, frameT1 * 4 ); gDPSetTextureImage(
    objScaleBg->imageFmt, objScaleBg->imageSiz, imageW, objScaleBg->imagePtr );

        gSPTexture( 1.0f, 1.0f, 0, 0, TRUE );

        for (u32 i = 0; i < frameT1 / loadHeight; i++)
        {
            //if (objScaleBg->imageLoad == G_BGLT_LOADTILE)
                gDPLoadTile( 7, frameS0 * 4, (frameT0 + loadHeight * i) * 4, frameS1 * 4, (frameT1 + loadHeight * (i +
    1) * 4 );
            //else
            //{
    //			gDPSetTextureImage( objScaleBg->imageFmt, objScaleBg->imageSiz, imageW, objScaleBg->imagePtr + (i +
    imageY) * (imageW << objScaleBg->imageSiz >> 1) + (imageX << objScaleBg->imageSiz >> 1) );
    //			gDPLoadBlock( 7, 0, 0, (loadHeight * frameW << objScaleBg->imageSiz >> 1) - 1, 0 );
    // 		}

            gDPTextureRectangle( frameX0, frameY0 + loadHeight * i,
                frameX1, frameY0 + loadHeight * (i + 1) - 1, 0, 0, 0, 4, 1 );
        }*/
}

void gSPBgRectCopy(u32 bg)
{
    u32 address = RSP_SegmentToPhysical(bg);
    auto objBg = (uObjBg *)&RDRAM[address];

    DrawList_StateChanged();
    gSP.bgImage.address = RSP_SegmentToPhysical(objBg->imagePtr);
    gSP.bgImage.width = objBg->imageW >> 2;
    gSP.bgImage.height = objBg->imageH >> 2;
    gSP.bgImage.format = objBg->imageFmt;
    gSP.bgImage.size = objBg->imageSiz;
    gSP.bgImage.palette = objBg->imagePal;
    gDP.textureMode = TEXTUREMODE_BGIMAGE;

    u16 imageX = objBg->imageX >> 5;
    u16 imageY = objBg->imageY >> 5;

    s16 frameX = objBg->frameX / 4;
    s16 frameY = objBg->frameY / 4;
    u16 frameW = objBg->frameW >> 2;
    u16 frameH = objBg->frameH >> 2;

    gSPTexture(1.0f, 1.0f, 0, 0, TRUE);

    gDPTextureRectangle(frameX, frameY, frameX + frameW - 1, frameY + frameH - 1, 0, imageX, imageY, 4, 1);
}

void gSPObjRectangle(u32 sp)
{
    u32 address = RSP_SegmentToPhysical(sp);
    auto objSprite = (uObjSprite *)&RDRAM[address];

    f32 scaleW = _FIXED2FLOAT(objSprite->scaleW, 10);
    f32 scaleH = _FIXED2FLOAT(objSprite->scaleH, 10);
    f32 objX = _FIXED2FLOAT(objSprite->objX, 2);
    f32 objY = _FIXED2FLOAT(objSprite->objY, 2);
    u32 imageW = objSprite->imageW >> 2;
    u32 imageH = objSprite->imageH >> 2;

    gDPTextureRectangle(objX, objY, objX + imageW / scaleW - 1, objY + imageH / scaleH - 1, 0, 0.0f, 0.0f,
        scaleW * (gDP.otherMode.cycleType == G_CYC_COPY ? 4.0f : 1.0f), scaleH);
}

void gSPObjLoadTxtr(u32 tx)
{
    u32 address = RSP_SegmentToPhysical(tx);
    auto objTxtr = (uObjTxtr *)&RDRAM[address];

    if ((gSP.status[objTxtr->block.sid >> 2] & objTxtr->block.mask) != objTxtr->block.flag)
    {
        switch (objTxtr->block.type)
        {
        case G_OBJLT_TXTRBLOCK:
            gDPSetTextureImage(0, 1, 0, objTxtr->block.image);
            gDPSetTile(0, 1, 0, objTxtr->block.tmem, 7, 0, 0, 0, 0, 0, 0, 0);
            gDPLoadBlock(7, 0, 0, ((objTxtr->block.tsize + 1) << 3) - 1, objTxtr->block.tline);
            break;
        case G_OBJLT_TXTRTILE:
            gDPSetTextureImage(0, 1, (objTxtr->tile.twidth + 1) << 1, objTxtr->tile.image);
            gDPSetTile(0, 1, (objTxtr->tile.twidth + 1) >> 2, objTxtr->tile.tmem, 7, 0, 0, 0, 0, 0, 0, 0);
            gDPLoadTile(
                7, 0, 0, (((objTxtr->tile.twidth + 1) << 1) - 1) << 2, (((objTxtr->tile.theight + 1) >> 2) - 1) << 2);
            break;
        case G_OBJLT_TLUT:
            gDPSetTextureImage(0, 2, 1, objTxtr->tlut.image);
            gDPSetTile(0, 2, 0, objTxtr->tlut.phead, 7, 0, 0, 0, 0, 0, 0, 0);
            gDPLoadTLUT(7, 0, 0, objTxtr->tlut.pnum << 2, 0);
            break;
        }
        gSP.status[objTxtr->block.sid >> 2] =
            (gSP.status[objTxtr->block.sid >> 2] & ~objTxtr->block.mask) | (objTxtr->block.flag & objTxtr->block.mask);
    }
}

void gSPObjSprite(u32 sp)
{
    u32 address = RSP_SegmentToPhysical(sp);
    auto objSprite = (uObjSprite *)&RDRAM[address];

    f32 scaleW = _FIXED2FLOAT(objSprite->scaleW, 10);
    f32 scaleH = _FIXED2FLOAT(objSprite->scaleH, 10);
    f32 objX = _FIXED2FLOAT(objSprite->objX, 2);
    f32 objY = _FIXED2FLOAT(objSprite->objY, 2);
    u32 imageW = objSprite->imageW >> 5;
    u32 imageH = objSprite->imageH >> 5;

    f32 x0 = objX;
    f32 y0 = objY;
    f32 x1 = objX + imageW / scaleW - 1;
    f32 y1 = objY + imageH / scaleH - 1;

    DrawList_VerticesChanged(0, 4);
    gSP.vertices[0].x = gSP.objMatrix.A * x0 + gSP.objMatrix.B * y0 + gSP.objMatrix.X;
    gSP.vertices[0].y = gSP.objMatrix.C * x0 + gSP.objMatrix.D * y0 + gSP.objMatrix.Y;
    gSP.vertices[0].z = 0.0f;
    gSP.vertices[0].w = 1.0f;
    gSP.vertices[0].s = 0.0f;
    gSP.vertices[0].t = 0.0f;

    gSP.vertices[1].x = gSP.objMatrix.A * x1 + gSP.objMatrix.B * y0 + gSP.objMatrix.X;
    gSP.vertices[1].y = gSP.objMatrix.C * x1 + gSP.objMatrix.D * y0 + gSP.objMatrix.Y;
    gSP.vertices[1].z = 0.0f;
    gSP.vertices[1].w = 1.0f;
    gSP.vertices[1].s = imageW - 1;
    gSP.vertices[1].t = 0.0f;

    gSP.vertices[2].x = gSP.objMatrix.A * x1 + gSP.objMatrix.B * y1 + gSP.objMatrix.X;
    gSP.vertices[2].y = gSP.objMatrix.C * x1 + gSP.objMatrix.D * y1 + gSP.objMatrix.Y;
    gSP.vertices[2].z = 0.0f;
    gSP.vertices[2].w = 1.0f;
    gSP.vertices[2].s = imageW - 1;
    gSP.vertices[2].t = imageH - 1;

    gSP.vertices[3].x = gSP.objMatrix.A * x0 + gSP.objMatrix.B * y1 + gSP.objMatrix.X;
    gSP.vertices[3].y = gSP.objMatrix.C * x0 + gSP.objMatrix.D * y1 + gSP.objMatrix.Y;
    gSP.vertices[3].z = 0.0f;
    gSP.vertices[3].w = 1.0f;
    gSP.vertices[3].s = 0;
    gSP.vertices[3].t = imageH - 1;

    gDPSetTile(objSprite->imageFmt, objSprite->imageSiz, objSprite->imageStride, objSprite->imageAdrs, 0,
        objSprite->imagePal, G_TX_CLAMP, G_TX_CLAMP, 0, 0, 0, 0);
    gDPSetTileSize(0, 0, 0, (imageW - 1) << 2, (imageH - 1) << 2);
    gSPTexture(1.0f, 1.0f, 0, 0, TRUE);

    if (DrawList_IsRecording())
    {
        Draw_Control(DrawControl::SpriteProjection);
        Draw_RecordTriangle(0, 1, 2, DrawTriangleMode::Sprite);
        Draw_RecordTriangle(0, 2, 3, DrawTriangleMode::Sprite);
        Draw_Control(DrawControl::IdentityProjection);
    }

    if (depthBuffer.current) depthBuffer.current->cleared = FALSE;
}

void gSPObjLoadTxSprite(u32 txsp)
{
    gSPObjLoadTxtr(txsp);
    gSPObjSprite(txsp + sizeof(uObjTxtr));
}

void gSPObjLoadTxRectR(u32 txsp)
{
    gSPObjLoadTxtr(txsp);
    //	gSPObjRectangleR( txsp + sizeof( uObjTxtr ) );
}

void gSPObjMatrix(u32 mtx)
{
    u32 address = RSP_SegmentToPhysical(mtx);
    auto objMtx = (uObjMtx *)&RDRAM[address];

    gSP.objMatrix.A = _FIXED2FLOAT(objMtx->A, 16);
    gSP.objMatrix.B = _FIXED2FLOAT(objMtx->B, 16);
    gSP.objMatrix.C = _FIXED2FLOAT(objMtx->C, 16);
    gSP.objMatrix.D = _FIXED2FLOAT(objMtx->D, 16);
    gSP.objMatrix.X = _FIXED2FLOAT(objMtx->X, 2);
    gSP.objMatrix.Y = _FIXED2FLOAT(objMtx->Y, 2);
    gSP.objMatrix.baseScaleX = _FIXED2FLOAT(objMtx->BaseScaleX, 10);
    gSP.objMatrix.baseScaleY = _FIXED2FLOAT(objMtx->BaseScaleY, 10);
}

void gSPObjSubMatrix(u32 mtx)
{
}
