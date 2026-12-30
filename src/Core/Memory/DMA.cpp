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

namespace Core::DMA
{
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
            R4300::g_state.rdramb[(dram_offset + i) ^ Memory::S8] =
                R4300::g_state.rom.data[(rom_offset + i) ^ Memory::S8];

        const uint32_t bulk_length = (length - i) & ~3u;
        if (bulk_length)
        {
            std::memcpy(R4300::g_state.rdramb + dram_offset + i, R4300::g_state.rom.data + rom_offset + i, bulk_length);
            i += bulk_length;
        }
    }

    for (; i < length; ++i)
        R4300::g_state.rdramb[(dram_offset + i) ^ Memory::S8] = R4300::g_state.rom.data[(rom_offset + i) ^ Memory::S8];
}

static void invalidate_dma_page(uint32_t page, uint32_t first_word, uint32_t last_word)
{
    if (R4300::g_state.invalid_code[page]) return;

    const auto *instructions = R4300::g_state.blocks[page]->block;
    for (uint32_t word = first_word; word <= last_word; ++word)
    {
        if (instructions[word].ops != R4300::NOTCOMPILED)
        {
            R4300::g_state.invalid_code[page] = 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            Dynarec::invalidate_rdram_page(page << 12);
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
    if (R4300::g_state.si_register.si_pif_addr_wr64b != 0x1FC007C0)
    {
        R4300::critical_stop(
            std::format("Unknown SI DMA PIF address {:#08x}", R4300::g_state.si_register.si_pif_addr_wr64b));
        return false;
    }

    return true;
}

void pi_read()
{
    uint32_t longueur;
    int32_t i;

    if (R4300::g_state.pi_register.pi_cart_addr_reg >= 0x08000000 &&
        R4300::g_state.pi_register.pi_cart_addr_reg < 0x08010000)
    {
        if (R4300::g_state.flashram_state.use_flashram != 1)
        {
            fseek(R4300::g_state.sram_file, 0, SEEK_SET);
            fread(R4300::g_state.sram, 1, 0x8000, R4300::g_state.sram_file);

            const uint32_t sram_offset = R4300::g_state.pi_register.pi_cart_addr_reg - 0x08000000;
            uint32_t length = clamp_dma_length(
                sram_offset, sizeof(R4300::g_state.sram), (R4300::g_state.pi_register.pi_rd_len_reg & 0xFFFFFF) + 1);
            length =
                clamp_dma_length(R4300::g_state.pi_register.pi_dram_addr_reg, sizeof(R4300::g_state.rdram), length);
            for (uint32_t i = 0; i < length; i++)
                R4300::g_state.sram[(sram_offset + i) ^ Memory::S8] = ((unsigned char *)
                        R4300::g_state.rdram)[(R4300::g_state.pi_register.pi_dram_addr_reg + i) ^ Memory::S8];

            fseek(R4300::g_state.sram_file, 0, SEEK_SET);
            fwrite(R4300::g_state.sram, 1, 0x8000, R4300::g_state.sram_file);
            R4300::g_state.flashram_state.use_flashram = -1;
        }
        else
            FlashRAM::dma_write();
    }
    else if (g_params->cfg->use_summercart)
    {
        longueur = (R4300::g_state.pi_register.pi_rd_len_reg & 0xFFFFFF) + 1;
        if (R4300::g_state.pi_register.pi_cart_addr_reg >= 0x1ffe0000 &&
            R4300::g_state.pi_register.pi_cart_addr_reg < 0x1fff0000)
        {
            for (i = 0; i < longueur; i++)
            {
                uint32_t dram = (R4300::g_state.pi_register.pi_dram_addr_reg + i);
                uint32_t cart = (R4300::g_state.pi_register.pi_cart_addr_reg + i) - 0x1ffe0000;
                if (dram > 0x7FFFFF || cart > 0x1FFF) break;
                R4300::g_state.summercart.buffer[cart ^ Memory::S8] = ((char *)R4300::g_state.rdram)[dram ^ Memory::S8];
            }
        }
        else if (R4300::g_state.pi_register.pi_cart_addr_reg >= 0x10000000 &&
                 R4300::g_state.pi_register.pi_cart_addr_reg < 0x14000000 && R4300::g_state.summercart.cfg_rom_write)
        {
            for (i = 0; i < longueur; i++)
            {
                uint32_t dram = (R4300::g_state.pi_register.pi_dram_addr_reg + i);
                uint32_t cart = (R4300::g_state.pi_register.pi_cart_addr_reg + i) - 0x10000000;
                if (dram > 0x7FFFFF || cart > 0x3FFFFFF) break;
                R4300::g_state.rom.data[cart ^ Memory::S8] = ((char *)R4300::g_state.rdram)[dram ^ Memory::S8];
            }
        }
        R4300::g_state.pi_register.read_pi_status_reg |= 1;
        R4300::update_count();
        Interrupt::add_interrupt_event(Interrupt::PI_INT, longueur / 8);
        return;
    }
    else
        g_params->log_warn("unknown dma read");

    R4300::g_state.pi_register.read_pi_status_reg |= 1;
    R4300::update_count();
    Interrupt::add_interrupt_event(Interrupt::PI_INT, 0x1000 /*pi_register.pi_rd_len_reg*/);
}

void pi_write()
{
    uint32_t longueur;

    if (R4300::g_state.pi_register.pi_cart_addr_reg < 0x10000000)
    {
        if (R4300::g_state.pi_register.pi_cart_addr_reg >= 0x08000000 &&
            R4300::g_state.pi_register.pi_cart_addr_reg < 0x08010000)
        {
            if (R4300::g_state.flashram_state.use_flashram != 1)
            {
                fseek(R4300::g_state.sram_file, 0, SEEK_SET);
                fread(R4300::g_state.sram, 1, 0x8000, R4300::g_state.sram_file);

                const uint32_t sram_offset = (R4300::g_state.pi_register.pi_cart_addr_reg - 0x08000000) & 0xFFFF;
                uint32_t length = clamp_dma_length(sram_offset, sizeof(R4300::g_state.sram),
                    (R4300::g_state.pi_register.pi_wr_len_reg & 0xFFFFFF) + 1);
                length =
                    clamp_dma_length(R4300::g_state.pi_register.pi_dram_addr_reg, sizeof(R4300::g_state.rdram), length);
                for (uint32_t i = 0; i < length; i++)
                    ((unsigned char *)
                            R4300::g_state.rdram)[(R4300::g_state.pi_register.pi_dram_addr_reg + i) ^ Memory::S8] =
                        R4300::g_state.sram[(sram_offset + i) ^ Memory::S8];
                R4300::g_state.flashram_state.use_flashram = -1;
            }
            else
                FlashRAM::dma_read();
        }
        else if (R4300::g_state.pi_register.pi_cart_addr_reg >= 0x06000000 &&
                 R4300::g_state.pi_register.pi_cart_addr_reg < 0x08000000)
        {
        }
        else
            g_params->log_warn(
                std::format("unknown dma write:{:#06x}", (int32_t)R4300::g_state.pi_register.pi_cart_addr_reg));

        R4300::g_state.pi_register.read_pi_status_reg |= 1;
        R4300::update_count();
        Interrupt::add_interrupt_event(Interrupt::PI_INT, /*pi_register.pi_wr_len_reg*/ 0x1000);

        return;
    }

    longueur = (R4300::g_state.pi_register.pi_wr_len_reg & 0xFFFFFF) + 1;

    if (g_params->cfg->use_summercart && R4300::g_state.pi_register.pi_cart_addr_reg >= 0x1ffe0000 &&
        R4300::g_state.pi_register.pi_cart_addr_reg < 0x1fff0000)
    {
        for (int32_t i = 0; i < longueur; i++)
        {
            uint32_t dram = (R4300::g_state.pi_register.pi_dram_addr_reg + i);
            uint32_t cart = (R4300::g_state.pi_register.pi_cart_addr_reg + i) - 0x1ffe0000;
            if (dram > 0x7FFFFF || cart > 0x1FFF) break;
            ((char *)R4300::g_state.rdram)[dram ^ Memory::S8] = R4300::g_state.summercart.buffer[cart ^ Memory::S8];
        }
        R4300::g_state.pi_register.read_pi_status_reg |= 1;
        R4300::update_count();
        Interrupt::add_interrupt_event(Interrupt::PI_INT, longueur / 8);
        return;
    }

    if (R4300::g_state.pi_register.pi_cart_addr_reg >= 0x1fc00000) // for paper mario
    {
        R4300::g_state.pi_register.read_pi_status_reg |= 1;
        R4300::update_count();
        Interrupt::add_interrupt_event(Interrupt::PI_INT, 0x1000);
        return;
    }

    const uint32_t rom_offset = (R4300::g_state.pi_register.pi_cart_addr_reg - 0x10000000) & 0x7FFFFFF;
    if (rom_offset > R4300::g_state.rom.size || R4300::g_state.pi_register.pi_dram_addr_reg > 0x7FFFFF)
    {
        R4300::g_state.pi_register.read_pi_status_reg |= 3;
        R4300::update_count();
        Interrupt::add_interrupt_event(Interrupt::PI_INT, 0x1000);
        return;
    }

    longueur = (rom_offset + longueur) > R4300::g_state.rom.size ? (R4300::g_state.rom.size - rom_offset) : longueur;
    longueur = (R4300::g_state.pi_register.pi_dram_addr_reg + longueur) > 0x7FFFFF
                   ? (0x7FFFFF - R4300::g_state.pi_register.pi_dram_addr_reg)
                   : longueur;

    copy_rom_to_rdram(R4300::g_state.pi_register.pi_dram_addr_reg, rom_offset, longueur);
    if (!R4300::g_state.interpcore) invalidate_rom_dma_code(R4300::g_state.pi_register.pi_dram_addr_reg, longueur);

    if ((R4300::g_state.debug_count + R4300::Count()) < 0x100000)
    {
        switch (R4300::g_state.CIC_Chip)
        {
        case 1:
        case 2:
        case 3:
        case 6:
            R4300::g_state.rdram[0x318 / 4] = 0x800000;
            break;
        case 5:
            R4300::g_state.rdram[0x3F0 / 4] = 0x800000;
            break;
        }
    }

    R4300::g_state.pi_register.read_pi_status_reg |= 3;
    R4300::update_count();
    Interrupt::add_interrupt_event(Interrupt::PI_INT, longueur / 8);
    return;
}

// NOTE: Row count, skip, alignment, wrapping and the address registers after a DMA can't affect SM64 and its decomp
// hacks. They only use SP DMA through libultra's osSpTaskLoad, which copies single, aligned rows and never reads the
// registers. COMPAT: SP DMAs finish instantly, while they take time on hardware. osSpTaskLoad waits for them to finish,
// so emulating that would change the timing of every RSP task and might desync existing movies. (cf.
// https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/rcp/rsp/rsp_core.c#L39-L94)
static void sp_dma(uint32_t &length_reg, bool to_sp)
{
    auto &sp = R4300::g_state.sp_register;
    const uint32_t row_length = ((length_reg & 0xFFF) | 7) + 1;
    const uint32_t row_count = ((length_reg >> 12) & 0xFF) + 1;
    const uint32_t skip = (length_reg >> 20) & 0xFF8;
    const uint32_t bank = sp.sp_mem_addr_reg & 0x1000;
    uint32_t sp_offset = sp.sp_mem_addr_reg & 0xFF8;
    uint32_t dram_offset = sp.sp_dram_addr_reg & 0xFFFFF8;

    for (uint32_t row = 0; row < row_count; row++)
    {
        for (uint32_t i = 0; i < row_length; i += 4)
        {
            auto *sp_word = (uint32_t *)(R4300::g_state.SP_DMEMb + bank + sp_offset);
            const bool dram_valid = dram_offset < sizeof(R4300::g_state.rdram);
            if (to_sp)
                *sp_word = dram_valid ? R4300::g_state.rdram[dram_offset / 4] : 0;
            else if (dram_valid)
                R4300::g_state.rdram[dram_offset / 4] = *sp_word;
            sp_offset = (sp_offset + 4) & 0xFFF;
            dram_offset = (dram_offset + 4) & 0xFFFFFF;
        }
        dram_offset = (dram_offset + skip) & 0xFFFFFF;
    }

    sp.sp_mem_addr_reg = bank | sp_offset;
    sp.sp_dram_addr_reg = dram_offset;
    length_reg = (skip << 20) | 0xFF8;
}

void sp_write()
{
    sp_dma(R4300::g_state.sp_register.sp_rd_len_reg, true);
}

void sp_read()
{
    sp_dma(R4300::g_state.sp_register.sp_wr_len_reg, false);
}

void si_write()
{
    if (!validate_dma())
    {
        return;
    }
    const bool si_register_valid = Memory::check_register_validity(&R4300::g_state.si_register);
    assert(si_register_valid && "SI DMA exceeds RDRAM");
    if (!si_register_valid)
    {
        R4300::critical_stop("Invalid SI register contents in dma_si_write");
        return;
    }
    for (int32_t i = 0; i < (64 / 4); i++)
        R4300::g_state.PIF_RAM[i] =
            std::byteswap(R4300::g_state.rdram[R4300::g_state.si_register.si_dram_addr / 4 + i]);
    Pif::update_write();
    R4300::update_count();
    Interrupt::add_interrupt_event(Interrupt::SI_INT, /*0x100*/ 0x900);
}

void si_read()
{
    if (!validate_dma())
    {
        return;
    }

    Pif::update_read();

    const bool si_register_valid = Memory::check_register_validity(&R4300::g_state.si_register);
    assert(si_register_valid && "SI DMA exceeds RDRAM");
    if (!si_register_valid)
    {
        R4300::critical_stop("Invalid SI register contents in dma_si_read");
        return;
    }

    for (int32_t i = 0; i < (64 / 4); i++)
        R4300::g_state.rdram[R4300::g_state.si_register.si_dram_addr / 4 + i] =
            std::byteswap(R4300::g_state.PIF_RAM[i]);

    // A savestate may have performed the DMA already. PIF RAM still holds the new inputs to copy.
    if (!R4300::g_state.savestate_resume.skip_dma)
    {
        R4300::update_count();
        Interrupt::add_interrupt_event(Interrupt::SI_INT, /*0x100*/ 0x900);
    }
    R4300::g_state.savestate_resume.skip_dma = false;
}
} // namespace Core::DMA
