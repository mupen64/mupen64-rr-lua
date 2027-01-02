/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::DMA
{
void pi_write();
void pi_read();
void si_write();
void si_read();
void copy_pif_ram_to_rdram();
void sp_write();
void sp_read();
// Marks compiled code in an RDRAM range as outdated.
void invalidate_rdram_code(uint32_t dram_offset, uint32_t length);
} // namespace Core::DMA
