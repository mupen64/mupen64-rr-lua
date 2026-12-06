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
#include "FrameBuffer.hpp"
#include "gSP.hpp"
#include "Types.hpp"
#include "convert.hpp"
#include "OpenGL.hpp"
#include "CRC.hpp"
#include "DepthBuffer.hpp"
#include "VI.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>

gDPInfo gDP;

void gDPSetOtherMode(u32 mode0, u32 mode1)
{
    gDP.otherMode.h = mode0;
    gDP.otherMode.l = mode1;

    gDP.changed |= CHANGED_RENDERMODE | CHANGED_CYCLETYPE | CHANGED_ALPHACOMPARE;

    DebugMsg(
        L"gDPSetOtherMode( %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s, %s | %s | %s%s%s%s%s | %s | %s%s%s );",
        AlphaDitherText[gDP.otherMode.alphaDither], ColorDitherText[gDP.otherMode.colorDither],
        CombineKeyText[gDP.otherMode.combineKey], TextureConvertText[gDP.otherMode.textureConvert],
        TextureFilterText[gDP.otherMode.textureFilter], TextureLUTText[gDP.otherMode.textureLUT],
        TextureLODText[gDP.otherMode.textureLOD], TextureDetailText[gDP.otherMode.textureDetail],
        TexturePerspText[gDP.otherMode.texturePersp], CycleTypeText[gDP.otherMode.cycleType],
        PipelineModeText[gDP.otherMode.pipelineMode], AlphaCompareText[gDP.otherMode.alphaCompare],
        DepthSourceText[gDP.otherMode.depthSource], gDP.otherMode.AAEnable ? "AA_EN | " : "",
        gDP.otherMode.depthCompare ? "Z_CMP | " : "", gDP.otherMode.depthUpdate ? "Z_UPD | " : "",
        gDP.otherMode.imageRead ? "IM_RD | " : "", CvgDestText[gDP.otherMode.cvgDest],
        DepthModeText[gDP.otherMode.depthMode], gDP.otherMode.cvgXAlpha ? "CVG_X_ALPHA | " : "",
        gDP.otherMode.alphaCvgSel ? "ALPHA_CVG_SEL | " : "", gDP.otherMode.forceBlender ? "FORCE_BL" : "");
}

void gDPSetPrimDepth(u16 z, u16 dz)
{
    gDP.primDepth.z =
        std::min(1.0f, std::max(0.0f, (_FIXED2FLOAT(z, 15) - gSP.viewport.vtrans[2]) / gSP.viewport.vscale[2]));
    gDP.primDepth.deltaZ = dz;

    DebugMsg(L"gDPSetPrimDepth( %f, %f );\n", gDP.primDepth.z, gDP.primDepth.deltaZ);
}

void gDPPipelineMode(u32 mode)
{
    gDP.otherMode.pipelineMode = mode;

    DebugMsg(L"gDPPipelineMode( %s );\n", PipelineModeText[gDP.otherMode.pipelineMode]);
}

void gDPSetCycleType(u32 type)
{
    gDP.otherMode.cycleType = type;

    gDP.changed |= CHANGED_CYCLETYPE;

    DebugMsg(L"gDPSetCycleType( %s );\n", CycleTypeText[gDP.otherMode.cycleType]);
}

void gDPSetTexturePersp(u32 enable)
{
    gDP.otherMode.texturePersp = enable;

    DebugMsg(L"gDPSetTexturePersp( %s );\n", TexturePerspText[gDP.otherMode.texturePersp]);
}

void gDPSetTextureDetail(u32 type)
{
    gDP.otherMode.textureDetail = type;

    DebugMsg(L"gDPSetTextureDetail( %s );\n", TextureDetailText[gDP.otherMode.textureDetail]);
}

void gDPSetTextureLOD(u32 mode)
{
    gDP.otherMode.textureLOD = mode;

    DebugMsg(L"gDPSetTextureLOD( %s );\n", TextureLODText[gDP.otherMode.textureLOD]);
}

void gDPSetTextureLUT(u32 mode)
{
    gDP.otherMode.textureLUT = mode;

    DebugMsg(L"gDPSetTextureLUT( %s );\n", TextureLUTText[gDP.otherMode.textureLUT]);
}

void gDPSetTextureFilter(u32 type)
{
    gDP.otherMode.textureFilter = type;

    DebugMsg(L"gDPSetTextureFilter( %s );\n", TextureFilterText[gDP.otherMode.textureFilter]);
}

void gDPSetTextureConvert(u32 type)
{
    gDP.otherMode.textureConvert = type;

    DebugMsg(L"gDPSetTextureConvert( %s );\n", TextureConvertText[gDP.otherMode.textureConvert]);
}

void gDPSetCombineKey(u32 type)
{
    gDP.otherMode.combineKey = type;

    DebugMsg(L"gDPSetCombineKey( %s );\n", CombineKeyText[gDP.otherMode.combineKey]);
}

void gDPSetColorDither(u32 type)
{
    gDP.otherMode.colorDither = type;

    DebugMsg(L"gDPSetColorDither( %s );\n", ColorDitherText[gDP.otherMode.colorDither]);
}

void gDPSetAlphaDither(u32 type)
{
    gDP.otherMode.alphaDither = type;

    DebugMsg(L"gDPSetAlphaDither( %s );\n", AlphaDitherText[gDP.otherMode.alphaDither]);
}

void gDPSetAlphaCompare(u32 mode)
{
    gDP.otherMode.alphaCompare = mode;

    gDP.changed |= CHANGED_ALPHACOMPARE;

    DebugMsg(L"gDPSetAlphaCompare( %s );\n", AlphaCompareText[gDP.otherMode.alphaCompare]);
}

void gDPSetDepthSource(u32 source)
{
    gDP.otherMode.depthSource = source;

    DebugMsg(L"gDPSetDepthSource( %s );\n", DepthSourceText[gDP.otherMode.depthSource]);
}

void gDPSetRenderMode(u32 mode1, u32 mode2)
{
    gDP.otherMode.l &= 0x00000007;
    gDP.otherMode.l |= mode1 | mode2;

    gDP.changed |= CHANGED_RENDERMODE;

    // THIS IS INCOMPLETE!!!
    DebugMsg(L"gDPSetRenderMode( %s%s%s%s%s | %s | %s%s%s );\n", gDP.otherMode.AAEnable ? "AA_EN | " : "",
        gDP.otherMode.depthCompare ? "Z_CMP | " : "", gDP.otherMode.depthUpdate ? "Z_UPD | " : "",
        gDP.otherMode.imageRead ? "IM_RD | " : "", CvgDestText[gDP.otherMode.cvgDest],
        DepthModeText[gDP.otherMode.depthMode], gDP.otherMode.cvgXAlpha ? "CVG_X_ALPHA | " : "",
        gDP.otherMode.alphaCvgSel ? "ALPHA_CVG_SEL | " : "", gDP.otherMode.forceBlender ? "FORCE_BL" : "");
}

void gDPSetCombine(s32 muxs0, s32 muxs1)
{
    gDP.combine.muxs0 = muxs0;
    gDP.combine.muxs1 = muxs1;

    gDP.changed |= CHANGED_COMBINE;

    DebugMsg(L"gDPSetCombine( %s, %s, %s, %s, %s, %s, %s, %s,\n", saRGBText[gDP.combine.saRGB0],
        sbRGBText[gDP.combine.sbRGB0], mRGBText[gDP.combine.mRGB0], aRGBText[gDP.combine.aRGB0],
        saAText[gDP.combine.saA0], sbAText[gDP.combine.sbA0], mAText[gDP.combine.mA0], aAText[gDP.combine.aA0]);

    DebugMsg(L"               %s, %s, %s, %s, %s, %s, %s, %s );\n", saRGBText[gDP.combine.saRGB1],
        sbRGBText[gDP.combine.sbRGB1], mRGBText[gDP.combine.mRGB1], aRGBText[gDP.combine.aRGB1],
        saAText[gDP.combine.saA1], sbAText[gDP.combine.sbA1], mAText[gDP.combine.mA1], aAText[gDP.combine.aA1]);
}

void gDPSetColorImage(u32 format, u32 size, u32 width, u32 address)
{
    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    address = RSP_SegmentToPhysical(address);

    if (gDP.colorImage.address != address)
    {
        gDP.colorImage.changed = FALSE;

        if (width == VI.width)
            gDP.colorImage.height = VI.height;
        else
            gDP.colorImage.height = 1;
    }

    gDP.colorImage.format = format;
    gDP.colorImage.size = size;
    gDP.colorImage.width = width;
    gDP.colorImage.address = address;
    FrameBuffer_SetColorImage();

    DebugMsg(L"gDPSetColorImage( %s, %s, %i, 0x%08X );\n", ImageFormatText[gDP.colorImage.format],
        ImageSizeText[gDP.colorImage.size], gDP.colorImage.width, gDP.colorImage.address);
}

void gDPSetTextureImage(u32 format, u32 size, u32 width, u32 address)
{
    gDP.textureImage.format = format;
    gDP.textureImage.size = size;
    gDP.textureImage.width = width;
    gDP.textureImage.address = RSP_SegmentToPhysical(address);
    gDP.textureImage.bpl = gDP.textureImage.width << gDP.textureImage.size >> 1;

    DebugMsg(L"gDPSetTextureImage( %s, %s, %i, 0x%08X );\n", ImageFormatText[gDP.textureImage.format],
        ImageSizeText[gDP.textureImage.size], gDP.textureImage.width, gDP.textureImage.address);
}

void gDPSetDepthImage(u32 address)
{
    address = RSP_SegmentToPhysical(address);
    if (FrameBuffer_Enabled())
    {
        if (OGL.numVertices) OGL_DrawTriangles();
        gDP.depthImageAddress = address;
        gDP.depthImageSet = true;
        FrameBuffer_SetColorImage();
    }
    else
    {
        DepthBuffer_SetBuffer(address);
        if (depthBuffer.current->cleared) OGL_ClearDepthBuffer();
        gDP.depthImageAddress = address;
    }

    DebugMsg(L"gDPSetDepthImage( 0x%08X );\n", gDP.depthImageAddress);
}

void gDPSetEnvColor(u32 r, u32 g, u32 b, u32 a)
{
    gDP.envColor.r = r * 0.0039215689f;
    gDP.envColor.g = g * 0.0039215689f;
    gDP.envColor.b = b * 0.0039215689f;
    gDP.envColor.a = a * 0.0039215689f;

    gDP.changed |= CHANGED_COMBINE_COLORS;

    DebugMsg(L"gDPSetEnvColor( %i, %i, %i, %i );\n", r, g, b, a);
}

void gDPSetBlendColor(u32 r, u32 g, u32 b, u32 a)
{
    gDP.blendColor.r = r * 0.0039215689f;
    gDP.blendColor.g = g * 0.0039215689f;
    gDP.blendColor.b = b * 0.0039215689f;
    gDP.blendColor.a = a * 0.0039215689f;

    DebugMsg(L"gDPSetBlendColor( %i, %i, %i, %i );\n", r, g, b, a);
}

void gDPSetFogColor(u32 r, u32 g, u32 b, u32 a)
{
    gDP.fogColor.r = r * 0.0039215689f;
    gDP.fogColor.g = g * 0.0039215689f;
    gDP.fogColor.b = b * 0.0039215689f;
    gDP.fogColor.a = a * 0.0039215689f;

    gDP.changed |= CHANGED_FOGCOLOR;

    DebugMsg(L"gDPSetFogColor( %i, %i, %i, %i );\n", r, g, b, a);
}

void gDPSetFillColor(u32 c)
{
    gDP.fillColorWord = c;
    gDP.fillColor.r = _SHIFTR(c, 11, 5) * 0.032258064f;
    gDP.fillColor.g = _SHIFTR(c, 6, 5) * 0.032258064f;
    gDP.fillColor.b = _SHIFTR(c, 1, 5) * 0.032258064f;
    gDP.fillColor.a = _SHIFTR(c, 0, 1);

    gDP.fillColor.z = _SHIFTR(c, 2, 14);
    gDP.fillColor.dz = _SHIFTR(c, 0, 2);

    DebugMsg(L"gDPSetFillColor( 0x%08X );\n", c);
}

void gDPSetPrimColor(u32 m, u32 l, u32 r, u32 g, u32 b, u32 a)
{
    gDP.primColor.m = m;
    gDP.primColor.l = l * 0.0039215689f;
    gDP.primColor.r = r * 0.0039215689f;
    gDP.primColor.g = g * 0.0039215689f;
    gDP.primColor.b = b * 0.0039215689f;
    gDP.primColor.a = a * 0.0039215689f;

    gDP.changed |= CHANGED_COMBINE_COLORS;

    DebugMsg(L"gDPSetPrimColor( %i, %i, %i, %i, %i, %i );\n", m, l, r, g, b, a);
}

void gDPSetTile(u32 format, u32 size, u32 line, u32 tmem, u32 tile, u32 palette, u32 cmt, u32 cms, u32 maskt, u32 masks,
    u32 shiftt, u32 shifts)
{
    if (((size == G_IM_SIZ_4b) || (size == G_IM_SIZ_8b)) && (format == G_IM_FMT_RGBA)) format = G_IM_FMT_CI;

    gDP.tiles[tile].format = format;
    gDP.tiles[tile].size = size;
    gDP.tiles[tile].line = line;
    gDP.tiles[tile].tmem = tmem;
    gDP.tiles[tile].palette = palette;
    gDP.tiles[tile].cmt = cmt;
    gDP.tiles[tile].cms = cms;
    gDP.tiles[tile].maskt = maskt;
    gDP.tiles[tile].masks = masks;
    gDP.tiles[tile].shiftt = shiftt;
    gDP.tiles[tile].shifts = shifts;

    if (!gDP.tiles[tile].masks) gDP.tiles[tile].clamps = 1;
    if (!gDP.tiles[tile].maskt) gDP.tiles[tile].clampt = 1;

    DebugMsg(L"gDPSetTile( %s, %s, %i, %i, %i, %i, %s%s, %s%s, %i, %i, %i, %i );\n", ImageFormatText[format],
        ImageSizeText[size], line, tmem, tile, palette, cmt & G_TX_MIRROR ? "G_TX_MIRROR" : "G_TX_NOMIRROR",
        cmt & G_TX_CLAMP ? " | G_TX_CLAMP" : "", cms & G_TX_MIRROR ? "G_TX_MIRROR" : "G_TX_NOMIRROR",
        cms & G_TX_CLAMP ? " | G_TX_CLAMP" : "", maskt, masks, shiftt, shifts);
}

void gDPSetTileSize(u32 tile, u32 uls, u32 ult, u32 lrs, u32 lrt)
{
    gDP.tiles[tile].uls = _SHIFTR(uls, 2, 10);
    gDP.tiles[tile].ult = _SHIFTR(ult, 2, 10);
    gDP.tiles[tile].lrs = _SHIFTR(lrs, 2, 10);
    gDP.tiles[tile].lrt = _SHIFTR(lrt, 2, 10);

    gDP.tiles[tile].fuls = _FIXED2FLOAT(uls, 2);
    gDP.tiles[tile].fult = _FIXED2FLOAT(ult, 2);
    gDP.tiles[tile].flrs = _FIXED2FLOAT(lrs, 2);
    gDP.tiles[tile].flrt = _FIXED2FLOAT(lrt, 2);

    gDP.changed |= CHANGED_TILE;

    DebugMsg(L"gDPSetTileSize( %i, %.2f, %.2f, %.2f, %.2f );\n", tile, gDP.tiles[tile].fuls, gDP.tiles[tile].fult,
        gDP.tiles[tile].flrs, gDP.tiles[tile].flrt);
}

void gDPLoadTile(u32 tile, u32 uls, u32 ult, u32 lrs, u32 lrt)
{
    void (*Interleave)(void *mem, u32 numDWords);

    u32 address, height, bpl, line, y;
    u64 *dest;
    u8 *src;

    gDPSetTileSize(tile, uls, ult, lrs, lrt);
    gDP.loadTile = &gDP.tiles[tile];

    if (gDP.loadTile->line == 0) return;

    address = gDP.textureImage.address + gDP.loadTile->ult * gDP.textureImage.bpl +
              (gDP.loadTile->uls << gDP.textureImage.size >> 1);
    bpl = (gDP.loadTile->lrs - gDP.loadTile->uls + 1) << gDP.loadTile->size >> 1;
    height = gDP.loadTile->lrt - gDP.loadTile->ult + 1;

    if (bpl == 0 || height == 0 || uint64_t{address} + uint64_t{height - 1} * gDP.textureImage.bpl + bpl > RDRAMSize ||
        (((gDP.loadTile->tmem << 3) + bpl * height) > 4096)) // Stay within TMEM
    {
        DebugMsg(L"// Attempting to load texture tile out of range\n");
        DebugMsg(L"gDPLoadTile( %i, %i, %i, %i, %i );\n", tile, gDP.loadTile->uls, gDP.loadTile->ult, gDP.loadTile->lrs,
            gDP.loadTile->lrt);
        return;
    }

    // Line given for 32-bit is half what it seems it should since they split the
    // high and low words. I'm cheating by putting them together.
    if (gDP.loadTile->size == G_IM_SIZ_32b)
    {
        line = gDP.loadTile->line << 1;
        Interleave = QWordInterleave;
    }
    else
    {
        line = gDP.loadTile->line;
        Interleave = DWordInterleave;
    }

    if (uint64_t{gDP.loadTile->tmem} * 8 + uint64_t{height - 1} * line * 8 + std::max(bpl, line * 8) > sizeof(TMEM))
        return;

    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    dest = &TMEM[gDP.loadTile->tmem];
    // Load through TMEM even when the source is the current draw attachment.
    for (y = 0; y < height; y++)
    {
        const u32 row = address + y * gDP.textureImage.bpl;
        FrameBuffer_Resolve(row, bpl);
        src = &RDRAM[row];
        unswap_copy(src, (uint8_t *)dest, bpl);
        if (y & 1) Interleave(dest, line);

        dest += line;
    }

    gDP.textureMode = TEXTUREMODE_NORMAL;
    gDP.loadType = LOADTYPE_TILE;
    gDP.changed |= CHANGED_TMEM;

    DebugMsg(L"gDPLoadTile( %i, %i, %i, %i, %i );\n", tile, gDP.loadTile->uls, gDP.loadTile->ult, gDP.loadTile->lrs,
        gDP.loadTile->lrt);
}

void gDPLoadBlock(u32 tile, u32 uls, u32 ult, u32 lrs, u32 dxt)
{
    gDPSetTileSize(tile, uls, ult, lrs, dxt);
    gDP.loadTile = &gDP.tiles[tile];

    u32 bytes = (lrs + 1) << gDP.loadTile->size >> 1;
    u32 address = gDP.textureImage.address + ult * gDP.textureImage.bpl + (uls << gDP.textureImage.size >> 1);

    if ((bytes == 0) || ((address + bytes) > RDRAMSize) || (((gDP.loadTile->tmem << 3) + bytes) > 4096))
    {
        return;
    }

    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    FrameBuffer_Resolve(address, bytes);
    auto src = (u64 *)&RDRAM[address];
    u64 *dest = &TMEM[gDP.loadTile->tmem];

    if (dxt > 0)
    {
        void (*Interleave)(void *mem, u32 numDWords);

        u32 line = (2047 + dxt) / dxt;
        u32 bpl = line << 3;
        u32 height = bytes / bpl;

        if (gDP.loadTile->size == G_IM_SIZ_32b)
            Interleave = QWordInterleave;
        else
            Interleave = DWordInterleave;

        for (u32 y = 0; y < height; y++)
        {
            unswap_copy((uint8_t *)src, (uint8_t *)dest, bpl);
            if (y & 1) Interleave(dest, line);

            src += line;
            dest += line;
        }
    }
    else
        unswap_copy((uint8_t *)src, (uint8_t *)dest, bytes);

    gDP.textureMode = TEXTUREMODE_NORMAL;
    gDP.loadType = LOADTYPE_BLOCK;
    gDP.changed |= CHANGED_TMEM;

    DebugMsg(L"gDPLoadBlock( %i, %i, %i, %i, %i );\n", tile, uls, ult, lrs, dxt);
}

void gDPLoadTLUT(u32 tile, u32 uls, u32 ult, u32 lrs, u32 lrt)
{
    gDPSetTileSize(tile, uls, ult, lrs, lrt);

    u32 count = (gDP.tiles[tile].lrs - gDP.tiles[tile].uls + 1) * (gDP.tiles[tile].lrt - gDP.tiles[tile].ult + 1);
    u32 address = gDP.textureImage.address + gDP.tiles[tile].ult * gDP.textureImage.bpl +
                  (gDP.tiles[tile].uls << gDP.textureImage.size >> 1);
    const u32 tmem = gDP.tiles[tile].tmem;

    // Limit because it would crash otherwise on some romhacks (e.g. B3313 v0.7)
    const u32 tmem_words = sizeof(TMEM) / sizeof(TMEM[0]);
    if (tmem >= tmem_words || address + 4 > RDRAMSize) return;
    count = std::min(count, tmem_words - tmem);
    count = std::min(count, (RDRAMSize - address - 2) / 2);

    if (FrameBuffer_Enabled() && OGL.numVertices) OGL_DrawTriangles();
    FrameBuffer_Resolve(address, count * 2);
    auto dest = (u16 *)&TMEM[tmem];
    auto src = (u16 *)&RDRAM[address];

    u32 i = 0;
    while (i < count)
    {
        const u32 group = tmem + i;
        for (u16 j = 0; (j < 16) && (i < count); j++, i++)
        {
            u16 color = swapword(src[i ^ 1]);

            *dest = color;
            // dest[1] = color;
            // dest[2] = color;
            // dest[3] = color;

            dest += 4;
        }

        // Only the upper half of TMEM holds palettes.
        if (group >= 256)
        {
            const u32 pal = (group - 256) >> 4;
            gDP.paletteCRC16[pal] = CRC_CalculatePalette(0xFFFFFFFF, &TMEM[256 + (pal << 4)], 16);
        }
    }

    gDP.paletteCRC256 = CRC_Calculate(0xFFFFFFFF, gDP.paletteCRC16, 64);

    gDP.changed |= CHANGED_TMEM;

    DebugMsg(L"gDPLoadTLUT( %i, %i, %i, %i, %i );\n", tile, gDP.tiles[tile].uls, gDP.tiles[tile].ult,
        gDP.tiles[tile].lrs, gDP.tiles[tile].lrt);
}

void gDPSetScissor(u32 mode, f32 ulx, f32 uly, f32 lrx, f32 lry)
{
    const auto is_sm64_border_scissor =
        (ulx == 0 && uly == 0 && lrx == 320 && lry == 240) || (ulx == 0 && uly == 8 && lrx == 320 && lry == 232);

    if (OGL.ignoreScissor && is_sm64_border_scissor)
    {
        ulx = 0;
        uly = 0;
        lrx = 320;
        lry = 240;
    }

    gDP.scissor.mode = mode;
    gDP.scissor.ulx = ulx;
    gDP.scissor.uly = uly;
    gDP.scissor.lrx = lrx;
    gDP.scissor.lry = lry;

    gDP.changed |= CHANGED_SCISSOR;

    DebugMsg(L"gDPSetScissor( %s, %.2f, %.2f, %.2f, %.2f );\n", ScissorModeText[gDP.scissor.mode], gDP.scissor.ulx,
        gDP.scissor.uly, gDP.scissor.lrx, gDP.scissor.lry);
}

void gDPFillRectangle(s32 ulx, s32 uly, s32 lrx, s32 lry)
{
    if (gDP.otherMode.cycleType == G_CYC_FILL)
    {
        lrx++;
        lry++;
    }
    else if (lry == uly)
        ++lry;

    u32 fill_color = (u32)gDP.fillColor.r | ((u32)gDP.fillColor.g << 8) | ((u32)gDP.fillColor.b << 16) |
                     ((u32)gDP.fillColor.a << 24);

    const bool depth_alias =
        gDP.depthImageAddress == gDP.colorImage.address && (!FrameBuffer_Enabled() || gDP.depthImageSet);
    if (depth_alias || (!FrameBuffer_Enabled() && gDP.otherMode.cycleType == G_CYC_FILL && fill_color == 0x01010100))
    {
        if (FrameBuffer_Enabled())
        {
            if (OGL.numVertices) OGL_DrawTriangles();
            const int right = std::min(lrx, static_cast<int>(gDP.scissor.lrx));
            const int bottom = std::min(lry, static_cast<int>(gDP.scissor.lry));
            if (bottom > 0)
                FrameBuffer_ClearDepth(gDP.colorImage.width, bottom, std::max(ulx, static_cast<int>(gDP.scissor.ulx)),
                    std::max(uly, static_cast<int>(gDP.scissor.uly)), right, bottom);
            return;
        }
        OGL_ClearDepthBuffer();
        DepthBuffer *buffer = DepthBuffer_FindBuffer(gDP.colorImage.address);
        if (buffer) buffer->cleared = TRUE;
        return;
    }

    const auto is_sm64_border_rect =
        (ulx == 0 && uly == 0 && lrx == 320 && lry == 8) || (ulx == 0 && uly == 232 && lrx == 320 && lry == 240);
    const auto ignore = OGL.ignoreScissor && is_sm64_border_rect;

    // SM64 fills only the area between the borders during screen transitions.
    if (OGL.ignoreScissor && gDP.otherMode.cycleType == G_CYC_FILL && ulx == 0 && uly == 8 && lrx == 320 && lry == 232)
    {
        uly = 0;
        lry = 240;
    }

    // We still need to set the correct gdp state even if we're ignoring the draw
    const bool native_fill =
        !ignore && gDP.otherMode.cycleType == G_CYC_FILL && OGL_FillNativeRect(ulx, uly, lrx, lry, gDP.fillColorWord);
    if (!ignore && !native_fill)
        OGL_DrawRect(
            ulx, uly, lrx, lry, (gDP.otherMode.cycleType == G_CYC_FILL) ? &gDP.fillColor.r : &gDP.blendColor.r);

    if (depthBuffer.current) depthBuffer.current->cleared = FALSE;
    gDP.colorImage.changed = TRUE;
    gDP.colorImage.height = std::max((s32)gDP.colorImage.height, lry);

    DebugMsg(L"gDPFillRectangle( %i, %i, %i, %i );\n", ulx, uly, lrx, lry);
}

void gDPSetConvert(s32 k0, s32 k1, s32 k2, s32 k3, s32 k4, s32 k5)
{
    gDP.convert.k0 = k0;
    gDP.convert.k1 = k1;
    gDP.convert.k2 = k2;
    gDP.convert.k3 = k3;
    gDP.convert.k4 = k4;
    gDP.convert.k5 = k5;
}

void gDPSetKeyR(u32 cR, u32 sR, u32 wR)
{
    gDP.key.center.r = cR * 0.0039215689f;
    ;
    gDP.key.scale.r = sR * 0.0039215689f;
    ;
    gDP.key.width.r = wR * 0.0039215689f;
    ;
}

void gDPSetKeyGB(u32 cG, u32 sG, u32 wG, u32 cB, u32 sB, u32 wB)
{
    gDP.key.center.g = cG * 0.0039215689f;
    ;
    gDP.key.scale.g = sG * 0.0039215689f;
    ;
    gDP.key.width.g = wG * 0.0039215689f;
    ;
    gDP.key.center.b = cB * 0.0039215689f;
    ;
    gDP.key.scale.b = sB * 0.0039215689f;
    ;
    gDP.key.width.b = wB * 0.0039215689f;
    ;
}

void gDPTextureRectangle(f32 ulx, f32 uly, f32 lrx, f32 lry, s32 tile, f32 s, f32 t, f32 dsdx, f32 dtdy, bool flip)
{
    if (gDP.otherMode.cycleType == G_CYC_COPY)
    {
        dsdx = 1.0f;
        lrx += 1.0f;
        lry += 1.0f;
    }

    gSP.textureTile[0] = &gDP.tiles[tile];
    gSP.textureTile[1] = &gDP.tiles[tile < 7 ? tile + 1 : tile];

    const f32 width = lrx - ulx;
    const f32 height = lry - uly;
    f32 lrs = s + ((flip ? height : width) - 1) * dsdx;
    f32 lrt = t + ((flip ? width : height) - 1) * dtdy;

    if (gDP.textureMode == TEXTUREMODE_NORMAL) gDP.textureMode = TEXTUREMODE_TEXRECT;

    gDP.texRect.width = std::max(lrs, s) + dsdx;
    gDP.texRect.height = std::max(lrt, t) + dtdy;

    if (lrs < s)
    {
        std::swap(s, lrs);
        if (flip)
            std::swap(uly, lry);
        else
            std::swap(ulx, lrx);
    }
    if (lrt < t)
    {
        std::swap(t, lrt);
        if (flip)
            std::swap(ulx, lrx);
        else
            std::swap(uly, lry);
    }
    OGL_DrawTexturedRect(ulx, uly, lrx, lry, s, t, lrs, lrt, flip);

    gSP.textureTile[0] = &gDP.tiles[gSP.texture.tile];
    gSP.textureTile[1] = &gDP.tiles[gSP.texture.tile < 7 ? gSP.texture.tile + 1 : gSP.texture.tile];

    if (depthBuffer.current) depthBuffer.current->cleared = FALSE;
    gDP.colorImage.changed = TRUE;
    gDP.colorImage.height = std::max(gDP.colorImage.height, (u32)gDP.scissor.lry);

    DebugMsg(L"gDPTextureRectangle( %f, %f, %f, %f, %i, %i, %f, %f, %f, %f );\n", ulx, uly, lrx, lry, tile, s, t, dsdx,
        dtdy);
}

void gDPFullSync()
{
    *MI_INTR |= MI_INTR_DP;

    DebugMsg(L"gDPFullSync();\n");
}

void gDPTileSync()
{
    DebugMsg(L"gDPTileSync();\n");
}

void gDPPipeSync()
{
    DebugMsg(L"gDPPipeSync();\n");
}

void gDPLoadSync()
{
    DebugMsg(L"gDPLoadSync();\n");
}

void gDPNoOp()
{
    DebugMsg(L"gDPNoOp();\n");
}
