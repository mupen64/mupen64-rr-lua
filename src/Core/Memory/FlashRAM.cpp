/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "FlashRAM.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "Memory.hpp"
#include <Core.hpp>
#include <R4300/R4300.hpp>
#include <format>

typedef enum flashram_mode
{
    NOPES_MODE = 0,
    ERASE_MODE,
    WRITE_MODE,
    READ_MODE,
    STATUS_MODE
} Flashram_mode;

void save_flashram_infos(char *buf)
{
    const int32_t use_flashram = g_r4300.flashram_state.use_flashram;
    const int32_t mode = g_r4300.flashram_state.mode;
    memcpy(buf + 0, &use_flashram, 4);
    memcpy(buf + 4, &mode, 4);
    memcpy(buf + 8, &g_r4300.flashram_state.status, 8);
    memcpy(buf + 16, &g_r4300.flashram_state.erase_offset, 4);
    memcpy(buf + 20, &g_r4300.flashram_state.write_pointer, 4);
}

void load_flashram_infos(char *buf)
{
    int32_t use_flashram, mode;
    memcpy(&use_flashram, buf + 0, 4);
    memcpy(&mode, buf + 4, 4);
    g_r4300.flashram_state.use_flashram =
        use_flashram == -1 || use_flashram == 1 ? static_cast<int8_t>(use_flashram) : 0;
    g_r4300.flashram_state.mode = mode >= NOPES_MODE && mode <= STATUS_MODE ? static_cast<uint8_t>(mode) : UINT8_MAX;
    memcpy(&g_r4300.flashram_state.status, buf + 8, 8);
    memcpy(&g_r4300.flashram_state.erase_offset, buf + 16, 4);
    memcpy(&g_r4300.flashram_state.write_pointer, buf + 20, 4);
}

bool check_flashram_infos(const uint8_t *buf)
{
    uint32_t erase_offset, write_pointer;
    memcpy(&erase_offset, buf + 16, 4);
    memcpy(&write_pointer, buf + 20, 4);

    return erase_offset <= sizeof(g_r4300.flashram) - 128 && write_pointer <= sizeof(g_r4300.rdram) - 128;
}

void init_flashram()
{
    g_r4300.flashram_state.mode = NOPES_MODE;
    g_r4300.flashram_state.status = 0;
}

uint32_t flashram_status()
{
    return (g_r4300.flashram_state.status >> 32);
}

void flashram_command(uint32_t command)
{
    switch (command & 0xff000000)
    {
    case 0x4b000000:
        g_r4300.flashram_state.erase_offset = (command & 0xffff) * 128;
        break;
    case 0x78000000:
        g_r4300.flashram_state.mode = ERASE_MODE;
        g_r4300.flashram_state.status = 0x1111800800c20000LL;
        break;
    case 0xa5000000:
        g_r4300.flashram_state.erase_offset = (command & 0xffff) * 128;
        g_r4300.flashram_state.status = 0x1111800400c20000LL;
        break;
    case 0xb4000000:
        g_r4300.flashram_state.mode = WRITE_MODE;
        break;
    case 0xd2000000: // execute
        switch (g_r4300.flashram_state.mode)
        {
        case NOPES_MODE:
            break;
        case ERASE_MODE: {
            if (g_r4300.flashram_state.erase_offset > sizeof(g_r4300.flashram) - 128) break;

            fseek(g_r4300.sram_file, 0, SEEK_SET);
            fread(g_r4300.flashram, 1, 0x20000, g_r4300.sram_file);

            for (int32_t i = g_r4300.flashram_state.erase_offset; i < (g_r4300.flashram_state.erase_offset + 128); i++)
                g_r4300.flashram[i ^ S8] = 0xff;

            fseek(g_r4300.sram_file, 0, SEEK_SET);
            fwrite(g_r4300.flashram, 1, 0x20000, g_r4300.sram_file);
        }
        break;
        case WRITE_MODE: {
            if (g_r4300.flashram_state.erase_offset > sizeof(g_r4300.flashram) - 128 ||
                g_r4300.flashram_state.write_pointer > sizeof(g_r4300.rdram) - 128)
                break;

            fseek(g_r4300.sram_file, 0, SEEK_SET);
            fread(g_r4300.flashram, 1, 0x20000, g_r4300.sram_file);

            for (int32_t i = 0; i < 128; i++)
                g_r4300.flashram[(g_r4300.flashram_state.erase_offset + i) ^ S8] =
                    ((unsigned char *)g_r4300.rdram)[(g_r4300.flashram_state.write_pointer + i) ^ S8];

            fseek(g_r4300.sram_file, 0, SEEK_SET);
            fwrite(g_r4300.flashram, 1, 0x20000, g_r4300.sram_file);
        }
        break;
        case STATUS_MODE:
            break;
        default:
            critical_stop(
                std::format("Unknown flashram command with mode {:#06x}", (int32_t)g_r4300.flashram_state.mode));
        }
        g_r4300.flashram_state.mode = NOPES_MODE;
        break;
    case 0xe1000000:
        g_r4300.flashram_state.mode = STATUS_MODE;
        g_r4300.flashram_state.status = 0x1111800100c20000LL;
        break;
    case 0xf0000000:
        g_r4300.flashram_state.mode = READ_MODE;
        g_r4300.flashram_state.status = 0x11118004f0000000LL;
        break;
    default:
        g_core->log_warn(std::format("unknown flashram command:{:#06x}", (int32_t)command));
        // stop=1;
    }
}

void dma_read_flashram()
{
    int32_t i;

    switch (g_r4300.flashram_state.mode)
    {
    case STATUS_MODE:
        if (g_r4300.pi_register.pi_dram_addr_reg <= sizeof(g_r4300.rdram) - 8)
        {
            g_r4300.rdram[g_r4300.pi_register.pi_dram_addr_reg / 4] = (uint32_t)(g_r4300.flashram_state.status >> 32);
            g_r4300.rdram[g_r4300.pi_register.pi_dram_addr_reg / 4 + 1] = (uint32_t)(g_r4300.flashram_state.status);
        }
        break;
    case READ_MODE: {
        const uint32_t flash_offset = ((g_r4300.pi_register.pi_cart_addr_reg - 0x08000000) & 0xFFFF) * 2;
        uint32_t length = (g_r4300.pi_register.pi_wr_len_reg & 0x0FFFFFF) + 1;
        length = flash_offset < sizeof(g_r4300.flashram)
                     ? std::min(length, (uint32_t)sizeof(g_r4300.flashram) - flash_offset)
                     : 0;
        length = g_r4300.pi_register.pi_dram_addr_reg < sizeof(g_r4300.rdram)
                     ? std::min(length, (uint32_t)sizeof(g_r4300.rdram) - g_r4300.pi_register.pi_dram_addr_reg)
                     : 0;

        fseek(g_r4300.fram_file, 0, SEEK_SET);
        fread(g_r4300.flashram, 1, 0x20000, g_r4300.fram_file);

        for (uint32_t i = 0; i < length; i++)
            ((unsigned char *)g_r4300.rdram)[(g_r4300.pi_register.pi_dram_addr_reg + i) ^ S8] =
                g_r4300.flashram[(flash_offset + i) ^ S8];
        break;
    }
    default:
        critical_stop(std::format("Unknown dma_read_flashram {:#06x}", g_r4300.flashram_state.mode));
    }
}

void dma_write_flashram()
{
    switch (g_r4300.flashram_state.mode)
    {
    case WRITE_MODE:
        g_r4300.flashram_state.write_pointer = g_r4300.pi_register.pi_dram_addr_reg;
        break;
    default:
        critical_stop(std::format("Unknown dma_read_flashram {:#06x}", g_r4300.flashram_state.mode));
    }
}
