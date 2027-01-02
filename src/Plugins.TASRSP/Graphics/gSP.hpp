/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "GBI.hpp"
#include "gDP.hpp"

#define CHANGED_VIEWPORT 0x01
#define CHANGED_MATRIX 0x02
#define CHANGED_COLORBUFFER 0x04
#define CHANGED_GEOMETRYMODE 0x08
#define CHANGED_TEXTURE 0x10
#define CHANGED_FOGPOSITION 0x10

enum VertexClip : u8
{
    CLIP_LEFT = 1 << 0,
    CLIP_RIGHT = 1 << 1,
    CLIP_BOTTOM = 1 << 2,
    CLIP_TOP = 1 << 3,
    CLIP_NEAR = 1 << 4,
    CLIP_FAR = 1 << 5,
    CLIP_BEHIND_EYE = 1 << 6,
};

struct SPVertex
{
    f32 x, y, z, w;
    f32 r, g, b, a;
    f32 s, t;
    s16 flag;
    u8 clip;
    bool widescreenAdjusted2D;
    bool background;
};

using SPTriangle = SPVertex[3];

struct SPPipelineState
{
    struct
    {
        f32 scales, scalet;
        s32 level, on, tile;
    } texture;

    struct
    {
        f32 vscale[4];
        f32 vtrans[4];
        f32 x, y, width, height;
        f32 nearz, farz;
    } viewport;

    struct
    {
        s16 multiplier, offset;
    } fog;

    struct
    {
        u32 address, width, height, format, size, palette;
    } bgImage;

    u32 geometryMode;
};

struct SPDrawState : SPPipelineState
{
    gDPTile *textureTile[2];
    u32 changed;
};

struct gSPInfo : SPDrawState
{
    u32 segment[16];

    struct
    {
        u32 modelViewi, stackSize, billboard;
        f32 modelView[32][4][4];
        f32 projection[4][4];
        f32 combined[4][4];
    } matrix;

    struct
    {
        f32 A, B, C, D;
        f32 X, Y;
        f32 baseScaleX, baseScaleY;
    } objMatrix;

    SPVertex vertices[80];

    u32 vertexColorBase;
    u32 vertexi;

    struct alignas(16)
    {
        f32 color[4];
        f32 direction[4];
    } lights[LIGHT_8 + 1];

    s32 numLights;

    u32 status[4];

    struct
    {
        u32 vtx, mtx;
    } DMAOffsets;
};

extern gSPInfo gSP;

enum class MatrixOpKind : u8;

constexpr u8 CANON_MTX_PROJECTION = 1 << 0;
constexpr u8 CANON_MTX_LOAD = 1 << 1;
constexpr u8 CANON_MTX_PUSH = 1 << 2;

void gSP_ResetLazy();
void gSP_BeginTask();
void gSP_EndTask();
void gSP_RunF3DHeadless(const u8 *rdram, u32 rdram_size, size_t &command_count, bool ultra_fast_forward);
void gSP_RunF3DEX2Headless(
    const u8 *rdram, u32 rdram_size, size_t &command_count, bool ultra_fast_forward, bool &switched_ucode);
void gSP_ApplyMatrixOp(f32 modelView[32][4][4], f32 projection[4][4], f32 combined[4][4], u32 &modelViewi,
    u32 stackSize, u32 &changed, u32 &billboard, MatrixOpKind kind, u8 param, u16 index_or_count, u32 data,
    const u8 *bytes);

void gSPLoadUcodeEx(u32 uc_start, u32 uc_dstart, u16 uc_dsize);
void gSPNoOp();
void gSPMatrix(u32 matrix, u8 param);
void gSPDMAMatrix(u32 matrix, u8 index, u8 multiply);
void gSPViewport(u32 v, bool f3dex3 = false);
void gSPForceMatrix(u32 mptr);
void gSPSetBillboard(u32 billboard);
void gSPSetModelViewIndex(u32 index);
void gSPLight(u32 l, s32 n);
void gSPLookAt(u32 l);
void gSPVertex(u32 v, u32 n, u32 v0);
void gSPCIVertex(u32 v, u32 n, u32 v0);
void gSPDMAVertex(u32 v, u32 n, u32 v0);
void gSPDisplayList(u32 dl);
void gSPDMADisplayList(u32 dl, u32 n);
void gSPBranchList(u32 dl);
void gSPBranchLessZ(u32 branchdl, u32 vtx, f32 zval);
void gSPSprite2DBase(u32 base);
using SPTriangleHandler = void (*)(s32 v0, s32 v1, s32 v2);
SPTriangleHandler gSPSelectTriangleHandler();
void gSP1Triangle(s32 v0, s32 v1, s32 v2, s32 flag);
void gSP2Triangles(s32 v00, s32 v01, s32 v02, s32 flag0, s32 v10, s32 v11, s32 v12, s32 flag1);
void gSP4Triangles(
    s32 v00, s32 v01, s32 v02, s32 v10, s32 v11, s32 v12, s32 v20, s32 v21, s32 v22, s32 v30, s32 v31, s32 v32);
void gSPDMATriangles(u32 tris, u32 n);
void gSP1Quadrangle(s32 v0, s32 v1, s32 v2, s32 v4);
void gSPCullDisplayList(u32 v0, u32 vn);
void gSPPopMatrix(u32 param);
void gSPPopMatrixN(u32 param, u32 num);
void gSPSegment(s32 seg, s32 base);
void gSPClipRatio(u32 r);
void gSPInsertMatrix(u32 where, u32 num);
void gSPModifyVertex(u32 vtx, u32 where, u32 val);
void gSPNumLights(s32 n);
void gSPLightColor(u32 lightNum, u32 packedColor);
void gSPFogFactor(s16 fm, s16 fo);
void gSPPerspNormalize(u16 scale);
void gSPTexture(f32 sc, f32 tc, s32 level, s32 tile, s32 on);
void gSPEndDisplayList();
void gSPGeometryMode(u32 clear, u32 set);
void gSPSetGeometryMode(u32 mode);
void gSPClearGeometryMode(u32 mode);
void gSPLine3D(s32 v0, s32 v1, s32 flag);
void gSPLineW3D(s32 v0, s32 v1, s32 wd, s32 flag);
void gSPObjRectangle(u32 sp);
void gSPObjSprite(u32 sp);
void gSPObjLoadTxtr(u32 tx);
void gSPObjLoadTxSprite(u32 txsp);
void gSPObjLoadTxRectR(u32 txsp);
void gSPBgRect1Cyc(u32 bg);
void gSPBgRectCopy(u32 bg);
void gSPObjMatrix(u32 mtx);
void gSPObjSubMatrix(u32 mtx);
void gSPSetDMAOffsets(u32 mtxoffset, u32 vtxoffset);
void gSPSetVertexColorBase(u32 base);
