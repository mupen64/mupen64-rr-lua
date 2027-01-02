/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once
#include "DrawList.hpp"
#include "VI.hpp"
#include <atomic>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <span>
#include <thread>

#define RENDER_CLOSE 0
#define RENDER_START 1
#define RENDER_DESTROYTEXTURES 5
#define RENDER_INITTEXTURES 6
#define RENDER_READPIXELS 7
#define RENDER_RESTART 8
#define RENDER_BLACKOUT 9
#define RENDER_STOP 10

struct RenderMessage
{
    u32 command;
    void *pixels;
    std::promise<bool> completed;
};

struct DPDrawState : DPPipelineState
{
    u32 paletteCRC16[16];
    u32 paletteCRC256;
    u32 colorImageAddress;
    u32 depthImageAddress;
    gDPTile *loadTile;
    u32 changed;
};

// The graphics tasks between two vertical interrupts, in submission order.
using DrawFrame = std::vector<std::shared_ptr<const DrawTask>>;

struct Renderer
{
    std::mutex pool_mutex;
    std::vector<std::unique_ptr<DrawTask>> pool;
    DrawFrame pending;
    std::atomic<std::shared_ptr<const DrawFrame>> latest;
    std::atomic<u64> sequence{};
    std::mutex mutex;
    std::condition_variable msg_available;
    std::unique_ptr<std::jthread> thread;
    std::deque<RenderMessage> messages;
    u32 list_number{}, cull_both{}, cull_back{};
    std::vector<u8> background_buf;
    std::span<const u8> background;
    ~Renderer();
};
extern Renderer renderer;
extern SPDrawState render_sp;
extern DPDrawState render_dp;
extern VIInfo render_vi;
extern std::array<u64, 512> render_tmem;
void Render_ThreadProc();
bool Render_SendMessage(u32 command, void *pixels = nullptr);
void Render_Submit(DrawTask &task);
void Render_VerticalInterrupt();
