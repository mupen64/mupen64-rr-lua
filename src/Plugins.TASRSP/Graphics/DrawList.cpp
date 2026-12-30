/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "DrawList.hpp"
#include "N64.hpp"
#include "convert.hpp"
#include <algorithm>
#include <cstring>
#include <optional>

void (*draw_sink)(DrawTask &);
DrawRawLight g_raw_lights[LIGHT_8 + 1];

static DrawTask list;
static u32 list_number;
static bool recording;

struct BackgroundSource
{
    u32 address;
    uint64_t size;

    bool operator==(const BackgroundSource &) const = default;
};
static std::optional<BackgroundSource> last_background;

static constexpr u32 TMEM_WORDS = 512;
static constexpr size_t MAX_CARRYOVER_OPS = 8;

struct CarryoverTmemOp
{
    u16 begin, end;
    DrawTmemOp op;
    std::vector<u8> raw;
};

struct TaskTmemEntry
{
    u16 begin, end;
    u32 cmd_index;
    u32 raw_offset;
    u32 raw_len;
};

static std::vector<CarryoverTmemOp> carryover_ops;
static std::vector<std::vector<u8>> carryover_buf_pool;
static bool has_folded_tmem;
static std::array<u64, TMEM_WORDS> folded_tmem;

static void recycle_carryover_buf(std::vector<u8> &&buf)
{
    if (carryover_buf_pool.size() < MAX_CARRYOVER_OPS * 2)
    {
        buf.clear();
        carryover_buf_pool.push_back(std::move(buf));
    }
}

static std::vector<u8> acquire_carryover_buf()
{
    if (!carryover_buf_pool.empty())
    {
        auto buf = std::move(carryover_buf_pool.back());
        carryover_buf_pool.pop_back();
        return buf;
    }
    return {};
}

static std::vector<TaskTmemEntry> task_tmem_tail;
static u8 carryover_live_mask;
static bool folded_live;
static bool baseline_emitted;

static u32 append_aligned_bytes(std::vector<u8> &dst, const void *src, u32 size)
{
    while (dst.size() & 3u) dst.push_back(0);
    const u32 aligned = u32(dst.size());
    if (size)
    {
        const auto *bytes = static_cast<const u8 *>(src);
        dst.insert(dst.end(), bytes, bytes + size);
    }
    return aligned;
}

static u32 reserve_aligned_bytes(std::vector<u8> &dst, u32 size)
{
    const u32 aligned = (u32(dst.size()) + 3u) & ~3u;
    dst.resize(aligned + size);
    return aligned;
}

static void copy_texture_rows(
    const u8 *src, u64 *dst, u32 bytes, u32 line, u32 pitch, u32 height, bool interleave_qwords)
{
    if (bytes == line * sizeof(*dst) && ((reinterpret_cast<uintptr_t>(src) | pitch) & 3) == 0)
    {
        if (!interleave_qwords)
        {
            while (height >= 2)
            {
                unswap_copy(const_cast<u8 *>(src), reinterpret_cast<u8 *>(dst), bytes);
                unswap_copy_interleaved(src + pitch, reinterpret_cast<u8 *>(dst + line), line);
                src += size_t{pitch} * 2;
                dst += line * 2;
                height -= 2;
            }
            if (height) unswap_copy(const_cast<u8 *>(src), reinterpret_cast<u8 *>(dst), bytes);
            return;
        }
        while (height >= 2)
        {
            unswap_copy(const_cast<u8 *>(src), reinterpret_cast<u8 *>(dst), bytes);
            unswap_copy_qword_interleaved(src + pitch, reinterpret_cast<u8 *>(dst + line), line);
            src += size_t{pitch} * 2;
            dst += line * 2;
            height -= 2;
        }
        if (height) unswap_copy(const_cast<u8 *>(src), reinterpret_cast<u8 *>(dst), bytes);
        return;
    }

    const auto interleave = interleave_qwords ? QWordInterleave : DWordInterleave;
    for (u32 row = 0; row < height; ++row)
    {
        unswap_copy(const_cast<u8 *>(src), reinterpret_cast<u8 *>(dst), bytes);
        if (row & 1) interleave(dst, line);
        src += pitch;
        dst += line;
    }
}

void Draw_ReplayTmemOp(const DrawTmemOp &op, const u8 *bytes, u64 *tmem_out)
{
    std::visit(
        [&](const auto &value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, DrawLoadTile>)
            {
                const u8 *src = bytes + value.bytes_offset + value.pad;
                copy_texture_rows(src, &tmem_out[value.tmem], value.bpl, value.line, value.row_stride, value.height,
                    value.interleave_qwords != 0);
            }
            else if constexpr (std::is_same_v<T, DrawLoadBlock>)
            {
                const u8 *src = bytes + value.bytes_offset + value.pad;
                u64 *dest = &tmem_out[value.tmem];
                if (value.dxt > 0)
                {
                    const u32 line = (2047 + value.dxt) / value.dxt;
                    const u32 bpl = line << 3;
                    const u32 height = value.bytes / bpl;
                    copy_texture_rows(src, dest, bpl, line, bpl, height, value.size == G_IM_SIZ_32b);
                }
                else
                    unswap_copy(const_cast<u8 *>(src), reinterpret_cast<u8 *>(dest), value.bytes);
            }
            else if constexpr (std::is_same_v<T, DrawLoadTLUT>)
            {
                const auto *src = reinterpret_cast<const u16 *>(bytes + value.bytes_offset);
                auto *dest = reinterpret_cast<u16 *>(&tmem_out[value.tmem]);
                for (u32 i = 0; i < value.count; ++i)
                {
                    *dest = swapword(src[i ^ 1]);
                    dest += 4;
                }
            }
        },
        op);
}

static void record_tmem_range(u16 begin, u16 end, u32 cmd_index, u32 raw_offset, u32 raw_len)
{
    end = static_cast<u16>(std::min<u32>(end, TMEM_WORDS));
    if (begin >= end) return;

    if (carryover_live_mask)
    {
        for (size_t i = 0; i < carryover_ops.size(); ++i)
        {
            const u8 bit = static_cast<u8>(1u << i);
            if ((carryover_live_mask & bit) && begin <= carryover_ops[i].begin && end >= carryover_ops[i].end)
                carryover_live_mask &= ~bit;
        }
    }
    if (begin == 0 && end >= TMEM_WORDS) folded_live = false;

    std::erase_if(
        task_tmem_tail, [begin, end](const TaskTmemEntry &entry) { return begin <= entry.begin && end >= entry.end; });
    task_tmem_tail.push_back({begin, end, cmd_index, raw_offset, raw_len});
}

static void ensure_tmem_baseline()
{
    if (baseline_emitted || (!folded_live && carryover_live_mask == 0)) return;
    baseline_emitted = true;

    if (has_folded_tmem)
    {
        list.has_initial_folded_tmem = true;
        list.initial_folded_tmem = folded_tmem;
    }

    for (const auto &entry : carryover_ops)
    {
        DrawTmemOp op = entry.op;
        const u32 offset = append_aligned_bytes(list.initial_tmem_bytes, entry.raw.data(), u32(entry.raw.size()));
        std::visit([offset](auto &v) { v.bytes_offset = offset; }, op);
        list.initial_tmem_ops.push_back(op);
    }
}

void DrawList_Reset()
{
    list = {};
    list_number = 0;
    recording = false;
    last_background.reset();
    carryover_ops.clear();
    carryover_buf_pool.clear();
    has_folded_tmem = false;
    folded_tmem.fill(0);
    task_tmem_tail.clear();
    carryover_live_mask = 0;
    folded_live = false;
    baseline_emitted = false;
    std::memset(g_raw_lights, 0, sizeof(g_raw_lights));
}

void DrawList_Begin(bool record)
{
    recording = record;
    list.clear();
    last_background.reset();
    task_tmem_tail.clear();
    baseline_emitted = false;
    folded_live = has_folded_tmem;
    carryover_live_mask = carryover_ops.empty() ? 0 : static_cast<u8>((1u << carryover_ops.size()) - 1u);

    if (!recording) return;

    auto &init = list.initial;
    init.dp = static_cast<const DPPipelineState &>(gDP);
    init.sp = static_cast<const SPPipelineState &>(gSP);
    init.color_image_address = gDP.colorImage.address;
    init.depth_image_address = gDP.depthImageAddress;
    init.cull_both = G_CULL_BOTH;
    init.cull_back = G_CULL_BACK;
    init.loadTile = int(gDP.loadTile - gDP.tiles);
    init.tile0 = int(gSP.textureTile[0] - gDP.tiles);
    init.tile1 = int(gSP.textureTile[1] - gDP.tiles);
    init.stackSize = gSP.matrix.stackSize;
    std::memcpy(init.projection, gSP.matrix.projection, sizeof(init.projection));
    std::memcpy(init.lights, g_raw_lights, sizeof(init.lights));
    init.numLights = gSP.numLights;
    init.billboard = gSP.matrix.billboard;
}

bool DrawList_IsRecording()
{
    return recording;
}

void DrawList_End(u32 width, u32 height)
{
    list.width = width;
    list.height = height;
    list.number = list_number++;
    if (!recording) return;

    // Persist only the non-subsumed tail TMEM loads for subsequent tasks in case frames are dropped.
    for (const auto &entry : task_tmem_tail)
    {
        for (size_t i = 0; i < carryover_ops.size();)
        {
            if (entry.begin <= carryover_ops[i].begin && entry.end >= carryover_ops[i].end)
            {
                recycle_carryover_buf(std::move(carryover_ops[i].raw));
                carryover_ops.erase(carryover_ops.begin() + ptrdiff_t(i));
            }
            else
                ++i;
        }
        if (entry.begin == 0 && entry.end >= TMEM_WORDS) has_folded_tmem = false;

        while (carryover_ops.size() >= MAX_CARRYOVER_OPS)
        {
            if (!has_folded_tmem)
            {
                folded_tmem.fill(0);
                has_folded_tmem = true;
            }
            Draw_ReplayTmemOp(carryover_ops.front().op, carryover_ops.front().raw.data(), folded_tmem.data());
            recycle_carryover_buf(std::move(carryover_ops.front().raw));
            carryover_ops.erase(carryover_ops.begin());
        }

        const auto &cmd = list.commands[entry.cmd_index];
        DrawTmemOp op = std::visit(
            [](const auto &v) -> DrawTmemOp {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, DrawLoadTile> || std::is_same_v<T, DrawLoadBlock> ||
                              std::is_same_v<T, DrawLoadTLUT>)
                {
                    T copy = v;
                    copy.bytes_offset = 0;
                    return copy;
                }
                else
                    return DrawLoadTLUT{};
            },
            cmd);

        CarryoverTmemOp saved;
        saved.begin = entry.begin;
        saved.end = entry.end;
        saved.op = op;
        saved.raw = acquire_carryover_buf();
        if (entry.raw_len)
        {
            const u8 *src = list.bytes.data() + entry.raw_offset;
            saved.raw.insert(saved.raw.end(), src, src + entry.raw_len);
        }
        carryover_ops.push_back(std::move(saved));
    }

    draw_sink(list);
    recording = false;
}

void Draw_StateDelta(StateDeltaKind kind, u8 index, u16 u16_val, u32 w0, u32 w1)
{
    if (!recording) return;
    list.commands.emplace_back(DrawStateDelta{kind, index, u16_val, w0, w1});
}

void Draw_StateBlob(StateDeltaKind kind, const void *data, u32 size)
{
    if (!recording) return;
    const u32 offset = append_aligned_bytes(list.bytes, data, size);
    list.commands.emplace_back(DrawStateDelta{kind, 0, 0, offset, size});
}

void Draw_MatrixOp(MatrixOpKind kind, u8 param, u16 index_or_count, u32 data)
{
    if (!recording) return;
    list.commands.emplace_back(DrawMatrixOp{kind, param, index_or_count, data});
}

void Draw_MatrixBytes(MatrixOpKind kind, u8 param, u16 index_or_count, const u8 *raw64)
{
    if (!recording) return;
    const u32 offset = append_aligned_bytes(list.bytes, raw64, 64);
    list.commands.emplace_back(DrawMatrixOp{kind, param, index_or_count, offset});
}

void Draw_LightOp(LightOpKind kind, u8 index, u8 r, u8 g, u8 b, s8 x, s8 y, s8 z)
{
    if (!recording) return;
    list.commands.emplace_back(DrawLightOp{kind, index, r, g, b, x, y, z});
}

void Draw_LoadVertices(u8 v0, u8 count, const Vertex *src)
{
    if (!recording) return;
    const u32 offset = append_aligned_bytes(list.bytes, src, u32(count) * sizeof(Vertex));
    list.commands.emplace_back(DrawLoadVertices{offset, v0, count});
}

void Draw_ModifyVertex(u8 vtx, u8 where, u32 val)
{
    if (!recording) return;
    list.commands.emplace_back(DrawModifyVertex{val, vtx, where});
}

void Draw_RecordTriangle(u8 a, u8 b, u8 c, DrawTriangleMode mode)
{
    if (!recording) return;
    ensure_tmem_baseline();
    const auto first = u32(list.triangles.size());
    list.triangles.push_back({a, b, c, static_cast<u8>(mode)});
    if (!list.commands.empty())
    {
        if (auto *run = std::get_if<DrawTriRun>(&list.commands.back()))
        {
            ++run->count;
            return;
        }
    }
    list.commands.emplace_back(DrawTriRun{first, 1});
}

void Draw_DMATriangles(const DKRTriangle *tris, u16 count)
{
    if (!recording || count == 0) return;
    ensure_tmem_baseline();
    const u32 offset = append_aligned_bytes(list.bytes, tris, u32(count) * sizeof(DKRTriangle));
    list.commands.emplace_back(DrawDMATriangles{offset, count});
}

void Draw_Line(u8 a, u8 b, float width)
{
    if (!recording) return;
    ensure_tmem_baseline();
    list.commands.emplace_back(DrawInputLine{a, b, width});
}

void Draw_SpriteQuad(const DrawVertex (&quad)[4])
{
    if (!recording) return;
    ensure_tmem_baseline();
    const u32 offset = append_aligned_bytes(list.bytes, quad, sizeof(quad));
    list.commands.emplace_back(DrawSpriteQuad{offset});
}

void Draw_FillRect(s32 ulx, s32 uly, s32 lrx, s32 lry)
{
    if (!recording) return;
    list.commands.emplace_back(
        DrawFillRect{static_cast<s16>(ulx), static_cast<s16>(uly), static_cast<s16>(lrx), static_cast<s16>(lry)});
}

void Draw_TexRect(const DrawTexRectPayload &payload)
{
    if (!recording) return;
    ensure_tmem_baseline();
    const u32 offset = append_aligned_bytes(list.bytes, &payload, sizeof(payload));
    list.commands.emplace_back(DrawTexRect{offset});
}

void Draw_SetDepthImage(u32 address)
{
    if (!recording) return;
    list.commands.emplace_back(DrawSetDepthImage{address});
}

void Draw_SetColorImage(u32 address)
{
    if (!recording) return;
    list.commands.emplace_back(DrawSetColorImage{address});
}

void Draw_LoadTile(u16 tmem, u16 line, u16 bpl, u16 height, u32 pitch, u32 address, bool interleave_qwords)
{
    if (!recording || height == 0) return;

    const u8 pad = static_cast<u8>(address & 3u);
    u32 offset = 0;
    u32 raw_len = 0;
    u16 row_stride = bpl;

    if (bpl == pitch || height == 1)
    {
        const u32 aligned_addr = address & ~3u;
        const u32 total = u32(bpl) * height;
        raw_len = std::min<u32>((pad + total + 3u) & ~3u, RDRAMSize - aligned_addr);
        offset = append_aligned_bytes(list.bytes, RDRAM + aligned_addr, raw_len);
        row_stride = bpl;
    }
    else if ((pitch & 3u) == 0)
    {
        const u32 row_copy = (pad + bpl + 3u) & ~3u;
        raw_len = row_copy * height;
        offset = reserve_aligned_bytes(list.bytes, raw_len);
        u8 *dst = list.bytes.data() + offset;
        for (u32 row = 0; row < height; ++row)
        {
            const u32 row_addr = (address + row * pitch) & ~3u;
            const u32 avail = row_addr < RDRAMSize ? std::min<u32>(row_copy, RDRAMSize - row_addr) : 0;
            if (avail) std::memcpy(dst + row * row_copy, RDRAM + row_addr, avail);
            if (avail < row_copy) std::memset(dst + row * row_copy + avail, 0, row_copy - avail);
        }
        row_stride = static_cast<u16>(row_copy);
    }
    else
    {
        const u32 aligned_addr = address & ~3u;
        const u32 span = (height - 1) * pitch + bpl;
        const u32 needed = (pad + span + 3u) & ~3u;
        const u32 avail = aligned_addr < RDRAMSize ? std::min<u32>(needed, RDRAMSize - aligned_addr) : 0;
        offset = reserve_aligned_bytes(list.bytes, needed);
        if (avail) std::memcpy(list.bytes.data() + offset, RDRAM + aligned_addr, avail);
        if (avail < needed) std::memset(list.bytes.data() + offset + avail, 0, needed - avail);
        raw_len = needed;
        row_stride = static_cast<u16>(pitch);
    }

    const u32 cmd_index = u32(list.commands.size());
    list.commands.emplace_back(
        DrawLoadTile{offset, tmem, line, bpl, height, row_stride, static_cast<u8>(interleave_qwords), pad});
    const u32 end = u32(tmem) + u32(height - 1) * line + std::max<u32>(line, (bpl + 7u) / 8u);
    record_tmem_range(tmem, static_cast<u16>(std::min<u32>(end, TMEM_WORDS)), cmd_index, offset, raw_len);
}

void Draw_LoadBlock(u16 tmem, u16 dxt, u16 bytes, u8 size, u32 address)
{
    if (!recording || bytes == 0) return;

    const u32 aligned_addr = address & ~3u;
    const u8 pad = static_cast<u8>(address & 3u);
    const u32 raw_len = std::min<u32>((pad + bytes + 3u) & ~3u, RDRAMSize - aligned_addr);
    const u32 offset = append_aligned_bytes(list.bytes, RDRAM + aligned_addr, raw_len);

    const u32 cmd_index = u32(list.commands.size());
    list.commands.emplace_back(DrawLoadBlock{offset, tmem, dxt, bytes, size, pad});

    u32 written_words;
    if (dxt > 0)
    {
        const u32 line = (2047u + dxt) / dxt;
        const u32 bpl = line << 3;
        const u32 height = bytes / bpl;
        written_words = line * height;
    }
    else
        written_words = (bytes + 7u) / 8u;

    record_tmem_range(
        tmem, static_cast<u16>(std::min<u32>(tmem + written_words, TMEM_WORDS)), cmd_index, offset, raw_len);
}

void Draw_LoadTLUT(u16 tmem, u16 count, u32 address)
{
    if (!recording || count == 0) return;

    // src[i ^ 1] accesses up to ((count + 1) & ~1) u16s from RDRAM + address.
    const u32 raw_len = std::min<u32>(((u32(count) + 1u) & ~1u) * 2u, RDRAMSize - address);
    const u32 offset = append_aligned_bytes(list.bytes, RDRAM + address, raw_len);

    const u32 cmd_index = u32(list.commands.size());
    list.commands.emplace_back(DrawLoadTLUT{offset, tmem, count});
    record_tmem_range(tmem, static_cast<u16>(std::min<u32>(tmem + count, TMEM_WORDS)), cmd_index, offset, raw_len);
}

void Draw_CaptureBackground()
{
    if (!recording) return;
    const auto &image = gSP.bgImage;
    const uint64_t size = image.size <= G_IM_SIZ_32b ? (uint64_t(image.width) * image.height << image.size) >> 1 : 0;
    const BackgroundSource source{image.address, size};
    if (last_background == source) return;

    u32 offset = 0;
    u32 copied = 0;
    u8 pad = 0;
    if (source.address < RDRAMSize && size <= RDRAMSize - source.address)
    {
        copied = u32(size);
        const u32 aligned_addr = source.address & ~3u;
        pad = static_cast<u8>(source.address & 3u);
        const u32 raw_len = std::min<u32>((pad + copied + 3u) & ~3u, RDRAMSize - aligned_addr);
        offset = append_aligned_bytes(list.bytes, RDRAM + aligned_addr, raw_len);
    }
    list.commands.emplace_back(DrawBackground{offset, copied, pad});
    last_background = source;
}
