/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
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
        gSP_RunF3DHeadless(rdram, RDRAMSize, command_count, ultra_fast_forward);
    }
    else if (!record && GBI.current && GBI.current->type == F3DEX2)
    {
        bool switched_ucode = false;
        gSP_RunF3DEX2Headless(rdram, RDRAMSize, command_count, ultra_fast_forward, switched_ucode);
        if (switched_ucode) goto generic_loop;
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
