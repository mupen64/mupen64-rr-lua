/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Graphics.hpp"
#include "gSP.hpp"
#include <array>
#include <variant>
#include <vector>

enum class DrawControl : u8
{
    ClearDepth,
    DisableOffset,
    EnableOffset,
    SpriteProjection,
    IdentityProjection,
};

// The subset of SPVertex the renderer consumes.
struct DrawVertex
{
    f32 x, y, z, w;
    f32 r, g, b, a;
    f32 s, t;
    bool background;
    // Part of a triangle covering the whole native screen.
    bool fullscreen;
};

struct DrawInputVertex
{
    DrawVertex vertex;
    bool outsideNearPlane;
    bool widescreenAdjusted2D;
};

// Switches to states[index].
struct DrawUseState
{
    u32 index;
};
// Overwrites `count` TMEM words starting at word `offset` with tmem[data, data + count).
struct DrawTmemWrite
{
    u16 offset, count;
    u32 data;
};
// Makes bytes[offset, offset + size) the current background image.
struct DrawBackground
{
    u32 offset, size;
};
enum class DrawTriangleMode : u8
{
    Normal,
    ClampNearPlane,
    Sprite,
};

// Indices into the task's immutable vertex snapshots.
struct DrawInputTriangle
{
    std::array<u32, 3> vertices;
    DrawTriangleMode mode;
};
struct DrawInputLine
{
    std::array<u32, 2> vertices;
    f32 width;
};
struct DrawRect
{
    s32 x0, y0, x1, y1;
    std::array<f32, 4> color;
};
struct DrawTexturedRect
{
    f32 x0, y0, x1, y1, s, t, lrs, lrt;
    bool flip;
};

using DrawInputCommand = std::variant<DrawUseState, DrawTmemWrite, DrawBackground, DrawControl, DrawInputTriangle,
    DrawInputLine, DrawRect, DrawTexturedRect>;

struct DrawPipelineState
{
    DPPipelineState dp;
    SPPipelineState sp;
    u32 cull_both, cull_back;
    int loadTile, tile0, tile1;
};

// Owns the render inputs captured while the graphics task executes.
struct DrawTask
{
    u32 width, height, number;
    std::vector<DrawInputCommand> commands;
    std::vector<DrawPipelineState> states;
    std::vector<DrawInputVertex> vertices;
    std::vector<u64> tmem;
    std::vector<u8> bytes;

    void clear()
    {
        commands.clear();
        states.clear();
        vertices.clear();
        tmem.clear();
        bytes.clear();
    }
};

extern void (*draw_sink)(DrawTask &);
void DrawList_Reset();
void DrawList_StateChanged();
void DrawList_TmemWritten(u32 begin, u32 end);
void DrawList_VerticesChanged(u32 first, u32 count = 1);
void DrawList_Begin(bool record);
bool DrawList_IsRecording();
void DrawList_End(u32 width, u32 height);
void Draw_Control(DrawControl control);
void Draw_RecordTriangle(int a, int b, int c, DrawTriangleMode mode);
void Draw_Line(int a, int b, float width);
void Draw_Rect(int x0, int y0, int x1, int y1, const float *color);
void Draw_TexturedRect(float x0, float y0, float x1, float y1, float s, float t, float lrs, float lrt, bool flip);
