/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#define F3DDKR_VTX_APPEND 0x00010000

#define F3DDKR_DMA_MTX 0x01
#define F3DDKR_DMA_VTX 0x04
#define F3DDKR_DMA_TRI 0x05
#define F3DDKR_DMA_DL 0x07
#define F3DDKR_DMA_OFFSETS 0xBF

void F3DDKR_MoveWord_Headless(u32 w0, u32 w1);
void F3DDKR_Init();