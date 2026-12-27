/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "gSP.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <smmintrin.h>
#include <vector>

#include "Common.hpp"
#include "N64.hpp"
#include "Types.hpp"
#include "RSP.hpp"
#include "GBI.hpp"
#include "gDP.hpp"
#include "3DMath.hpp"
#include "DrawList.hpp"
#include "S2DEX.hpp"

gSPInfo gSP;

f32 identityMatrix[4][4] = {
    {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};

namespace
{
struct PendingMtxOp
{
    MatrixOpKind kind;
    u8 param;
    u16 index_or_count;
    u32 data;
    bool has_vtx_before;
};

enum class EmuSlotState : u8
{
    Materialized = 0,
    PendingOp = 1,
    SavedCombined = 2,
};

struct EmuVertexSlot
{
    s16 x, y, z;
    u8 depth_enabled;
    EmuSlotState state;
    u32 mtx_ref;
};

std::vector<PendingMtxOp> pending_mtx_ops;
std::vector<u8> pending_mtx_bytes;
std::vector<std::array<f32, 16>> saved_combined;
u32 applied_mtx_ops = 0;
bool vtx_loaded_at_current_op = false;
bool projection_pending = false;
EmuVertexSlot emu_slots[80];
} // namespace

static void apply_insert_matrix(f32 combined[4][4], u32 where, u32 num)
{
    if ((where & 0x3) || (where > 0x3C)) return;

    f32 fraction, integer;
    if (where < 0x20)
    {
        fraction = modff(combined[0][where >> 1], &integer);
        combined[0][where >> 1] = static_cast<s16>(_SHIFTR(num, 16, 16)) + fabsf(fraction);

        fraction = modff(combined[0][(where >> 1) + 1], &integer);
        combined[0][(where >> 1) + 1] = static_cast<s16>(_SHIFTR(num, 0, 16)) + fabsf(fraction);
    }
    else
    {
        f32 newValue;

        fraction = modff(combined[0][(where - 0x20) >> 1], &integer);
        newValue = integer + _FIXED2FLOAT(_SHIFTR(num, 16, 16), 16);
        if ((integer == 0.0f) && (fraction != 0.0f)) newValue = newValue * (fraction / fabsf(fraction));
        combined[0][(where - 0x20) >> 1] = newValue;

        fraction = modff(combined[0][((where - 0x20) >> 1) + 1], &integer);
        newValue = integer + _FIXED2FLOAT(_SHIFTR(num, 0, 16), 16);
        if ((integer == 0.0f) && (fraction != 0.0f)) newValue = newValue * (fraction / fabsf(fraction));
        combined[0][((where - 0x20) >> 1) + 1] = newValue;
    }
}

void gSP_ApplyMatrixOp(f32 modelView[32][4][4], f32 projection[4][4], f32 combined[4][4], u32 &modelViewi,
    u32 stackSize, u32 &changed, u32 &billboard, MatrixOpKind kind, u8 param, u16 index_or_count, u32 data,
    const u8 *bytes)
{
    switch (kind)
    {
    case MatrixOpKind::Matrix: {
        if (param & CANON_MTX_PROJECTION)
        {
            if (param & CANON_MTX_LOAD)
                RSP_DecodeMatrix(projection, bytes + data);
            else
            {
                f32 mtx[4][4];
                RSP_DecodeMatrix(mtx, bytes + data);
                mat_mul(projection, mtx);
            }
        }
        else
        {
            const bool push = (param & CANON_MTX_PUSH) && (modelViewi < (stackSize - 1));
            if (push)
            {
                if (!(param & CANON_MTX_LOAD)) mat_cpy(modelView[modelViewi + 1], modelView[modelViewi]);
                modelViewi++;
            }

            if (param & CANON_MTX_LOAD)
                RSP_DecodeMatrix(modelView[modelViewi], bytes + data);
            else
            {
                f32 mtx[4][4];
                RSP_DecodeMatrix(mtx, bytes + data);
                mat_mul(modelView[modelViewi], mtx);
            }
        }
        changed |= CHANGED_MATRIX;
        break;
    }
    case MatrixOpKind::DMAMatrix: {
        modelViewi = index_or_count;
        if (param)
        {
            f32 mtx[4][4];
            RSP_DecodeMatrix(mtx, bytes + data);
            mat_mul(modelView[modelViewi], modelView[0], mtx);
        }
        else
            RSP_DecodeMatrix(modelView[modelViewi], bytes + data);

        mat_cpy(projection, identityMatrix);
        changed |= CHANGED_MATRIX;
        break;
    }
    case MatrixOpKind::PopMatrix:
        if (modelViewi > index_or_count - 1)
        {
            modelViewi -= index_or_count;
            changed |= CHANGED_MATRIX;
        }
        break;
    case MatrixOpKind::ForceMatrix:
        RSP_DecodeMatrix(combined, bytes + data);
        changed &= ~CHANGED_MATRIX;
        break;
    case MatrixOpKind::SetModelViewIndex:
        modelViewi = index_or_count;
        changed |= CHANGED_MATRIX;
        break;
    case MatrixOpKind::SetBillboard:
        billboard = param;
        break;
    case MatrixOpKind::ResetModelView0:
        modelViewi = 0;
        changed |= CHANGED_MATRIX;
        break;
    case MatrixOpKind::InsertMatrix:
        if (changed & CHANGED_MATRIX)
        {
            mat_mul(combined, projection, modelView[modelViewi]);
            changed &= ~CHANGED_MATRIX;
        }
        apply_insert_matrix(combined, param, data);
        break;
    }
}

void gSPCombineMatrices()
{
    mat_mul(gSP.matrix.combined, gSP.matrix.projection, gSP.matrix.modelView[gSP.matrix.modelViewi]);
    gSP.changed &= ~CHANGED_MATRIX;
}

static void transform_emu_position(
    SPVertex &vertex, s16 x, s16 y, s16 z, bool depth_enabled, const f32 mtx[4][4], bool billboard)
{
    auto position = vert_transform(_mm_set_ps(0.0f, z, y, x), mtx);
    if (billboard)
    {
        const auto offset = &vertex == &gSP.vertices[0] ? position : _mm_loadu_ps(&gSP.vertices[0].x);
        position = _mm_add_ps(position, offset);
    }

    const auto w_lane = broadcast_lane<3>(position);
    const f32 w = _mm_cvtss_f32(w_lane);
    if (depth_enabled)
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
        const auto above = _mm_movemask_ps(_mm_cmpgt_ps(position, w_lane));
        auto clip = clip_flags[below | (above << 3)];
        if (w <= 0.0f) clip = (clip & (CLIP_LEFT | CLIP_RIGHT | CLIP_BOTTOM | CLIP_TOP)) | CLIP_NEAR | CLIP_BEHIND_EYE;
        vertex.clip = clip;
    }
    else
    {
        const f32 neg_w = -w;
        const f32 px = _mm_cvtss_f32(position);
        const f32 py = _mm_cvtss_f32(broadcast_lane<1>(position));
        const u8 x_clip = px < neg_w ? CLIP_LEFT : px > w ? CLIP_RIGHT : 0;
        const u8 y_clip = py < neg_w ? CLIP_BOTTOM : py > w ? CLIP_TOP : 0;
        vertex.clip = x_clip | y_clip | (w <= 0.0f ? CLIP_NEAR | CLIP_BEHIND_EYE : 0);

        const auto zw = _mm_unpacklo_ps(_mm_set_ss(neg_w), w_lane);
        position = _mm_movelh_ps(position, zw);
    }
    _mm_storeu_ps(&vertex.x, position);
}

static void save_dependent_slots(u32 boundary_op)
{
    bool any = false;
    for (u32 s = 0; s < 80; ++s)
    {
        if (emu_slots[s].state == EmuSlotState::PendingOp && emu_slots[s].mtx_ref == boundary_op)
        {
            any = true;
            break;
        }
    }
    if (!any) return;

    if (gSP.changed & CHANGED_MATRIX) gSPCombineMatrices();
    const u32 saved_id = static_cast<u32>(saved_combined.size());
    auto &dst = saved_combined.emplace_back();
    std::memcpy(dst.data(), gSP.matrix.combined, sizeof(dst));

    for (u32 s = 0; s < 80; ++s)
    {
        if (emu_slots[s].state == EmuSlotState::PendingOp && emu_slots[s].mtx_ref == boundary_op)
        {
            emu_slots[s].state = EmuSlotState::SavedCombined;
            emu_slots[s].mtx_ref = saved_id;
        }
    }
}

static void materialize_mtx_up_to(u32 target_op)
{
    while (applied_mtx_ops < target_op)
    {
        const auto &op = pending_mtx_ops[applied_mtx_ops];
        if (op.has_vtx_before) save_dependent_slots(applied_mtx_ops);
        gSP_ApplyMatrixOp(gSP.matrix.modelView, gSP.matrix.projection, gSP.matrix.combined, gSP.matrix.modelViewi,
            gSP.matrix.stackSize, gSP.changed, gSP.matrix.billboard, op.kind, op.param, op.index_or_count, op.data,
            pending_mtx_bytes.data());
        ++applied_mtx_ops;
    }
}

static void materialize_slot_range(u32 first, u32 last_inclusive)
{
    u32 max_op = applied_mtx_ops;
    bool need_any = false;
    for (u32 i = first; i <= last_inclusive; ++i)
    {
        if (emu_slots[i].state != EmuSlotState::Materialized)
        {
            need_any = true;
            if (emu_slots[i].state == EmuSlotState::PendingOp && emu_slots[i].mtx_ref > max_op)
                max_op = emu_slots[i].mtx_ref;
        }
    }
    if (!need_any) return;

    materialize_mtx_up_to(max_op);

    bool combined_ready = (gSP.changed & CHANGED_MATRIX) == 0;
    for (u32 i = first; i <= last_inclusive; ++i)
    {
        auto &slot = emu_slots[i];
        if (slot.state == EmuSlotState::Materialized) continue;

        const f32(*mtx)[4];
        if (slot.state == EmuSlotState::SavedCombined)
        {
            mtx = reinterpret_cast<const f32(*)[4]>(saved_combined[slot.mtx_ref].data());
        }
        else
        {
            if (!combined_ready)
            {
                gSPCombineMatrices();
                combined_ready = true;
            }
            mtx = gSP.matrix.combined;
        }

        transform_emu_position(gSP.vertices[i], slot.x, slot.y, slot.z, slot.depth_enabled != 0, mtx, false);
        slot.state = EmuSlotState::Materialized;
    }
}

static void enqueue_mtx_op(MatrixOpKind kind, u8 param, u16 index_or_count, u32 data, const u8 *raw64 = nullptr)
{
    u32 op_data = data;
    if (raw64)
    {
        op_data = static_cast<u32>(pending_mtx_bytes.size());
        pending_mtx_bytes.insert(pending_mtx_bytes.end(), raw64, raw64 + 64);
    }
    pending_mtx_ops.push_back({kind, param, index_or_count, op_data, vtx_loaded_at_current_op});
    vtx_loaded_at_current_op = false;
}

void gSP_ResetLazy()
{
    pending_mtx_ops.clear();
    pending_mtx_bytes.clear();
    saved_combined.clear();
    applied_mtx_ops = 0;
    vtx_loaded_at_current_op = false;
    projection_pending = false;
    std::memset(emu_slots, 0, sizeof(emu_slots));
}

void gSP_BeginTask()
{
    pending_mtx_ops.clear();
    pending_mtx_bytes.clear();
    saved_combined.clear();
    applied_mtx_ops = 0;
    vtx_loaded_at_current_op = false;
    projection_pending = false;
    std::memset(emu_slots, 0, sizeof(emu_slots));

    gSP.matrix.modelViewi = 0;
    gSP.changed |= CHANGED_MATRIX;
    mat_cpy(gSP.matrix.modelView[0], identityMatrix);
}

void gSP_EndTask()
{
    if (projection_pending)
    {
        while (applied_mtx_ops < pending_mtx_ops.size())
        {
            const auto &op = pending_mtx_ops[applied_mtx_ops++];
            if (op.kind == MatrixOpKind::Matrix && (op.param & CANON_MTX_PROJECTION))
            {
                gSP_ApplyMatrixOp(gSP.matrix.modelView, gSP.matrix.projection, gSP.matrix.combined,
                    gSP.matrix.modelViewi, gSP.matrix.stackSize, gSP.changed, gSP.matrix.billboard, op.kind, op.param,
                    op.index_or_count, op.data, pending_mtx_bytes.data());
            }
            else if (op.kind == MatrixOpKind::DMAMatrix)
            {
                mat_cpy(gSP.matrix.projection, identityMatrix);
                gSP.changed |= CHANGED_MATRIX;
            }
            else if (op.kind == MatrixOpKind::SetBillboard)
            {
                gSP.matrix.billboard = op.param;
            }
        }
    }
    pending_mtx_ops.clear();
    pending_mtx_bytes.clear();
    saved_combined.clear();
    applied_mtx_ops = 0;
    vtx_loaded_at_current_op = false;
    projection_pending = false;
}

void gSPLoadUcodeEx(u32 uc_start, u32 uc_dstart, u16 uc_dsize)
{
    RSP.PCi = 0;
    enqueue_mtx_op(MatrixOpKind::ResetModelView0, 0, 0, 0);
    Draw_MatrixOp(MatrixOpKind::ResetModelView0);
    gSP.status[0] = gSP.status[1] = gSP.status[2] = gSP.status[3] = 0;

    if ((((uc_start & 0x1FFFFFFF) + 4096) > RDRAMSize) ||
        (((uc_dstart & 0x1FFFFFFF) + std::max<u32>(2048, uc_dsize)) > RDRAMSize))
    {
        RSP.halt = TRUE;
        return;
    }

    MicrocodeInfo *ucode = GBI_DetectMicrocode(uc_start, uc_dstart, uc_dsize);

    if (ucode->type != NONE)
        GBI_MakeCurrent(ucode);
    else
        RSP.halt = TRUE;
}

void gSPNoOp()
{
}

void gSPMatrix(u32 matrix, u8 param)
{
    const u32 address = RSP_SegmentToPhysical(matrix);
    if (address + 64 > RDRAMSize) return;

    const u8 canon = ((param & G_MTX_PROJECTION) ? CANON_MTX_PROJECTION : 0) |
                     ((param & G_MTX_LOAD) ? CANON_MTX_LOAD : 0) | ((param & G_MTX_PUSH) ? CANON_MTX_PUSH : 0);
    if (canon & CANON_MTX_PROJECTION) projection_pending = true;

    const u8 *raw64 = RDRAM + address;
    enqueue_mtx_op(MatrixOpKind::Matrix, canon, 0, 0, raw64);
    Draw_MatrixBytes(MatrixOpKind::Matrix, canon, 0, raw64);
}

void gSPDMAMatrix(u32 matrix, u8 index, u8 multiply)
{
    const u32 address = gSP.DMAOffsets.mtx + RSP_SegmentToPhysical(matrix);
    if (address + 64 > RDRAMSize) return;

    projection_pending = true;
    const u8 *raw64 = RDRAM + address;
    enqueue_mtx_op(MatrixOpKind::DMAMatrix, multiply, index, 0, raw64);
    Draw_MatrixBytes(MatrixOpKind::DMAMatrix, multiply, index, raw64);
}

void gSPViewport(u32 v, bool f3dex3)
{
    const u32 address = RSP_SegmentToPhysical(v);
    if ((address + 16) > RDRAMSize) return;

    gSP.viewport.vscale[0] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 2], 2);
    gSP.viewport.vscale[1] = _FIXED2FLOAT(*(s16 *)&RDRAM[address], 2);
    gSP.viewport.vscale[2] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 6], 10);
    gSP.viewport.vscale[3] = *(s16 *)&RDRAM[address + 4];
    gSP.viewport.vtrans[0] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 10], 2);
    gSP.viewport.vtrans[1] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 8], 2);
    gSP.viewport.vtrans[2] = _FIXED2FLOAT(*(s16 *)&RDRAM[address + 14], 10);
    gSP.viewport.vtrans[3] = *(s16 *)&RDRAM[address + 12];

    if (f3dex3)
    {
        gSP.viewport.vscale[1] = -gSP.viewport.vscale[1];
        gSP.viewport.vscale[2] /= 32.0f;
        gSP.viewport.vtrans[2] /= 32.0f;
    }

    gSP.viewport.x = gSP.viewport.vtrans[0] - gSP.viewport.vscale[0];
    gSP.viewport.y = gSP.viewport.vtrans[1] - gSP.viewport.vscale[1];
    gSP.viewport.width = gSP.viewport.vscale[0] * 2;
    gSP.viewport.height = gSP.viewport.vscale[1] * 2;
    gSP.viewport.nearz = gSP.viewport.vtrans[2] - gSP.viewport.vscale[2];
    gSP.viewport.farz = gSP.viewport.vtrans[2] + gSP.viewport.vscale[2];

    gSP.changed |= CHANGED_VIEWPORT;
    Draw_StateBlob(StateDeltaKind::Viewport, &gSP.viewport, sizeof(gSP.viewport));
}

void gSPForceMatrix(u32 mptr)
{
    const u32 address = RSP_SegmentToPhysical(mptr);
    if (address + 64 > RDRAMSize) return;

    const u8 *raw64 = RDRAM + address;
    enqueue_mtx_op(MatrixOpKind::ForceMatrix, 0, 0, 0, raw64);
    Draw_MatrixBytes(MatrixOpKind::ForceMatrix, 0, 0, raw64);
}

void gSPSetBillboard(u32 billboard)
{
    projection_pending = true;
    enqueue_mtx_op(MatrixOpKind::SetBillboard, static_cast<u8>(billboard), 0, 0);
    Draw_MatrixOp(MatrixOpKind::SetBillboard, static_cast<u8>(billboard));
}

void gSPSetModelViewIndex(u32 index)
{
    enqueue_mtx_op(MatrixOpKind::SetModelViewIndex, 0, static_cast<u16>(index), 0);
    Draw_MatrixOp(MatrixOpKind::SetModelViewIndex, 0, static_cast<u16>(index));
}

void gSPLight(u32 l, s32 n)
{
    n--;
    const u32 address = RSP_SegmentToPhysical(l);
    if ((address + sizeof(Light)) > RDRAMSize) return;

    if (n >= 0 && n < LIGHT_8)
    {
        const auto *light = reinterpret_cast<const Light *>(&RDRAM[address]);
        g_raw_lights[n] = {light->r, light->g, light->b, light->x, light->y, light->z};
        Draw_LightOp(
            LightOpKind::Light, static_cast<u8>(n), light->r, light->g, light->b, light->x, light->y, light->z);
    }
}

void gSPLookAt(u32 l)
{
}

static bool is_billboard_active()
{
    // If SetBillboard ops are pending, materialize to observe exact billboard flag (only used by DKR).
    if (gSP.matrix.billboard) return true;
    for (u32 i = applied_mtx_ops; i < pending_mtx_ops.size(); ++i)
        if (pending_mtx_ops[i].kind == MatrixOpKind::SetBillboard) return true;
    return false;
}

static void record_emu_vertex_positions(u32 v0, u32 n, const Vertex *vertices)
{
    const u8 depth_enabled = (gSP.geometryMode & G_ZBUFFER) ? 1 : 0;
    if (is_billboard_active()) [[unlikely]]
    {
        materialize_mtx_up_to(static_cast<u32>(pending_mtx_ops.size()));
        if (gSP.matrix.billboard)
        {
            if (gSP.changed & CHANGED_MATRIX) gSPCombineMatrices();
            if (v0 != 0 && emu_slots[0].state != EmuSlotState::Materialized) materialize_slot_range(0, 0);
            for (u32 i = 0; i < n; ++i)
            {
                transform_emu_position(gSP.vertices[v0 + i], vertices[i].x, vertices[i].y, vertices[i].z,
                    depth_enabled != 0, gSP.matrix.combined, true);
                emu_slots[v0 + i].state = EmuSlotState::Materialized;
            }
            return;
        }
    }

    const u32 op_index = static_cast<u32>(pending_mtx_ops.size());
    for (u32 i = 0; i < n; ++i)
    {
        emu_slots[v0 + i] = {
            vertices[i].x, vertices[i].y, vertices[i].z, depth_enabled, EmuSlotState::PendingOp, op_index};
    }
    vtx_loaded_at_current_op = true;
}

void gSPVertex(u32 v, u32 n, u32 v0)
{
    const u32 address = RSP_SegmentToPhysical(v);
    if ((address + sizeof(Vertex) * n) > RDRAMSize) return;

    if (v0 < 80 && n < 80 - v0)
    {
        if (!n) return;
        const auto *vertices = reinterpret_cast<const Vertex *>(&RDRAM[address]);
        Draw_LoadVertices(static_cast<u8>(v0), static_cast<u8>(n), vertices);
        record_emu_vertex_positions(v0, n, vertices);
    }
}

void gSPCIVertex(u32 v, u32 n, u32 v0)
{
    const u32 address = RSP_SegmentToPhysical(v);
    if ((address + sizeof(PDVertex) * n) > RDRAMSize) return;

    if (v0 < 80 && n < 80 - v0)
    {
        if (!n) return;
        const auto *vertices = reinterpret_cast<const PDVertex *>(&RDRAM[address]);
        Vertex packed[80];
        for (u32 i = 0; i < n; ++i)
        {
            const auto &src = vertices[i];
            auto &dst = packed[i];
            dst.y = src.y;
            dst.x = src.x;
            dst.flag = 0;
            dst.z = src.z;
            dst.t = src.t;
            dst.s = src.s;
            std::memcpy(&dst.color, &RDRAM[gSP.vertexColorBase + (src.ci & 0xff)], 4);
        }
        Draw_LoadVertices(static_cast<u8>(v0), static_cast<u8>(n), packed);
        record_emu_vertex_positions(v0, n, packed);
    }
}

void gSPDMAVertex(u32 v, u32 n, u32 v0)
{
    const u32 address = gSP.DMAOffsets.vtx + RSP_SegmentToPhysical(v);
    if ((address + 10 * n) > RDRAMSize) return;

    if (v0 < 80 && n < 80 - v0)
    {
        if (!n) return;
        Vertex packed[80];
        for (u32 i = 0; i < n; ++i)
        {
            const u32 src = address + 10 * i;
            auto &dst = packed[i];
            dst.x = *reinterpret_cast<const s16 *>(&RDRAM[src ^ 2]);
            dst.y = *reinterpret_cast<const s16 *>(&RDRAM[(src + 2) ^ 2]);
            dst.z = *reinterpret_cast<const s16 *>(&RDRAM[(src + 4) ^ 2]);
            dst.flag = 0;
            dst.s = 0;
            dst.t = 0;
            dst.color.r = RDRAM[(src + 6) ^ 3];
            dst.color.g = RDRAM[(src + 7) ^ 3];
            dst.color.b = RDRAM[(src + 8) ^ 3];
            dst.color.a = RDRAM[(src + 9) ^ 3];
        }
        Draw_LoadVertices(static_cast<u8>(v0), static_cast<u8>(n), packed);
        record_emu_vertex_positions(v0, n, packed);
    }
}

void gSPDisplayList(u32 dl)
{
    const u32 address = RSP_SegmentToPhysical(dl);
    if ((address + 8) > RDRAMSize) return;

    if (RSP.PCi < (GBI.PCStackSize - 1))
    {
        RSP.PCi++;
        RSP.PC[RSP.PCi] = address;
    }
}

void gSPDMADisplayList(u32 dl, u32 n)
{
    if ((dl + (n << 3)) > RDRAMSize) return;

    const u32 curDL = RSP.PC[RSP.PCi];
    RSP.PC[RSP.PCi] = RSP_SegmentToPhysical(dl);
    const auto *cmds = DrawList_IsRecording() ? GBI.cmd : GBI.cmd_headless;

    while ((RSP.PC[RSP.PCi] - dl) < (n << 3))
    {
        if ((RSP.PC[RSP.PCi] + 8) > RDRAMSize) break;

        const u32 w0 = *reinterpret_cast<const u32 *>(&RDRAM[RSP.PC[RSP.PCi]]);
        const u32 w1 = *reinterpret_cast<const u32 *>(&RDRAM[RSP.PC[RSP.PCi] + 4]);
        RSP.PC[RSP.PCi] += 8;
        cmds[_SHIFTR(w0, 24, 8)](w0, w1);
    }

    RSP.PC[RSP.PCi] = curDL;
}

void gSPBranchList(u32 dl)
{
    const u32 address = RSP_SegmentToPhysical(dl);
    if ((address + 8) > RDRAMSize) return;

    RSP.PC[RSP.PCi] = address;
}

void gSPBranchLessZ(u32 branchdl, u32 vtx, f32 zval)
{
    const u32 address = RSP_SegmentToPhysical(branchdl);
    if ((address + 8) > RDRAMSize) return;

    if (vtx < 80) materialize_slot_range(vtx, vtx);
    if (gSP.vertices[vtx].z <= zval) RSP.PC[RSP.PCi] = address;
}

void gSPSetDMAOffsets(u32 mtxoffset, u32 vtxoffset)
{
    gSP.DMAOffsets.mtx = mtxoffset;
    gSP.DMAOffsets.vtx = vtxoffset;
}

void gSPSetVertexColorBase(u32 base)
{
    gSP.vertexColorBase = RSP_SegmentToPhysical(base);
}

void gSPSprite2DBase(u32 base)
{
}

static inline void submit_triangle_record(s32 v0, s32 v1, s32 v2)
{
    if (u32(v0) < 80 && u32(v1) < 80 && u32(v2) < 80)
    {
        const auto mode = GBI.current->NoN ? DrawTriangleMode::ClampNearPlane : DrawTriangleMode::Normal;
        Draw_RecordTriangle(static_cast<u8>(v0), static_cast<u8>(v1), static_cast<u8>(v2), mode);
    }
}

static void submit_triangle_noop(s32, s32, s32)
{
}

SPTriangleHandler gSPSelectTriangleHandler()
{
    return DrawList_IsRecording() ? submit_triangle_record : submit_triangle_noop;
}

void gSP1Triangle(s32 v0, s32 v1, s32 v2, s32 flag)
{
    if (!DrawList_IsRecording()) return;
    submit_triangle_record(v0, v1, v2);
}

void gSP2Triangles(s32 v00, s32 v01, s32 v02, s32 flag0, s32 v10, s32 v11, s32 v12, s32 flag1)
{
    if (!DrawList_IsRecording()) return;
    submit_triangle_record(v00, v01, v02);
    submit_triangle_record(v10, v11, v12);
}

void gSP4Triangles(
    s32 v00, s32 v01, s32 v02, s32 v10, s32 v11, s32 v12, s32 v20, s32 v21, s32 v22, s32 v30, s32 v31, s32 v32)
{
    if (!DrawList_IsRecording()) return;
    submit_triangle_record(v00, v01, v02);
    submit_triangle_record(v10, v11, v12);
    submit_triangle_record(v20, v21, v22);
    submit_triangle_record(v30, v31, v32);
}

void gSPDMATriangles(u32 tris, u32 n)
{
    if (!DrawList_IsRecording() || n == 0) return;

    const u32 address = RSP_SegmentToPhysical(tris);
    if (address + sizeof(DKRTriangle) * n > RDRAMSize) return;

    const auto *triangles = reinterpret_cast<const DKRTriangle *>(&RDRAM[address]);
    Draw_DMATriangles(triangles, static_cast<u16>(n));

    // Keep emu-side geometryMode consistent with the last triangle in case the task ends right after.
    gSP.geometryMode &= ~G_CULL_BOTH;
    if (!(triangles[n - 1].flag & 0x40)) gSP.geometryMode |= (gSP.viewport.vscale[0] > 0) ? G_CULL_BACK : G_CULL_FRONT;
}

void gSP1Quadrangle(s32 v0, s32 v1, s32 v2, s32 v3)
{
    if (!DrawList_IsRecording()) return;
    submit_triangle_record(v0, v1, v2);
    submit_triangle_record(v0, v2, v3);
}

bool gSPCullVertices(u32 v0, u32 vn)
{
    const u32 vertex_count = sizeof(gSP.vertices) / sizeof(gSP.vertices[0]);
    if (v0 >= vertex_count || vn >= vertex_count || v0 > vn) return FALSE;

    materialize_slot_range(v0, vn);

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
            RSP.halt = TRUE;
    }
}

void gSPPopMatrixN(u32 param, u32 num)
{
    enqueue_mtx_op(MatrixOpKind::PopMatrix, 0, static_cast<u16>(num), 0);
    Draw_MatrixOp(MatrixOpKind::PopMatrix, 0, static_cast<u16>(num));
}

void gSPPopMatrix(u32 param)
{
    gSPPopMatrixN(param, 1);
}

void gSPSegment(s32 seg, s32 base)
{
    if (seg > 0xF || base > RDRAMSize - 1) return;
    gSP.segment[seg] = base;
}

void gSPClipRatio(u32 r)
{
}

void gSPInsertMatrix(u32 where, u32 num)
{
    if ((where & 0x3) || (where > 0x3C)) return;
    enqueue_mtx_op(MatrixOpKind::InsertMatrix, static_cast<u8>(where), 0, num);
    Draw_MatrixOp(MatrixOpKind::InsertMatrix, static_cast<u8>(where), 0, num);
}

void gSPModifyVertex(u32 vtx, u32 where, u32 val)
{
    if (!DrawList_IsRecording() || vtx >= 80) return;
    if (where == G_MWO_POINT_RGBA || where == G_MWO_POINT_ST)
        Draw_ModifyVertex(static_cast<u8>(vtx), static_cast<u8>(where), val);
}

void gSPNumLights(s32 n)
{
    if (n >= 0 && n <= LIGHT_8)
    {
        if (gSP.numLights == n) return;
        gSP.numLights = n;
        Draw_LightOp(LightOpKind::NumLights, static_cast<u8>(n));
    }
}

void gSPLightColor(u32 lightNum, u32 packedColor)
{
    lightNum--;
    if (lightNum < LIGHT_8)
    {
        const u8 r = static_cast<u8>(_SHIFTR(packedColor, 24, 8));
        const u8 g = static_cast<u8>(_SHIFTR(packedColor, 16, 8));
        const u8 b = static_cast<u8>(_SHIFTR(packedColor, 8, 8));
        g_raw_lights[lightNum].r = r;
        g_raw_lights[lightNum].g = g;
        g_raw_lights[lightNum].b = b;
        Draw_LightOp(LightOpKind::LightColor, static_cast<u8>(lightNum), r, g, b);
    }
}

void gSPFogFactor(s16 fm, s16 fo)
{
    if (gSP.fog.multiplier == fm && gSP.fog.offset == fo) return;
    gSP.fog.multiplier = fm;
    gSP.fog.offset = fo;
    gSP.changed |= CHANGED_FOGPOSITION;
    Draw_StateDelta(
        StateDeltaKind::FogFactor, 0, 0, (static_cast<u32>(static_cast<u16>(fm)) << 16) | static_cast<u16>(fo));
}

void gSPPerspNormalize(u16 scale)
{
}

void gSPTexture(f32 sc, f32 tc, s32 level, s32 tile, s32 on)
{
    if (sc == 0.0f) sc = 1.0f;
    if (tc == 0.0f) tc = 1.0f;

    if (gSP.texture.scales == sc && gSP.texture.scalet == tc && gSP.texture.level == level &&
        gSP.texture.tile == tile && gSP.texture.on == on)
        return;

    gSP.texture.scales = sc;
    gSP.texture.scalet = tc;
    gSP.texture.level = level;
    gSP.texture.on = on;
    gSP.texture.tile = tile;
    gSP.textureTile[0] = &gDP.tiles[tile];
    gSP.textureTile[1] = &gDP.tiles[(tile < 7) ? (tile + 1) : tile];
    gSP.changed |= CHANGED_TEXTURE;

    Draw_StateDelta(StateDeltaKind::Texture, static_cast<u8>(tile),
        static_cast<u16>(((level & 0xFF) << 8) | (on & 0xFF)), std::bit_cast<u32>(sc), std::bit_cast<u32>(tc));
}

void gSPEndDisplayList()
{
    if (RSP.PCi > 0)
        RSP.PCi--;
    else
        RSP.halt = TRUE;
}

void gSPGeometryMode(u32 clear, u32 set)
{
    const u32 next = (gSP.geometryMode & ~clear) | set;
    if (next == gSP.geometryMode) return;
    gSP.geometryMode = next;
    gSP.changed |= CHANGED_GEOMETRYMODE;
    Draw_StateDelta(StateDeltaKind::GeometryMode, 0, 0, next);
}

void gSPSetGeometryMode(u32 mode)
{
    const u32 next = gSP.geometryMode | mode;
    if (next == gSP.geometryMode) return;
    gSP.geometryMode = next;
    gSP.changed |= CHANGED_GEOMETRYMODE;
    Draw_StateDelta(StateDeltaKind::GeometryMode, 0, 0, next);
}

void gSPClearGeometryMode(u32 mode)
{
    const u32 next = gSP.geometryMode & ~mode;
    if (next == gSP.geometryMode) return;
    gSP.geometryMode = next;
    gSP.changed |= CHANGED_GEOMETRYMODE;
    Draw_StateDelta(StateDeltaKind::GeometryMode, 0, 0, next);
}

void gSPLine3D(s32 v0, s32 v1, s32 flag)
{
    if (!DrawList_IsRecording() || u32(v0) >= 80 || u32(v1) >= 80) return;
    Draw_Line(static_cast<u8>(v0), static_cast<u8>(v1), 1.5f);
}

void gSPLineW3D(s32 v0, s32 v1, s32 wd, s32 flag)
{
    if (!DrawList_IsRecording() || u32(v0) >= 80 || u32(v1) >= 80) return;
    Draw_Line(static_cast<u8>(v0), static_cast<u8>(v1), 1.5f + wd * 0.5f);
}

void gSPBgRect1Cyc(u32 bg)
{
    if (!DrawList_IsRecording()) return;

    const u32 address = RSP_SegmentToPhysical(bg);
    const auto *objScaleBg = reinterpret_cast<const uObjScaleBg *>(&RDRAM[address]);

    gSP.bgImage.address = RSP_SegmentToPhysical(objScaleBg->imagePtr);
    gSP.bgImage.width = objScaleBg->imageW >> 2;
    gSP.bgImage.height = objScaleBg->imageH >> 2;
    gSP.bgImage.format = objScaleBg->imageFmt;
    gSP.bgImage.size = objScaleBg->imageSiz;
    gSP.bgImage.palette = objScaleBg->imagePal;
    gDP.textureMode = TEXTUREMODE_BGIMAGE;
    Draw_StateBlob(StateDeltaKind::BgImage, &gSP.bgImage, sizeof(gSP.bgImage));
    Draw_StateDelta(StateDeltaKind::TextureMode, 0, 0, TEXTUREMODE_BGIMAGE);
    Draw_CaptureBackground();

    const f32 imageX = _FIXED2FLOAT(objScaleBg->imageX, 5);
    const f32 imageY = _FIXED2FLOAT(objScaleBg->imageY, 5);
    const f32 imageW = objScaleBg->imageW >> 2;
    const f32 imageH = objScaleBg->imageH >> 2;

    const f32 frameX = _FIXED2FLOAT(objScaleBg->frameX, 2);
    const f32 frameY = _FIXED2FLOAT(objScaleBg->frameY, 2);
    const f32 frameW = _FIXED2FLOAT(objScaleBg->frameW, 2);
    const f32 frameH = _FIXED2FLOAT(objScaleBg->frameH, 2);
    const f32 scaleW = _FIXED2FLOAT(objScaleBg->scaleW, 10);
    const f32 scaleH = _FIXED2FLOAT(objScaleBg->scaleH, 10);

    const f32 frameX0 = frameX;
    const f32 frameY0 = frameY;
    const f32 frameS0 = imageX;
    const f32 frameT0 = imageY;

    const f32 frameX1 = frameX + std::min((imageW - imageX) / scaleW, frameW);
    const f32 frameY1 = frameY + std::min((imageH - imageY) / scaleH, frameH);

    gDPSetCycleType(G_CYC_1CYCLE);
    gSPTexture(1.0f, 1.0f, 0, 0, TRUE);
    gDPTextureRectangle(frameX0, frameY0, frameX1 - 1, frameY1 - 1, 0, frameS0 - 1, frameT0 - 1, scaleW, scaleH);

    if ((frameX1 - frameX0) < frameW)
    {
        const f32 frameX2 = frameW - (frameX1 - frameX0) + frameX1;
        gDPTextureRectangle(frameX1, frameY0, frameX2 - 1, frameY1 - 1, 0, 0, frameT0, scaleW, scaleH);
    }

    if ((frameY1 - frameY0) < frameH)
    {
        const f32 frameY2 = frameH - (frameY1 - frameY0) + frameY1;
        gDPTextureRectangle(frameX0, frameY1, frameX1 - 1, frameY2 - 1, 0, frameS0, 0, scaleW, scaleH);
    }

    gDPTextureRectangle(0, 0, 319, 239, 0, 0, 0, scaleW, scaleH);
}

void gSPBgRectCopy(u32 bg)
{
    if (!DrawList_IsRecording()) return;

    const u32 address = RSP_SegmentToPhysical(bg);
    const auto *objBg = reinterpret_cast<const uObjBg *>(&RDRAM[address]);

    gSP.bgImage.address = RSP_SegmentToPhysical(objBg->imagePtr);
    gSP.bgImage.width = objBg->imageW >> 2;
    gSP.bgImage.height = objBg->imageH >> 2;
    gSP.bgImage.format = objBg->imageFmt;
    gSP.bgImage.size = objBg->imageSiz;
    gSP.bgImage.palette = objBg->imagePal;
    gDP.textureMode = TEXTUREMODE_BGIMAGE;
    Draw_StateBlob(StateDeltaKind::BgImage, &gSP.bgImage, sizeof(gSP.bgImage));
    Draw_StateDelta(StateDeltaKind::TextureMode, 0, 0, TEXTUREMODE_BGIMAGE);
    Draw_CaptureBackground();

    const u16 imageX = objBg->imageX >> 5;
    const u16 imageY = objBg->imageY >> 5;

    const s16 frameX = objBg->frameX / 4;
    const s16 frameY = objBg->frameY / 4;
    const u16 frameW = objBg->frameW >> 2;
    const u16 frameH = objBg->frameH >> 2;

    gSPTexture(1.0f, 1.0f, 0, 0, TRUE);
    gDPTextureRectangle(frameX, frameY, frameX + frameW - 1, frameY + frameH - 1, 0, imageX, imageY, 4, 1);
}

void gSPObjRectangle(u32 sp)
{
    if (!DrawList_IsRecording()) return;

    const u32 address = RSP_SegmentToPhysical(sp);
    const auto *objSprite = reinterpret_cast<const uObjSprite *>(&RDRAM[address]);

    const f32 scaleW = _FIXED2FLOAT(objSprite->scaleW, 10);
    const f32 scaleH = _FIXED2FLOAT(objSprite->scaleH, 10);
    const f32 objX = _FIXED2FLOAT(objSprite->objX, 2);
    const f32 objY = _FIXED2FLOAT(objSprite->objY, 2);
    const u32 imageW = objSprite->imageW >> 2;
    const u32 imageH = objSprite->imageH >> 2;

    gDPTextureRectangle(objX, objY, objX + imageW / scaleW - 1, objY + imageH / scaleH - 1, 0, 0.0f, 0.0f,
        scaleW * (gDP.otherMode.cycleType == G_CYC_COPY ? 4.0f : 1.0f), scaleH);
}

void gSPObjLoadTxtr(u32 tx)
{
    if (!DrawList_IsRecording()) return;

    const u32 address = RSP_SegmentToPhysical(tx);
    const auto *objTxtr = reinterpret_cast<const uObjTxtr *>(&RDRAM[address]);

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
    if (!DrawList_IsRecording()) return;

    const u32 address = RSP_SegmentToPhysical(sp);
    const auto *objSprite = reinterpret_cast<const uObjSprite *>(&RDRAM[address]);

    const f32 scaleW = _FIXED2FLOAT(objSprite->scaleW, 10);
    const f32 scaleH = _FIXED2FLOAT(objSprite->scaleH, 10);
    const f32 objX = _FIXED2FLOAT(objSprite->objX, 2);
    const f32 objY = _FIXED2FLOAT(objSprite->objY, 2);
    const u32 imageW = objSprite->imageW >> 5;
    const u32 imageH = objSprite->imageH >> 5;

    const f32 x0 = objX;
    const f32 y0 = objY;
    const f32 x1 = objX + imageW / scaleW - 1;
    const f32 y1 = objY + imageH / scaleH - 1;

    DrawVertex quad[4]{};
    quad[0].x = gSP.objMatrix.A * x0 + gSP.objMatrix.B * y0 + gSP.objMatrix.X;
    quad[0].y = gSP.objMatrix.C * x0 + gSP.objMatrix.D * y0 + gSP.objMatrix.Y;
    quad[0].w = 1.0f;

    quad[1].x = gSP.objMatrix.A * x1 + gSP.objMatrix.B * y0 + gSP.objMatrix.X;
    quad[1].y = gSP.objMatrix.C * x1 + gSP.objMatrix.D * y0 + gSP.objMatrix.Y;
    quad[1].w = 1.0f;
    quad[1].s = static_cast<f32>(imageW - 1);

    quad[2].x = gSP.objMatrix.A * x1 + gSP.objMatrix.B * y1 + gSP.objMatrix.X;
    quad[2].y = gSP.objMatrix.C * x1 + gSP.objMatrix.D * y1 + gSP.objMatrix.Y;
    quad[2].w = 1.0f;
    quad[2].s = static_cast<f32>(imageW - 1);
    quad[2].t = static_cast<f32>(imageH - 1);

    quad[3].x = gSP.objMatrix.A * x0 + gSP.objMatrix.B * y1 + gSP.objMatrix.X;
    quad[3].y = gSP.objMatrix.C * x0 + gSP.objMatrix.D * y1 + gSP.objMatrix.Y;
    quad[3].w = 1.0f;
    quad[3].t = static_cast<f32>(imageH - 1);

    gDPSetTile(objSprite->imageFmt, objSprite->imageSiz, objSprite->imageStride, objSprite->imageAdrs, 0,
        objSprite->imagePal, G_TX_CLAMP, G_TX_CLAMP, 0, 0, 0, 0);
    gDPSetTileSize(0, 0, 0, (imageW - 1) << 2, (imageH - 1) << 2);
    gSPTexture(1.0f, 1.0f, 0, 0, TRUE);

    Draw_SpriteQuad(quad);
}

void gSPObjLoadTxSprite(u32 txsp)
{
    gSPObjLoadTxtr(txsp);
    gSPObjSprite(txsp + sizeof(uObjTxtr));
}

void gSPObjLoadTxRectR(u32 txsp)
{
    gSPObjLoadTxtr(txsp);
}

void gSPObjMatrix(u32 mtx)
{
    const u32 address = RSP_SegmentToPhysical(mtx);
    const auto *objMtx = reinterpret_cast<const uObjMtx *>(&RDRAM[address]);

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
