/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/Types.hpp>
#include "Types.hpp"

bool FrameBuffer_Enabled();
void FrameBuffer_SetEnabled(bool enabled);
void FrameBuffer_Discard();
void FrameBuffer_Commit();
void FrameBuffer_Publish();
void FrameBuffer_GetInfo(CoreFBInfo info[6]);
void FrameBuffer_Read(u32 address);
void FrameBuffer_Write(u32 address, u32 size);
void FrameBuffer_Resolve(u32 address, u32 size);
void FrameBuffer_SetColorImage();
bool FrameBuffer_BindColor(u32 rows, u32 &width, u32 &height);
bool FrameBuffer_ClearDepth(u32 width, u32 height, int left, int top, int right, int bottom);
void FrameBuffer_Drawn();
void FrameBuffer_Fill(u32 left, u32 top, u32 width, u32 height, u32 value);
void FrameBuffer_Present(u32 output, int left, int right, int height, bool restore_from_ram);
