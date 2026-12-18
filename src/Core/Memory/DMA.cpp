/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "DMA.hpp"

#include <algorithm>
#include <bit>
#include <cassert>

#include "FlashRAM.hpp"
#include "Memory.hpp"
#include "Pif.hpp"
#include "Savestates.hpp"
#include "Summercart.hpp"
#include <Core.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Rom.hpp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>

static uint32_t clamp_dma_length(const uint32_t offset, const uint32_t capacity, const uint32_t requested)
{
    return offset < capacity ? std::min(requested, capacity - offset) : 0;
}

static void copy_rom_to_rdram(uint32_t dram_offset, uint32_t rom_offset, uint32_t length)
{
    uint32_t i = 0;
    if ((dram_offset & 3) == (rom_offset & 3))
    {
        for (; i < length && ((dram_offset + i) & 3); ++i) rdramb[(dram_offset + i) ^ S8] = rom[(rom_offset + i) ^ S8];

        const uint32_t bulk_length = (length - i) & ~3u;
        if (bulk_length)
        {
            std::memcpy(rdramb + dram_offset + i, rom + rom_offset + i, bulk_length);
            i += bulk_length;
        }
    }

    for (; i < length; ++i) rdramb[(dram_offset + i) ^ S8] = rom[(rom_offset + i) ^ S8];
}

static void invalidate_dma_page(uint32_t page, uint32_t first_word, uint32_t last_word)
{
    if (invalid_code[page]) return;

    const auto *instructions = blocks[page]->block;
    for (uint32_t word = first_word; word <= last_word; ++word)
    {
        if (instructions[word].ops != NOTCOMPILED)
        {
            invalid_code[page] = 1;
            return;
        }
    }
}

static void invalidate_rom_dma_code(uint32_t dram_offset, uint32_t length)
{
    const uint32_t end = dram_offset + length;
    while (dram_offset < end)
    {
        const uint32_t page = dram_offset >> 12;
        const uint32_t page_end = std::min(end, (page + 1) << 12);
        const uint32_t first_word = (dram_offset & 0xFFF) / 4;
        const uint32_t last_word = ((page_end - 1) & 0xFFF) / 4;
        invalidate_dma_page((0x80000000 >> 12) + page, first_word, last_word);
        invalidate_dma_page((0xA0000000 >> 12) + page, first_word, last_word);
        dram_offset = page_end;
    }
}

static bool validate_dma()
{
    if (si_register.si_pif_addr_wr64b != 0x1FC007C0)
    {
        critical_stop(std::format("Unknown SI DMA PIF address {:#08x}", si_register.si_pif_addr_wr64b));
        return false;
    }

    return true;
}

void dma_pi_read()
{
    uint32_t longueur;
    int32_t i;

    if (pi_register.pi_cart_addr_reg >= 0x08000000 && pi_register.pi_cart_addr_reg < 0x08010000)
    {
        if (use_flashram != 1)
        {
            fseek(g_sram_file, 0, SEEK_SET);
            fread(sram, 1, 0x8000, g_sram_file);

            const uint32_t sram_offset = pi_register.pi_cart_addr_reg - 0x08000000;
            uint32_t length = clamp_dma_length(sram_offset, sizeof(sram), (pi_register.pi_rd_len_reg & 0xFFFFFF) + 1);
            length = clamp_dma_length(pi_register.pi_dram_addr_reg, sizeof(rdram), length);
            for (uint32_t i = 0; i < length; i++)
                sram[(sram_offset + i) ^ S8] = ((unsigned char *)rdram)[(pi_register.pi_dram_addr_reg + i) ^ S8];

            fseek(g_sram_file, 0, SEEK_SET);
            fwrite(sram, 1, 0x8000, g_sram_file);
            use_flashram = -1;
        }
        else
            dma_write_flashram();
    }
    else if (g_core->cfg->use_summercart)
    {
        longueur = (pi_register.pi_rd_len_reg & 0xFFFFFF) + 1;
        if (pi_register.pi_cart_addr_reg >= 0x1ffe0000 && pi_register.pi_cart_addr_reg < 0x1fff0000)
        {
            for (i = 0; i < longueur; i++)
            {
                uint32_t dram = (pi_register.pi_dram_addr_reg + i);
                uint32_t cart = (pi_register.pi_cart_addr_reg + i) - 0x1ffe0000;
                if (dram > 0x7FFFFF || cart > 0x1FFF) break;
                summercart.buffer[cart ^ S8] = ((char *)rdram)[dram ^ S8];
            }
        }
        else if (pi_register.pi_cart_addr_reg >= 0x10000000 && pi_register.pi_cart_addr_reg < 0x14000000 &&
                 summercart.cfg_rom_write)
        {
            for (i = 0; i < longueur; i++)
            {
                uint32_t dram = (pi_register.pi_dram_addr_reg + i);
                uint32_t cart = (pi_register.pi_cart_addr_reg + i) - 0x10000000;
                if (dram > 0x7FFFFF || cart > 0x3FFFFFF) break;
                rom[cart ^ S8] = ((char *)rdram)[dram ^ S8];
            }
        }
        pi_register.read_pi_status_reg |= 1;
        update_count();
        add_interrupt_event(PI_INT, longueur / 8);
        return;
    }
    else
        g_core->log_warn("unknown dma read");

    pi_register.read_pi_status_reg |= 1;
    update_count();
    add_interrupt_event(PI_INT, 0x1000 /*pi_register.pi_rd_len_reg*/);
}

void dma_pi_write()
{
    uint32_t longueur;

    if (pi_register.pi_cart_addr_reg < 0x10000000)
    {
        if (pi_register.pi_cart_addr_reg >= 0x08000000 && pi_register.pi_cart_addr_reg < 0x08010000)
        {
            if (use_flashram != 1)
            {
                fseek(g_sram_file, 0, SEEK_SET);
                fread(sram, 1, 0x8000, g_sram_file);

                const uint32_t sram_offset = (pi_register.pi_cart_addr_reg - 0x08000000) & 0xFFFF;
                uint32_t length =
                    clamp_dma_length(sram_offset, sizeof(sram), (pi_register.pi_wr_len_reg & 0xFFFFFF) + 1);
                length = clamp_dma_length(pi_register.pi_dram_addr_reg, sizeof(rdram), length);
                for (uint32_t i = 0; i < length; i++)
                    ((unsigned char *)rdram)[(pi_register.pi_dram_addr_reg + i) ^ S8] = sram[(sram_offset + i) ^ S8];
                use_flashram = -1;
            }
            else
                dma_read_flashram();
        }
        else if (pi_register.pi_cart_addr_reg >= 0x06000000 && pi_register.pi_cart_addr_reg < 0x08000000)
        {
        }
        else
            g_core->log_warn(std::format("unknown dma write:{:#06x}", (int32_t)pi_register.pi_cart_addr_reg));

        pi_register.read_pi_status_reg |= 1;
        update_count();
        add_interrupt_event(PI_INT, /*pi_register.pi_wr_len_reg*/ 0x1000);

        return;
    }

    longueur = (pi_register.pi_wr_len_reg & 0xFFFFFF) + 1;

    if (g_core->cfg->use_summercart && pi_register.pi_cart_addr_reg >= 0x1ffe0000 &&
        pi_register.pi_cart_addr_reg < 0x1fff0000)
    {
        for (int32_t i = 0; i < longueur; i++)
        {
            uint32_t dram = (pi_register.pi_dram_addr_reg + i);
            uint32_t cart = (pi_register.pi_cart_addr_reg + i) - 0x1ffe0000;
            if (dram > 0x7FFFFF || cart > 0x1FFF) break;
            ((char *)rdram)[dram ^ S8] = summercart.buffer[cart ^ S8];
        }
        pi_register.read_pi_status_reg |= 1;
        update_count();
        add_interrupt_event(PI_INT, longueur / 8);
        return;
    }

    if (pi_register.pi_cart_addr_reg >= 0x1fc00000) // for paper mario
    {
        pi_register.read_pi_status_reg |= 1;
        update_count();
        add_interrupt_event(PI_INT, 0x1000);
        return;
    }

    const uint32_t rom_offset = (pi_register.pi_cart_addr_reg - 0x10000000) & 0x7FFFFFF;
    longueur = (rom_offset + longueur) > rom_size ? (rom_size - rom_offset) : longueur;
    longueur =
        (pi_register.pi_dram_addr_reg + longueur) > 0x7FFFFF ? (0x7FFFFF - pi_register.pi_dram_addr_reg) : longueur;

    if (rom_offset > rom_size || pi_register.pi_dram_addr_reg > 0x7FFFFF)
    {
        pi_register.read_pi_status_reg |= 3;
        update_count();
        add_interrupt_event(PI_INT, longueur / 8);
        return;
    }

    copy_rom_to_rdram(pi_register.pi_dram_addr_reg, rom_offset, longueur);
    if (!interpcore) invalidate_rom_dma_code(pi_register.pi_dram_addr_reg, longueur);

    if ((debug_count + core_Count) < 0x100000)
    {
        switch (CIC_Chip)
        {
        case 1:
        case 2:
        case 3:
        case 6:
            rdram[0x318 / 4] = 0x800000;
            break;
        case 5:
            rdram[0x3F0 / 4] = 0x800000;
            break;
        }
    }

    pi_register.read_pi_status_reg |= 3;
    update_count();
    add_interrupt_event(PI_INT, longueur / 8);
    return;
}

void dma_sp_write()
{
    const uint32_t sp_offset = sp_register.sp_mem_addr_reg & 0xFFF;
    const uint32_t dram_offset = sp_register.sp_dram_addr_reg & 0xFFFFFF;
    const uint32_t requested_length = (sp_register.sp_rd_len_reg & 0xFFF) + 1;
    assert(requested_length <= 0x1000 - sp_offset && "SP DMA crosses a DMEM/IMEM boundary");
    assert(dram_offset < sizeof(rdram) && requested_length <= sizeof(rdram) - dram_offset && "SP DMA exceeds RDRAM");
    uint32_t length = clamp_dma_length(sp_offset, 0x1000, requested_length);
    length = clamp_dma_length(dram_offset, sizeof(rdram), length);
    auto *sp_memory = (sp_register.sp_mem_addr_reg & 0x1000) ? (unsigned char *)SP_IMEM : (unsigned char *)SP_DMEM;

    for (uint32_t i = 0; i < length; i++)
        sp_memory[(sp_offset + i) ^ S8] = ((unsigned char *)rdram)[(dram_offset + i) ^ S8];
}

void dma_sp_read()
{
    const uint32_t sp_offset = sp_register.sp_mem_addr_reg & 0xFFF;
    const uint32_t dram_offset = sp_register.sp_dram_addr_reg & 0xFFFFFF;
    const uint32_t requested_length = (sp_register.sp_wr_len_reg & 0xFFF) + 1;
    assert(requested_length <= 0x1000 - sp_offset && "SP DMA crosses a DMEM/IMEM boundary");
    assert(dram_offset < sizeof(rdram) && requested_length <= sizeof(rdram) - dram_offset && "SP DMA exceeds RDRAM");
    uint32_t length = clamp_dma_length(sp_offset, 0x1000, requested_length);
    length = clamp_dma_length(dram_offset, sizeof(rdram), length);
    auto *sp_memory = (sp_register.sp_mem_addr_reg & 0x1000) ? (unsigned char *)SP_IMEM : (unsigned char *)SP_DMEM;

    for (uint32_t i = 0; i < length; i++)
        ((unsigned char *)rdram)[(dram_offset + i) ^ S8] = sp_memory[(sp_offset + i) ^ S8];
}

void dma_si_write()
{
    if (!validate_dma())
    {
        return;
    }
    const bool si_register_valid = check_register_validity(&si_register);
    assert(si_register_valid && "SI DMA exceeds RDRAM");
    if (!si_register_valid)
    {
        critical_stop("Invalid SI register contents in dma_si_write");
        return;
    }
    for (int32_t i = 0; i < (64 / 4); i++) PIF_RAM[i] = std::byteswap(rdram[si_register.si_dram_addr / 4 + i]);
    update_pif_write();
    update_count();
    add_interrupt_event(SI_INT, /*0x100*/ 0x900);
}

void dma_si_read()
{
    if (!validate_dma())
    {
        return;
    }

    update_pif_read();

    const bool si_register_valid = check_register_validity(&si_register);
    assert(si_register_valid && "SI DMA exceeds RDRAM");
    if (!si_register_valid)
    {
        critical_stop("Invalid SI register contents in dma_si_read");
        return;
    }

    for (int32_t i = 0; i < (64 / 4); i++) rdram[si_register.si_dram_addr / 4 + i] = std::byteswap(PIF_RAM[i]);

    if (!g_st_skip_dma) // st already did this, see savestates.cpp, we still copy pif ram tho because it has new inputs
    {
        update_count();
        add_interrupt_event(SI_INT, /*0x100*/ 0x900);
    }
    g_st_skip_dma = false;
}
