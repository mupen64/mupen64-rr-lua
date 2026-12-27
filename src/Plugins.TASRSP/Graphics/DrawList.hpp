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

enum class DrawTriangleMode : u8
{
    Normal,
    ClampNearPlane,
    Sprite,
};

struct DrawTri
{
    u8 v0, v1, v2, mode;
};

struct DrawRawLight
{
    u8 r, g, b;
    s8 x, y, z;
};

struct DrawLoadTile
{
    u32 bytes_offset;
    u16 tmem, line, bpl, height, row_stride;
    u8 interleave_qwords, pad;
};

struct DrawLoadBlock
{
    u32 bytes_offset;
    u16 tmem, dxt, bytes;
    u8 size, pad;
};

struct DrawLoadTLUT
{
    u32 bytes_offset;
    u16 tmem, count;
};

using DrawTmemOp = std::variant<DrawLoadTile, DrawLoadBlock, DrawLoadTLUT>;

struct DrawBackground
{
    u32 bytes_offset, size;
    u8 pad;
};

enum class MatrixOpKind : u8
{
    Matrix,
    DMAMatrix,
    PopMatrix,
    ForceMatrix,
    SetModelViewIndex,
    SetBillboard,
    ResetModelView0,
    InsertMatrix,
};

struct DrawMatrixOp
{
    MatrixOpKind kind;
    u8 param;
    u16 index_or_count;
    u32 data;
};

enum class LightOpKind : u8
{
    Light,
    LightColor,
    NumLights,
};

struct DrawLightOp
{
    LightOpKind kind;
    u8 index;
    u8 r, g, b;
    s8 x, y, z;
};

struct DrawLoadVertices
{
    u32 bytes_offset;
    u8 v0, count;
};

struct DrawModifyVertex
{
    u32 val;
    u8 vtx, where;
};

struct DrawTriRun
{
    u32 first, count;
};

struct DrawDMATriangles
{
    u32 bytes_offset;
    u16 count;
};

struct DrawInputLine
{
    u8 v0, v1;
    f32 width;
};

struct DrawSpriteQuad
{
    u32 bytes_offset;
};

struct DrawFillRect
{
    s16 ulx, uly, lrx, lry;
};

struct DrawTexRectPayload
{
    f32 ulx, uly, lrx, lry, s, t, dsdx, dtdy;
    s32 tile;
    bool flip;
};

struct DrawTexRect
{
    u32 bytes_offset;
};

struct DrawSetDepthImage
{
    u32 address;
};

struct DrawSetColorImage
{
    u32 address;
};

enum class StateDeltaKind : u8
{
    OtherMode,
    Combine,
    EnvColor,
    BlendColor,
    FogColor,
    FillColor,
    PrimColor,
    PrimDepth,
    GeometryMode,
    FogFactor,
    Texture,
    TextureImage,
    Tile,
    TileSize,
    TextureMode,
    LoadType,
    CullFlags,
    Scissor,
    Viewport,
    BgImage,
    Convert,
    KeyR,
    KeyGB,
};

struct DrawStateDelta
{
    StateDeltaKind kind;
    u8 index;
    u16 u16_val;
    u32 w0, w1;
};

using DrawInputCommand = std::variant<DrawLoadTile, DrawLoadBlock, DrawLoadTLUT, DrawBackground, DrawMatrixOp,
    DrawLightOp, DrawLoadVertices, DrawModifyVertex, DrawTriRun, DrawDMATriangles, DrawInputLine, DrawSpriteQuad,
    DrawFillRect, DrawTexRect, DrawSetDepthImage, DrawSetColorImage, DrawStateDelta>;

struct DrawInitialState
{
    DPPipelineState dp;
    SPPipelineState sp;
    u32 color_image_address;
    u32 depth_image_address;
    u32 cull_both, cull_back;
    int loadTile, tile0, tile1;
    u32 stackSize;
    f32 projection[4][4];
    DrawRawLight lights[LIGHT_8 + 1];
    s32 numLights;
    u32 billboard;
};

// Owns the render inputs captured while the graphics task executes.
struct DrawTask
{
    u32 width, height, number;
    DrawInitialState initial;
    std::vector<DrawTmemOp> initial_tmem_ops;
    std::vector<u8> initial_tmem_bytes;
    bool has_initial_folded_tmem{};
    std::array<u64, 512> initial_folded_tmem;

    std::vector<u8> bytes;
    std::vector<DrawTri> triangles;
    std::vector<DrawInputCommand> commands;

    void clear()
    {
        initial_tmem_ops.clear();
        initial_tmem_bytes.clear();
        has_initial_folded_tmem = false;
        bytes.clear();
        triangles.clear();
        commands.clear();
    }
};

extern void (*draw_sink)(DrawTask &);
extern DrawRawLight g_raw_lights[LIGHT_8 + 1];

void DrawList_Reset();
void DrawList_Begin(bool record);
bool DrawList_IsRecording();
void DrawList_End(u32 width, u32 height);

void Draw_StateDelta(StateDeltaKind kind, u8 index = 0, u16 u16_val = 0, u32 w0 = 0, u32 w1 = 0);
void Draw_StateBlob(StateDeltaKind kind, const void *data, u32 size);
void Draw_MatrixOp(MatrixOpKind kind, u8 param = 0, u16 index_or_count = 0, u32 data = 0);
void Draw_MatrixBytes(MatrixOpKind kind, u8 param, u16 index_or_count, const u8 *raw64);
void Draw_LightOp(LightOpKind kind, u8 index, u8 r = 0, u8 g = 0, u8 b = 0, s8 x = 0, s8 y = 0, s8 z = 0);
void Draw_LoadVertices(u8 v0, u8 count, const Vertex *src);
void Draw_ModifyVertex(u8 vtx, u8 where, u32 val);
void Draw_RecordTriangle(u8 a, u8 b, u8 c, DrawTriangleMode mode);
void Draw_DMATriangles(const DKRTriangle *tris, u16 count);
void Draw_Line(u8 a, u8 b, float width);
void Draw_SpriteQuad(const DrawVertex (&quad)[4]);
void Draw_FillRect(s32 ulx, s32 uly, s32 lrx, s32 lry);
void Draw_TexRect(const DrawTexRectPayload &payload);
void Draw_SetDepthImage(u32 address);
void Draw_SetColorImage(u32 address);
void Draw_LoadTile(u16 tmem, u16 line, u16 bpl, u16 height, u32 pitch, u32 address, bool interleave_qwords);
void Draw_LoadBlock(u16 tmem, u16 dxt, u16 bytes, u8 size, u32 address);
void Draw_LoadTLUT(u16 tmem, u16 count, u32 address);
void Draw_CaptureBackground();
void Draw_ReplayTmemOp(const DrawTmemOp &op, const u8 *bytes, u64 *tmem_out);
