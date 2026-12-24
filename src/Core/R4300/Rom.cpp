/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Rom.hpp"
#include "Core/Types.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <md5.h>

#include <Common/IOUtils.hpp>
#include <Common/MiscHelpers.hpp>

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Rom.hpp>
#include <string>
#include <unordered_map>
#include <utility>

namespace
{
struct RomInternal
{
    std::unordered_map<std::filesystem::path, std::pair<uint8_t *, size_t>> cache;
};

RomInternal g_romi;
} // namespace

std::string rom_country_code_to_country_name(uint16_t country_code)
{
    switch (country_code & 0xFF)
    {
    case 0:
        return "Demo";
    case '7':
        return "Beta";
    case 0x41:
        return "USA/Japan";
    case 0x44:
        return "Germany";
    case 0x45:
        return "USA";
    case 0x46:
        return "France";
    case 'I':
        return "Italy";
    case 0x4A:
        return "Japan";
    case 'S':
        return "Spain";
    case 0x55:
    case 0x59:
        return "Australia";
    case 0x50:
    case 0x58:
    case 0x20:
    case 0x21:
    case 0x38:
    case 0x70:
        return "Europe";
    default:
        // return "Unknown (" + std::to_wstring(country_code & 0xFF) + ")";
        return std::format("Unknown ({})", country_code & 0xFF);
    }
}

void print_rom_info()
{
    g_core->log_info("--- Rom Info ---");
    g_core->log_info(std::format("{:#06x} {:#06x} {:#06x} {:#06x}", g_r4300.rom.header.init_PI_BSB_DOM1_LAT_REG,
        g_r4300.rom.header.init_PI_BSB_DOM1_PGS_REG, g_r4300.rom.header.init_PI_BSB_DOM1_PWD_REG,
        g_r4300.rom.header.init_PI_BSB_DOM1_PGS_REG2));
    g_core->log_info(std::format("Clock rate: {:#06x}", std::byteswap(g_r4300.rom.header.ClockRate)));
    g_core->log_info(std::format("Version: {:#06x}", std::byteswap(g_r4300.rom.header.Release)));
    g_core->log_info(std::format(
        "CRC: {:#06x} {:#06x}", std::byteswap(g_r4300.rom.header.CRC1), std::byteswap(g_r4300.rom.header.CRC2)));
    g_core->log_info(std::format("Name: {}", (char *)g_r4300.rom.header.nom));
    if (std::byteswap(g_r4300.rom.header.Manufacturer_ID) == 'N')
        g_core->log_info("Manufacturer: Nintendo");
    else
        g_core->log_info(std::format("Manufacturer: {:#06x}", g_r4300.rom.header.Manufacturer_ID));
    g_core->log_info(std::format("Cartridge ID: {:#06x}", g_r4300.rom.header.Cartridge_ID));
    g_core->log_info(std::format("Size: {}", g_r4300.rom.size));
    g_core->log_info(std::format("PC: {:#06x}\n", std::byteswap(g_r4300.rom.header.PC)));
    g_core->log_info(std::format("Country: {}", rom_country_code_to_country_name(g_r4300.rom.header.Country_code)));
    g_core->log_info("----------------");
}

CoreROMHeader *rom_get_rom_header()
{
    return &g_r4300.rom.header;
}

uint32_t rom_get_vis_per_second(uint16_t country_code)
{
    switch (country_code & 0xFF)
    {
    case 0x44:
    case 0x46:
    case 0x49:
    case 0x50:
    case 0x53:
    case 0x55:
    case 0x58:
    case 0x59:
        return 50;
    case 0x37:
    case 0x41:
    case 0x45:
    case 0x4a:
        return 60;
    default:
        return 60;
    }
}

CoreSystemType rom_system_type_for_country_code(const uint16_t country_code)
{
    switch (country_code & 0xFF)
    {
    case 0x37:
    case 0x41:
    case 0x45:
    case 0x4a:
        return CoreSystemType::NTSC;
    default:
        return CoreSystemType::PAL;
    }
}

uint32_t rom_get_audio_sample_rate()
{
    const uint32_t clock = g_r4300.sys_type == CoreSystemType::NTSC ? 48681812 : 49656530;
    const auto dacrate = g_r4300.ai_register.ai_dacrate & 0x3FFFu;
    return dacrate ? clock / (dacrate + 1) : 0;
}

void rom_byteswap(uint8_t *rom)
{
    uint8_t tmp = 0;

    if (rom[0] == 0x37)
    {
        for (size_t i = 0; i < (0x40 / 2); i++)
        {
            tmp = rom[i * 2];
            rom[i * 2] = rom[i * 2 + 1];
            rom[i * 2 + 1] = tmp;
        }
    }
    if (rom[0] == 0x40)
    {
        for (size_t i = 0; i < (0x40 / 4); i++)
        {
            tmp = rom[i * 4];
            rom[i * 4] = rom[i * 4 + 3];
            rom[i * 4 + 3] = tmp;
            tmp = rom[i * 4 + 1];
            rom[i * 4 + 1] = rom[i * 4 + 2];
            rom[i * 4 + 2] = tmp;
        }
    }
}

bool rom_load(std::filesystem::path path)
{
    if (g_r4300.rom.data)
    {
        free(g_r4300.rom.data);
        g_ctx.rom = g_r4300.rom.data = nullptr;
    }

    if (g_romi.cache.contains(path))
    {
        g_core->log_info("[Core] Loading cached ROM...");
        g_ctx.rom = g_r4300.rom.data = (unsigned char *)malloc(g_romi.cache[path].second);
        memcpy(g_r4300.rom.data, g_romi.cache[path].first, g_romi.cache[path].second);
        return true;
    }

    auto rom_buf = IOUtils::read_entire_file(path);
    auto decompressed_rom = MiscHelpers::auto_decompress(rom_buf, 8000000);

    if (decompressed_rom.empty())
    {
        return false;
    }

    g_r4300.rom.size = decompressed_rom.size();
    uint32_t taille = g_r4300.rom.size;
    if (g_core->cfg->use_summercart && taille < 0x4000000) taille = 0x4000000;

    g_ctx.rom = g_r4300.rom.data = (unsigned char *)malloc(taille);
    memcpy(g_r4300.rom.data, decompressed_rom.data(), g_r4300.rom.size);

    uint8_t tmp;
    if (g_r4300.rom.data[0] == 0x37)
    {
        for (size_t i = 0; i < (g_r4300.rom.size / 2); i++)
        {
            tmp = g_r4300.rom.data[i * 2];
            g_r4300.rom.data[i * 2] = g_r4300.rom.data[i * 2 + 1];
            g_r4300.rom.data[i * 2 + 1] = (unsigned char)tmp;
        }
    }
    if (g_r4300.rom.data[0] == 0x40)
    {
        for (size_t i = 0; i < (g_r4300.rom.size / 4); i++)
        {
            tmp = g_r4300.rom.data[i * 4];
            g_r4300.rom.data[i * 4] = g_r4300.rom.data[i * 4 + 3];
            g_r4300.rom.data[i * 4 + 3] = (unsigned char)tmp;
            tmp = g_r4300.rom.data[i * 4 + 1];
            g_r4300.rom.data[i * 4 + 1] = g_r4300.rom.data[i * 4 + 2];
            g_r4300.rom.data[i * 4 + 2] = (unsigned char)tmp;
        }
    }
    else if ((g_r4300.rom.data[0] != 0x80) || (g_r4300.rom.data[1] != 0x37) || (g_r4300.rom.data[2] != 0x12) ||
             (g_r4300.rom.data[3] != 0x40)

    )
    {
        g_core->log_info("wrong file format!");
        return false;
    }

    g_core->log_info("rom loaded succesfully");

    memcpy(&g_r4300.rom.header, g_r4300.rom.data, sizeof(CoreROMHeader));
    g_r4300.rom.header.unknown = 0;
    // Clean up ROMs that accidentally set the unused bytes (ensuring previous fields are null terminated)
    g_r4300.rom.header.Unknown[0] = 0;
    g_r4300.rom.header.Unknown[1] = 0;

    // trim header
    MiscHelpers::strtrim((char *)g_r4300.rom.header.nom, sizeof(g_r4300.rom.header.nom));

    {
        md5_state_t state;
        md5_byte_t digest[16];
        md5_init(&state);
        md5_append(&state, g_r4300.rom.data, g_r4300.rom.size);
        md5_finish(&state, digest);

        // extra insurance for weird safety bugs
        char str_temp[256] = {0};
        char *sp = &str_temp[0];
        for (size_t i = 0; i < 16; i++)
        {
            sp = std::format_to(sp, "{:02X}", digest[i]);
        }
        *sp = '\0';
        std::snprintf(g_r4300.rom.md5, sizeof(g_r4300.rom.md5), "%s", str_temp);
    }

    auto roml = (uint32_t *)g_r4300.rom.data;
    for (size_t i = 0; i < (g_r4300.rom.size / 4); i++) roml[i] = std::byteswap(roml[i]);

    g_r4300.sys_type = rom_system_type_for_country_code(g_r4300.rom.header.Country_code);

    if (g_romi.cache.size() < g_core->cfg->rom_cache_size)
    {
        g_core->log_info(std::format(
            "[Core] Putting ROM in cache... ({}/{} full)\n", g_romi.cache.size(), g_core->cfg->rom_cache_size));
        auto data = (uint8_t *)malloc(taille);
        memcpy(data, g_r4300.rom.data, taille);
        g_romi.cache[path] = std::make_pair(data, taille);
    }

    return true;
}
