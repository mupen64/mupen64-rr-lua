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
#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#endif
#include <R4300/Precomp.hpp>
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
        for (; i < length && ((dram_offset + i) & 3); ++i)
            g_r4300.rdramb[(dram_offset + i) ^ S8] = g_r4300.rom.data[(rom_offset + i) ^ S8];

        const uint32_t bulk_length = (length - i) & ~3u;
        if (bulk_length)
        {
            std::memcpy(g_r4300.rdramb + dram_offset + i, g_r4300.rom.data + rom_offset + i, bulk_length);
            i += bulk_length;
        }
    }

    for (; i < length; ++i) g_r4300.rdramb[(dram_offset + i) ^ S8] = g_r4300.rom.data[(rom_offset + i) ^ S8];
}

static void invalidate_dma_page(uint32_t page, uint32_t first_word, uint32_t last_word)
{
    if (g_r4300.invalid_code[page]) return;

    const auto *instructions = g_r4300.blocks[page]->block;
    for (uint32_t word = first_word; word <= last_word; ++word)
    {
        if (instructions[word].ops != NOTCOMPILED)
        {
            g_r4300.invalid_code[page] = 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            dynarec_invalidate_rdram_page(page << 12);
#endif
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
    if (g_r4300.si_register.si_pif_addr_wr64b != 0x1FC007C0)
    {
        critical_stop(std::format("Unknown SI DMA PIF address {:#08x}", g_r4300.si_register.si_pif_addr_wr64b));
        return false;
    }

    return true;
}

void dma_pi_read()
{
    uint32_t longueur;
    int32_t i;

    if (g_r4300.pi_register.pi_cart_addr_reg >= 0x08000000 && g_r4300.pi_register.pi_cart_addr_reg < 0x08010000)
    {
        if (g_r4300.flashram_state.use_flashram != 1)
        {
            fseek(g_r4300.sram_file, 0, SEEK_SET);
            fread(g_r4300.sram, 1, 0x8000, g_r4300.sram_file);

            const uint32_t sram_offset = g_r4300.pi_register.pi_cart_addr_reg - 0x08000000;
            uint32_t length =
                clamp_dma_length(sram_offset, sizeof(g_r4300.sram), (g_r4300.pi_register.pi_rd_len_reg & 0xFFFFFF) + 1);
            length = clamp_dma_length(g_r4300.pi_register.pi_dram_addr_reg, sizeof(g_r4300.rdram), length);
            for (uint32_t i = 0; i < length; i++)
                g_r4300.sram[(sram_offset + i) ^ S8] =
                    ((unsigned char *)g_r4300.rdram)[(g_r4300.pi_register.pi_dram_addr_reg + i) ^ S8];

            fseek(g_r4300.sram_file, 0, SEEK_SET);
            fwrite(g_r4300.sram, 1, 0x8000, g_r4300.sram_file);
            g_r4300.flashram_state.use_flashram = -1;
        }
        else
            dma_write_flashram();
    }
    else if (g_core->cfg->use_summercart)
    {
        longueur = (g_r4300.pi_register.pi_rd_len_reg & 0xFFFFFF) + 1;
        if (g_r4300.pi_register.pi_cart_addr_reg >= 0x1ffe0000 && g_r4300.pi_register.pi_cart_addr_reg < 0x1fff0000)
        {
            for (i = 0; i < longueur; i++)
            {
                uint32_t dram = (g_r4300.pi_register.pi_dram_addr_reg + i);
                uint32_t cart = (g_r4300.pi_register.pi_cart_addr_reg + i) - 0x1ffe0000;
                if (dram > 0x7FFFFF || cart > 0x1FFF) break;
                g_r4300.summercart.buffer[cart ^ S8] = ((char *)g_r4300.rdram)[dram ^ S8];
            }
        }
        else if (g_r4300.pi_register.pi_cart_addr_reg >= 0x10000000 &&
                 g_r4300.pi_register.pi_cart_addr_reg < 0x14000000 && g_r4300.summercart.cfg_rom_write)
        {
            for (i = 0; i < longueur; i++)
            {
                uint32_t dram = (g_r4300.pi_register.pi_dram_addr_reg + i);
                uint32_t cart = (g_r4300.pi_register.pi_cart_addr_reg + i) - 0x10000000;
                if (dram > 0x7FFFFF || cart > 0x3FFFFFF) break;
                g_r4300.rom.data[cart ^ S8] = ((char *)g_r4300.rdram)[dram ^ S8];
            }
        }
        g_r4300.pi_register.read_pi_status_reg |= 1;
        update_count();
        add_interrupt_event(PI_INT, longueur / 8);
        return;
    }
    else
        g_core->log_warn("unknown dma read");

    g_r4300.pi_register.read_pi_status_reg |= 1;
    update_count();
    add_interrupt_event(PI_INT, 0x1000 /*pi_register.pi_rd_len_reg*/);
}

void dma_pi_write()
{
    uint32_t longueur;

    if (g_r4300.pi_register.pi_cart_addr_reg < 0x10000000)
    {
        if (g_r4300.pi_register.pi_cart_addr_reg >= 0x08000000 && g_r4300.pi_register.pi_cart_addr_reg < 0x08010000)
        {
            if (g_r4300.flashram_state.use_flashram != 1)
            {
                fseek(g_r4300.sram_file, 0, SEEK_SET);
                fread(g_r4300.sram, 1, 0x8000, g_r4300.sram_file);

                const uint32_t sram_offset = (g_r4300.pi_register.pi_cart_addr_reg - 0x08000000) & 0xFFFF;
                uint32_t length = clamp_dma_length(
                    sram_offset, sizeof(g_r4300.sram), (g_r4300.pi_register.pi_wr_len_reg & 0xFFFFFF) + 1);
                length = clamp_dma_length(g_r4300.pi_register.pi_dram_addr_reg, sizeof(g_r4300.rdram), length);
                for (uint32_t i = 0; i < length; i++)
                    ((unsigned char *)g_r4300.rdram)[(g_r4300.pi_register.pi_dram_addr_reg + i) ^ S8] =
                        g_r4300.sram[(sram_offset + i) ^ S8];
                g_r4300.flashram_state.use_flashram = -1;
            }
            else
                dma_read_flashram();
        }
        else if (g_r4300.pi_register.pi_cart_addr_reg >= 0x06000000 &&
                 g_r4300.pi_register.pi_cart_addr_reg < 0x08000000)
        {
        }
        else
            g_core->log_warn(std::format("unknown dma write:{:#06x}", (int32_t)g_r4300.pi_register.pi_cart_addr_reg));

        g_r4300.pi_register.read_pi_status_reg |= 1;
        update_count();
        add_interrupt_event(PI_INT, /*pi_register.pi_wr_len_reg*/ 0x1000);

        return;
    }

    longueur = (g_r4300.pi_register.pi_wr_len_reg & 0xFFFFFF) + 1;

    if (g_core->cfg->use_summercart && g_r4300.pi_register.pi_cart_addr_reg >= 0x1ffe0000 &&
        g_r4300.pi_register.pi_cart_addr_reg < 0x1fff0000)
    {
        for (int32_t i = 0; i < longueur; i++)
        {
            uint32_t dram = (g_r4300.pi_register.pi_dram_addr_reg + i);
            uint32_t cart = (g_r4300.pi_register.pi_cart_addr_reg + i) - 0x1ffe0000;
            if (dram > 0x7FFFFF || cart > 0x1FFF) break;
            ((char *)g_r4300.rdram)[dram ^ S8] = g_r4300.summercart.buffer[cart ^ S8];
        }
        g_r4300.pi_register.read_pi_status_reg |= 1;
        update_count();
        add_interrupt_event(PI_INT, longueur / 8);
        return;
    }

    if (g_r4300.pi_register.pi_cart_addr_reg >= 0x1fc00000) // for paper mario
    {
        g_r4300.pi_register.read_pi_status_reg |= 1;
        update_count();
        add_interrupt_event(PI_INT, 0x1000);
        return;
    }

    const uint32_t rom_offset = (g_r4300.pi_register.pi_cart_addr_reg - 0x10000000) & 0x7FFFFFF;
    longueur = (rom_offset + longueur) > g_r4300.rom.size ? (g_r4300.rom.size - rom_offset) : longueur;
    longueur = (g_r4300.pi_register.pi_dram_addr_reg + longueur) > 0x7FFFFF
                   ? (0x7FFFFF - g_r4300.pi_register.pi_dram_addr_reg)
                   : longueur;

    if (rom_offset > g_r4300.rom.size || g_r4300.pi_register.pi_dram_addr_reg > 0x7FFFFF)
    {
        g_r4300.pi_register.read_pi_status_reg |= 3;
        update_count();
        add_interrupt_event(PI_INT, longueur / 8);
        return;
    }

    copy_rom_to_rdram(g_r4300.pi_register.pi_dram_addr_reg, rom_offset, longueur);
    if (!g_r4300.interpcore) invalidate_rom_dma_code(g_r4300.pi_register.pi_dram_addr_reg, longueur);

    if ((g_r4300.debug_count + core_Count) < 0x100000)
    {
        switch (g_r4300.CIC_Chip)
        {
        case 1:
        case 2:
        case 3:
        case 6:
            g_r4300.rdram[0x318 / 4] = 0x800000;
            break;
        case 5:
            g_r4300.rdram[0x3F0 / 4] = 0x800000;
            break;
        }
    }

    g_r4300.pi_register.read_pi_status_reg |= 3;
    update_count();
    add_interrupt_event(PI_INT, longueur / 8);
    return;
}

void dma_sp_write()
{
    const uint32_t sp_offset = g_r4300.sp_register.sp_mem_addr_reg & 0xFFF;
    const uint32_t dram_offset = g_r4300.sp_register.sp_dram_addr_reg & 0xFFFFFF;
    const uint32_t requested_length = (g_r4300.sp_register.sp_rd_len_reg & 0xFFF) + 1;
    assert(requested_length <= 0x1000 - sp_offset && "SP DMA crosses a DMEM/IMEM boundary");
    assert(dram_offset < sizeof(g_r4300.rdram) && requested_length <= sizeof(g_r4300.rdram) - dram_offset &&
           "SP DMA exceeds RDRAM");
    uint32_t length = clamp_dma_length(sp_offset, 0x1000, requested_length);
    length = clamp_dma_length(dram_offset, sizeof(g_r4300.rdram), length);
    auto *sp_memory = (g_r4300.sp_register.sp_mem_addr_reg & 0x1000) ? (unsigned char *)g_r4300.SP_IMEM
                                                                     : (unsigned char *)g_r4300.SP_DMEM;

    for (uint32_t i = 0; i < length; i++)
        sp_memory[(sp_offset + i) ^ S8] = ((unsigned char *)g_r4300.rdram)[(dram_offset + i) ^ S8];
}

void dma_sp_read()
{
    const uint32_t sp_offset = g_r4300.sp_register.sp_mem_addr_reg & 0xFFF;
    const uint32_t dram_offset = g_r4300.sp_register.sp_dram_addr_reg & 0xFFFFFF;
    const uint32_t requested_length = (g_r4300.sp_register.sp_wr_len_reg & 0xFFF) + 1;
    assert(requested_length <= 0x1000 - sp_offset && "SP DMA crosses a DMEM/IMEM boundary");
    assert(dram_offset < sizeof(g_r4300.rdram) && requested_length <= sizeof(g_r4300.rdram) - dram_offset &&
           "SP DMA exceeds RDRAM");
    uint32_t length = clamp_dma_length(sp_offset, 0x1000, requested_length);
    length = clamp_dma_length(dram_offset, sizeof(g_r4300.rdram), length);
    auto *sp_memory = (g_r4300.sp_register.sp_mem_addr_reg & 0x1000) ? (unsigned char *)g_r4300.SP_IMEM
                                                                     : (unsigned char *)g_r4300.SP_DMEM;

    for (uint32_t i = 0; i < length; i++)
        ((unsigned char *)g_r4300.rdram)[(dram_offset + i) ^ S8] = sp_memory[(sp_offset + i) ^ S8];
}

void dma_si_write()
{
    if (!validate_dma())
    {
        return;
    }
    const bool si_register_valid = check_register_validity(&g_r4300.si_register);
    assert(si_register_valid && "SI DMA exceeds RDRAM");
    if (!si_register_valid)
    {
        critical_stop("Invalid SI register contents in dma_si_write");
        return;
    }
    for (int32_t i = 0; i < (64 / 4); i++)
        g_r4300.PIF_RAM[i] = std::byteswap(g_r4300.rdram[g_r4300.si_register.si_dram_addr / 4 + i]);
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

    const bool si_register_valid = check_register_validity(&g_r4300.si_register);
    assert(si_register_valid && "SI DMA exceeds RDRAM");
    if (!si_register_valid)
    {
        critical_stop("Invalid SI register contents in dma_si_read");
        return;
    }

    for (int32_t i = 0; i < (64 / 4); i++)
        g_r4300.rdram[g_r4300.si_register.si_dram_addr / 4 + i] = std::byteswap(g_r4300.PIF_RAM[i]);

    // A savestate may have performed the DMA already. PIF RAM still holds the new inputs to copy.
    if (!g_r4300.savestate_resume.skip_dma)
    {
        update_count();
        add_interrupt_event(SI_INT, /*0x100*/ 0x900);
    }
    g_r4300.savestate_resume.skip_dma = false;
}
