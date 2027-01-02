/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::FlashRAM
{
void init();
void command(uint32_t command);
uint32_t status();
void dma_read();
void dma_write();

void save_infos(char *buf);
void load_infos(char *buf);
bool check_infos(const uint8_t *buf);
} // namespace Core::FlashRAM
