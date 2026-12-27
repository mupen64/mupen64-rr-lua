/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "GBI.hpp"
#include "N64.hpp"
#include "convert.hpp"
#include <cstdint>
#include <cstdlib>

#ifdef _WIN32
#include <cstring>
#else
#include <safeclib/safe_str_lib.h>
#endif

#include "Common.hpp"
#include "DrawList.hpp"
#include "RDP.hpp"
#include "F3D.hpp"
#include "F3DEX.hpp"
#include "F3DEX2.hpp"
#include "L3D.hpp"
#include "L3DEX.hpp"
#include "L3DEX2.hpp"
#include "S2DEX.hpp"
#include "S2DEX2.hpp"
#include "F3DDKR.hpp"
#include "F3DWRUS.hpp"
#include "F3DPD.hpp"
#include "F3DEX3.hpp"
#include "Types.hpp"
#include "CRC.hpp"
#include "convert.hpp"
#ifdef TASRSP_MICROCODE_DIALOG
#include "MicrocodeDialog_Win32.hpp"
#endif

u32 uc_crc, uc_dcrc;
char uc_str[256];

SpecialMicrocodeInfo specialMicrocodes[] = {{F3DWRUS, FALSE, 0xd17906e2, "RSP SW Version: 2.0D, 04-01-96"},
    {F3DWRUS, FALSE, 0x94c4c833, "RSP SW Version: 2.0D, 04-01-96"},

    {S2DEX, FALSE, 0x9df31081, "RSP Gfx ucode S2DEX  1.06 Yoshitaka Yasumoto Nintendo."},

    {F3DDKR, FALSE, 0x8d91244f, "Diddy Kong Racing"}, {F3DDKR, FALSE, 0x6e6fc893, "Diddy Kong Racing"},
    {F3DDKR, FALSE, 0xbde9d1fb, "Jet Force Gemini"}, {F3DPD, FALSE, 0x1c4f7869, "Perfect Dark"},
    {F3DEX3, TRUE, 0xfe621f3d, "F3DEX3_LVP_BrZ_NOC_B by Sauraen & Yoshitaka Yasumoto/Nintendo"}};

u32 G_RDPHALF_1, G_RDPHALF_2, G_RDPHALF_CONT;
u32 G_SPNOOP;
u32 G_SETOTHERMODE_H, G_SETOTHERMODE_L;
u32 G_DL, G_ENDDL, G_CULLDL, G_BRANCH_Z;
u32 G_LOAD_UCODE;
u32 G_MOVEMEM, G_MOVEWORD;
u32 G_MTX, G_POPMTX;
u32 G_GEOMETRYMODE, G_SETGEOMETRYMODE, G_CLEARGEOMETRYMODE;
u32 G_TEXTURE;
u32 G_DMA_IO, G_DMA_DL, G_DMA_TRI, G_DMA_MTX, G_DMA_VTX, G_DMA_OFFSETS;
u32 G_SPECIAL_1, G_SPECIAL_2, G_SPECIAL_3;
u32 G_VTX, G_MODIFYVTX, G_VTXCOLORBASE;
u32 G_TRI1, G_TRI2, G_TRI4;
u32 G_QUAD, G_LINE3D;
u32 G_RESERVED0, G_RESERVED1, G_RESERVED2, G_RESERVED3;
u32 G_SPRITE2D_BASE;
u32 G_BG_1CYC, G_BG_COPY;
u32 G_OBJ_RECTANGLE, G_OBJ_SPRITE, G_OBJ_MOVEMEM;
u32 G_SELECT_DL, G_OBJ_RENDERMODE, G_OBJ_RECTANGLE_R;
u32 G_OBJ_LOADTXTR, G_OBJ_LDTX_SPRITE, G_OBJ_LDTX_RECT, G_OBJ_LDTX_RECT_R;
u32 G_RDPHALF_0;

u32 G_MTX_STACKSIZE;
u32 G_MTX_MODELVIEW;
u32 G_MTX_PROJECTION;
u32 G_MTX_MUL;
u32 G_MTX_LOAD;
u32 G_MTX_NOPUSH;
u32 G_MTX_PUSH;

u32 G_TEXTURE_ENABLE;
u32 G_SHADING_SMOOTH;
u32 G_CULL_FRONT;
u32 G_CULL_BACK;
u32 G_CULL_BOTH;
u32 G_CLIPPING;

u32 G_MV_VIEWPORT;

u32 G_MWO_aLIGHT_1, G_MWO_bLIGHT_1;
u32 G_MWO_aLIGHT_2, G_MWO_bLIGHT_2;
u32 G_MWO_aLIGHT_3, G_MWO_bLIGHT_3;
u32 G_MWO_aLIGHT_4, G_MWO_bLIGHT_4;
u32 G_MWO_aLIGHT_5, G_MWO_bLIGHT_5;
u32 G_MWO_aLIGHT_6, G_MWO_bLIGHT_6;
u32 G_MWO_aLIGHT_7, G_MWO_bLIGHT_7;
u32 G_MWO_aLIGHT_8, G_MWO_bLIGHT_8;

// GBIFunc GBICmd[256];
GBIInfo GBI;

void GBI_Unknown(u32 w0, u32 w1)
{
    DebugMsg(L"UNKNOWN GBI COMMAND 0x%02X", _SHIFTR(w0, 24, 8));
}

MicrocodeInfo *GBI_AddMicrocode()
{
    auto newtop = (MicrocodeInfo *)malloc(sizeof(MicrocodeInfo));

    newtop->lower = GBI.top;
    newtop->higher = NULL;

    if (GBI.top) GBI.top->higher = newtop;

    if (!GBI.bottom) GBI.bottom = newtop;

    GBI.top = newtop;

    return newtop;
}

void GBI_Init()
{
    GBI.top = NULL;
    GBI.bottom = NULL;
    GBI.current = NULL;

    for (u32 i = 0; i <= 0xFF; i++)
    {
        GBI.cmd[i] = GBI_Unknown;
        GBI.cmd_headless[i] = GBI_Unknown;
    }
}

void GBI_Destroy()
{
    while (GBI.bottom)
    {
        MicrocodeInfo *newBottom = GBI.bottom->higher;

        if (GBI.bottom == GBI.top) GBI.top = NULL;

        free(GBI.bottom);

        GBI.bottom = newBottom;

        if (GBI.bottom) GBI.bottom->lower = NULL;
    }
}

MicrocodeInfo *GBI_DetectMicrocode(u32 uc_start, u32 uc_dstart, u16 uc_dsize)
{
    for (auto *current = GBI.top; current; current = current->lower)
    {
        if (current->address == uc_start && current->dataAddress == uc_dstart && current->dataSize == uc_dsize)
            return current;
    }

    auto *current = GBI_AddMicrocode();

    current->address = uc_start;
    current->dataAddress = uc_dstart;
    current->dataSize = uc_dsize;
    current->NoN = FALSE;
    current->type = NONE;

    // See if we can identify it by CRC
    uc_crc = CRC_Calculate(0xFFFFFFFF, &RDRAM[uc_start & 0x1FFFFFFF], 4096);
    for (u32 i = 0; i < sizeof(specialMicrocodes) / sizeof(SpecialMicrocodeInfo); i++)
    {
        if (uc_crc == specialMicrocodes[i].crc)
        {
            current->type = specialMicrocodes[i].type;
            current->NoN = specialMicrocodes[i].NoN;
            return current;
        }
    }

    // See if we can identify it by text
    char uc_data[2048];
    unswap_copy(&RDRAM[uc_dstart & 0x1FFFFFFF], (uint8_t *)uc_data, 2048);
    strcpy_s(uc_str, sizeof(uc_str), "Not Found");

    for (u32 i = 0; i + 2 < sizeof(uc_data); i++)
    {
        if ((uc_data[i] == 'R') && (uc_data[i + 1] == 'S') && (uc_data[i + 2] == 'P'))
        {
            u32 j = 0;
            while (i + j < sizeof(uc_data) && j < sizeof(uc_str) - 1 && uc_data[i + j] > 0x0A)
            {
                uc_str[j] = uc_data[i + j];
                j++;
            }

            uc_str[j] = 0x00;

            int type = NONE;

            if (strncmp(&uc_str[4], "SW", 2) == 0)
            {
                type = F3D;
            }
            else if (strncmp(&uc_str[4], "Gfx", 3) == 0)
            {
                current->NoN = (strncmp(&uc_str[20], ".NoN", 4) == 0);

                if (strncmp(&uc_str[14], "F3D", 3) == 0)
                {
                    if (uc_str[28] == '1')
                        type = F3DEX;
                    else if (uc_str[31] == '2')
                        type = F3DEX2;
                }
                else if (strncmp(&uc_str[14], "L3D", 3) == 0)
                {
                    if (uc_str[28] == '1')
                        type = L3DEX;
                    else if (uc_str[31] == '2')
                        type = L3DEX2;
                }
                else if (strncmp(&uc_str[14], "S2D", 3) == 0)
                {
                    if (uc_str[28] == '1')
                        type = S2DEX;
                    else if (uc_str[31] == '2')
                        type = S2DEX2;
                }
            }

            if (type != NONE)
            {
                current->type = type;
                return current;
            }

            break;
        }
        else if (i + 6 <= sizeof(uc_data) && strncmp(&uc_data[i], "F3DEX3", 6) == 0)
        {
            u32 j = 0;
            while (i + j < sizeof(uc_data) && uc_data[i + j] > 0x0A && j < sizeof(uc_str) - 1)
            {
                uc_str[j] = uc_data[i + j];
                j++;
            }
            uc_str[j] = 0x00;

            current->NoN = TRUE;
            current->type = F3DEX3;
            return current;
        }
    }

    for (u32 i = 0; i < sizeof(specialMicrocodes) / sizeof(SpecialMicrocodeInfo); i++)
    {
        if (strcmp(uc_str, specialMicrocodes[i].text) == 0)
        {
            current->type = specialMicrocodes[i].type;
            current->NoN = specialMicrocodes[i].NoN;
            return current;
        }
    }

#ifdef TASRSP_MICROCODE_DIALOG
    current->type = MicrocodeDialog::show();
#else
    current->type = NONE;
#endif
    return current;
}

static void GBI_BuildHeadless(u32 type)
{
    for (int i = 0; i <= 0xFF; i++) GBI.cmd_headless[i] = GBI_Unknown;

    GBI.cmd_headless[G_RDPFULLSYNC] = RDP_FullSync;
    GBI.cmd_headless[G_TEXRECT] = RDP_TexRect_Headless;
    GBI.cmd_headless[G_TEXRECTFLIP] = RDP_TexRect_Headless;

    auto keep = [](u32 op) { GBI.cmd_headless[op] = GBI.cmd[op]; };

    switch (type)
    {
    case F3D:
    case L3D:
    case F3DPD:
    case F3DWRUS:
        keep(F3D_MTX);
        keep(F3D_VTX);
        keep(F3D_DL);
        keep(F3D_SPRITE2D_BASE);
        keep(F3D_CULLDL);
        keep(F3D_POPMTX);
        keep(F3D_ENDDL);
        keep(F3D_SETGEOMETRYMODE);
        keep(F3D_CLEARGEOMETRYMODE);
        keep(F3D_RDPHALF_1);
        GBI.cmd_headless[F3D_MOVEMEM] = F3D_MoveMem_Headless;
        GBI.cmd_headless[F3D_MOVEWORD] = F3D_MoveWord_Headless;
        break;
    case F3DEX:
    case L3DEX:
        keep(F3D_MTX);
        keep(F3D_VTX);
        keep(F3D_DL);
        keep(F3D_SPRITE2D_BASE);
        keep(F3D_CULLDL);
        keep(F3D_POPMTX);
        keep(F3D_ENDDL);
        keep(F3D_SETGEOMETRYMODE);
        keep(F3D_CLEARGEOMETRYMODE);
        keep(F3D_RDPHALF_1);
        keep(F3DEX_BRANCH_Z);
        keep(F3DEX_LOAD_UCODE);
        GBI.cmd_headless[F3D_MOVEMEM] = F3D_MoveMem_Headless;
        GBI.cmd_headless[F3D_MOVEWORD] = F3D_MoveWord_Headless;
        break;
    case F3DEX2:
    case L3DEX2:
        keep(F3DEX2_MTX);
        keep(F3DEX2_VTX);
        keep(F3DEX2_DL);
        keep(F3DEX2_ENDDL);
        keep(F3DEX2_LOAD_UCODE);
        keep(F3DEX2_GEOMETRYMODE);
        keep(F3DEX2_POPMTX);
        keep(F3DEX2_RDPHALF_1);
        keep(F3DEX2_CULLDL);
        keep(F3DEX2_BRANCH_Z);
        GBI.cmd_headless[F3DEX2_MOVEMEM] = F3DEX2_MoveMem_Headless;
        GBI.cmd_headless[F3DEX2_MOVEWORD] = F3DEX2_MoveWord_Headless;
        break;
    case F3DEX3:
        keep(F3DEX2_MTX);
        keep(F3DEX2_VTX);
        keep(F3DEX2_DL);
        keep(F3DEX2_ENDDL);
        keep(F3DEX2_LOAD_UCODE);
        keep(F3DEX2_GEOMETRYMODE);
        keep(F3DEX2_POPMTX);
        keep(F3DEX2_RDPHALF_1);
        keep(F3DEX2_CULLDL);
        keep(F3DEX2_BRANCH_Z);
        keep(F3DEX3_RELSEGMENT);
        GBI.cmd_headless[F3DEX3_TRISNAKE] = F3DEX3_TriSnake_Headless;
        GBI.cmd_headless[F3DEX2_MOVEWORD] = F3DEX2_MoveWord_Headless;
        break;
    case F3DDKR:
        keep(F3DDKR_DMA_MTX);
        keep(F3DDKR_DMA_VTX);
        keep(F3DDKR_DMA_DL);
        keep(F3DDKR_DMA_OFFSETS);
        keep(F3D_DL);
        keep(F3D_CULLDL);
        keep(F3D_ENDDL);
        keep(F3D_SETGEOMETRYMODE);
        keep(F3D_CLEARGEOMETRYMODE);
        keep(F3D_RDPHALF_1);
        GBI.cmd_headless[F3D_MOVEMEM] = F3D_MoveMem_Headless;
        GBI.cmd_headless[F3D_MOVEWORD] = F3DDKR_MoveWord_Headless;
        break;
    case S2DEX:
        keep(F3D_DL);
        keep(F3D_ENDDL);
        keep(F3D_RDPHALF_1);
        keep(S2DEX_LOAD_UCODE);
        GBI.cmd_headless[F3D_MOVEWORD] = F3D_MoveWord_Headless;
        break;
    case S2DEX2:
        keep(F3DEX2_DL);
        keep(F3DEX2_ENDDL);
        keep(F3DEX2_RDPHALF_1);
        keep(F3DEX2_LOAD_UCODE);
        GBI.cmd_headless[F3DEX2_MOVEWORD] = F3DEX2_MoveWord_Headless;
        break;
    }
}

void GBI_MakeCurrent(MicrocodeInfo *current)
{
    if (current != GBI.top)
    {
        if (current == GBI.bottom)
        {
            GBI.bottom = current->higher;
            GBI.bottom->lower = NULL;
        }
        else
        {
            current->higher->lower = current->lower;
            current->lower->higher = current->higher;
        }

        current->higher = NULL;
        current->lower = GBI.top;
        GBI.top->higher = current;
        GBI.top = current;
    }

    if (!GBI.current || (GBI.current->type != current->type))
    {
        for (int i = 0; i <= 0xFF; i++) GBI.cmd[i] = GBI_Unknown;

        RDP_Init();

        switch (current->type)
        {
        case F3D:
            F3D_Init();
            break;
        case F3DEX:
            F3DEX_Init();
            break;
        case F3DEX2:
            F3DEX2_Init();
            break;
        case L3D:
            L3D_Init();
            break;
        case L3DEX:
            L3DEX_Init();
            break;
        case L3DEX2:
            L3DEX2_Init();
            break;
        case S2DEX:
            S2DEX_Init();
            break;
        case S2DEX2:
            S2DEX2_Init();
            break;
        case F3DDKR:
            F3DDKR_Init();
            break;
        case F3DWRUS:
            F3DWRUS_Init();
            break;
        case F3DPD:
            F3DPD_Init();
            break;
        case F3DEX3:
            F3DEX3_Init();
            break;
        }

        Draw_StateDelta(StateDeltaKind::CullFlags, 0, 0, G_CULL_BOTH, G_CULL_BACK);
        GBI_BuildHeadless(current->type);
    }

    GBI.current = current;
}
