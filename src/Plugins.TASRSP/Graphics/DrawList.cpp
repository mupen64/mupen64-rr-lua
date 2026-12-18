/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "DrawList.hpp"
#include "N64.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <iterator>
#include <limits>
#include <optional>

void (*draw_sink)(DrawTask &);
static DrawTask list;
static u32 list_number;
static bool recording;
static bool state_changed;
struct BackgroundSource
{
    u32 address;
    uint64_t size;

    bool operator==(const BackgroundSource &) const = default;
};
static std::optional<BackgroundSource> last_background;

static constexpr u32 TMEM_WORDS = sizeof(TMEM) / sizeof(TMEM[0]);

struct TmemRange
{
    u32 begin, end;
};
static std::vector<TmemRange> dirty_tmem;
static bool tmem_baseline_pending;

static constexpr u32 NO_VERTEX_SNAPSHOT = std::numeric_limits<u32>::max();
static std::array<u32, std::size(gSP.vertices)> vertex_snapshots;

static void write_tmem(u32 begin, u32 end)
{
    list.commands.emplace_back(DrawTmemWrite{u16(begin), u16(end - begin), u32(list.tmem.size())});
    list.tmem.insert(list.tmem.end(), TMEM + begin, TMEM + end);
}

static void capture_tmem()
{
    if (tmem_baseline_pending)
    {
        // Keep each task self-contained and fold in loads leading up to its first draw.
        write_tmem(0, TMEM_WORDS);
        tmem_baseline_pending = false;
        return;
    }
    if (dirty_tmem.empty()) return;

    std::ranges::sort(dirty_tmem, {}, &TmemRange::begin);
    auto [begin, end] = dirty_tmem.front();
    for (size_t i = 1; i < dirty_tmem.size(); ++i)
    {
        const auto &range = dirty_tmem[i];
        if (range.begin > end)
        {
            write_tmem(begin, end);
            begin = range.begin;
            end = range.end;
        }
        else
            end = std::max(end, range.end);
    }
    write_tmem(begin, end);
    dirty_tmem.clear();
}

// RDRAM is stored as native 32-bit words, so byte `a` lives at RDRAM[a ^ 3].
static void copy_rdram(u8 *dst, u32 address, size_t size)
{
    size_t i = 0;
    for (; i < size && ((address + i) & 3); ++i) dst[i] = RDRAM[(address + i) ^ 3];
    for (; i + 4 <= size; i += 4)
    {
        u32 word;
        std::memcpy(&word, RDRAM + address + i, sizeof(word));
        word = std::byteswap(word);
        std::memcpy(dst + i, &word, sizeof(word));
    }
    for (; i < size; ++i) dst[i] = RDRAM[(address + i) ^ 3];
}

void DrawList_StateChanged()
{
    state_changed = true;
}

void DrawList_TmemWritten(u32 begin, u32 end)
{
    if (!recording || tmem_baseline_pending) return;
    end = std::min(end, TMEM_WORDS);
    if (begin < end) dirty_tmem.push_back({begin, end});
}

void DrawList_VerticesChanged(u32 first, u32 count)
{
    if (!recording || first >= vertex_snapshots.size() || count > vertex_snapshots.size() - first) return;
    std::fill_n(vertex_snapshots.begin() + first, count, NO_VERTEX_SNAPSHOT);
}

void DrawList_Reset()
{
    list = {};
    list_number = 0;
}
void DrawList_Begin(bool record)
{
    recording = record;
    list.clear();
    last_background.reset();
    state_changed = true;
    dirty_tmem.clear();
    tmem_baseline_pending = record;
    if (recording) vertex_snapshots.fill(NO_VERTEX_SNAPSHOT);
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
    if (recording) draw_sink(list);
}

static void capture_state()
{
    capture_tmem();
    if (state_changed)
    {
        const DrawPipelineState state{gDP, gSP, G_CULL_BOTH, G_CULL_BACK, int(gDP.loadTile - gDP.tiles),
            int(gSP.textureTile[0] - gDP.tiles), int(gSP.textureTile[1] - gDP.tiles)};
        if (list.states.empty() || std::memcmp(&list.states.back(), &state, sizeof(state)) != 0)
        {
            list.commands.emplace_back(DrawUseState{u32(list.states.size())});
            list.states.push_back(state);
        }
        state_changed = false;
    }
    if (gDP.textureMode == TEXTUREMODE_BGIMAGE)
    {
        const auto &image = gSP.bgImage;
        const uint64_t size =
            image.size <= G_IM_SIZ_32b ? (uint64_t(image.width) * image.height << image.size) >> 1 : 0;
        const BackgroundSource source{image.address, size};
        // Graphics tasks read RDRAM synchronously, so the same range can be reused within this list.
        if (last_background == source) return;

        const auto offset = u32(list.bytes.size());
        u32 copied = 0;
        if (source.address < RDRAMSize && size <= RDRAMSize - source.address)
        {
            copied = u32(size);
            list.bytes.resize(offset + copied);
            copy_rdram(list.bytes.data() + offset, source.address, copied);
        }
        list.commands.emplace_back(DrawBackground{offset, copied});
        last_background = source;
    }
}

static u32 snapshot_vertex(int slot)
{
    const auto &v = gSP.vertices[slot];
    const auto index = u32(list.vertices.size());
    list.vertices.push_back({{v.x, v.y, v.z, v.w, v.r, v.g, v.b, v.a, v.s, v.t, v.background, false},
        (v.clip & CLIP_NEAR) != 0, v.widescreenAdjusted2D});
    vertex_snapshots[slot] = index;
    return index;
}

static inline u32 capture_vertex(int slot)
{
    const auto index = vertex_snapshots[slot];
    if (index == NO_VERTEX_SNAPSHOT) [[unlikely]]
        return snapshot_vertex(slot);
    return index;
}

void Draw_Control(DrawControl control)
{
    if (!recording) return;
    if (control == DrawControl::ClearDepth) capture_state();
    list.commands.emplace_back(control);
}
void Draw_Triangle(int a, int b, int c, DrawTriangleMode mode)
{
    if (!recording) return;
    if (state_changed || tmem_baseline_pending || !dirty_tmem.empty() || gDP.textureMode == TEXTUREMODE_BGIMAGE)
        capture_state();
    list.commands.emplace_back(DrawInputTriangle{{capture_vertex(a), capture_vertex(b), capture_vertex(c)}, mode});
}
void Draw_Line(int a, int b, float width)
{
    if (!recording || u32(a) >= vertex_snapshots.size() || u32(b) >= vertex_snapshots.size()) return;
    capture_state();
    list.commands.emplace_back(DrawInputLine{{capture_vertex(a), capture_vertex(b)}, width});
}
void Draw_Rect(int x0, int y0, int x1, int y1, const float *color)
{
    if (!recording) return;
    capture_state();
    list.commands.emplace_back(DrawRect{x0, y0, x1, y1, {color[0], color[1], color[2], color[3]}});
}
void Draw_TexturedRect(float x0, float y0, float x1, float y1, float s, float t, float lrs, float lrt, bool flip)
{
    if (!recording) return;
    capture_state();
    list.commands.emplace_back(DrawTexturedRect{x0, y0, x1, y1, s, t, lrs, lrt, flip});
}
