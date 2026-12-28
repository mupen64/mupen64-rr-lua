/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "RSP.hpp"
#include "DrawList.hpp"
#include "CRC.hpp"
#include "F3D.hpp"
#include "F3DEX2.hpp"
#include "VI.hpp"

#include <cstring>
#include <smmintrin.h>

RSPInfo RSP;
M64RRSpec::PluginInit *graphics_plugin;

void RSP_DecodeMatrix(f32 mtx[4][4], const u8 *base)
{
    const auto vrecip = _mm_set1_ps(1.0f / 65536.0f);
    const auto swap16 = _mm_setr_epi8(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13);

    const auto decode_two_rows = [&](int row, int offset) {
        const auto lo = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(base + offset)), swap16);
        const auto hi =
            _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(base + offset + 0x20)), swap16);

        const auto lo0 = _mm_cvtepi32_ps(_mm_cvtepi16_epi32(lo));
        const auto hi0 = _mm_cvtepi32_ps(_mm_cvtepu16_epi32(hi));
        _mm_storeu_ps(mtx[row], _mm_add_ps(lo0, _mm_mul_ps(hi0, vrecip)));

        const auto lo1 = _mm_cvtepi32_ps(_mm_cvtepi16_epi32(_mm_srli_si128(lo, 8)));
        const auto hi1 = _mm_cvtepi32_ps(_mm_cvtepu16_epi32(_mm_srli_si128(hi, 8)));
        _mm_storeu_ps(mtx[row + 1], _mm_add_ps(lo1, _mm_mul_ps(hi1, vrecip)));
    };

    decode_two_rows(0, 0);
    decode_two_rows(2, 16);
}

void RSP_LoadMatrix(f32 mtx[4][4], u32 address)
{
    RSP_DecodeMatrix(mtx, RDRAM + address);
}

void Graphics_Reset()
{
    GBI_Destroy();
    GBI_Init();
    CRC_BuildTable();
    RSP = {};
    gSP = {};
    gDP = {};
    std::fill_n(TMEM, 512, 0);
    gDP.loadTile = &gDP.tiles[7];
    gSP.textureTile[0] = &gDP.tiles[0];
    gSP.textureTile[1] = &gDP.tiles[1];
    gSP_ResetLazy();
    DrawList_Reset();
}

void Graphics_Process(M64RRSpec::PluginInit *plugin)
{
    if (!gDP.loadTile) Graphics_Reset();
    graphics_plugin = plugin;
    const bool ultra_fast_forward = plugin->get_effective_speed_mode() == Core::CoreSpeedMode::UltraFastForward;
    const bool record = draw_sink != nullptr && !ultra_fast_forward;
    if (record) VI_UpdateSize();

    RSP.PC[0] = *(u32 *)&DMEM[0x0FF0];
    RSP.PCi = 0;
    RSP.halt = FALSE;
    RSP.frameHas3D = false;

    gSP.matrix.stackSize = std::min(32u, *(u32 *)&DMEM[0x0FE4] >> 6);
    gSP_BeginTask();

    const u32 uc_start = *(u32 *)&DMEM[0x0FD0];
    const u32 uc_dstart = *(u32 *)&DMEM[0x0FD8];
    const u32 uc_dsize = *(u32 *)&DMEM[0x0FDC];

    gSPLoadUcodeEx(uc_start, uc_dstart, uc_dsize);

    if (record)
    {
        gDP.otherMode.l = 0;
        gDP.otherMode.alphaDither = G_AD_DISABLE;
        gDP.otherMode.colorDither = G_CD_DISABLE;
        gDP.otherMode.combineKey = G_CK_NONE;
        gDP.otherMode.textureConvert = G_TC_FILT;
        gDP.otherMode.textureFilter = G_TF_POINT;
        gDP.otherMode.textureLUT = G_TT_NONE;
        gDP.otherMode.textureLOD = G_TL_TILE;
        gDP.otherMode.textureDetail = G_TD_CLAMP;
        gDP.otherMode.texturePersp = G_TP_PERSP;
        gDP.otherMode.cycleType = G_CYC_1CYCLE;
        gDP.otherMode.pipelineMode = G_PM_NPRIMITIVE;
    }

    DrawList_Begin(record);

    const auto *rdram = plugin->rdram;
    size_t command_count = 0;

    if (!record && GBI.current && GBI.current->type == F3D)
    {
        while (!RSP.halt)
        {
            auto &pc = RSP.PC[RSP.PCi];
            if (pc > RDRAMSize - 8) break;

            const u32 w0 = *reinterpret_cast<const u32 *>(rdram + pc);
            const u32 w1 = *reinterpret_cast<const u32 *>(rdram + pc + 4);
            pc += 8;
            const u32 opcode = w0 >> 24;
            ++command_count;

            switch (opcode)
            {
            case F3D_DL: {
                const u32 push = (w0 >> 16) & 0xFF;
                if (push == G_DL_PUSH)
                {
                    const u32 addr = RSP_SegmentToPhysical(w1);
                    if (addr + 8 <= RDRAMSize && RSP.PCi < (GBI.PCStackSize - 1)) RSP.PC[++RSP.PCi] = addr;
                }
                else if (push == G_DL_NOPUSH)
                {
                    const u32 addr = RSP_SegmentToPhysical(w1);
                    if (addr + 8 <= RDRAMSize) pc = addr;
                }
                break;
            }
            case F3D_ENDDL:
                if (RSP.PCi > 0)
                    --RSP.PCi;
                else
                    RSP.halt = TRUE;
                break;
            case F3D_VTX:
                gSPVertex(w1, ((w0 >> 20) & 0xF) + 1, (w0 >> 16) & 0xF);
                break;
            case F3D_MTX:
                if ((w0 & 0xFFFF) == 64) gSPMatrix(w1, (w0 >> 16) & 0xFF);
                break;
            case F3D_POPMTX:
                gSPPopMatrix(w1);
                break;
            case F3D_MOVEWORD: {
                const u32 idx = w0 & 0xFF;
                if (idx == G_MW_SEGMENT)
                {
                    const s32 seg = ((w0 >> 8) & 0xFFFF) >> 2;
                    const u32 base = w1 & 0x00FFFFFF;
                    if (seg <= 0xF && base <= RDRAMSize - 1) gSP.segment[seg] = base;
                }
                else if (idx == G_MW_MATRIX)
                    gSPInsertMatrix((w0 >> 8) & 0xFFFF, w1);
                break;
            }
            case F3D_MOVEMEM:
                if (((w0 >> 16) & 0xFF) == G_MV_MATRIX_1)
                {
                    gSPForceMatrix(w1);
                    pc += 24;
                }
                break;
            case F3D_CULLDL:
                gSPCullDisplayList((w0 & 0xFFFFFF) / 40, (w1 / 40) - 1);
                break;
            case F3D_SETGEOMETRYMODE:
                gSP.geometryMode |= w1;
                break;
            case F3D_CLEARGEOMETRYMODE:
                gSP.geometryMode &= ~w1;
                break;
            case F3D_RDPHALF_1:
                gDP.half_1 = w1;
                break;
            case F3D_SPRITE2D_BASE:
                pc += 8;
                break;
            case G_TEXRECT:
            case G_TEXRECTFLIP:
                pc += 16;
                if (ultra_fast_forward) command_count += 2;
                break;
            case G_RDPFULLSYNC:
                *MI_INTR |= MI_INTR_DP;
                break;
            default:
                break;
            }
        }
    }
    else if (!record && GBI.current && GBI.current->type == F3DEX2)
    {
        while (!RSP.halt)
        {
            auto &pc = RSP.PC[RSP.PCi];
            if (pc > RDRAMSize - 8) break;

            const u32 w0 = *reinterpret_cast<const u32 *>(rdram + pc);
            const u32 w1 = *reinterpret_cast<const u32 *>(rdram + pc + 4);
            pc += 8;
            const u32 opcode = w0 >> 24;
            ++command_count;

            switch (opcode)
            {
            case F3DEX2_DL: {
                const u32 push = (w0 >> 16) & 0xFF;
                if (push == G_DL_PUSH)
                {
                    const u32 addr = RSP_SegmentToPhysical(w1);
                    if (addr + 8 <= RDRAMSize && RSP.PCi < (GBI.PCStackSize - 1)) RSP.PC[++RSP.PCi] = addr;
                }
                else if (push == G_DL_NOPUSH)
                {
                    const u32 addr = RSP_SegmentToPhysical(w1);
                    if (addr + 8 <= RDRAMSize) pc = addr;
                }
                break;
            }
            case F3DEX2_ENDDL:
                if (RSP.PCi > 0)
                    --RSP.PCi;
                else
                    RSP.halt = TRUE;
                break;
            case F3DEX2_VTX: {
                const u32 n = (w0 >> 12) & 0xFF;
                gSPVertex(w1, n, ((w0 >> 1) & 0x7F) - n);
                break;
            }
            case F3DEX2_MTX:
                gSPMatrix(w1, (w0 & 0xFF) ^ G_MTX_PUSH);
                break;
            case F3DEX2_POPMTX:
                gSPPopMatrixN(0, w1 >> 6);
                break;
            case F3DEX2_MOVEWORD: {
                const u32 idx = (w0 >> 16) & 0xFF;
                if (idx == G_MW_SEGMENT)
                {
                    const s32 seg = (w0 & 0xFFFF) >> 2;
                    const u32 base = w1 & 0x00FFFFFF;
                    if (seg <= 0xF && base <= RDRAMSize - 1) gSP.segment[seg] = base;
                }
                else if (idx == G_MW_MATRIX)
                    gSPInsertMatrix(w0 & 0xFFFF, w1);
                break;
            }
            case F3DEX2_MOVEMEM:
                if ((w0 & 0xFF) == G_MV_MATRIX)
                {
                    gSPForceMatrix(w1);
                    pc += 8;
                }
                break;
            case F3DEX2_CULLDL:
                gSPCullDisplayList((w0 >> 1) & 0x7FFF, (w1 >> 1) & 0x7FFF);
                break;
            case F3DEX2_BRANCH_Z:
                gSPBranchLessZ(gDP.half_1, (w0 >> 1) & 0x7FF, static_cast<s32>(w1));
                break;
            case F3DEX2_GEOMETRYMODE:
                gSP.geometryMode = (gSP.geometryMode & (w0 & 0xFFFFFF)) | w1;
                break;
            case F3DEX2_RDPHALF_1:
                gDP.half_1 = w1;
                break;
            case F3DEX2_LOAD_UCODE:
                gSPLoadUcodeEx(w1, gDP.half_1, (w0 & 0xFFFF) + 1);
                if (!RSP.halt && GBI.current && GBI.current->type != F3DEX2) goto generic_loop;
                break;
            case G_TEXRECT:
            case G_TEXRECTFLIP:
                pc += 16;
                if (ultra_fast_forward) command_count += 2;
                break;
            case G_RDPFULLSYNC:
                *MI_INTR |= MI_INTR_DP;
                break;
            default:
                break;
            }
        }
    }
    else
    {
    generic_loop:
        const auto *cmds = record ? GBI.cmd : GBI.cmd_headless;
        while (!RSP.halt)
        {
            auto &pc = RSP.PC[RSP.PCi];
            if (pc > RDRAMSize - 8)
            {
                DebugMsg(L"ATTEMPTING TO EXECUTE RSP COMMAND AT INVALID RDRAM LOCATION\n");
                break;
            }

            const u32 w0 = *reinterpret_cast<const u32 *>(rdram + pc);
            const u32 w1 = *reinterpret_cast<const u32 *>(rdram + pc + 4);
            pc += 8;
            const u32 opcode = w0 >> 24;
            if (const auto fn = cmds[opcode]) fn(w0, w1);
            ++command_count;

            // COMPAT: The old headless loop counted the two texture rectangle parameters as separate commands.
            // This is only relevant when RCP lag emulation is enabled, so it isnt much of a desync risk, but we do it
            // anyway.
            if (ultra_fast_forward && (opcode == G_TEXRECT || opcode == G_TEXRECTFLIP)) command_count += 2;
        }
    }

    gSP_EndTask();
    if (command_count) *plugin->rcp_counter += command_count;
    DrawList_End(VI.width, VI.height);
}
