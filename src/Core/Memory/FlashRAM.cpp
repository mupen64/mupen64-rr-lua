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

namespace Core::FlashRAM
{
typedef enum flashram_mode
{
    NOPES_MODE = 0,
    ERASE_MODE,
    WRITE_MODE,
    READ_MODE,
    STATUS_MODE
} Flashram_mode;

void save_infos(char *buf)
{
    const int32_t use_flashram = R4300::g_state.flashram_state.use_flashram;
    const int32_t mode = R4300::g_state.flashram_state.mode;
    memcpy(buf + 0, &use_flashram, 4);
    memcpy(buf + 4, &mode, 4);
    memcpy(buf + 8, &R4300::g_state.flashram_state.status, 8);
    memcpy(buf + 16, &R4300::g_state.flashram_state.erase_offset, 4);
    memcpy(buf + 20, &R4300::g_state.flashram_state.write_pointer, 4);
}

void load_infos(char *buf)
{
    int32_t use_flashram, mode;
    memcpy(&use_flashram, buf + 0, 4);
    memcpy(&mode, buf + 4, 4);
    R4300::g_state.flashram_state.use_flashram =
        use_flashram == -1 || use_flashram == 1 ? static_cast<int8_t>(use_flashram) : 0;
    R4300::g_state.flashram_state.mode =
        mode >= NOPES_MODE && mode <= STATUS_MODE ? static_cast<uint8_t>(mode) : UINT8_MAX;
    memcpy(&R4300::g_state.flashram_state.status, buf + 8, 8);
    memcpy(&R4300::g_state.flashram_state.erase_offset, buf + 16, 4);
    memcpy(&R4300::g_state.flashram_state.write_pointer, buf + 20, 4);
}

bool check_infos(const uint8_t *buf)
{
    uint32_t erase_offset, write_pointer;
    memcpy(&erase_offset, buf + 16, 4);
    memcpy(&write_pointer, buf + 20, 4);

    return erase_offset <= sizeof(R4300::g_state.flashram) - 128 && write_pointer <= sizeof(R4300::g_state.rdram) - 128;
}

void init()
{
    R4300::g_state.flashram_state.mode = NOPES_MODE;
    R4300::g_state.flashram_state.status = 0;
}

uint32_t status()
{
    return (R4300::g_state.flashram_state.status >> 32);
}

void command(uint32_t command)
{
    switch (command & 0xff000000)
    {
    case 0x4b000000:
        R4300::g_state.flashram_state.erase_offset = (command & 0xffff) * 128;
        break;
    case 0x78000000:
        R4300::g_state.flashram_state.mode = ERASE_MODE;
        R4300::g_state.flashram_state.status = 0x1111800800c20000LL;
        break;
    case 0xa5000000:
        R4300::g_state.flashram_state.erase_offset = (command & 0xffff) * 128;
        R4300::g_state.flashram_state.status = 0x1111800400c20000LL;
        break;
    case 0xb4000000:
        R4300::g_state.flashram_state.mode = WRITE_MODE;
        break;
    case 0xd2000000: // execute
        switch (R4300::g_state.flashram_state.mode)
        {
        case NOPES_MODE:
            break;
        case ERASE_MODE: {
            if (R4300::g_state.flashram_state.erase_offset > sizeof(R4300::g_state.flashram) - 128) break;

            fseek(R4300::g_state.sram_file, 0, SEEK_SET);
            fread(R4300::g_state.flashram, 1, 0x20000, R4300::g_state.sram_file);

            for (int32_t i = R4300::g_state.flashram_state.erase_offset;
                i < (R4300::g_state.flashram_state.erase_offset + 128); i++)
                R4300::g_state.flashram[i ^ Memory::S8] = 0xff;

            fseek(R4300::g_state.sram_file, 0, SEEK_SET);
            fwrite(R4300::g_state.flashram, 1, 0x20000, R4300::g_state.sram_file);
        }
        break;
        case WRITE_MODE: {
            if (R4300::g_state.flashram_state.erase_offset > sizeof(R4300::g_state.flashram) - 128 ||
                R4300::g_state.flashram_state.write_pointer > sizeof(R4300::g_state.rdram) - 128)
                break;

            fseek(R4300::g_state.sram_file, 0, SEEK_SET);
            fread(R4300::g_state.flashram, 1, 0x20000, R4300::g_state.sram_file);

            for (int32_t i = 0; i < 128; i++)
                R4300::g_state.flashram[(R4300::g_state.flashram_state.erase_offset + i) ^ Memory::S8] =
                    ((unsigned char *)
                            R4300::g_state.rdram)[(R4300::g_state.flashram_state.write_pointer + i) ^ Memory::S8];

            fseek(R4300::g_state.sram_file, 0, SEEK_SET);
            fwrite(R4300::g_state.flashram, 1, 0x20000, R4300::g_state.sram_file);
        }
        break;
        case STATUS_MODE:
            break;
        default:
            R4300::critical_stop({TextKey::error_unknown_flashram_mode,
                {std::format("{:#06x}", (int32_t)R4300::g_state.flashram_state.mode)}});
        }
        R4300::g_state.flashram_state.mode = NOPES_MODE;
        break;
    case 0xe1000000:
        R4300::g_state.flashram_state.mode = STATUS_MODE;
        R4300::g_state.flashram_state.status = 0x1111800100c20000LL;
        break;
    case 0xf0000000:
        R4300::g_state.flashram_state.mode = READ_MODE;
        R4300::g_state.flashram_state.status = 0x11118004f0000000LL;
        break;
    default:
        g_params->log_warn(std::format("unknown flashram command:{:#06x}", (int32_t)command));
        // stop=1;
    }
}

void dma_read()
{
    int32_t i;

    switch (R4300::g_state.flashram_state.mode)
    {
    case STATUS_MODE:
        if (R4300::g_state.pi_register.pi_dram_addr_reg <= sizeof(R4300::g_state.rdram) - 8)
        {
            R4300::g_state.rdram[R4300::g_state.pi_register.pi_dram_addr_reg / 4] =
                (uint32_t)(R4300::g_state.flashram_state.status >> 32);
            R4300::g_state.rdram[R4300::g_state.pi_register.pi_dram_addr_reg / 4 + 1] =
                (uint32_t)(R4300::g_state.flashram_state.status);
        }
        break;
    case READ_MODE: {
        const uint32_t flash_offset = ((R4300::g_state.pi_register.pi_cart_addr_reg - 0x08000000) & 0xFFFF) * 2;
        uint32_t length = (R4300::g_state.pi_register.pi_wr_len_reg & 0x0FFFFFF) + 1;
        length = flash_offset < sizeof(R4300::g_state.flashram)
                     ? std::min(length, (uint32_t)sizeof(R4300::g_state.flashram) - flash_offset)
                     : 0;
        length =
            R4300::g_state.pi_register.pi_dram_addr_reg < sizeof(R4300::g_state.rdram)
                ? std::min(length, (uint32_t)sizeof(R4300::g_state.rdram) - R4300::g_state.pi_register.pi_dram_addr_reg)
                : 0;

        fseek(R4300::g_state.fram_file, 0, SEEK_SET);
        fread(R4300::g_state.flashram, 1, 0x20000, R4300::g_state.fram_file);

        for (uint32_t i = 0; i < length; i++)
            ((unsigned char *)R4300::g_state.rdram)[(R4300::g_state.pi_register.pi_dram_addr_reg + i) ^ Memory::S8] =
                R4300::g_state.flashram[(flash_offset + i) ^ Memory::S8];
        break;
    }
    default:
        R4300::critical_stop(
            {TextKey::error_unknown_flashram_dma_read, {std::format("{:#06x}", R4300::g_state.flashram_state.mode)}});
    }
}

void dma_write()
{
    switch (R4300::g_state.flashram_state.mode)
    {
    case WRITE_MODE:
        R4300::g_state.flashram_state.write_pointer = R4300::g_state.pi_register.pi_dram_addr_reg;
        break;
    default:
        R4300::critical_stop(
            {TextKey::error_unknown_flashram_dma_write, {std::format("{:#06x}", R4300::g_state.flashram_state.mode)}});
    }
}
} // namespace Core::FlashRAM
