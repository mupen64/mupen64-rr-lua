/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Main.hpp"

#define S 1
#define S8 3

#define A_INIT 0x01
#define A_CONTINUE 0x00
#define A_LOOP 0x02
#define A_OUT 0x02
#define A_LEFT 0x02
#define A_RIGHT 0x00
#define A_VOL 0x04
#define A_RATE 0x00
#define A_AUX 0x08
#define A_NOAUX 0x00
#define A_MAIN 0x00
#define A_MIX 0x10

typedef struct
{
    uint32_t type;
    uint32_t flags;

    uint32_t ucode_boot;
    uint32_t ucode_boot_size;

    uint32_t ucode;
    uint32_t ucode_size;

    uint32_t ucode_data;
    uint32_t ucode_data_size;

    uint32_t dram_stack;
    uint32_t dram_stack_size;

    uint32_t output_buff;
    uint32_t output_buff_size;

    uint32_t data_ptr;
    uint32_t data_size;

    uint32_t yield_data_ptr;
    uint32_t yield_data_size;
} OSTask_t;

void jpg_uncompress(OSTask_t *task);
void MP3();

extern uint32_t inst1, inst2;
extern uint16_t AudioInBuffer, AudioOutBuffer, AudioCount;
extern uint16_t AudioAuxA, AudioAuxC, AudioAuxE;
extern uint32_t loopval;

void resample_audio_per_tap(
    uint32_t address, uint32_t pitch, uint32_t source, uint32_t destination, int output_samples, bool initialize);
void mix_audio_buffer(int16_t *dst, const int16_t *src, int32_t byte_count, int16_t gain);
void interleave_audio_buffer(uint16_t *dst, const uint16_t *src_l, const uint16_t *src_r, uint32_t byte_count);
void dmem_move_buffer(uint8_t *buffer, uint32_t dst, uint32_t src, uint32_t count);
