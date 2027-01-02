/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Summercart.hpp"
#include "Core/Types.hpp"

#include <Common/IOUtils.hpp>

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <R4300/R4300.hpp>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace Core::Summercart
{
struct vhd
{
    char cookie[8];
    uint32_t feature;
    uint32_t version;
    uint64_t next;
    uint32_t stamp;
    char creator_app[4];
    uint32_t creator_version;
    char creator_os[4];
    uint64_t disk_size;
    uint64_t data_size;
    uint16_t ncylinder;
    unsigned char nhead;
    unsigned char nsector;
    uint32_t type;
    uint32_t checksum;
    char guid[16];
    unsigned char saved_state;
    char pad[427];
};

static void vhd_copy(struct vhd *vhd, FILE *dst, FILE *src, void *buf, uint32_t n)
{
    uint64_t len;
    fseek(src, -512, SEEK_END);
    fread(vhd, 1, sizeof(struct vhd), src);
    fseek(src, 0, SEEK_SET);
    for (len = std::byteswap(vhd->disk_size) / 512; len > 0; len -= n)
    {
        if (n > len) n = len;
        fread(buf, n, 512, src);
        fwrite(buf, n, 512, dst);
    }
}

static int32_t sd_seek(FILE *fp, const char *caption)
{
    struct vhd vhd;
    uint32_t sector = R4300::g_state.summercart.sd_sector;
    uint32_t count = R4300::g_state.summercart.data1;
    if (fseek(fp, -512, SEEK_END))
    {
        g_params->show_dialog({TextKey::summercart_seek_error_1}, {caption}, CoreMessageTone::Error);
        return -1;
    }
    if (fread(&vhd, 1, sizeof(struct vhd), fp) != sizeof(struct vhd))
    {
        g_params->show_dialog({TextKey::summercart_read_error}, {caption}, CoreMessageTone::Error);
        return -1;
    }
    if (memcmp(vhd.cookie, "conectix", 8))
    {
        g_params->show_dialog({TextKey::summercart_invalid_vhd}, {caption}, CoreMessageTone::Error);
        return -1;
    }
    if (std::byteswap(vhd.type) != 2)
    {
        g_params->show_dialog({TextKey::summercart_invalid_vhd_type}, {caption}, CoreMessageTone::Error);
        return -1;
    }
    if ((int64_t)sector + count > std::byteswap(vhd.disk_size) / 512) return -1;
    if (fseek(fp, 512 * (int64_t)sector, SEEK_SET))
    {
        g_params->show_dialog({TextKey::summercart_seek_error_2}, {caption}, CoreMessageTone::Error);
        return -1;
    }
    return 0;
}

static void sd_read()
{
    uint32_t i;
    FILE *fp = nullptr;
    const auto path = g_params->get_summercart_path();
    char *ptr = NULL;
    uint32_t addr = R4300::g_state.summercart.data0 & 0x1fffffff;
    uint32_t count = R4300::g_state.summercart.data1;
    uint32_t size = 512 * count;

    if (count > 131072) return;

    if (IOUtils::path_fopen_s(fp, path, "rb"))
    {
        g_params->show_dialog(
            {TextKey::summercart_open_image_failed}, {TextKey::summercart_read_title}, CoreMessageTone::Error);
    }
    else
    {
        char s = Memory::S8;
        if (!sd_seek(fp, TextKey::summercart_read_title))
        {
            if (addr >= 0x1ffe0000 && addr + size <= 0x1ffe2000)
            {
                addr -= 0x1ffe0000;
                ptr = R4300::g_state.summercart.buffer;
            }
            if (addr >= 0x10000000 && addr + size <= 0x14000000 &&
                addr - 0x10000000 + size <= R4300::g_state.rom.capacity)
            {
                s ^= R4300::g_state.summercart.sd_byteswap;
                addr -= 0x10000000;
                ptr = (char *)R4300::g_state.rom.data;
            }
        }
        if (ptr)
        {
            for (i = 0; i < size; i++) ptr[(addr + i) ^ s] = fgetc(fp);
            R4300::g_state.summercart.status = 0;
        }
        fclose(fp);
    }
}

static void sd_write()
{
    uint32_t i;
    FILE *fp = nullptr;
    const auto path = g_params->get_summercart_path();
    char *ptr = NULL;
    uint32_t addr = R4300::g_state.summercart.data0 & 0x1fffffff;
    uint32_t count = R4300::g_state.summercart.data1;
    uint32_t size = 512 * count;

    if (count > 131072) return;

    if (IOUtils::path_fopen_s(fp, path, "r+b"))
    {
        g_params->show_dialog(
            {TextKey::summercart_open_image_failed}, {TextKey::summercart_write_title}, CoreMessageTone::Error);
    }
    else
    {
        if (!sd_seek(fp, TextKey::summercart_write_title))
        {
            if (addr >= 0x1ffe0000 && addr + size <= 0x1ffe2000)
            {
                addr -= 0x1ffe0000;
                ptr = R4300::g_state.summercart.buffer;
            }
            if (addr >= 0x10000000 && addr + size <= 0x14000000 &&
                addr - 0x10000000 + size <= R4300::g_state.rom.capacity)
            {
                addr -= 0x10000000;
                ptr = (char *)R4300::g_state.rom.data;
            }
        }
        if (ptr)
        {
            for (i = 0; i < size; i++) fputc(ptr[(addr + i) ^ Memory::S8], fp);
            R4300::g_state.summercart.status = 0;
        }
        fclose(fp);
    }
}

void save(const std::filesystem::path &path)
{
    uint32_t n;
    void *buf;
    FILE *sdf = nullptr;
    FILE *stf = nullptr;
    struct vhd vhd;
    const auto smc_path = g_params->get_summercart_path();

    if ((buf = malloc(512 * (n = 128))))
    {
        if (IOUtils::path_fopen_s(sdf, smc_path, "rb") == 0)
        {
            if (IOUtils::path_fopen_s(stf, path, "wb") == 0)
            {
                vhd_copy(&vhd, stf, sdf, buf, n);
                fwrite(&R4300::g_state.summercart, 1, sizeof(R4300::g_state.summercart), stf);
                fwrite(&vhd, 1, sizeof(struct vhd), stf);
                fclose(stf);
            }
            else
                g_params->show_dialog(
                    {TextKey::summercart_open_state_failed}, {TextKey::summercart_save_title}, CoreMessageTone::Error);
            fclose(sdf);
        }
        else
            g_params->show_dialog(
                {TextKey::summercart_open_image_failed}, {TextKey::summercart_save_title}, CoreMessageTone::Error);
    }
    else
        g_params->show_dialog(
            {TextKey::summercart_allocate_buffer_failed}, {TextKey::summercart_save_title}, CoreMessageTone::Error);
}

void load(const std::filesystem::path &path)
{
    uint32_t n;
    void *buf;
    FILE *stf = nullptr;
    FILE *sdf = nullptr;
    struct vhd vhd;
    const auto smc_path = g_params->get_summercart_path();
    if ((buf = malloc(512 * (n = 128))))
    {
        if (IOUtils::path_fopen_s(stf, smc_path, "rb") == 0)
        {
            if (IOUtils::path_fopen_s(sdf, path, "wb") == 0)
            {
                vhd_copy(&vhd, sdf, stf, buf, n);
                fread(&R4300::g_state.summercart, 1, sizeof(R4300::g_state.summercart), stf);
                fwrite(&vhd, 1, sizeof(struct vhd), sdf);
                fclose(sdf);
            }
            else
                g_params->show_dialog(
                    {TextKey::summercart_open_image_failed}, {TextKey::summercart_load_title}, CoreMessageTone::Error);
            fclose(stf);
        }
        else
            g_params->show_dialog(
                {TextKey::summercart_open_state_failed}, {TextKey::summercart_load_title}, CoreMessageTone::Error);
        free(buf);
    }
    else
        g_params->show_dialog(
            {TextKey::summercart_allocate_buffer_failed}, {TextKey::summercart_load_title}, CoreMessageTone::Error);
}

void init()
{
    memset(&R4300::g_state.summercart, 0, sizeof(R4300::g_state.summercart));
}

uint32_t read(uint32_t address)
{
    switch (address & 0xFFFC)
    {
    case 0x00:
        if (R4300::g_state.summercart.unlock) return R4300::g_state.summercart.status;
        break;
    case 0x04:
        if (R4300::g_state.summercart.unlock) return R4300::g_state.summercart.data0;
        break;
    case 0x08:
        if (R4300::g_state.summercart.unlock) return R4300::g_state.summercart.data1;
        break;
    case 0x0C:
        if (R4300::g_state.summercart.unlock) return 0x53437632;
        break;
    }
    return 0;
}

void write(uint32_t address, uint32_t value)
{
    switch (address & 0xFFFC)
    {
    case 0x00:
        if (R4300::g_state.summercart.unlock)
        {
            R4300::g_state.summercart.status = 0x40000000;
            switch (value)
            {
            case 'c':
                switch (R4300::g_state.summercart.data0)
                {
                case 1:
                    R4300::g_state.summercart.data1 = R4300::g_state.summercart.cfg_rom_write;
                    R4300::g_state.summercart.status = 0;
                    break;
                case 3:
                    R4300::g_state.summercart.data1 = 0;
                    R4300::g_state.summercart.status = 0;
                    break;
                case 6:
                    R4300::g_state.summercart.data1 = 0;
                    R4300::g_state.summercart.status = 0;
                    break;
                }
                break;
            case 'C':
                switch (R4300::g_state.summercart.data0)
                {
                case 1:
                    if (R4300::g_state.summercart.data1)
                    {
                        R4300::g_state.summercart.data1 = R4300::g_state.summercart.cfg_rom_write;
                        R4300::g_state.summercart.cfg_rom_write = 1;
                    }
                    else
                    {
                        R4300::g_state.summercart.data1 = R4300::g_state.summercart.cfg_rom_write;
                        R4300::g_state.summercart.cfg_rom_write = 0;
                    }
                    R4300::g_state.summercart.status = 0;
                    break;
                }
                break;
            case 'i':
                switch (R4300::g_state.summercart.data1)
                {
                case 0:
                    R4300::g_state.summercart.status = 0;
                    break;
                case 1:
                    R4300::g_state.summercart.status = 0;
                    break;
                case 4:
                    R4300::g_state.summercart.sd_byteswap = 1;
                    R4300::g_state.summercart.status = 0;
                    break;
                case 5:
                    R4300::g_state.summercart.sd_byteswap = 0;
                    R4300::g_state.summercart.status = 0;
                    break;
                }
                break;
            case 'I':
                R4300::g_state.summercart.sd_sector = R4300::g_state.summercart.data0;
                R4300::g_state.summercart.status = 0;
                break;
            case 's':
                sd_read();
                break;
            case 'S':
                sd_write();
                break;
            }
        }
        break;
    case 0x04:
        if (R4300::g_state.summercart.unlock) R4300::g_state.summercart.data0 = value;
        break;
    case 0x08:
        if (R4300::g_state.summercart.unlock) R4300::g_state.summercart.data1 = value;
        break;
    case 0x10:
        switch (value)
        {
        case 0xFFFFFFFF:
            R4300::g_state.summercart.unlock = 0;
            break;
        case 0x5F554E4C:
            if (R4300::g_state.summercart.lock_seq == 0)
            {
                R4300::g_state.summercart.lock_seq = 2;
            }
            break;
        case 0x4F434B5F:
            if (R4300::g_state.summercart.lock_seq == 2)
            {
                R4300::g_state.summercart.unlock = 1;
                R4300::g_state.summercart.lock_seq = 0;
            }
            break;
        default:
            R4300::g_state.summercart.lock_seq = 0;
            break;
        }
        break;
    }
}
} // namespace Core::Summercart
