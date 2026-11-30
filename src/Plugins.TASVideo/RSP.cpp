/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "RSP.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <future>
#include <hqx.h>
#include <mutex>
#include <utility>

#include "Common.hpp"
#include "TASVideo.hpp"
#include "OpenGL.hpp"
#include "RSP.hpp"
#include "N64.hpp"
#include "Textures.hpp"
#include "Types.hpp"
#include "VI.hpp"
#include "Combiner.hpp"
#include "FrameBuffer.hpp"
#include "DepthBuffer.hpp"
#include "GBI.hpp"
#include "gDP.hpp"
#include "gSP.hpp"

RSPInfo RSP;

RSPInfo::~RSPInfo()
{
    RSP_StopWorker();
}

void RSP_LoadMatrix(f32 mtx[4][4], u32 address)
{
    constexpr float recip = 1.0 / 65536.0;
    constexpr int offset_lo[] = {2, 0, 6, 4};
    constexpr int offset_hi[] = {0x22, 0x20, 0x26, 0x24};

    uint8_t *base = RDRAM + address;

    for (uint8_t row = 0; row < 4; ++row)
    {
        for (uint8_t col = 0; col < 4; ++col)
        {
            int16_t lo;
            uint16_t hi;
            std::memcpy(&lo, base + offset_lo[col], sizeof(lo));
            std::memcpy(&hi, base + offset_hi[col], sizeof(hi));
            const float result = static_cast<float>(lo) + static_cast<float>(hi) * recip;

            mtx[row][col] = result;
        }

        base += 8;
    }
}

void RSP_StartWorker(bool framebuffer_emulation)
{
    std::lock_guard lifecycle(RSP.lifecycle_mutex);
    {
        std::lock_guard lock(RSP.mutex);
        if (!RSP.thread) RSP.thread = std::make_unique<std::jthread>(RSP_ThreadProc);
        RSP.accepting = true;
    }
    RSP_SendMessage(RSPStart{framebuffer_emulation});
}

void RSP_StopWorker()
{
    std::lock_guard lifecycle(RSP.lifecycle_mutex);
    if (!RSP.thread) return;
    RSP_SendMessage(RSPMSG_CLOSE);
    RSP.thread->join();
    RSP.thread.reset();
}

void RSP_SendMessage(RSPRequest request)
{
    std::future<void> completed;
    {
        std::lock_guard lock(RSP.mutex);
        if (!RSP.accepting) return;
        auto &message = RSP.messages.emplace_back(request);
        completed = message.completed.get_future();
        if (const auto *command = std::get_if<RSPCommand>(&request); command && *command == RSPMSG_CLOSE)
            RSP.accepting = false;
    }
    RSP.msg_available.notify_one();
    completed.get();
}

void RSP_ThreadProc()
{
    hqxInit();
    bool present_from_ram = false;

    while (true)
    {
        RSPMessage message;
        {
            std::unique_lock lock(RSP.mutex);
            RSP.msg_available.wait(lock, [] { return !RSP.messages.empty(); });
            message = std::move(RSP.messages.front());
            RSP.messages.pop_front();
        }

        if (const auto *start = std::get_if<RSPStart>(&message.request))
        {
            if (OGL.context_initialized) OGL_Stop();
            FrameBuffer_SetEnabled(start->framebuffer_emulation);
            present_from_ram = start->framebuffer_emulation;
            if (start->framebuffer_emulation)
            {
                gDP = {};
                gSP = {};
                std::fill(std::begin(TMEM), std::end(TMEM), 0);
            }
            RSP_Init();
            if (OGL.context_initialized) OGL_ResizeWindow();
        }
        else if (const auto *capture = std::get_if<RSPReadPixels>(&message.request))
        {
            if (OGL.context_initialized) OGL_ReadPixels(capture->buffer);
        }
        else if (const auto *read = std::get_if<RSPFramebufferRead>(&message.request))
        {
            FrameBuffer_Read(read->address);
        }
        else if (const auto *write = std::get_if<RSPFramebufferWrite>(&message.request))
        {
            FrameBuffer_Write(write->address, write->size);
        }
        else
            switch (std::get<RSPCommand>(message.request))
            {
            case RSPMSG_CLOSE:
                OGL_Stop();
                if (OGL.context_initialized) OGL_DestroyContext();
                GBI_Destroy();
                DepthBuffer_Destroy();
                FrameBuffer_SetEnabled(false);
                message.completed.set_value();
                return;
            case RSPMSG_RESTART:
                OGL_Stop();
                if (OGL.context_initialized) OGL_DestroyContext();
                if (OGL_Start()) OGL_ResizeWindow();
                present_from_ram = FrameBuffer_Enabled();
                break;
            case RSPMSG_PROCESSDLIST:
                if (OGL.context_initialized) RSP_ProcessDList();
                break;
            case RSPMSG_BLACKOUT:
                FrameBuffer_Discard();
                FrameBuffer_SetEnabled(false);
                if (OGL.context_initialized) OGL_ClearOutput();
                break;
            case RSPMSG_RESTORE:
                FrameBuffer_Discard();
                if (OGL.context_initialized)
                {
                    OGL_ClearOutput();
                    OGL_Present(true);
                }
                gDP.changed = gSP.changed = 0xffffffff;
                break;
            case RSPMSG_PRESENT:
                if (OGL.context_initialized && FrameBuffer_Enabled())
                {
                    OGL_Present(present_from_ram);
                    present_from_ram = false;
                }
                break;
            default:
                break;
            }
        message.completed.set_value();
    }
}

void RSP_ProcessDList()
{
    const bool framebuffer_emulation = FrameBuffer_Enabled();
    OGL.headless = g_plugin->frame_skipped() && !framebuffer_emulation;
    OGL.frameHas3D = false;

    if (!OGL.headless)
    {
        VI_UpdateSize();
        OGL_UpdateScale();

        if (OGL.clear_override) OGL_ClearOutput();
    }

    RSP.PC[0] = *(u32 *)&DMEM[0x0FF0];
    RSP.PCi = 0;
    RSP.count = 0;

    RSP.halt = FALSE;
    RSP.busy = TRUE;

    gSP.matrix.stackSize = std::min(32u, *(u32 *)&DMEM[0x0FE4] >> 6);
    gSP.matrix.modelViewi = 0;
    gSP.changed |= CHANGED_MATRIX;

    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) gSP.matrix.modelView[0][i][j] = 0.0f;

    gSP.matrix.modelView[0][0][0] = 1.0f;
    gSP.matrix.modelView[0][1][1] = 1.0f;
    gSP.matrix.modelView[0][2][2] = 1.0f;
    gSP.matrix.modelView[0][3][3] = 1.0f;

    u32 uc_start = *(u32 *)&DMEM[0x0FD0];
    u32 uc_dstart = *(u32 *)&DMEM[0x0FD8];
    u32 uc_dsize = *(u32 *)&DMEM[0x0FDC];

    if (uc_start != RSP.uc_start || uc_dstart != RSP.uc_dstart) gSPLoadUcodeEx(uc_start, uc_dstart, uc_dsize);

    gDPSetAlphaCompare(G_AC_NONE);
    gDPSetDepthSource(G_ZS_PIXEL);
    gDPSetRenderMode(0, 0);
    gDPSetAlphaDither(G_AD_DISABLE);
    gDPSetColorDither(G_CD_DISABLE);
    gDPSetCombineKey(G_CK_NONE);
    gDPSetTextureConvert(G_TC_FILT);
    gDPSetTextureFilter(G_TF_POINT);
    gDPSetTextureLUT(G_TT_NONE);
    gDPSetTextureLOD(G_TL_TILE);
    gDPSetTextureDetail(G_TD_CLAMP);
    gDPSetTexturePersp(G_TP_PERSP);
    gDPSetCycleType(G_CYC_1CYCLE);
    gDPPipelineMode(G_PM_NPRIMITIVE);

    const auto cmds = OGL.headless ? GBI.cmd_headless : GBI.cmd;
    while (!RSP.halt)
    {
        if (RSP.PC[RSP.PCi] + 8 > RDRAMSize)
        {
            DebugMsg(L"ATTEMPTING TO EXECUTE RSP COMMAND AT INVALID RDRAM LOCATION\n");
            break;
        }

        u32 w0 = *(u32 *)&RDRAM[RSP.PC[RSP.PCi]];
        u32 w1 = *(u32 *)&RDRAM[RSP.PC[RSP.PCi] + 4];
        RSP.cmd = _SHIFTR(w0, 24, 8);

        RSP.PC[RSP.PCi] += 8;
        RSP.nextCmd = _SHIFTR(*(u32 *)&RDRAM[RSP.PC[RSP.PCi]], 24, 8);

        cmds[RSP.cmd](w0, w1);

        *g_plugin->rcp_counter += 1;
    }

    if (framebuffer_emulation)
    {
        if (OGL.numVertices) OGL_DrawTriangles();
        // DMA, Lua and plugins can access the raw RDRAM pointer between graphics tasks.
        FrameBuffer_Commit();
        FrameBuffer_Publish();
    }
    RSP.busy = FALSE;
    RSP.DList++;
    gSP.changed |= CHANGED_COLORBUFFER;
}

void RSP_Init()
{
    RSP.DList = 0;
    RSP.uc_start = RSP.uc_dstart = 0;

    gDP.loadTile = &gDP.tiles[7];
    gSP.textureTile[0] = &gDP.tiles[0];
    gSP.textureTile[1] = &gDP.tiles[1];
    DepthBuffer_Destroy();
    DepthBuffer_Init();
    GBI_Destroy();
    GBI_Init();
    OGL_Start();
}
