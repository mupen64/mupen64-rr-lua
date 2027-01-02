/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Rom.hpp"
#include "Core/Types.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <md5.h>
#include <xxh64.h>

#include <Common/IOUtils.hpp>
#include <Common/MiscHelpers.hpp>

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Rom.hpp>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Core::Rom
{
namespace
{
// The PI bus can't address more cartridge ROM than this.
constexpr size_t max_rom_size = 0x0FC00000;
// The cartridge memory that the Summercart lets games write to.
constexpr size_t summercart_capacity = 0x04000000;

struct CachedRom
{
    std::vector<uint8_t> data;
    CoreROMHeader header{};
    char md5[33]{};
};

struct RomInternal
{
    std::unordered_map<std::filesystem::path, CachedRom> cache;
    // The MD5 of the last loaded ROM and a much faster hash of it, which tells whether the next one is the same.
    uint64_t last_hash{};
    char last_md5[33]{};
};

RomInternal g_romi;

// Replaces the ROM buffer with a zeroed one for a ROM of this size.
bool allocate(size_t size)
{
    auto &rom = R4300::g_state.rom;
    const size_t capacity = g_params->cfg->use_summercart ? std::max(size, summercart_capacity) : size;
    free(rom.data);
    // Code and unaligned accesses read past the end, which the padding covers.
    g_ctx.rom = rom.data = static_cast<uint8_t *>(calloc(capacity + padding, 1));
    rom.size = rom.data ? size : 0;
    rom.capacity = rom.data ? capacity : 0;
    if (!rom.data) g_params->log_error("[Core] Failed to allocate memory for the ROM");
    return rom.data != nullptr;
}
} // namespace

std::string country_code_to_country_name(uint16_t country_code)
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

CoreROMHeader *get_rom_header()
{
    return &R4300::g_state.rom.header;
}

TvRegion tv_region(uint16_t country_code)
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
        return TvRegion::PAL;
    case 0x37:
    case 0x41:
    case 0x45:
    case 0x4a:
        return TvRegion::NTSC;
    default:
        return TvRegion::Unknown;
    }
}

uint32_t get_vis_per_second(uint16_t country_code)
{
    return tv_region(country_code) == TvRegion::PAL ? 50 : 60;
}

CoreSystemType system_type_for_country_code(const uint16_t country_code)
{
    return tv_region(country_code) == TvRegion::NTSC ? CoreSystemType::NTSC : CoreSystemType::PAL;
}

uint32_t get_audio_sample_rate()
{
    const uint32_t clock = R4300::g_state.sys_type == CoreSystemType::NTSC ? 48681812 : 49656530;
    const auto dacrate = R4300::g_state.ai_register.ai_dacrate & 0x3FFFu;
    return dacrate ? clock / (dacrate + 1) : 0;
}

void byteswap(uint8_t *rom)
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

bool load(std::filesystem::path path)
{
    if (const auto it = g_romi.cache.find(path); it != g_romi.cache.end())
    {
        g_params->log_info("[Core] Loading cached ROM...");
        const auto &cached = it->second;
        if (!allocate(cached.data.size())) return false;
        memcpy(R4300::g_state.rom.data, cached.data.data(), cached.data.size());
        R4300::g_state.rom.header = cached.header;
        memcpy(R4300::g_state.rom.md5, cached.md5, sizeof(cached.md5));
        R4300::g_state.sys_type = system_type_for_country_code(cached.header.Country_code);
        return true;
    }

    const auto rom_buf = IOUtils::read_entire_file(path, max_rom_size);
    std::vector<uint8_t> storage;
    const auto &decompressed_rom = MiscHelpers::auto_decompress(rom_buf, 8000000, storage, max_rom_size);

    // The format is recognized by the first 4 bytes.
    if (decompressed_rom.size() < 4)
    {
        return false;
    }

    if (!allocate(decompressed_rom.size())) return false;
    memcpy(R4300::g_state.rom.data, decompressed_rom.data(), R4300::g_state.rom.size);

    uint8_t tmp;
    if (R4300::g_state.rom.data[0] == 0x37)
    {
        for (size_t i = 0; i < (R4300::g_state.rom.size / 2); i++)
        {
            tmp = R4300::g_state.rom.data[i * 2];
            R4300::g_state.rom.data[i * 2] = R4300::g_state.rom.data[i * 2 + 1];
            R4300::g_state.rom.data[i * 2 + 1] = (unsigned char)tmp;
        }
    }
    if (R4300::g_state.rom.data[0] == 0x40)
    {
        for (size_t i = 0; i < (R4300::g_state.rom.size / 4); i++)
        {
            tmp = R4300::g_state.rom.data[i * 4];
            R4300::g_state.rom.data[i * 4] = R4300::g_state.rom.data[i * 4 + 3];
            R4300::g_state.rom.data[i * 4 + 3] = (unsigned char)tmp;
            tmp = R4300::g_state.rom.data[i * 4 + 1];
            R4300::g_state.rom.data[i * 4 + 1] = R4300::g_state.rom.data[i * 4 + 2];
            R4300::g_state.rom.data[i * 4 + 2] = (unsigned char)tmp;
        }
    }
    else if ((R4300::g_state.rom.data[0] != 0x80) || (R4300::g_state.rom.data[1] != 0x37) ||
             (R4300::g_state.rom.data[2] != 0x12) || (R4300::g_state.rom.data[3] != 0x40)

    )
    {
        g_params->log_info("wrong file format!");
        return false;
    }

    g_params->log_info("rom loaded succesfully");

    memcpy(&R4300::g_state.rom.header, R4300::g_state.rom.data, sizeof(CoreROMHeader));
    R4300::g_state.rom.header.unknown = 0;
    // Clean up ROMs that accidentally set the unused bytes (ensuring previous fields are null terminated)
    R4300::g_state.rom.header.Unknown[0] = 0;
    R4300::g_state.rom.header.Unknown[1] = 0;

    // trim header
    MiscHelpers::strtrim((char *)R4300::g_state.rom.header.nom, sizeof(R4300::g_state.rom.header.nom));

    // MD5 takes most of the loading time of large ROMs, so resets reuse it.
    const uint64_t hash = xxh64::hash((const char *)R4300::g_state.rom.data, R4300::g_state.rom.size, 0);
    if (hash == g_romi.last_hash && g_romi.last_md5[0])
    {
        memcpy(R4300::g_state.rom.md5, g_romi.last_md5, sizeof(g_romi.last_md5));
    }
    else
    {
        md5_state_t state;
        md5_byte_t digest[16];
        md5_init(&state);
        md5_append(&state, R4300::g_state.rom.data, R4300::g_state.rom.size);
        md5_finish(&state, digest);

        // extra insurance for weird safety bugs
        char str_temp[256] = {0};
        char *sp = &str_temp[0];
        for (size_t i = 0; i < 16; i++)
        {
            sp = std::format_to(sp, "{:02X}", digest[i]);
        }
        *sp = '\0';
        std::snprintf(R4300::g_state.rom.md5, sizeof(R4300::g_state.rom.md5), "%s", str_temp);

        g_romi.last_hash = hash;
        memcpy(g_romi.last_md5, R4300::g_state.rom.md5, sizeof(g_romi.last_md5));
    }

    auto roml = (uint32_t *)R4300::g_state.rom.data;
    for (size_t i = 0; i < (R4300::g_state.rom.size / 4); i++) roml[i] = std::byteswap(roml[i]);

    R4300::g_state.sys_type = system_type_for_country_code(R4300::g_state.rom.header.Country_code);

    if (g_romi.cache.size() < g_params->cfg->rom_cache_size)
    {
        g_params->log_info(std::format(
            "[Core] Putting ROM in cache... ({}/{} full)\n", g_romi.cache.size(), g_params->cfg->rom_cache_size));
        auto &cached = g_romi.cache[path];
        cached.data.assign(R4300::g_state.rom.data, R4300::g_state.rom.data + R4300::g_state.rom.size);
        cached.header = R4300::g_state.rom.header;
        memcpy(cached.md5, R4300::g_state.rom.md5, sizeof(cached.md5));
    }

    return true;
}
} // namespace Core::Rom
