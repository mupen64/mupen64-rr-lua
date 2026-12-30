/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "N64.hpp"
#include "GBI.hpp"
#include "RSP.hpp"
#include "gDP.hpp"
#include "gSP.hpp"
#include "Types.hpp"
#include "DrawList.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdlib>

gDPInfo gDP;

static inline void emit_other_mode(u64 prev)
{
    if (gDP.otherMode._u64 != prev) Draw_StateDelta(StateDeltaKind::OtherMode, 0, 0, gDP.otherMode.h, gDP.otherMode.l);
}

void gDPSetOtherMode(u32 mode0, u32 mode1)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.h = mode0;
    gDP.otherMode.l = mode1;
    emit_other_mode(prev);
}

void gDPSetPrimDepth(u16 z, u16 dz)
{
    gDP.primDepth.z =
        std::min(1.0f, std::max(0.0f, (_FIXED2FLOAT(z, 15) - gSP.viewport.vtrans[2]) / gSP.viewport.vscale[2]));
    gDP.primDepth.deltaZ = dz;
    Draw_StateDelta(StateDeltaKind::PrimDepth, 0, z, dz);
}

void gDPPipelineMode(u32 mode)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.pipelineMode = mode;
    emit_other_mode(prev);
}

void gDPSetCycleType(u32 type)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.cycleType = type;
    emit_other_mode(prev);
}

void gDPSetTexturePersp(u32 enable)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.texturePersp = enable;
    emit_other_mode(prev);
}

void gDPSetTextureDetail(u32 type)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.textureDetail = type;
    emit_other_mode(prev);
}

void gDPSetTextureLOD(u32 mode)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.textureLOD = mode;
    emit_other_mode(prev);
}

void gDPSetTextureLUT(u32 mode)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.textureLUT = mode;
    emit_other_mode(prev);
}

void gDPSetTextureFilter(u32 type)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.textureFilter = type;
    emit_other_mode(prev);
}

void gDPSetTextureConvert(u32 type)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.textureConvert = type;
    emit_other_mode(prev);
}

void gDPSetCombineKey(u32 type)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.combineKey = type;
    emit_other_mode(prev);
}

void gDPSetColorDither(u32 type)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.colorDither = type;
    emit_other_mode(prev);
}

void gDPSetAlphaDither(u32 type)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.alphaDither = type;
    emit_other_mode(prev);
}

void gDPSetAlphaCompare(u32 mode)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.alphaCompare = mode;
    emit_other_mode(prev);
}

void gDPSetDepthSource(u32 source)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.depthSource = source;
    emit_other_mode(prev);
}

void gDPSetRenderMode(u32 mode1, u32 mode2)
{
    const u64 prev = gDP.otherMode._u64;
    gDP.otherMode.l &= 0x00000007;
    gDP.otherMode.l |= mode1 | mode2;
    emit_other_mode(prev);
}

void gDPSetCombine(s32 muxs0, s32 muxs1)
{
    if (gDP.combine.muxs0 == static_cast<u32>(muxs0) && gDP.combine.muxs1 == static_cast<u32>(muxs1)) return;
    gDP.combine.muxs0 = muxs0;
    gDP.combine.muxs1 = muxs1;
    Draw_StateDelta(StateDeltaKind::Combine, 0, 0, static_cast<u32>(muxs0), static_cast<u32>(muxs1));
}

void gDPSetColorImage(u32 format, u32 size, u32 width, u32 address)
{
    address = RSP_SegmentToPhysical(address);
    const u32 phys = RSP_SegmentToPhysical(address);

    gDP.colorImage.format = format;
    gDP.colorImage.size = size;
    gDP.colorImage.width = width;
    if (gDP.colorImage.address != phys)
    {
        gDP.colorImage.address = phys;
        Draw_SetColorImage(phys);
    }
}

void gDPSetTextureImage(u32 format, u32 size, u32 width, u32 address)
{
    const u32 phys = RSP_SegmentToPhysical(address);
    const u32 bpl = width << size >> 1;
    if (gDP.textureImage.format == format && gDP.textureImage.size == size && gDP.textureImage.width == width &&
        gDP.textureImage.address == phys && gDP.textureImage.bpl == bpl)
        return;

    gDP.textureImage.format = format;
    gDP.textureImage.size = size;
    gDP.textureImage.width = width;
    gDP.textureImage.address = phys;
    gDP.textureImage.bpl = bpl;

    Draw_StateDelta(StateDeltaKind::TextureImage, static_cast<u8>((format << 4) | (size & 0xF)),
        static_cast<u16>(width), phys, bpl);
}

void gDPSetDepthImage(u32 address)
{
    const u32 phys = RSP_SegmentToPhysical(address);
    gDP.depthImageAddress = phys;
    Draw_SetDepthImage(phys);
}

void gDPSetEnvColor(u32 r, u32 g, u32 b, u32 a)
{
    const f32 fr = r * 0.0039215689f;
    const f32 fg = g * 0.0039215689f;
    const f32 fb = b * 0.0039215689f;
    const f32 fa = a * 0.0039215689f;
    if (gDP.envColor.r == fr && gDP.envColor.g == fg && gDP.envColor.b == fb && gDP.envColor.a == fa) return;
    gDP.envColor.r = fr;
    gDP.envColor.g = fg;
    gDP.envColor.b = fb;
    gDP.envColor.a = fa;
    Draw_StateDelta(StateDeltaKind::EnvColor, 0, 0, (r << 24) | (g << 16) | (b << 8) | a);
}

void gDPSetBlendColor(u32 r, u32 g, u32 b, u32 a)
{
    const f32 fr = r * 0.0039215689f;
    const f32 fg = g * 0.0039215689f;
    const f32 fb = b * 0.0039215689f;
    const f32 fa = a * 0.0039215689f;
    if (gDP.blendColor.r == fr && gDP.blendColor.g == fg && gDP.blendColor.b == fb && gDP.blendColor.a == fa) return;
    gDP.blendColor.r = fr;
    gDP.blendColor.g = fg;
    gDP.blendColor.b = fb;
    gDP.blendColor.a = fa;
    Draw_StateDelta(StateDeltaKind::BlendColor, 0, 0, (r << 24) | (g << 16) | (b << 8) | a);
}

void gDPSetFogColor(u32 r, u32 g, u32 b, u32 a)
{
    const f32 fr = r * 0.0039215689f;
    const f32 fg = g * 0.0039215689f;
    const f32 fb = b * 0.0039215689f;
    const f32 fa = a * 0.0039215689f;
    if (gDP.fogColor.r == fr && gDP.fogColor.g == fg && gDP.fogColor.b == fb && gDP.fogColor.a == fa) return;
    gDP.fogColor.r = fr;
    gDP.fogColor.g = fg;
    gDP.fogColor.b = fb;
    gDP.fogColor.a = fa;
    Draw_StateDelta(StateDeltaKind::FogColor, 0, 0, (r << 24) | (g << 16) | (b << 8) | a);
}

void gDPSetFillColor(u32 c)
{
    gDP.fillColor.r = _SHIFTR(c, 11, 5) * 0.032258064f;
    gDP.fillColor.g = _SHIFTR(c, 6, 5) * 0.032258064f;
    gDP.fillColor.b = _SHIFTR(c, 1, 5) * 0.032258064f;
    gDP.fillColor.a = _SHIFTR(c, 0, 1);
    gDP.fillColor.z = _SHIFTR(c, 2, 14);
    gDP.fillColor.dz = _SHIFTR(c, 0, 2);
    Draw_StateDelta(StateDeltaKind::FillColor, 0, 0, c);
}

void gDPSetPrimColor(u32 m, u32 l, u32 r, u32 g, u32 b, u32 a)
{
    const f32 fl = l * 0.0039215689f;
    const f32 fr = r * 0.0039215689f;
    const f32 fg = g * 0.0039215689f;
    const f32 fb = b * 0.0039215689f;
    const f32 fa = a * 0.0039215689f;
    if (gDP.primColor.m == m && gDP.primColor.l == fl && gDP.primColor.r == fr && gDP.primColor.g == fg &&
        gDP.primColor.b == fb && gDP.primColor.a == fa)
        return;
    gDP.primColor.m = m;
    gDP.primColor.l = fl;
    gDP.primColor.r = fr;
    gDP.primColor.g = fg;
    gDP.primColor.b = fb;
    gDP.primColor.a = fa;
    Draw_StateDelta(StateDeltaKind::PrimColor, 0, static_cast<u16>(l), (r << 24) | (g << 16) | (b << 8) | a, m);
}

void gDPSetTile(u32 format, u32 size, u32 line, u32 tmem, u32 tile, u32 palette, u32 cmt, u32 cms, u32 maskt, u32 masks,
    u32 shiftt, u32 shifts)
{
    if (((size == G_IM_SIZ_4b) || (size == G_IM_SIZ_8b)) && (format == G_IM_FMT_RGBA)) format = G_IM_FMT_CI;

    auto &t = gDP.tiles[tile];
    t.format = format;
    t.size = size;
    t.line = line;
    t.tmem = tmem;
    t.palette = palette;
    t.cmt = cmt;
    t.cms = cms;
    t.maskt = maskt;
    t.masks = masks;
    t.shiftt = shiftt;
    t.shifts = shifts;

    if (!t.masks) t.clamps = 1;
    if (!t.maskt) t.clampt = 1;

    const u32 w0 = ((format & 7u) << 21) | ((size & 3u) << 19) | ((line & 0x1FFu) << 9) | (tmem & 0x1FFu);
    const u32 w1 = ((palette & 0xFu) << 20) | ((cmt & 3u) << 18) | ((maskt & 0xFu) << 14) | ((shiftt & 0xFu) << 10) |
                   ((cms & 3u) << 8) | ((masks & 0xFu) << 4) | (shifts & 0xFu);
    Draw_StateDelta(StateDeltaKind::Tile, static_cast<u8>(tile), 0, w0, w1);
}

void gDPSetTileSize(u32 tile, u32 uls, u32 ult, u32 lrs, u32 lrt)
{
    auto &t = gDP.tiles[tile];
    t.uls = _SHIFTR(uls, 2, 10);
    t.ult = _SHIFTR(ult, 2, 10);
    t.lrs = _SHIFTR(lrs, 2, 10);
    t.lrt = _SHIFTR(lrt, 2, 10);

    t.fuls = _FIXED2FLOAT(uls, 2);
    t.fult = _FIXED2FLOAT(ult, 2);
    t.flrs = _FIXED2FLOAT(lrs, 2);
    t.flrt = _FIXED2FLOAT(lrt, 2);

    const u32 w0 = ((uls & 0xFFFu) << 12) | (ult & 0xFFFu);
    const u32 w1 = ((lrs & 0xFFFu) << 12) | (lrt & 0xFFFu);
    Draw_StateDelta(StateDeltaKind::TileSize, static_cast<u8>(tile), 0, w0, w1);
}

void gDPLoadTile(u32 tile, u32 uls, u32 ult, u32 lrs, u32 lrt)
{
    if (!DrawList_IsRecording()) return;

    gDPSetTileSize(tile, uls, ult, lrs, lrt);
    gDP.loadTile = &gDP.tiles[tile];

    if (gDP.loadTile->line == 0) return;

    const u32 address = gDP.textureImage.address + gDP.loadTile->ult * gDP.textureImage.bpl +
                        (gDP.loadTile->uls << gDP.textureImage.size >> 1);
    const u32 bpl = (gDP.loadTile->lrs - gDP.loadTile->uls + 1) << gDP.loadTile->size >> 1;
    const u32 height = gDP.loadTile->lrt - gDP.loadTile->ult + 1;

    if (((address + height * bpl) > RDRAMSize) || (((gDP.loadTile->tmem << 3) + bpl * height) > 4096)) return;

    const bool interleave_qwords = gDP.loadTile->size == G_IM_SIZ_32b;
    const u32 line = interleave_qwords ? gDP.loadTile->line << 1 : gDP.loadTile->line;

    gDP.textureMode = TEXTUREMODE_NORMAL;
    gDP.loadType = LOADTYPE_TILE;
    Draw_StateDelta(StateDeltaKind::LoadType, static_cast<u8>(tile), 0, LOADTYPE_TILE, TEXTUREMODE_NORMAL);
    Draw_LoadTile(static_cast<u16>(gDP.loadTile->tmem), static_cast<u16>(line), static_cast<u16>(bpl),
        static_cast<u16>(height), gDP.textureImage.bpl, address, interleave_qwords);
}

void gDPLoadBlock(u32 tile, u32 uls, u32 ult, u32 lrs, u32 dxt)
{
    if (!DrawList_IsRecording()) return;

    gDPSetTileSize(tile, uls, ult, lrs, dxt);
    gDP.loadTile = &gDP.tiles[tile];

    const u32 bytes = (lrs + 1) << gDP.loadTile->size >> 1;
    const u32 address = gDP.textureImage.address + ult * gDP.textureImage.bpl + (uls << gDP.textureImage.size >> 1);

    if ((bytes == 0) || ((address + bytes) > RDRAMSize) || (((gDP.loadTile->tmem << 3) + bytes) > 4096)) return;

    gDP.textureMode = TEXTUREMODE_NORMAL;
    gDP.loadType = LOADTYPE_BLOCK;
    Draw_StateDelta(StateDeltaKind::LoadType, static_cast<u8>(tile), 0, LOADTYPE_BLOCK, TEXTUREMODE_NORMAL);
    Draw_LoadBlock(static_cast<u16>(gDP.loadTile->tmem), static_cast<u16>(dxt), static_cast<u16>(bytes),
        static_cast<u8>(gDP.loadTile->size), address);
}

void gDPLoadTLUT(u32 tile, u32 uls, u32 ult, u32 lrs, u32 lrt)
{
    if (!DrawList_IsRecording()) return;

    gDPSetTileSize(tile, uls, ult, lrs, lrt);

    u32 count = (gDP.tiles[tile].lrs - gDP.tiles[tile].uls + 1) * (gDP.tiles[tile].lrt - gDP.tiles[tile].ult + 1);
    const u32 address = gDP.textureImage.address + gDP.tiles[tile].ult * gDP.textureImage.bpl +
                        (gDP.tiles[tile].uls << gDP.textureImage.size >> 1);
    const u32 tmem = gDP.tiles[tile].tmem;

    // Limit because it would crash otherwise on some romhacks (e.g. B3313 v0.7)
    constexpr u32 tmem_words = 512;
    if (tmem >= tmem_words || address + 4 > RDRAMSize) return;
    count = std::min(count, tmem_words - tmem);
    count = std::min(count, (RDRAMSize - address - 2) / 2);

    Draw_LoadTLUT(static_cast<u16>(tmem), static_cast<u16>(count), address);
}

void gDPSetScissor(u32 mode, f32 ulx, f32 uly, f32 lrx, f32 lry)
{
    if (gDP.scissor.mode == mode && gDP.scissor.ulx == ulx && gDP.scissor.uly == uly && gDP.scissor.lrx == lrx &&
        gDP.scissor.lry == lry)
        return;
    gDP.scissor.mode = mode;
    gDP.scissor.ulx = ulx;
    gDP.scissor.uly = uly;
    gDP.scissor.lrx = lrx;
    gDP.scissor.lry = lry;
    Draw_StateBlob(StateDeltaKind::Scissor, &gDP.scissor, sizeof(gDP.scissor));
}

void gDPFillRectangle(s32 ulx, s32 uly, s32 lrx, s32 lry)
{
    if (!DrawList_IsRecording()) return;
    Draw_FillRect(ulx, uly, lrx, lry);
}

void gDPSetConvert(s32 k0, s32 k1, s32 k2, s32 k3, s32 k4, s32 k5)
{
    if (gDP.convert.k0 == k0 && gDP.convert.k1 == k1 && gDP.convert.k2 == k2 && gDP.convert.k3 == k3 &&
        gDP.convert.k4 == k4 && gDP.convert.k5 == k5)
        return;
    gDP.convert.k0 = k0;
    gDP.convert.k1 = k1;
    gDP.convert.k2 = k2;
    gDP.convert.k3 = k3;
    gDP.convert.k4 = k4;
    gDP.convert.k5 = k5;
    Draw_StateBlob(StateDeltaKind::Convert, &gDP.convert, sizeof(gDP.convert));
}

void gDPSetKeyR(u32 cR, u32 sR, u32 wR)
{
    gDP.key.center.r = cR * 0.0039215689f;
    gDP.key.scale.r = sR * 0.0039215689f;
    gDP.key.width.r = wR * 0.0039215689f;
    Draw_StateDelta(StateDeltaKind::KeyR, 0, 0, ((cR & 0xFFu) << 16) | (sR & 0xFFu), wR);
}

void gDPSetKeyGB(u32 cG, u32 sG, u32 wG, u32 cB, u32 sB, u32 wB)
{
    gDP.key.center.g = cG * 0.0039215689f;
    gDP.key.scale.g = sG * 0.0039215689f;
    gDP.key.width.g = wG * 0.0039215689f;
    gDP.key.center.b = cB * 0.0039215689f;
    gDP.key.scale.b = sB * 0.0039215689f;
    gDP.key.width.b = wB * 0.0039215689f;
    Draw_StateDelta(StateDeltaKind::KeyGB, 0, 0,
        ((cG & 0xFFu) << 24) | ((sG & 0xFFu) << 16) | ((cB & 0xFFu) << 8) | (sB & 0xFFu),
        ((wG & 0xFFFFu) << 16) | (wB & 0xFFFFu));
}

void gDPTextureRectangle(f32 ulx, f32 uly, f32 lrx, f32 lry, s32 tile, f32 s, f32 t, f32 dsdx, f32 dtdy, bool flip)
{
    if (!DrawList_IsRecording()) return;

    if (gDP.textureMode == TEXTUREMODE_NORMAL) gDP.textureMode = TEXTUREMODE_TEXRECT;
    Draw_TexRect({ulx, uly, lrx, lry, s, t, dsdx, dtdy, tile, flip});
}

void gDPFullSync()
{
    *MI_INTR |= MI_INTR_DP;
}

void gDPTileSync()
{
}

void gDPPipeSync()
{
}

void gDPLoadSync()
{
}

void gDPNoOp()
{
}
