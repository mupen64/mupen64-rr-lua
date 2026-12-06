/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Types.hpp"
#include "N64.hpp"
#include "GBI.hpp"
#include "gSP.hpp"

#include <condition_variable>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <variant>

enum RSPCommand
{
    RSPMSG_CLOSE,
    RSPMSG_PROCESSDLIST,
    RSPMSG_RESTART,
    RSPMSG_BLACKOUT,
    RSPMSG_RESTORE,
    RSPMSG_PRESENT,
};

struct RSPStart
{
    bool framebuffer_emulation;
};

struct RSPReadPixels
{
    void *buffer;
};

struct RSPFramebufferRead
{
    u32 address;
};

struct RSPFramebufferWrite
{
    u32 address, size;
};

using RSPRequest = std::variant<RSPCommand, RSPStart, RSPReadPixels, RSPFramebufferRead, RSPFramebufferWrite>;

struct RSPMessage
{
    RSPRequest request;
    std::promise<void> completed;
};

struct RSPInfo
{
    std::mutex lifecycle_mutex;
    std::mutex mutex;
    bool accepting{};
    std::condition_variable msg_available;
    std::unique_ptr<std::jthread> thread;
    std::deque<RSPMessage> messages;

    u32 PC[18], PCi, busy, halt, close, DList, uc_start, uc_dstart, cmd, nextCmd, count;

    ~RSPInfo();
};

extern RSPInfo RSP;

#define RSP_SegmentToPhysical(segaddr) ((gSP.segment[(segaddr >> 24) & 0x0F] + (segaddr & 0x00FFFFFF)) & 0x00FFFFFF)

void RSP_Init();
void RSP_ProcessDList();
void RSP_ThreadProc();
void RSP_StartWorker(bool framebuffer_emulation);
void RSP_StopWorker();
void RSP_SendMessage(RSPRequest request);
void RSP_LoadMatrix(f32 mtx[4][4], u32 address);
