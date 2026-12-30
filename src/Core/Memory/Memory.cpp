/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Memory.hpp"

#include "AudioStream.hpp"
#include "Core/Types.hpp"
#include "DMA.hpp"
#include "FlashRAM.hpp"
#include "ISViewer.hpp"
#include "Memory/TLB.hpp"
#include "Pif.hpp"
#include "R4300/Rom.hpp"
#include "Summercart.hpp"
#include <Core.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#endif
#include <R4300/Timers.hpp>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace Core::Memory
{
/**
 * The delay, in cycles, before the RSP signals task completion.
 */
constexpr size_t sp_int_delay = 1000;

/**
 * The delay, in cycles, before the RDP signals task completion when accurate_rdp_completion is enabled.
 * Only the ordering relative to sp_int_delay is meaningful; the exact value is empirical.
 */
constexpr size_t dp_int_accurate_delay = 20000;

static uint16_t address_low()
{
    return static_cast<uint16_t>(R4300::g_state.address);
}

static const int32_t MemoryMaxCount = 0x10000;

int32_t init()
{
    R4300::g_state.total_frames = 0;
    R4300::g_state.lag_count = 0;

    int32_t i;

    // init hash tables
    for (i = 0; i < MemoryMaxCount; i++)
    {
        R4300::g_state.readmem[i] = read_nomem;
        R4300::g_state.readmemb[i] = read_nomemb;
        R4300::g_state.readmemd[i] = read_nomemd;
        R4300::g_state.readmemh[i] = read_nomemh;
        R4300::g_state.writemem[i] = write_nomem;
        R4300::g_state.writememb[i] = write_nomemb;
        R4300::g_state.writememd[i] = write_nomemd;
        R4300::g_state.writememh[i] = write_nomemh;
    }

    // init RDRAM
#ifdef MUPEN64RR_ENABLE_DYNAREC
    Dynarec::unprotect_all_rdram();
#endif
    for (i = 0; i < (0x800000 / 4); i++) R4300::g_state.rdram[i] = 0;
    for (i = 0; i < /*0x40*/ 0x80; i++)
    {
        R4300::g_state.readmem[(0x8000 + i)] = read_rdram;
        R4300::g_state.readmem[(0xa000 + i)] = read_rdram;
        R4300::g_state.readmemb[(0x8000 + i)] = read_rdramb;
        R4300::g_state.readmemb[(0xa000 + i)] = read_rdramb;
        R4300::g_state.readmemh[(0x8000 + i)] = read_rdramh;
        R4300::g_state.readmemh[(0xa000 + i)] = read_rdramh;
        R4300::g_state.readmemd[(0x8000 + i)] = read_rdramd;
        R4300::g_state.readmemd[(0xa000 + i)] = read_rdramd;
        R4300::g_state.writemem[(0x8000 + i)] = write_rdram;
        R4300::g_state.writemem[(0xa000 + i)] = write_rdram;
        R4300::g_state.writememb[(0x8000 + i)] = write_rdramb;
        R4300::g_state.writememb[(0xa000 + i)] = write_rdramb;
        R4300::g_state.writememh[(0x8000 + i)] = write_rdramh;
        R4300::g_state.writememh[(0xa000 + i)] = write_rdramh;
        R4300::g_state.writememd[(0x8000 + i)] = write_rdramd;
        R4300::g_state.writememd[(0xa000 + i)] = write_rdramd;
    }

    for (i = /*0x40*/ 0x80; i < 0x3F0; i++)
    {
        R4300::g_state.readmem[0x8000 + i] = read_nothing;
        R4300::g_state.readmem[0xa000 + i] = read_nothing;
        R4300::g_state.readmemb[0x8000 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa000 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8000 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa000 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8000 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa000 + i] = read_nothingd;
        R4300::g_state.writemem[0x8000 + i] = write_nothing;
        R4300::g_state.writemem[0xa000 + i] = write_nothing;
        R4300::g_state.writememb[0x8000 + i] = write_nothingb;
        R4300::g_state.writememb[0xa000 + i] = write_nothingb;
        R4300::g_state.writememh[0x8000 + i] = write_nothingh;
        R4300::g_state.writememh[0xa000 + i] = write_nothingh;
        R4300::g_state.writememd[0x8000 + i] = write_nothingd;
        R4300::g_state.writememd[0xa000 + i] = write_nothingd;
    }

    // init RDRAM registers
    R4300::g_state.readmem[0x83f0] = read_rdramreg;
    R4300::g_state.readmem[0xa3f0] = read_rdramreg;
    R4300::g_state.readmemb[0x83f0] = read_rdramregb;
    R4300::g_state.readmemb[0xa3f0] = read_rdramregb;
    R4300::g_state.readmemh[0x83f0] = read_rdramregh;
    R4300::g_state.readmemh[0xa3f0] = read_rdramregh;
    R4300::g_state.readmemd[0x83f0] = read_rdramregd;
    R4300::g_state.readmemd[0xa3f0] = read_rdramregd;
    R4300::g_state.writemem[0x83f0] = write_rdramreg;
    R4300::g_state.writemem[0xa3f0] = write_rdramreg;
    R4300::g_state.writememb[0x83f0] = write_rdramregb;
    R4300::g_state.writememb[0xa3f0] = write_rdramregb;
    R4300::g_state.writememh[0x83f0] = write_rdramregh;
    R4300::g_state.writememh[0xa3f0] = write_rdramregh;
    R4300::g_state.writememd[0x83f0] = write_rdramregd;
    R4300::g_state.writememd[0xa3f0] = write_rdramregd;
    R4300::g_state.rdram_register.rdram_config = 0xB4190010; // read-only on RDRAM chips
    R4300::g_state.rdram_register.rdram_device_id = 0;
    R4300::g_state.rdram_register.rdram_delay = 0;
    R4300::g_state.rdram_register.rdram_mode = 0;
    R4300::g_state.rdram_register.rdram_ref_interval = 0;
    R4300::g_state.rdram_register.rdram_ref_row = 0;
    R4300::g_state.rdram_register.rdram_ras_interval = 0;
    R4300::g_state.rdram_register.rdram_min_interval = 0;
    R4300::g_state.rdram_register.rdram_addr_select = 0;
    R4300::g_state.rdram_register.rdram_device_manuf = 0;
    R4300::g_state.memory.readrdramreg[0x0] = &R4300::g_state.rdram_register.rdram_config;
    R4300::g_state.memory.readrdramreg[0x4] = &R4300::g_state.rdram_register.rdram_device_id;
    R4300::g_state.memory.readrdramreg[0x8] = &R4300::g_state.rdram_register.rdram_delay;
    R4300::g_state.memory.readrdramreg[0xc] = &R4300::g_state.rdram_register.rdram_mode;
    R4300::g_state.memory.readrdramreg[0x10] = &R4300::g_state.rdram_register.rdram_ref_interval;
    R4300::g_state.memory.readrdramreg[0x14] = &R4300::g_state.rdram_register.rdram_ref_row;
    R4300::g_state.memory.readrdramreg[0x18] = &R4300::g_state.rdram_register.rdram_ras_interval;
    R4300::g_state.memory.readrdramreg[0x1c] = &R4300::g_state.rdram_register.rdram_min_interval;
    R4300::g_state.memory.readrdramreg[0x20] = &R4300::g_state.rdram_register.rdram_addr_select;
    R4300::g_state.memory.readrdramreg[0x24] = &R4300::g_state.rdram_register.rdram_device_manuf;

    for (i = 0x28; i < MemoryMaxCount; i++)
        R4300::g_state.memory.readrdramreg[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x83f0 + i] = read_nothing;
        R4300::g_state.readmem[0xa3f0 + i] = read_nothing;
        R4300::g_state.readmemb[0x83f0 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa3f0 + i] = read_nothingb;
        R4300::g_state.readmemh[0x83f0 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa3f0 + i] = read_nothingh;
        R4300::g_state.readmemd[0x83f0 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa3f0 + i] = read_nothingd;
        R4300::g_state.writemem[0x83f0 + i] = write_nothing;
        R4300::g_state.writemem[0xa3f0 + i] = write_nothing;
        R4300::g_state.writememb[0x83f0 + i] = write_nothingb;
        R4300::g_state.writememb[0xa3f0 + i] = write_nothingb;
        R4300::g_state.writememh[0x83f0 + i] = write_nothingh;
        R4300::g_state.writememh[0xa3f0 + i] = write_nothingh;
        R4300::g_state.writememd[0x83f0 + i] = write_nothingd;
        R4300::g_state.writememd[0xa3f0 + i] = write_nothingd;
    }

    // init RSP memory
    for (i = 0; i < 4; i++)
    {
        R4300::g_state.readmem[0x8400 + i] = read_rsp_mem;
        R4300::g_state.readmem[0xa400 + i] = read_rsp_mem;
        R4300::g_state.readmemb[0x8400 + i] = read_rsp_memb;
        R4300::g_state.readmemb[0xa400 + i] = read_rsp_memb;
        R4300::g_state.readmemh[0x8400 + i] = read_rsp_memh;
        R4300::g_state.readmemh[0xa400 + i] = read_rsp_memh;
        R4300::g_state.readmemd[0x8400 + i] = read_rsp_memd;
        R4300::g_state.readmemd[0xa400 + i] = read_rsp_memd;
        R4300::g_state.writemem[0x8400 + i] = write_rsp_mem;
        R4300::g_state.writemem[0xa400 + i] = write_rsp_mem;
        R4300::g_state.writememb[0x8400 + i] = write_rsp_memb;
        R4300::g_state.writememb[0xa400 + i] = write_rsp_memb;
        R4300::g_state.writememh[0x8400 + i] = write_rsp_memh;
        R4300::g_state.writememh[0xa400 + i] = write_rsp_memh;
        R4300::g_state.writememd[0x8400 + i] = write_rsp_memd;
        R4300::g_state.writememd[0xa400 + i] = write_rsp_memd;
    }
    for (i = 0; i < (0x1000 / 4); i++) R4300::g_state.SP_DMEM[i] = 0;
    for (i = 0; i < (0x1000 / 4); i++) R4300::g_state.SP_IMEM[i] = 0;

    // init RSP registers
    R4300::g_state.readmem[0x8404] = read_rsp_reg;
    R4300::g_state.readmem[0xa404] = read_rsp_reg;
    R4300::g_state.readmemb[0x8404] = read_rsp_regb;
    R4300::g_state.readmemb[0xa404] = read_rsp_regb;
    R4300::g_state.readmemh[0x8404] = read_rsp_regh;
    R4300::g_state.readmemh[0xa404] = read_rsp_regh;
    R4300::g_state.readmemd[0x8404] = read_rsp_regd;
    R4300::g_state.readmemd[0xa404] = read_rsp_regd;
    R4300::g_state.writemem[0x8404] = write_rsp_reg;
    R4300::g_state.writemem[0xa404] = write_rsp_reg;
    R4300::g_state.writememb[0x8404] = write_rsp_regb;
    R4300::g_state.writememb[0xa404] = write_rsp_regb;
    R4300::g_state.writememh[0x8404] = write_rsp_regh;
    R4300::g_state.writememh[0xa404] = write_rsp_regh;
    R4300::g_state.writememd[0x8404] = write_rsp_regd;
    R4300::g_state.writememd[0xa404] = write_rsp_regd;
    R4300::g_state.sp_register.sp_mem_addr_reg = 0;
    R4300::g_state.sp_register.sp_dram_addr_reg = 0;
    R4300::g_state.sp_register.sp_rd_len_reg = 0;
    R4300::g_state.sp_register.sp_wr_len_reg = 0;
    R4300::g_state.sp_register.sp_status_reg = 1;
    R4300::g_state.sp_register.w_sp_status_reg = 0;
    R4300::g_state.sp_register.halt = 1;
    R4300::g_state.sp_register.broke = 0;
    R4300::g_state.sp_register.dma_busy = 0;
    R4300::g_state.sp_register.dma_full = 0;
    R4300::g_state.sp_register.io_full = 0;
    R4300::g_state.sp_register.single_step = 0;
    R4300::g_state.sp_register.intr_break = 0;
    R4300::g_state.sp_register.signal0 = 0;
    R4300::g_state.sp_register.signal1 = 0;
    R4300::g_state.sp_register.signal2 = 0;
    R4300::g_state.sp_register.signal3 = 0;
    R4300::g_state.sp_register.signal4 = 0;
    R4300::g_state.sp_register.signal5 = 0;
    R4300::g_state.sp_register.signal6 = 0;
    R4300::g_state.sp_register.signal7 = 0;
    R4300::g_state.sp_register.sp_dma_full_reg = 0;
    R4300::g_state.sp_register.sp_dma_busy_reg = 0;
    R4300::g_state.sp_register.sp_semaphore_reg = 0;
    R4300::g_state.memory.readrspreg[0x0] = &R4300::g_state.sp_register.sp_mem_addr_reg;
    R4300::g_state.memory.readrspreg[0x4] = &R4300::g_state.sp_register.sp_dram_addr_reg;
    R4300::g_state.memory.readrspreg[0x8] = &R4300::g_state.sp_register.sp_rd_len_reg;
    R4300::g_state.memory.readrspreg[0xc] = &R4300::g_state.sp_register.sp_wr_len_reg;
    R4300::g_state.memory.readrspreg[0x10] = &R4300::g_state.sp_register.sp_status_reg;
    R4300::g_state.memory.readrspreg[0x14] = &R4300::g_state.sp_register.sp_dma_full_reg;
    R4300::g_state.memory.readrspreg[0x18] = &R4300::g_state.sp_register.sp_dma_busy_reg;
    R4300::g_state.memory.readrspreg[0x1c] = &R4300::g_state.sp_register.sp_semaphore_reg;

    for (i = 0x20; i < MemoryMaxCount; i++) R4300::g_state.memory.readrspreg[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 5; i < 8; i++)
    {
        R4300::g_state.readmem[0x8400 + i] = read_nothing;
        R4300::g_state.readmem[0xa400 + i] = read_nothing;
        R4300::g_state.readmemb[0x8400 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa400 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8400 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa400 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8400 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa400 + i] = read_nothingd;
        R4300::g_state.writemem[0x8400 + i] = write_nothing;
        R4300::g_state.writemem[0xa400 + i] = write_nothing;
        R4300::g_state.writememb[0x8400 + i] = write_nothingb;
        R4300::g_state.writememb[0xa400 + i] = write_nothingb;
        R4300::g_state.writememh[0x8400 + i] = write_nothingh;
        R4300::g_state.writememh[0xa400 + i] = write_nothingh;
        R4300::g_state.writememd[0x8400 + i] = write_nothingd;
        R4300::g_state.writememd[0xa400 + i] = write_nothingd;
    }

    R4300::g_state.readmem[0x8408] = read_rsp;
    R4300::g_state.readmem[0xa408] = read_rsp;
    R4300::g_state.readmemb[0x8408] = read_rspb;
    R4300::g_state.readmemb[0xa408] = read_rspb;
    R4300::g_state.readmemh[0x8408] = read_rsph;
    R4300::g_state.readmemh[0xa408] = read_rsph;
    R4300::g_state.readmemd[0x8408] = read_rspd;
    R4300::g_state.readmemd[0xa408] = read_rspd;
    R4300::g_state.writemem[0x8408] = write_rsp;
    R4300::g_state.writemem[0xa408] = write_rsp;
    R4300::g_state.writememb[0x8408] = write_rspb;
    R4300::g_state.writememb[0xa408] = write_rspb;
    R4300::g_state.writememh[0x8408] = write_rsph;
    R4300::g_state.writememh[0xa408] = write_rsph;
    R4300::g_state.writememd[0x8408] = write_rspd;
    R4300::g_state.writememd[0xa408] = write_rspd;
    R4300::g_state.rsp_register.rsp_pc = 0;
    R4300::g_state.rsp_register.rsp_ibist = 0;
    R4300::g_state.memory.readrsp[0x0] = &R4300::g_state.rsp_register.rsp_pc;
    R4300::g_state.memory.readrsp[0x4] = &R4300::g_state.rsp_register.rsp_ibist;

    for (i = 0x8; i < MemoryMaxCount; i++) R4300::g_state.memory.readrsp[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 9; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x8400 + i] = read_nothing;
        R4300::g_state.readmem[0xa400 + i] = read_nothing;
        R4300::g_state.readmemb[0x8400 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa400 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8400 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa400 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8400 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa400 + i] = read_nothingd;
        R4300::g_state.writemem[0x8400 + i] = write_nothing;
        R4300::g_state.writemem[0xa400 + i] = write_nothing;
        R4300::g_state.writememb[0x8400 + i] = write_nothingb;
        R4300::g_state.writememb[0xa400 + i] = write_nothingb;
        R4300::g_state.writememh[0x8400 + i] = write_nothingh;
        R4300::g_state.writememh[0xa400 + i] = write_nothingh;
        R4300::g_state.writememd[0x8400 + i] = write_nothingd;
        R4300::g_state.writememd[0xa400 + i] = write_nothingd;
    }

    // init rdp command registers
    R4300::g_state.readmem[0x8410] = read_dp;
    R4300::g_state.readmem[0xa410] = read_dp;
    R4300::g_state.readmemb[0x8410] = read_dpb;
    R4300::g_state.readmemb[0xa410] = read_dpb;
    R4300::g_state.readmemh[0x8410] = read_dph;
    R4300::g_state.readmemh[0xa410] = read_dph;
    R4300::g_state.readmemd[0x8410] = read_dpd;
    R4300::g_state.readmemd[0xa410] = read_dpd;
    R4300::g_state.writemem[0x8410] = write_dp;
    R4300::g_state.writemem[0xa410] = write_dp;
    R4300::g_state.writememb[0x8410] = write_dpb;
    R4300::g_state.writememb[0xa410] = write_dpb;
    R4300::g_state.writememh[0x8410] = write_dph;
    R4300::g_state.writememh[0xa410] = write_dph;
    R4300::g_state.writememd[0x8410] = write_dpd;
    R4300::g_state.writememd[0xa410] = write_dpd;
    R4300::g_state.dpc_register.dpc_start = 0;
    R4300::g_state.dpc_register.dpc_end = 0;
    R4300::g_state.dpc_register.dpc_current = 0;
    R4300::g_state.dpc_register.w_dpc_status = 0;
    R4300::g_state.dpc_register.dpc_status = 0;
    R4300::g_state.dpc_register.xbus_dmem_dma = 0;
    R4300::g_state.dpc_register.freeze = 0;
    R4300::g_state.dpc_register.flush = 0;
    R4300::g_state.dpc_register.start_glck = 0;
    R4300::g_state.dpc_register.tmem_busy = 0;
    R4300::g_state.dpc_register.pipe_busy = 0;
    R4300::g_state.dpc_register.cmd_busy = 0;
    R4300::g_state.dpc_register.cbuf_busy = 0;
    R4300::g_state.dpc_register.dma_busy = 0;
    R4300::g_state.dpc_register.end_valid = 0;
    R4300::g_state.dpc_register.start_valid = 0;
    R4300::g_state.dpc_register.dpc_clock = 0;
    R4300::g_state.dpc_register.dpc_bufbusy = 0;
    R4300::g_state.dpc_register.dpc_pipebusy = 0;
    R4300::g_state.dpc_register.dpc_tmem = 0;
    R4300::g_state.memory.readdp[0x0] = &R4300::g_state.dpc_register.dpc_start;
    R4300::g_state.memory.readdp[0x4] = &R4300::g_state.dpc_register.dpc_end;
    R4300::g_state.memory.readdp[0x8] = &R4300::g_state.dpc_register.dpc_current;
    R4300::g_state.memory.readdp[0xc] = &R4300::g_state.dpc_register.dpc_status;
    R4300::g_state.memory.readdp[0x10] = &R4300::g_state.dpc_register.dpc_clock;
    R4300::g_state.memory.readdp[0x14] = &R4300::g_state.dpc_register.dpc_bufbusy;
    R4300::g_state.memory.readdp[0x18] = &R4300::g_state.dpc_register.dpc_pipebusy;
    R4300::g_state.memory.readdp[0x1c] = &R4300::g_state.dpc_register.dpc_tmem;

    for (i = 0x20; i < MemoryMaxCount; i++) R4300::g_state.memory.readdp[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x8410 + i] = read_nothing;
        R4300::g_state.readmem[0xa410 + i] = read_nothing;
        R4300::g_state.readmemb[0x8410 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa410 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8410 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa410 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8410 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa410 + i] = read_nothingd;
        R4300::g_state.writemem[0x8410 + i] = write_nothing;
        R4300::g_state.writemem[0xa410 + i] = write_nothing;
        R4300::g_state.writememb[0x8410 + i] = write_nothingb;
        R4300::g_state.writememb[0xa410 + i] = write_nothingb;
        R4300::g_state.writememh[0x8410 + i] = write_nothingh;
        R4300::g_state.writememh[0xa410 + i] = write_nothingh;
        R4300::g_state.writememd[0x8410 + i] = write_nothingd;
        R4300::g_state.writememd[0xa410 + i] = write_nothingd;
    }

    // init rsp span registers
    R4300::g_state.readmem[0x8420] = read_dps;
    R4300::g_state.readmem[0xa420] = read_dps;
    R4300::g_state.readmemb[0x8420] = read_dpsb;
    R4300::g_state.readmemb[0xa420] = read_dpsb;
    R4300::g_state.readmemh[0x8420] = read_dpsh;
    R4300::g_state.readmemh[0xa420] = read_dpsh;
    R4300::g_state.readmemd[0x8420] = read_dpsd;
    R4300::g_state.readmemd[0xa420] = read_dpsd;
    R4300::g_state.writemem[0x8420] = write_dps;
    R4300::g_state.writemem[0xa420] = write_dps;
    R4300::g_state.writememb[0x8420] = write_dpsb;
    R4300::g_state.writememb[0xa420] = write_dpsb;
    R4300::g_state.writememh[0x8420] = write_dpsh;
    R4300::g_state.writememh[0xa420] = write_dpsh;
    R4300::g_state.writememd[0x8420] = write_dpsd;
    R4300::g_state.writememd[0xa420] = write_dpsd;
    R4300::g_state.dps_register.dps_tbist = 0;
    R4300::g_state.dps_register.dps_test_mode = 0;
    R4300::g_state.dps_register.dps_buftest_addr = 0;
    R4300::g_state.dps_register.dps_buftest_data = 0;
    R4300::g_state.memory.readdps[0x0] = &R4300::g_state.dps_register.dps_tbist;
    R4300::g_state.memory.readdps[0x4] = &R4300::g_state.dps_register.dps_test_mode;
    R4300::g_state.memory.readdps[0x8] = &R4300::g_state.dps_register.dps_buftest_addr;
    R4300::g_state.memory.readdps[0xc] = &R4300::g_state.dps_register.dps_buftest_data;

    for (i = 0x10; i < MemoryMaxCount; i++) R4300::g_state.memory.readdps[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x8420 + i] = read_nothing;
        R4300::g_state.readmem[0xa420 + i] = read_nothing;
        R4300::g_state.readmemb[0x8420 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa420 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8420 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa420 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8420 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa420 + i] = read_nothingd;
        R4300::g_state.writemem[0x8420 + i] = write_nothing;
        R4300::g_state.writemem[0xa420 + i] = write_nothing;
        R4300::g_state.writememb[0x8420 + i] = write_nothingb;
        R4300::g_state.writememb[0xa420 + i] = write_nothingb;
        R4300::g_state.writememh[0x8420 + i] = write_nothingh;
        R4300::g_state.writememh[0xa420 + i] = write_nothingh;
        R4300::g_state.writememd[0x8420 + i] = write_nothingd;
        R4300::g_state.writememd[0xa420 + i] = write_nothingd;
    }

    // init mips registers
    R4300::g_state.readmem[0xa830] = read_mi;
    R4300::g_state.readmem[0xa430] = read_mi;
    R4300::g_state.readmemb[0xa830] = read_mib;
    R4300::g_state.readmemb[0xa430] = read_mib;
    R4300::g_state.readmemh[0xa830] = read_mih;
    R4300::g_state.readmemh[0xa430] = read_mih;
    R4300::g_state.readmemd[0xa830] = read_mid;
    R4300::g_state.readmemd[0xa430] = read_mid;
    R4300::g_state.writemem[0x8430] = write_mi;
    R4300::g_state.writemem[0xa430] = write_mi;
    R4300::g_state.writememb[0x8430] = write_mib;
    R4300::g_state.writememb[0xa430] = write_mib;
    R4300::g_state.writememh[0x8430] = write_mih;
    R4300::g_state.writememh[0xa430] = write_mih;
    R4300::g_state.writememd[0x8430] = write_mid;
    R4300::g_state.writememd[0xa430] = write_mid;
    R4300::g_state.MI_register.w_mi_init_mode_reg = 0;
    R4300::g_state.MI_register.mi_init_mode_reg = 0;
    R4300::g_state.MI_register.init_length = 0;
    R4300::g_state.MI_register.init_mode = 0;
    R4300::g_state.MI_register.ebus_test_mode = 0;
    R4300::g_state.MI_register.RDRAM_reg_mode = 0;
    R4300::g_state.MI_register.mi_version_reg = 0x02020102;
    R4300::g_state.MI_register.mi_intr_reg = 0;
    R4300::g_state.MI_register.w_mi_intr_mask_reg = 0;
    R4300::g_state.MI_register.mi_intr_mask_reg = 0;
    R4300::g_state.MI_register.SP_intr_mask = 0;
    R4300::g_state.MI_register.SI_intr_mask = 0;
    R4300::g_state.MI_register.AI_intr_mask = 0;
    R4300::g_state.MI_register.VI_intr_mask = 0;
    R4300::g_state.MI_register.PI_intr_mask = 0;
    R4300::g_state.MI_register.DP_intr_mask = 0;
    R4300::g_state.memory.readmi[0x0] = &R4300::g_state.MI_register.mi_init_mode_reg;
    R4300::g_state.memory.readmi[0x4] = &R4300::g_state.MI_register.mi_version_reg;
    R4300::g_state.memory.readmi[0x8] = &R4300::g_state.MI_register.mi_intr_reg;
    R4300::g_state.memory.readmi[0xc] = &R4300::g_state.MI_register.mi_intr_mask_reg;

    for (i = 0x10; i < MemoryMaxCount; i++) R4300::g_state.memory.readmi[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x8430 + i] = read_nothing;
        R4300::g_state.readmem[0xa430 + i] = read_nothing;
        R4300::g_state.readmemb[0x8430 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa430 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8430 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa430 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8430 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa430 + i] = read_nothingd;
        R4300::g_state.writemem[0x8430 + i] = write_nothing;
        R4300::g_state.writemem[0xa430 + i] = write_nothing;
        R4300::g_state.writememb[0x8430 + i] = write_nothingb;
        R4300::g_state.writememb[0xa430 + i] = write_nothingb;
        R4300::g_state.writememh[0x8430 + i] = write_nothingh;
        R4300::g_state.writememh[0xa430 + i] = write_nothingh;
        R4300::g_state.writememd[0x8430 + i] = write_nothingd;
        R4300::g_state.writememd[0xa430 + i] = write_nothingd;
    }

    // init VI registers
    R4300::g_state.readmem[0x8440] = read_vi;
    R4300::g_state.readmem[0xa440] = read_vi;
    R4300::g_state.readmemb[0x8440] = read_vib;
    R4300::g_state.readmemb[0xa440] = read_vib;
    R4300::g_state.readmemh[0x8440] = read_vih;
    R4300::g_state.readmemh[0xa440] = read_vih;
    R4300::g_state.readmemd[0x8440] = read_vid;
    R4300::g_state.readmemd[0xa440] = read_vid;
    R4300::g_state.writemem[0x8440] = write_vi;
    R4300::g_state.writemem[0xa440] = write_vi;
    R4300::g_state.writememb[0x8440] = write_vib;
    R4300::g_state.writememb[0xa440] = write_vib;
    R4300::g_state.writememh[0x8440] = write_vih;
    R4300::g_state.writememh[0xa440] = write_vih;
    R4300::g_state.writememd[0x8440] = write_vid;
    R4300::g_state.writememd[0xa440] = write_vid;
    R4300::g_state.vi_register.vi_status = 0;
    R4300::g_state.vi_register.vi_origin = 0;
    R4300::g_state.vi_register.vi_width = 0;
    R4300::g_state.vi_register.vi_v_intr = 0;
    R4300::g_state.vi_register.vi_current = 0;
    R4300::g_state.vi_register.vi_burst = 0;
    R4300::g_state.vi_register.vi_v_sync = 0;
    R4300::g_state.vi_register.vi_h_sync = 0;
    R4300::g_state.vi_register.vi_leap = 0;
    R4300::g_state.vi_register.vi_h_start = 0;
    R4300::g_state.vi_register.vi_v_start = 0;
    R4300::g_state.vi_register.vi_v_burst = 0;
    R4300::g_state.vi_register.vi_x_scale = 0;
    R4300::g_state.vi_register.vi_y_scale = 0;
    R4300::g_state.memory.readvi[0x0] = &R4300::g_state.vi_register.vi_status;
    R4300::g_state.memory.readvi[0x4] = &R4300::g_state.vi_register.vi_origin;
    R4300::g_state.memory.readvi[0x8] = &R4300::g_state.vi_register.vi_width;
    R4300::g_state.memory.readvi[0xc] = &R4300::g_state.vi_register.vi_v_intr;
    R4300::g_state.memory.readvi[0x10] = &R4300::g_state.vi_register.vi_current;
    R4300::g_state.memory.readvi[0x14] = &R4300::g_state.vi_register.vi_burst;
    R4300::g_state.memory.readvi[0x18] = &R4300::g_state.vi_register.vi_v_sync;
    R4300::g_state.memory.readvi[0x1c] = &R4300::g_state.vi_register.vi_h_sync;
    R4300::g_state.memory.readvi[0x20] = &R4300::g_state.vi_register.vi_leap;
    R4300::g_state.memory.readvi[0x24] = &R4300::g_state.vi_register.vi_h_start;
    R4300::g_state.memory.readvi[0x28] = &R4300::g_state.vi_register.vi_v_start;
    R4300::g_state.memory.readvi[0x2c] = &R4300::g_state.vi_register.vi_v_burst;
    R4300::g_state.memory.readvi[0x30] = &R4300::g_state.vi_register.vi_x_scale;
    R4300::g_state.memory.readvi[0x34] = &R4300::g_state.vi_register.vi_y_scale;

    for (i = 0x38; i < MemoryMaxCount; i++) R4300::g_state.memory.readvi[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x8440 + i] = read_nothing;
        R4300::g_state.readmem[0xa440 + i] = read_nothing;
        R4300::g_state.readmemb[0x8440 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa440 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8440 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa440 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8440 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa440 + i] = read_nothingd;
        R4300::g_state.writemem[0x8440 + i] = write_nothing;
        R4300::g_state.writemem[0xa440 + i] = write_nothing;
        R4300::g_state.writememb[0x8440 + i] = write_nothingb;
        R4300::g_state.writememb[0xa440 + i] = write_nothingb;
        R4300::g_state.writememh[0x8440 + i] = write_nothingh;
        R4300::g_state.writememh[0xa440 + i] = write_nothingh;
        R4300::g_state.writememd[0x8440 + i] = write_nothingd;
        R4300::g_state.writememd[0xa440 + i] = write_nothingd;
    }

    // init AI registers
    R4300::g_state.readmem[0x8450] = read_ai;
    R4300::g_state.readmem[0xa450] = read_ai;
    R4300::g_state.readmemb[0x8450] = read_aib;
    R4300::g_state.readmemb[0xa450] = read_aib;
    R4300::g_state.readmemh[0x8450] = read_aih;
    R4300::g_state.readmemh[0xa450] = read_aih;
    R4300::g_state.readmemd[0x8450] = read_aid;
    R4300::g_state.readmemd[0xa450] = read_aid;
    R4300::g_state.writemem[0x8450] = write_ai;
    R4300::g_state.writemem[0xa450] = write_ai;
    R4300::g_state.writememb[0x8450] = write_aib;
    R4300::g_state.writememb[0xa450] = write_aib;
    R4300::g_state.writememh[0x8450] = write_aih;
    R4300::g_state.writememh[0xa450] = write_aih;
    R4300::g_state.writememd[0x8450] = write_aid;
    R4300::g_state.writememd[0xa450] = write_aid;
    R4300::g_state.ai_register.ai_dram_addr = 0;
    R4300::g_state.ai_register.ai_len = 0;
    R4300::g_state.ai_register.ai_control = 0;
    R4300::g_state.ai_register.ai_status = 0;
    R4300::g_state.ai_register.ai_dacrate = 0;
    R4300::g_state.ai_register.ai_bitrate = 0;
    R4300::g_state.ai_register.next_delay = 0;
    R4300::g_state.ai_register.next_len = 0;
    R4300::g_state.ai_register.current_delay = 0;
    R4300::g_state.ai_register.current_len = 0;
    R4300::g_state.memory.readai[0x0] = &R4300::g_state.ai_register.ai_dram_addr;
    R4300::g_state.memory.readai[0x4] = &R4300::g_state.ai_register.ai_len;
    R4300::g_state.memory.readai[0x8] = &R4300::g_state.ai_register.ai_control;
    R4300::g_state.memory.readai[0xc] = &R4300::g_state.ai_register.ai_status;
    R4300::g_state.memory.readai[0x10] = &R4300::g_state.ai_register.ai_dacrate;
    R4300::g_state.memory.readai[0x14] = &R4300::g_state.ai_register.ai_bitrate;

    for (i = 0x18; i < MemoryMaxCount; i++) R4300::g_state.memory.readai[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x8450 + i] = read_nothing;
        R4300::g_state.readmem[0xa450 + i] = read_nothing;
        R4300::g_state.readmemb[0x8450 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa450 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8450 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa450 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8450 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa450 + i] = read_nothingd;
        R4300::g_state.writemem[0x8450 + i] = write_nothing;
        R4300::g_state.writemem[0xa450 + i] = write_nothing;
        R4300::g_state.writememb[0x8450 + i] = write_nothingb;
        R4300::g_state.writememb[0xa450 + i] = write_nothingb;
        R4300::g_state.writememh[0x8450 + i] = write_nothingh;
        R4300::g_state.writememh[0xa450 + i] = write_nothingh;
        R4300::g_state.writememd[0x8450 + i] = write_nothingd;
        R4300::g_state.writememd[0xa450 + i] = write_nothingd;
    }

    // init PI registers
    R4300::g_state.readmem[0x8460] = read_pi;
    R4300::g_state.readmem[0xa460] = read_pi;
    R4300::g_state.readmemb[0x8460] = read_pib;
    R4300::g_state.readmemb[0xa460] = read_pib;
    R4300::g_state.readmemh[0x8460] = read_pih;
    R4300::g_state.readmemh[0xa460] = read_pih;
    R4300::g_state.readmemd[0x8460] = read_pid;
    R4300::g_state.readmemd[0xa460] = read_pid;
    R4300::g_state.writemem[0x8460] = write_pi;
    R4300::g_state.writemem[0xa460] = write_pi;
    R4300::g_state.writememb[0x8460] = write_pib;
    R4300::g_state.writememb[0xa460] = write_pib;
    R4300::g_state.writememh[0x8460] = write_pih;
    R4300::g_state.writememh[0xa460] = write_pih;
    R4300::g_state.writememd[0x8460] = write_pid;
    R4300::g_state.writememd[0xa460] = write_pid;
    R4300::g_state.pi_register.pi_dram_addr_reg = 0;
    R4300::g_state.pi_register.pi_cart_addr_reg = 0;
    R4300::g_state.pi_register.pi_rd_len_reg = 0;
    R4300::g_state.pi_register.pi_wr_len_reg = 0;
    R4300::g_state.pi_register.read_pi_status_reg = 0;
    R4300::g_state.pi_register.pi_bsd_dom1_lat_reg = 0;
    R4300::g_state.pi_register.pi_bsd_dom1_pwd_reg = 0;
    R4300::g_state.pi_register.pi_bsd_dom1_pgs_reg = 0;
    R4300::g_state.pi_register.pi_bsd_dom1_rls_reg = 0;
    R4300::g_state.pi_register.pi_bsd_dom2_lat_reg = 0;
    R4300::g_state.pi_register.pi_bsd_dom2_pwd_reg = 0;
    R4300::g_state.pi_register.pi_bsd_dom2_pgs_reg = 0;
    R4300::g_state.pi_register.pi_bsd_dom2_rls_reg = 0;
    R4300::g_state.memory.readpi[0x0] = &R4300::g_state.pi_register.pi_dram_addr_reg;
    R4300::g_state.memory.readpi[0x4] = &R4300::g_state.pi_register.pi_cart_addr_reg;
    R4300::g_state.memory.readpi[0x8] = &R4300::g_state.pi_register.pi_rd_len_reg;
    R4300::g_state.memory.readpi[0xc] = &R4300::g_state.pi_register.pi_wr_len_reg;
    R4300::g_state.memory.readpi[0x10] = &R4300::g_state.pi_register.read_pi_status_reg;
    R4300::g_state.memory.readpi[0x14] = &R4300::g_state.pi_register.pi_bsd_dom1_lat_reg;
    R4300::g_state.memory.readpi[0x18] = &R4300::g_state.pi_register.pi_bsd_dom1_pwd_reg;
    R4300::g_state.memory.readpi[0x1c] = &R4300::g_state.pi_register.pi_bsd_dom1_pgs_reg;
    R4300::g_state.memory.readpi[0x20] = &R4300::g_state.pi_register.pi_bsd_dom1_rls_reg;
    R4300::g_state.memory.readpi[0x24] = &R4300::g_state.pi_register.pi_bsd_dom2_lat_reg;
    R4300::g_state.memory.readpi[0x28] = &R4300::g_state.pi_register.pi_bsd_dom2_pwd_reg;
    R4300::g_state.memory.readpi[0x2c] = &R4300::g_state.pi_register.pi_bsd_dom2_pgs_reg;
    R4300::g_state.memory.readpi[0x30] = &R4300::g_state.pi_register.pi_bsd_dom2_rls_reg;

    for (i = 0x34; i < MemoryMaxCount; i++) R4300::g_state.memory.readpi[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x8460 + i] = read_nothing;
        R4300::g_state.readmem[0xa460 + i] = read_nothing;
        R4300::g_state.readmemb[0x8460 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa460 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8460 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa460 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8460 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa460 + i] = read_nothingd;
        R4300::g_state.writemem[0x8460 + i] = write_nothing;
        R4300::g_state.writemem[0xa460 + i] = write_nothing;
        R4300::g_state.writememb[0x8460 + i] = write_nothingb;
        R4300::g_state.writememb[0xa460 + i] = write_nothingb;
        R4300::g_state.writememh[0x8460 + i] = write_nothingh;
        R4300::g_state.writememh[0xa460 + i] = write_nothingh;
        R4300::g_state.writememd[0x8460 + i] = write_nothingd;
        R4300::g_state.writememd[0xa460 + i] = write_nothingd;
    }

    // init RI registers
    R4300::g_state.readmem[0x8470] = read_ri;
    R4300::g_state.readmem[0xa470] = read_ri;
    R4300::g_state.readmemb[0x8470] = read_rib;
    R4300::g_state.readmemb[0xa470] = read_rib;
    R4300::g_state.readmemh[0x8470] = read_rih;
    R4300::g_state.readmemh[0xa470] = read_rih;
    R4300::g_state.readmemd[0x8470] = read_rid;
    R4300::g_state.readmemd[0xa470] = read_rid;
    R4300::g_state.writemem[0x8470] = write_ri;
    R4300::g_state.writemem[0xa470] = write_ri;
    R4300::g_state.writememb[0x8470] = write_rib;
    R4300::g_state.writememb[0xa470] = write_rib;
    R4300::g_state.writememh[0x8470] = write_rih;
    R4300::g_state.writememh[0xa470] = write_rih;
    R4300::g_state.writememd[0x8470] = write_rid;
    R4300::g_state.writememd[0xa470] = write_rid;
    R4300::g_state.ri_register.ri_mode = 0;
    R4300::g_state.ri_register.ri_config = 0;
    R4300::g_state.ri_register.ri_select = 0x14;
    R4300::g_state.ri_register.ri_current_load = 0;
    R4300::g_state.ri_register.ri_refresh = 0;
    R4300::g_state.ri_register.ri_latency = 0;
    R4300::g_state.ri_register.ri_error = 0;
    R4300::g_state.ri_register.ri_werror = 0;
    R4300::g_state.memory.readri[0x0] = &R4300::g_state.ri_register.ri_mode;
    R4300::g_state.memory.readri[0x4] = &R4300::g_state.ri_register.ri_config;
    R4300::g_state.memory.readri[0x8] = &R4300::g_state.ri_register.ri_current_load;
    R4300::g_state.memory.readri[0xc] = &R4300::g_state.ri_register.ri_select;
    R4300::g_state.memory.readri[0x10] = &R4300::g_state.ri_register.ri_refresh;
    R4300::g_state.memory.readri[0x14] = &R4300::g_state.ri_register.ri_latency;
    R4300::g_state.memory.readri[0x18] = &R4300::g_state.ri_register.ri_error;
    R4300::g_state.memory.readri[0x1c] = &R4300::g_state.ri_register.ri_werror;

    for (i = 0x20; i < MemoryMaxCount; i++) R4300::g_state.memory.readri[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        R4300::g_state.readmem[0x8470 + i] = read_nothing;
        R4300::g_state.readmem[0xa470 + i] = read_nothing;
        R4300::g_state.readmemb[0x8470 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa470 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8470 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa470 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8470 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa470 + i] = read_nothingd;
        R4300::g_state.writemem[0x8470 + i] = write_nothing;
        R4300::g_state.writemem[0xa470 + i] = write_nothing;
        R4300::g_state.writememb[0x8470 + i] = write_nothingb;
        R4300::g_state.writememb[0xa470 + i] = write_nothingb;
        R4300::g_state.writememh[0x8470 + i] = write_nothingh;
        R4300::g_state.writememh[0xa470 + i] = write_nothingh;
        R4300::g_state.writememd[0x8470 + i] = write_nothingd;
        R4300::g_state.writememd[0xa470 + i] = write_nothingd;
    }

    // init SI registers
    R4300::g_state.readmem[0x8480] = read_si;
    R4300::g_state.readmem[0xa480] = read_si;
    R4300::g_state.readmemb[0x8480] = read_sib;
    R4300::g_state.readmemb[0xa480] = read_sib;
    R4300::g_state.readmemh[0x8480] = read_sih;
    R4300::g_state.readmemh[0xa480] = read_sih;
    R4300::g_state.readmemd[0x8480] = read_sid;
    R4300::g_state.readmemd[0xa480] = read_sid;
    R4300::g_state.writemem[0x8480] = write_si;
    R4300::g_state.writemem[0xa480] = write_si;
    R4300::g_state.writememb[0x8480] = write_sib;
    R4300::g_state.writememb[0xa480] = write_sib;
    R4300::g_state.writememh[0x8480] = write_sih;
    R4300::g_state.writememh[0xa480] = write_sih;
    R4300::g_state.writememd[0x8480] = write_sid;
    R4300::g_state.writememd[0xa480] = write_sid;
    R4300::g_state.si_register.si_dram_addr = 0;
    R4300::g_state.si_register.si_pif_addr_rd64b = 0;
    R4300::g_state.si_register.si_pif_addr_wr64b = 0;
    R4300::g_state.si_register.si_status = 0;
    R4300::g_state.memory.readsi[0x0] = &R4300::g_state.si_register.si_dram_addr;
    R4300::g_state.memory.readsi[0x4] = &R4300::g_state.si_register.si_pif_addr_rd64b;
    R4300::g_state.memory.readsi[0x8] = &R4300::g_state.memory.unmapped_value;
    R4300::g_state.memory.readsi[0x10] = &R4300::g_state.si_register.si_pif_addr_wr64b;
    R4300::g_state.memory.readsi[0x14] = &R4300::g_state.memory.unmapped_value;
    R4300::g_state.memory.readsi[0x18] = &R4300::g_state.si_register.si_status;

    for (i = 0x1c; i < MemoryMaxCount; i++) R4300::g_state.memory.readsi[i] = &R4300::g_state.memory.unmapped_value;
    for (i = 0x481; i < 0x800; i++)
    {
        R4300::g_state.readmem[0x8000 + i] = read_nothing;
        R4300::g_state.readmem[0xa000 + i] = read_nothing;
        R4300::g_state.readmemb[0x8000 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa000 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8000 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa000 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8000 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa000 + i] = read_nothingd;
        R4300::g_state.writemem[0x8000 + i] = write_nothing;
        R4300::g_state.writemem[0xa000 + i] = write_nothing;
        R4300::g_state.writememb[0x8000 + i] = write_nothingb;
        R4300::g_state.writememb[0xa000 + i] = write_nothingb;
        R4300::g_state.writememh[0x8000 + i] = write_nothingh;
        R4300::g_state.writememh[0xa000 + i] = write_nothingh;
        R4300::g_state.writememd[0x8000 + i] = write_nothingd;
        R4300::g_state.writememd[0xa000 + i] = write_nothingd;
    }

    // init flashram / sram
    R4300::g_state.readmem[0x8800] = read_flashram_status;
    R4300::g_state.readmem[0xa800] = read_flashram_status;
    R4300::g_state.readmemb[0x8800] = read_flashram_statusb;
    R4300::g_state.readmemb[0xa800] = read_flashram_statusb;
    R4300::g_state.readmemh[0x8800] = read_flashram_statush;
    R4300::g_state.readmemh[0xa800] = read_flashram_statush;
    R4300::g_state.readmemd[0x8800] = read_flashram_statusd;
    R4300::g_state.readmemd[0xa800] = read_flashram_statusd;
    R4300::g_state.writemem[0x8800] = write_flashram_dummy;
    R4300::g_state.writemem[0xa800] = write_flashram_dummy;
    R4300::g_state.writememb[0x8800] = write_flashram_dummyb;
    R4300::g_state.writememb[0xa800] = write_flashram_dummyb;
    R4300::g_state.writememh[0x8800] = write_flashram_dummyh;
    R4300::g_state.writememh[0xa800] = write_flashram_dummyh;
    R4300::g_state.writememd[0x8800] = write_flashram_dummyd;
    R4300::g_state.writememd[0xa800] = write_flashram_dummyd;
    R4300::g_state.readmem[0x8801] = read_nothing;
    R4300::g_state.readmem[0xa801] = read_nothing;
    R4300::g_state.readmemb[0x8801] = read_nothingb;
    R4300::g_state.readmemb[0xa801] = read_nothingb;
    R4300::g_state.readmemh[0x8801] = read_nothingh;
    R4300::g_state.readmemh[0xa801] = read_nothingh;
    R4300::g_state.readmemd[0x8801] = read_nothingd;
    R4300::g_state.readmemd[0xa801] = read_nothingd;
    R4300::g_state.writemem[0x8801] = write_flashram_command;
    R4300::g_state.writemem[0xa801] = write_flashram_command;
    R4300::g_state.writememb[0x8801] = write_flashram_commandb;
    R4300::g_state.writememb[0xa801] = write_flashram_commandb;
    R4300::g_state.writememh[0x8801] = write_flashram_commandh;
    R4300::g_state.writememh[0xa801] = write_flashram_commandh;
    R4300::g_state.writememd[0x8801] = write_flashram_commandd;
    R4300::g_state.writememd[0xa801] = write_flashram_commandd;

    for (i = 0x802; i < 0x1000; i++)
    {
        R4300::g_state.readmem[0x8000 + i] = read_nothing;
        R4300::g_state.readmem[0xa000 + i] = read_nothing;
        R4300::g_state.readmemb[0x8000 + i] = read_nothingb;
        R4300::g_state.readmemb[0xa000 + i] = read_nothingb;
        R4300::g_state.readmemh[0x8000 + i] = read_nothingh;
        R4300::g_state.readmemh[0xa000 + i] = read_nothingh;
        R4300::g_state.readmemd[0x8000 + i] = read_nothingd;
        R4300::g_state.readmemd[0xa000 + i] = read_nothingd;
        R4300::g_state.writemem[0x8000 + i] = write_nothing;
        R4300::g_state.writemem[0xa000 + i] = write_nothing;
        R4300::g_state.writememb[0x8000 + i] = write_nothingb;
        R4300::g_state.writememb[0xa000 + i] = write_nothingb;
        R4300::g_state.writememh[0x8000 + i] = write_nothingh;
        R4300::g_state.writememh[0xa000 + i] = write_nothingh;
        R4300::g_state.writememd[0x8000 + i] = write_nothingd;
        R4300::g_state.writememd[0xa000 + i] = write_nothingd;
    }

    // init rom area
    R4300::g_state.memory.rom_write_pending = false;
    for (i = 0; i < (R4300::g_state.rom.size >> 16); i++)
    {
        R4300::g_state.readmem[0x9000 + i] = read_rom;
        R4300::g_state.readmem[0xb000 + i] = read_rom;
        R4300::g_state.readmemb[0x9000 + i] = read_romb;
        R4300::g_state.readmemb[0xb000 + i] = read_romb;
        R4300::g_state.readmemh[0x9000 + i] = read_romh;
        R4300::g_state.readmemh[0xb000 + i] = read_romh;
        R4300::g_state.readmemd[0x9000 + i] = read_romd;
        R4300::g_state.readmemd[0xb000 + i] = read_romd;
        R4300::g_state.writemem[0x9000 + i] = write_nothing;
        R4300::g_state.writemem[0xb000 + i] = write_rom;
        R4300::g_state.writememb[0x9000 + i] = write_nothingb;
        R4300::g_state.writememb[0xb000 + i] = write_romb;
        R4300::g_state.writememh[0x9000 + i] = write_nothingh;
        R4300::g_state.writememh[0xb000 + i] = write_romh;
        R4300::g_state.writememd[0x9000 + i] = write_nothingd;
        R4300::g_state.writememd[0xb000 + i] = write_romd;
    }
    for (i = (R4300::g_state.rom.size >> 16); i < 0xfc0; i++)
    {
        R4300::g_state.readmem[0x9000 + i] = read_nothing;
        R4300::g_state.readmem[0xb000 + i] = read_nothing;
        R4300::g_state.readmemb[0x9000 + i] = read_nothingb;
        R4300::g_state.readmemb[0xb000 + i] = read_nothingb;
        R4300::g_state.readmemh[0x9000 + i] = read_nothingh;
        R4300::g_state.readmemh[0xb000 + i] = read_nothingh;
        R4300::g_state.readmemd[0x9000 + i] = read_nothingd;
        R4300::g_state.readmemd[0xb000 + i] = read_nothingd;
        R4300::g_state.writemem[0x9000 + i] = write_nothing;
        R4300::g_state.writemem[0xb000 + i] = write_nothing;
        R4300::g_state.writememb[0x9000 + i] = write_nothingb;
        R4300::g_state.writememb[0xb000 + i] = write_nothingb;
        R4300::g_state.writememh[0x9000 + i] = write_nothingh;
        R4300::g_state.writememh[0xb000 + i] = write_nothingh;
        R4300::g_state.writememd[0x9000 + i] = write_nothingd;
        R4300::g_state.writememd[0xb000 + i] = write_nothingd;
    }

    // init PIF_RAM
    R4300::g_state.readmem[0x9fc0] = read_pif;
    R4300::g_state.readmem[0xbfc0] = read_pif;
    R4300::g_state.readmemb[0x9fc0] = read_pifb;
    R4300::g_state.readmemb[0xbfc0] = read_pifb;
    R4300::g_state.readmemh[0x9fc0] = read_pifh;
    R4300::g_state.readmemh[0xbfc0] = read_pifh;
    R4300::g_state.readmemd[0x9fc0] = read_pifd;
    R4300::g_state.readmemd[0xbfc0] = read_pifd;
    R4300::g_state.writemem[0x9fc0] = write_pif;
    R4300::g_state.writemem[0xbfc0] = write_pif;
    R4300::g_state.writememb[0x9fc0] = write_pifb;
    R4300::g_state.writememb[0xbfc0] = write_pifb;
    R4300::g_state.writememh[0x9fc0] = write_pifh;
    R4300::g_state.writememh[0xbfc0] = write_pifh;
    R4300::g_state.writememd[0x9fc0] = write_pifd;
    R4300::g_state.writememd[0xbfc0] = write_pifd;
    for (i = 0; i < (0x40 / 4); i++) R4300::g_state.PIF_RAM[i] = 0;

    for (i = 0xfc1; i < 0x1000; i++)
    {
        R4300::g_state.readmem[0x9000 + i] = read_nothing;
        R4300::g_state.readmem[0xb000 + i] = read_nothing;
        R4300::g_state.readmemb[0x9000 + i] = read_nothingb;
        R4300::g_state.readmemb[0xb000 + i] = read_nothingb;
        R4300::g_state.readmemh[0x9000 + i] = read_nothingh;
        R4300::g_state.readmemh[0xb000 + i] = read_nothingh;
        R4300::g_state.readmemd[0x9000 + i] = read_nothingd;
        R4300::g_state.readmemd[0xb000 + i] = read_nothingd;
        R4300::g_state.writemem[0x9000 + i] = write_nothing;
        R4300::g_state.writemem[0xb000 + i] = write_nothing;
        R4300::g_state.writememb[0x9000 + i] = write_nothingb;
        R4300::g_state.writememb[0xb000 + i] = write_nothingb;
        R4300::g_state.writememh[0x9000 + i] = write_nothingh;
        R4300::g_state.writememh[0xb000 + i] = write_nothingh;
        R4300::g_state.writememd[0x9000 + i] = write_nothingd;
        R4300::g_state.writememd[0xb000 + i] = write_nothingd;
    }

    // init ISViewer (used by homebrew/emulator test ROMs such as nemu64-test)
    if (g_params->callbacks.isviewer_output)
    {
        R4300::g_state.readmem[0x93ff] = ISViewer::read_word;
        R4300::g_state.readmem[0xb3ff] = ISViewer::read_word;
        R4300::g_state.readmemb[0x93ff] = ISViewer::read_byte;
        R4300::g_state.readmemb[0xb3ff] = ISViewer::read_byte;
        R4300::g_state.readmemh[0x93ff] = ISViewer::read_halfword;
        R4300::g_state.readmemh[0xb3ff] = ISViewer::read_halfword;
        R4300::g_state.readmemd[0x93ff] = ISViewer::read_doubleword;
        R4300::g_state.readmemd[0xb3ff] = ISViewer::read_doubleword;
        R4300::g_state.writemem[0x93ff] = ISViewer::write_word;
        R4300::g_state.writemem[0xb3ff] = ISViewer::write_word;
        R4300::g_state.writememb[0x93ff] = ISViewer::write_byte;
        R4300::g_state.writememb[0xb3ff] = ISViewer::write_byte;
        R4300::g_state.writememh[0x93ff] = ISViewer::write_halfword;
        R4300::g_state.writememh[0xb3ff] = ISViewer::write_halfword;
        R4300::g_state.writememd[0x93ff] = ISViewer::write_doubleword;
        R4300::g_state.writememd[0xb3ff] = ISViewer::write_doubleword;
        ISViewer::init();
    }

    // init SUMMERCART
    if (g_params->cfg->use_summercart)
    {
        R4300::g_state.readmem[0x9fff] = read_sc_reg;
        R4300::g_state.readmem[0xbfff] = read_sc_reg;
        R4300::g_state.readmemb[0x9fff] = read_sc_regb;
        R4300::g_state.readmemb[0xbfff] = read_sc_regb;
        R4300::g_state.readmemh[0x9fff] = read_sc_regh;
        R4300::g_state.readmemh[0xbfff] = read_sc_regh;
        R4300::g_state.readmemd[0x9fff] = read_sc_regd;
        R4300::g_state.readmemd[0xbfff] = read_sc_regd;
        R4300::g_state.writemem[0x9fff] = write_sc_reg;
        R4300::g_state.writemem[0xbfff] = write_sc_reg;
        R4300::g_state.writememb[0x9fff] = write_sc_regb;
        R4300::g_state.writememb[0xbfff] = write_sc_regb;
        R4300::g_state.writememh[0x9fff] = write_sc_regh;
        R4300::g_state.writememh[0xbfff] = write_sc_regh;
        R4300::g_state.writememd[0x9fff] = write_sc_regd;
        R4300::g_state.writememd[0xbfff] = write_sc_regd;
        Summercart::init();
    }

    R4300::g_state.flashram_state.use_flashram = 0;
    FlashRAM::init();

    R4300::g_state.memory.framebuffer_infos[0].addr = 0;
    R4300::g_state.fast_memory = 1;
    R4300::g_state.memory.first_framebuffer_setting = 1;

    g_params->log_info("memory initialized");
    return 0;
}

static void update_MI_init_mode_reg()
{
    // Setting and clearing repeat mode at once has no effect. The length is only updated when setting it.
    const uint32_t repeat_bits = R4300::g_state.MI_register.w_mi_init_mode_reg & 0x180;
    if (repeat_bits == 0x80) R4300::g_state.MI_register.init_mode = 0;
    if (repeat_bits == 0x100)
    {
        R4300::g_state.MI_register.init_mode = 1;
        R4300::g_state.MI_register.init_length = R4300::g_state.MI_register.w_mi_init_mode_reg & 0x7F;
    }
    if (R4300::g_state.MI_register.w_mi_init_mode_reg & 0x200) R4300::g_state.MI_register.ebus_test_mode = 0;
    if (R4300::g_state.MI_register.w_mi_init_mode_reg & 0x400) R4300::g_state.MI_register.ebus_test_mode = 1;
    if (R4300::g_state.MI_register.w_mi_init_mode_reg & 0x800)
    {
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFDF;
        Interrupt::check_interrupt();
    }
    if (R4300::g_state.MI_register.w_mi_init_mode_reg & 0x1000) R4300::g_state.MI_register.RDRAM_reg_mode = 0;
    if (R4300::g_state.MI_register.w_mi_init_mode_reg & 0x2000) R4300::g_state.MI_register.RDRAM_reg_mode = 1;
    R4300::g_state.MI_register.mi_init_mode_reg =
        ((R4300::g_state.MI_register.init_length) | (R4300::g_state.MI_register.init_mode << 7) |
            (R4300::g_state.MI_register.ebus_test_mode << 8) | (R4300::g_state.MI_register.RDRAM_reg_mode << 9));
}

static void update_MI_intr_mask_reg()
{
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x1) R4300::g_state.MI_register.SP_intr_mask = 0;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x2) R4300::g_state.MI_register.SP_intr_mask = 1;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x4) R4300::g_state.MI_register.SI_intr_mask = 0;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x8) R4300::g_state.MI_register.SI_intr_mask = 1;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x10) R4300::g_state.MI_register.AI_intr_mask = 0;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x20) R4300::g_state.MI_register.AI_intr_mask = 1;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x40) R4300::g_state.MI_register.VI_intr_mask = 0;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x80) R4300::g_state.MI_register.VI_intr_mask = 1;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x100) R4300::g_state.MI_register.PI_intr_mask = 0;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x200) R4300::g_state.MI_register.PI_intr_mask = 1;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x400) R4300::g_state.MI_register.DP_intr_mask = 0;
    if (R4300::g_state.MI_register.w_mi_intr_mask_reg & 0x800) R4300::g_state.MI_register.DP_intr_mask = 1;
    R4300::g_state.MI_register.mi_intr_mask_reg =
        ((R4300::g_state.MI_register.SP_intr_mask) | (R4300::g_state.MI_register.SI_intr_mask << 1) |
            (R4300::g_state.MI_register.AI_intr_mask << 2) | (R4300::g_state.MI_register.VI_intr_mask << 3) |
            (R4300::g_state.MI_register.PI_intr_mask << 4) | (R4300::g_state.MI_register.DP_intr_mask << 5));
}

void update_SP()
{
    const bool was_halted = R4300::g_state.sp_register.halt;

    const uint32_t w = R4300::g_state.sp_register.w_sp_status_reg;

    // Writing a flag's clear and set bits at the same time leaves it unchanged.
    // (cf. https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/rcp/rsp/rsp_core.c#L148-L204)
    const auto update_flag = [w](char &flag, uint32_t clear_bit, uint32_t set_bit) {
        const bool clear = w & clear_bit;
        const bool set = w & set_bit;
        if (clear != set) flag = set;
    };

    update_flag(R4300::g_state.sp_register.halt, 0x1, 0x2);
    if (w & 0x4) R4300::g_state.sp_register.broke = 0;
    if ((w & 0x18) == 0x8)
    {
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFE;
        Interrupt::check_interrupt();
    }
    if ((w & 0x18) == 0x10)
    {
        R4300::g_state.MI_register.mi_intr_reg |= 1;
        Interrupt::check_interrupt();
    }
    update_flag(R4300::g_state.sp_register.single_step, 0x20, 0x40);
    update_flag(R4300::g_state.sp_register.intr_break, 0x80, 0x100);
    update_flag(R4300::g_state.sp_register.signal0, 0x200, 0x400);
    update_flag(R4300::g_state.sp_register.signal1, 0x800, 0x1000);
    update_flag(R4300::g_state.sp_register.signal2, 0x2000, 0x4000);
    update_flag(R4300::g_state.sp_register.signal3, 0x8000, 0x10000);
    update_flag(R4300::g_state.sp_register.signal4, 0x20000, 0x40000);
    update_flag(R4300::g_state.sp_register.signal5, 0x80000, 0x100000);
    update_flag(R4300::g_state.sp_register.signal6, 0x200000, 0x400000);
    update_flag(R4300::g_state.sp_register.signal7, 0x800000, 0x1000000);
    R4300::g_state.sp_register.sp_status_reg =
        ((R4300::g_state.sp_register.halt) | (R4300::g_state.sp_register.broke << 1) |
            (R4300::g_state.sp_register.dma_busy << 2) | (R4300::g_state.sp_register.dma_full << 3) |
            (R4300::g_state.sp_register.io_full << 4) | (R4300::g_state.sp_register.single_step << 5) |
            (R4300::g_state.sp_register.intr_break << 6) | (R4300::g_state.sp_register.signal0 << 7) |
            (R4300::g_state.sp_register.signal1 << 8) | (R4300::g_state.sp_register.signal2 << 9) |
            (R4300::g_state.sp_register.signal3 << 10) | (R4300::g_state.sp_register.signal4 << 11) |
            (R4300::g_state.sp_register.signal5 << 12) | (R4300::g_state.sp_register.signal6 << 13) |
            (R4300::g_state.sp_register.signal7 << 14));

    if (was_halted && !R4300::g_state.sp_register.halt)
    {
        // COMPAT: A task is always treated as finished once the RSP plugin returns, and the SP interrupt is always
        // scheduled. mupen64plus instead resumes tasks that returned without halting, and only schedules the interrupt
        // if the plugin raised it. SM64 goes through here for every graphics and audio task, so changing this might
        // desync existing movies, depending on the RSP plugin.
        // (cf. https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/rcp/rsp/rsp_core.c#L386-L399)
        const uint32_t broke_flag = R4300::g_state.sp_register.broke << 1;
        int32_t save_pc = R4300::g_state.rsp_register.rsp_pc & ~0xFFF;
        if (R4300::g_state.SP_DMEM[0xFC0 / 4] == 1)
        {
            // unprotecting old frame buffers
            if (g_params->video_fb_get_frame_buffer_info && g_params->video_fb_read && g_params->video_fb_write &&
                R4300::g_state.memory.framebuffer_infos[0].addr)
            {
                int32_t i;
                for (i = 0; i < 6; i++)
                {
                    if (R4300::g_state.memory.framebuffer_infos[i].addr)
                    {
                        int32_t j;
                        int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
                        int32_t end = start +
                                      R4300::g_state.memory.framebuffer_infos[i].width *
                                          R4300::g_state.memory.framebuffer_infos[i].height *
                                          R4300::g_state.memory.framebuffer_infos[i].size -
                                      1;
                        start = start >> 16;
                        end = end >> 16;
                        for (j = start; j <= end; j++)
                        {
                            R4300::g_state.readmem[0x8000 + j] = read_rdram;
                            R4300::g_state.readmem[0xa000 + j] = read_rdram;
                            R4300::g_state.readmemb[0x8000 + j] = read_rdramb;
                            R4300::g_state.readmemb[0xa000 + j] = read_rdramb;
                            R4300::g_state.readmemh[0x8000 + j] = read_rdramh;
                            R4300::g_state.readmemh[0xa000 + j] = read_rdramh;
                            R4300::g_state.readmemd[0x8000 + j] = read_rdramd;
                            R4300::g_state.readmemd[0xa000 + j] = read_rdramd;
                            R4300::g_state.writemem[0x8000 + j] = write_rdram;
                            R4300::g_state.writemem[0xa000 + j] = write_rdram;
                            R4300::g_state.writememb[0x8000 + j] = write_rdramb;
                            R4300::g_state.writememb[0xa000 + j] = write_rdramb;
                            R4300::g_state.writememh[0x8000 + j] = write_rdramh;
                            R4300::g_state.writememh[0xa000 + j] = write_rdramh;
                            R4300::g_state.writememd[0x8000 + j] = write_rdramd;
                            R4300::g_state.writememd[0xa000 + j] = write_rdramd;
                        }
                    }
                }
            }

            R4300::g_state.rsp_register.rsp_pc &= 0xFFF;

            if (!R4300::g_state.frame_counted)
            {
                R4300::g_state.frame_counted = true;
                R4300::g_state.total_frames++;
                g_params->cfg->total_frames++;
                Timers::new_frame();
            }

            g_params->rsp_do_rsp_cycles(100);

            R4300::g_state.rsp_register.rsp_pc |= save_pc;

            R4300::g_state.MI_register.mi_intr_reg &= ~0x21;
            R4300::g_state.sp_register.sp_status_reg &= ~0x303;
            R4300::g_state.sp_register.sp_status_reg |= broke_flag;
            R4300::update_count();
            // The RDP consumes the RSP's output, so on hardware its completion always comes after the RSP's.
            // Signalling both at the same instant breaks games that chain several RSP tasks per frame: they
            // release their queue slot before the chain reaches the task that arms the display.
            // The legacy timing stays the default because changing it desynchronizes existing movies.
            Interrupt::add_interrupt_event(Interrupt::SP_INT, sp_int_delay);
            Interrupt::add_interrupt_event(
                Interrupt::DP_INT, R4300::get_sync_config().accurate_rdp_completion ? dp_int_accurate_delay : sp_int_delay);

            g_params->callbacks.frame();

            // protecting new frame buffers
            if (g_params->video_fb_get_frame_buffer_info && g_params->video_fb_read && g_params->video_fb_write)
            {
                g_params->video_fb_get_frame_buffer_info(R4300::g_state.memory.framebuffer_infos);
            }

            if (g_params->video_fb_get_frame_buffer_info && g_params->video_fb_read && g_params->video_fb_write &&
                R4300::g_state.memory.framebuffer_infos[0].addr)
            {
                int32_t i;
                for (i = 0; i < 6; i++)
                {
                    if (R4300::g_state.memory.framebuffer_infos[i].addr)
                    {
                        int32_t j;
                        int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
                        int32_t end = start +
                                      R4300::g_state.memory.framebuffer_infos[i].width *
                                          R4300::g_state.memory.framebuffer_infos[i].height *
                                          R4300::g_state.memory.framebuffer_infos[i].size -
                                      1;
                        const int32_t first_page = start >> 12;
                        const int32_t last_page = end >> 12;
                        start >>= 16;
                        end >>= 16;
                        for (j = start; j <= end; j++)
                        {
                            R4300::g_state.readmem[0x8000 + j] = read_rdramFB;
                            R4300::g_state.readmem[0xa000 + j] = read_rdramFB;
                            R4300::g_state.readmemb[0x8000 + j] = read_rdramFBb;
                            R4300::g_state.readmemb[0xa000 + j] = read_rdramFBb;
                            R4300::g_state.readmemh[0x8000 + j] = read_rdramFBh;
                            R4300::g_state.readmemh[0xa000 + j] = read_rdramFBh;
                            R4300::g_state.readmemd[0x8000 + j] = read_rdramFBd;
                            R4300::g_state.readmemd[0xa000 + j] = read_rdramFBd;
                            R4300::g_state.writemem[0x8000 + j] = write_rdramFB;
                            R4300::g_state.writemem[0xa000 + j] = write_rdramFB;
                            R4300::g_state.writememb[0x8000 + j] = write_rdramFBb;
                            R4300::g_state.writememb[0xa000 + j] = write_rdramFBb;
                            R4300::g_state.writememh[0x8000 + j] = write_rdramFBh;
                            R4300::g_state.writememh[0xa000 + j] = write_rdramFBh;
                            R4300::g_state.writememd[0x8000 + j] = write_rdramFBd;
                            R4300::g_state.writememd[0xa000 + j] = write_rdramFBd;
                        }
                        for (j = first_page; j <= last_page; j++) R4300::g_state.memory.framebuffer_read[j] = 1;
                        if (R4300::g_state.memory.first_framebuffer_setting)
                        {
                            R4300::g_state.memory.first_framebuffer_setting = 0;
                            R4300::g_state.fast_memory = 0;
                            for (j = 0; j < 0x100000; j++) R4300::g_state.invalid_code[j] = 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
                            Dynarec::free_blocks();
#endif
                        }
                    }
                }
            }
        }
        else if (R4300::g_state.SP_DMEM[0xFC0 / 4] == 2)
        {
            // processAList();
            R4300::g_state.rsp_register.rsp_pc &= 0xFFF;

            g_params->rsp_do_rsp_cycles(100);
            R4300::g_state.rsp_register.rsp_pc |= save_pc;

            R4300::g_state.MI_register.mi_intr_reg &= ~0x1;
            R4300::g_state.sp_register.sp_status_reg &= ~0x303;
            R4300::g_state.sp_register.sp_status_reg |= broke_flag;
            R4300::update_count();
            // add_interrupt_event(SP_INT, 500);
            Interrupt::add_interrupt_event(Interrupt::SP_INT, 4000);
        }
        else
        {
            // g_core->log_info("other task");
            R4300::g_state.rsp_register.rsp_pc &= 0xFFF;
            g_params->rsp_do_rsp_cycles(100);
            R4300::g_state.rsp_register.rsp_pc |= save_pc;

            R4300::g_state.MI_register.mi_intr_reg &= ~0x1;
            R4300::g_state.sp_register.sp_status_reg &= ~0x203;
            R4300::g_state.sp_register.sp_status_reg |= broke_flag;
            R4300::update_count();
            Interrupt::add_interrupt_event(Interrupt::SP_INT, 0 /*100*/);
        }
        // g_core->log_info("unknown task type");
    }
}

void update_DPC()
{
    if (R4300::g_state.dpc_register.w_dpc_status & 0x1) R4300::g_state.dpc_register.xbus_dmem_dma = 0;
    if (R4300::g_state.dpc_register.w_dpc_status & 0x2) R4300::g_state.dpc_register.xbus_dmem_dma = 1;
    if (R4300::g_state.dpc_register.w_dpc_status & 0x4) R4300::g_state.dpc_register.freeze = 0;
    if (R4300::g_state.dpc_register.w_dpc_status & 0x8) R4300::g_state.dpc_register.freeze = 1;
    if (R4300::g_state.dpc_register.w_dpc_status & 0x10) R4300::g_state.dpc_register.flush = 0;
    if (R4300::g_state.dpc_register.w_dpc_status & 0x20) R4300::g_state.dpc_register.flush = 1;
    R4300::g_state.dpc_register.dpc_status =
        ((R4300::g_state.dpc_register.xbus_dmem_dma) | (R4300::g_state.dpc_register.freeze << 1) |
            (R4300::g_state.dpc_register.flush << 2) | (R4300::g_state.dpc_register.start_glck << 3) |
            (R4300::g_state.dpc_register.tmem_busy << 4) | (R4300::g_state.dpc_register.pipe_busy << 5) |
            (R4300::g_state.dpc_register.cmd_busy << 6) | (R4300::g_state.dpc_register.cbuf_busy << 7) |
            (R4300::g_state.dpc_register.dma_busy << 8) | (R4300::g_state.dpc_register.end_valid << 9) |
            (R4300::g_state.dpc_register.start_valid << 10));
}

constexpr uint32_t si_dram_addr_mask = 0xFFFFF8;

bool check_register_validity(const CoreSIReg *si_reg)
{
    return (si_reg->si_dram_addr & ~si_dram_addr_mask) == 0;
}

void read_nothing()
{
    if (R4300::g_state.address == 0xa5000508)
        *R4300::g_state.rdword = 0xFFFFFFFF;
    else
        *R4300::g_state.rdword = 0;
}

void read_nothingb()
{
    *R4300::g_state.rdword = 0;
}

void read_nothingh()
{
    *R4300::g_state.rdword = 0;
}

void read_nothingd()
{
    *R4300::g_state.rdword = 0;
}

void write_nothing()
{
}

void write_nothingb()
{
}

void write_nothingh()
{
}

void write_nothingd()
{
}

void read_nomem()
{
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 0);
    if (R4300::g_state.address == 0x00000000) return;
    read_word_in_memory();
}

void read_nomemb()
{
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 0);
    if (R4300::g_state.address == 0x00000000) return;
    read_byte_in_memory();
}

void read_nomemh()
{
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 0);
    if (R4300::g_state.address == 0x00000000) return;
    read_hword_in_memory();
}

void read_nomemd()
{
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 0);
    if (R4300::g_state.address == 0x00000000) return;
    read_dword_in_memory();
}

void write_nomem()
{
    if (!R4300::g_state.interpcore && !R4300::g_state.invalid_code[R4300::g_state.address >> 12])
        if (R4300::g_state.blocks[R4300::g_state.address >> 12]->block[(R4300::g_state.address & 0xFFF) / 4].ops !=
            R4300::NOTCOMPILED)
            R4300::g_state.invalid_code[R4300::g_state.address >> 12] = 1;
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 1);
    if (R4300::g_state.address == 0x00000000) return;
    write_word_in_memory();
}

void write_nomemb()
{
    if (!R4300::g_state.interpcore && !R4300::g_state.invalid_code[R4300::g_state.address >> 12])
        if (R4300::g_state.blocks[R4300::g_state.address >> 12]->block[(R4300::g_state.address & 0xFFF) / 4].ops !=
            R4300::NOTCOMPILED)
            R4300::g_state.invalid_code[R4300::g_state.address >> 12] = 1;
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 1);
    if (R4300::g_state.address == 0x00000000) return;
    write_byte_in_memory();
}

void write_nomemh()
{
    if (!R4300::g_state.interpcore && !R4300::g_state.invalid_code[R4300::g_state.address >> 12])
        if (R4300::g_state.blocks[R4300::g_state.address >> 12]->block[(R4300::g_state.address & 0xFFF) / 4].ops !=
            R4300::NOTCOMPILED)
            R4300::g_state.invalid_code[R4300::g_state.address >> 12] = 1;
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 1);
    if (R4300::g_state.address == 0x00000000) return;
    write_hword_in_memory();
}

void write_nomemd()
{
    if (!R4300::g_state.interpcore && !R4300::g_state.invalid_code[R4300::g_state.address >> 12])
        if (R4300::g_state.blocks[R4300::g_state.address >> 12]->block[(R4300::g_state.address & 0xFFF) / 4].ops !=
            R4300::NOTCOMPILED)
            R4300::g_state.invalid_code[R4300::g_state.address >> 12] = 1;
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 1);
    if (R4300::g_state.address == 0x00000000) return;
    write_dword_in_memory();
}

void read_rdram()
{
    ;
    *R4300::g_state.rdword = *((uint32_t *)(R4300::g_state.rdramb + (R4300::g_state.address & 0xFFFFFF)));
}

void read_rdramb()
{
    *R4300::g_state.rdword = *(R4300::g_state.rdramb + ((R4300::g_state.address & 0xFFFFFF) ^ S8));
}

void read_rdramh()
{
    *R4300::g_state.rdword = *((uint16_t *)(R4300::g_state.rdramb + ((R4300::g_state.address & 0xFFFFFF) ^ S16)));
}

void read_rdramd()
{
    *R4300::g_state.rdword =
        ((uint64_t)(*(uint32_t *)(R4300::g_state.rdramb + (R4300::g_state.address & 0xFFFFFF))) << 32) |
        ((*(uint32_t *)(R4300::g_state.rdramb + (R4300::g_state.address & 0xFFFFFF) + 4)));
}

void sync_rdram_framebuffers()
{
    if (!g_params->video_fb_read || !g_params->video_fb_write || !g_params->video_fb_get_frame_buffer_info) return;

    CoreFBInfo buffers[6]{};
    g_params->video_fb_get_frame_buffer_info(buffers);
    for (const auto &buffer : buffers)
    {
        const auto start = buffer.addr & addr_mask;
        const auto end = start + static_cast<uint64_t>(buffer.width) * buffer.height * buffer.size;
        if (!buffer.addr || end <= start || end > rdram_size) continue;

        for (auto addr = start; addr < end; addr = (addr & ~0xFFFU) + 0x1000)
            g_params->video_fb_read(addr | 0x80000000);
    }
}

void read_rdramFB()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (R4300::g_state.memory.framebuffer_infos[i].addr)
        {
            int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          R4300::g_state.memory.framebuffer_infos[i].width *
                              R4300::g_state.memory.framebuffer_infos[i].height *
                              R4300::g_state.memory.framebuffer_infos[i].size -
                          1;
            if ((R4300::g_state.address & 0x7FFFFF) >= start && (R4300::g_state.address & 0x7FFFFF) <= end &&
                R4300::g_state.memory.framebuffer_read[(R4300::g_state.address & 0x7FFFFF) >> 12])
            {
                g_params->video_fb_read(R4300::g_state.address);
                R4300::g_state.memory.framebuffer_read[(R4300::g_state.address & 0x7FFFFF) >> 12] = 0;
            }
        }
    }
    read_rdram();
}

void read_rdramFBb()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (R4300::g_state.memory.framebuffer_infos[i].addr)
        {
            int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          R4300::g_state.memory.framebuffer_infos[i].width *
                              R4300::g_state.memory.framebuffer_infos[i].height *
                              R4300::g_state.memory.framebuffer_infos[i].size -
                          1;
            if ((R4300::g_state.address & 0x7FFFFF) >= start && (R4300::g_state.address & 0x7FFFFF) <= end &&
                R4300::g_state.memory.framebuffer_read[(R4300::g_state.address & 0x7FFFFF) >> 12])
            {
                g_params->video_fb_read(R4300::g_state.address);
                R4300::g_state.memory.framebuffer_read[(R4300::g_state.address & 0x7FFFFF) >> 12] = 0;
            }
        }
    }
    read_rdramb();
}

void read_rdramFBh()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (R4300::g_state.memory.framebuffer_infos[i].addr)
        {
            int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          R4300::g_state.memory.framebuffer_infos[i].width *
                              R4300::g_state.memory.framebuffer_infos[i].height *
                              R4300::g_state.memory.framebuffer_infos[i].size -
                          1;
            if ((R4300::g_state.address & 0x7FFFFF) >= start && (R4300::g_state.address & 0x7FFFFF) <= end &&
                R4300::g_state.memory.framebuffer_read[(R4300::g_state.address & 0x7FFFFF) >> 12])
            {
                g_params->video_fb_read(R4300::g_state.address);
                R4300::g_state.memory.framebuffer_read[(R4300::g_state.address & 0x7FFFFF) >> 12] = 0;
            }
        }
    }
    read_rdramh();
}

void read_rdramFBd()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (R4300::g_state.memory.framebuffer_infos[i].addr)
        {
            int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          R4300::g_state.memory.framebuffer_infos[i].width *
                              R4300::g_state.memory.framebuffer_infos[i].height *
                              R4300::g_state.memory.framebuffer_infos[i].size -
                          1;
            if ((R4300::g_state.address & 0x7FFFFF) >= start && (R4300::g_state.address & 0x7FFFFF) <= end &&
                R4300::g_state.memory.framebuffer_read[(R4300::g_state.address & 0x7FFFFF) >> 12])
            {
                g_params->video_fb_read(R4300::g_state.address);
                R4300::g_state.memory.framebuffer_read[(R4300::g_state.address & 0x7FFFFF) >> 12] = 0;
            }
        }
    }
    read_rdramd();
}

// SP memory and PIF RAM ignore the access size of a store. The register is shifted to its byte lane and the whole word
// gets overwritten.
static uint32_t bus_word(uint32_t offset_mask)
{
    return R4300::g_state.word << (8 * (~R4300::g_state.address & offset_mask));
}

static void clear_repeat_mode()
{
    R4300::g_state.MI_register.init_mode = 0;
    R4300::g_state.MI_register.mi_init_mode_reg &= ~0x80;
}

// In MI repeat mode, the next RDRAM write repeats the 8 bytes on the bus for up to 128 bytes, within a 2 KiB RDRAM row.
// Returns whether it handled the store.
// NOTE: Stores through the dynarec's RDRAM fast path skip this, but they are cached on hardware and don't reach the
// bus. COMPAT: Cache writebacks should also use up repeat mode, but there is no cache emulation. SM64 and its decomp
// hacks only enable repeat mode in the RDRAM setup of their boot code, which gets skipped.
static bool repeat_store(uint64_t bus_value)
{
    constexpr uint32_t uncached_bit = 0x20000000;
    constexpr uint32_t row_mask = 0x7FF;
    const auto &mi = R4300::g_state.MI_register;
    if (!mi.init_mode || !(R4300::g_state.address & uncached_bit)) [[likely]]
        return false;

    const uint32_t start = R4300::g_state.address & 0xFFFFFF;
    const uint32_t end = (start & ~7u) + mi.init_length + 1;
    clear_repeat_mode();
    for (uint32_t i = start; i < end; ++i)
    {
        const uint32_t offset = (start & ~row_mask) | (i & row_mask);
        R4300::g_state.rdramb[offset ^ S8] = static_cast<uint8_t>(bus_value >> (8 * (~i & 7)));
    }
    if (!R4300::g_state.interpcore) DMA::invalidate_rdram_code(start & ~row_mask, row_mask + 1);
    return true;
}

static uint64_t repeated_word(uint32_t word)
{
    return (static_cast<uint64_t>(word) << 32) | word;
}

void write_rdram()
{
    if (repeat_store(repeated_word(R4300::g_state.word))) return;
    *((uint32_t *)(R4300::g_state.rdramb + (R4300::g_state.address & 0xFFFFFF))) = R4300::g_state.word;
}

void write_rdramb()
{
    if (repeat_store(repeated_word(bus_word(3)))) return;
    *((R4300::g_state.rdramb + ((R4300::g_state.address & 0xFFFFFF) ^ S8))) = R4300::g_state.byte;
}

void write_rdramh()
{
    if (repeat_store(repeated_word(bus_word(2)))) return;
    *(uint16_t *)((R4300::g_state.rdramb + ((R4300::g_state.address & 0xFFFFFF) ^ S16))) = R4300::g_state.hword;
}

void write_rdramd()
{
    if (repeat_store(R4300::g_state.dword)) return;
    *((uint32_t *)(R4300::g_state.rdramb + (R4300::g_state.address & 0xFFFFFF))) = R4300::g_state.dword >> 32;
    *((uint32_t *)(R4300::g_state.rdramb + (R4300::g_state.address & 0xFFFFFF) + 4)) =
        R4300::g_state.dword & 0xFFFFFFFF;
}

void write_rdramFB()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (R4300::g_state.memory.framebuffer_infos[i].addr)
        {
            int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          R4300::g_state.memory.framebuffer_infos[i].width *
                              R4300::g_state.memory.framebuffer_infos[i].height *
                              R4300::g_state.memory.framebuffer_infos[i].size -
                          1;
            if ((R4300::g_state.address & 0x7FFFFF) >= start && (R4300::g_state.address & 0x7FFFFF) <= end)
                g_params->video_fb_write(R4300::g_state.address, 4);
        }
    }
    write_rdram();
}

void write_rdramFBb()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (R4300::g_state.memory.framebuffer_infos[i].addr)
        {
            int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          R4300::g_state.memory.framebuffer_infos[i].width *
                              R4300::g_state.memory.framebuffer_infos[i].height *
                              R4300::g_state.memory.framebuffer_infos[i].size -
                          1;
            if ((R4300::g_state.address & 0x7FFFFF) >= start && (R4300::g_state.address & 0x7FFFFF) <= end)
                g_params->video_fb_write(R4300::g_state.address ^ S8, 1);
        }
    }
    write_rdramb();
}

void write_rdramFBh()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (R4300::g_state.memory.framebuffer_infos[i].addr)
        {
            int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          R4300::g_state.memory.framebuffer_infos[i].width *
                              R4300::g_state.memory.framebuffer_infos[i].height *
                              R4300::g_state.memory.framebuffer_infos[i].size -
                          1;
            if ((R4300::g_state.address & 0x7FFFFF) >= start && (R4300::g_state.address & 0x7FFFFF) <= end)
                g_params->video_fb_write(R4300::g_state.address ^ S16, 2);
        }
    }
    write_rdramh();
}

void write_rdramFBd()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (R4300::g_state.memory.framebuffer_infos[i].addr)
        {
            int32_t start = R4300::g_state.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          R4300::g_state.memory.framebuffer_infos[i].width *
                              R4300::g_state.memory.framebuffer_infos[i].height *
                              R4300::g_state.memory.framebuffer_infos[i].size -
                          1;
            if ((R4300::g_state.address & 0x7FFFFF) >= start && (R4300::g_state.address & 0x7FFFFF) <= end)
                g_params->video_fb_write(R4300::g_state.address, 8);
        }
    }
    write_rdramd();
}

void read_rdramreg()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readrdramreg[address_low()]);
}

void read_rdramregb()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readrdramreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_rdramregh()
{
    *R4300::g_state.rdword =
        *((uint16_t *)((unsigned char *)R4300::g_state.memory.readrdramreg[address_low() & 0xfffc] +
                       ((address_low() & 3) ^ S16)));
}

void read_rdramregd()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readrdramreg[address_low()]) << 32) |
                             *R4300::g_state.memory.readrdramreg[address_low() + 4];
}

void write_rdramreg()
{
    clear_repeat_mode();
    *R4300::g_state.memory.readrdramreg[address_low()] = R4300::g_state.word;
}

void write_rdramregb()
{
    clear_repeat_mode();
    *((unsigned char *)R4300::g_state.memory.readrdramreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
}

void write_rdramregh()
{
    clear_repeat_mode();
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readrdramreg[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
}

void write_rdramregd()
{
    clear_repeat_mode();
    *R4300::g_state.memory.readrdramreg[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readrdramreg[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
}

// DMEM and IMEM are contiguous and mirrored every 0x2000 bytes.
// (cf. https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/rcp/rsp/rsp_core.h#L109)
static uint16_t rsp_mem_address()
{
    return address_low() & 0x1FFF;
}

// The boot code can overwrite itself. The interpreters check for that after every store, but the dynarec only detects
// it for RDRAM.
static void invalidate_dmem_code()
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    constexpr uint32_t dmem_start = 0xa4000000;
    constexpr uint32_t dmem_page = dmem_start >> 12;
    const uint32_t address = rsp_mem_address();
    if (!R4300::g_state.dynacore || address >= 0x1000 || R4300::g_state.invalid_code[dmem_page]) return;
    if (R4300::g_state.blocks[dmem_page]->block[address / 4].ops == R4300::NOTCOMPILED) return;

    R4300::g_state.invalid_code[dmem_page] = 1;
    Dynarec::invalidate_rdram_page(dmem_start);
#endif
}

void read_rsp_mem()
{
    *R4300::g_state.rdword = *(uint32_t *)(R4300::g_state.SP_DMEMb + rsp_mem_address());
}

void read_rsp_memb()
{
    *R4300::g_state.rdword = *(R4300::g_state.SP_DMEMb + (rsp_mem_address() ^ S8));
}

void read_rsp_memh()
{
    *R4300::g_state.rdword = *(uint16_t *)(R4300::g_state.SP_DMEMb + (rsp_mem_address() ^ S16));
}

void read_rsp_memd()
{
    *R4300::g_state.rdword = ((uint64_t)(*(uint32_t *)(R4300::g_state.SP_DMEMb + rsp_mem_address())) << 32) |
                             *(uint32_t *)(R4300::g_state.SP_DMEMb + rsp_mem_address() + 4);
}

void write_rsp_mem()
{
    *(uint32_t *)(R4300::g_state.SP_DMEMb + rsp_mem_address()) = R4300::g_state.word;
    invalidate_dmem_code();
}

void write_rsp_memb()
{
    *(uint32_t *)(R4300::g_state.SP_DMEMb + (rsp_mem_address() & ~3)) = bus_word(3);
    invalidate_dmem_code();
}

void write_rsp_memh()
{
    *(uint32_t *)(R4300::g_state.SP_DMEMb + (rsp_mem_address() & ~3)) = bus_word(2);
    invalidate_dmem_code();
}

void write_rsp_memd()
{
    *(uint32_t *)(R4300::g_state.SP_DMEMb + rsp_mem_address()) = R4300::g_state.dword >> 32;
    invalidate_dmem_code();
}

void read_rsp_reg()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readrspreg[address_low()]);
    switch (address_low())
    {
    case 0x1c:
        R4300::g_state.sp_register.sp_semaphore_reg = 1;
        break;
    }
}

void read_rsp_regb()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readrspreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
    switch (address_low())
    {
    case 0x1c:
    case 0x1d:
    case 0x1e:
    case 0x1f:
        R4300::g_state.sp_register.sp_semaphore_reg = 1;
        break;
    }
}

void read_rsp_regh()
{
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readrspreg[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
    switch (address_low())
    {
    case 0x1c:
    case 0x1e:
        R4300::g_state.sp_register.sp_semaphore_reg = 1;
        break;
    }
}

void read_rsp_regd()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readrspreg[address_low()]) << 32) |
                             *R4300::g_state.memory.readrspreg[address_low() + 4];
    switch (address_low())
    {
    case 0x18:
        R4300::g_state.sp_register.sp_semaphore_reg = 1;
        break;
    }
}

void write_rsp_reg()
{
    switch (address_low())
    {
    case 0x10:
        R4300::g_state.sp_register.w_sp_status_reg = R4300::g_state.word;
        update_SP();
    case 0x14:
    case 0x18:
        return;
        break;
    }
    *R4300::g_state.memory.readrspreg[address_low()] = R4300::g_state.word;
    switch (address_low())
    {
    case 0x8:
        DMA::sp_write();
        break;
    case 0xc:
        DMA::sp_read();
        break;
    case 0x1c:
        R4300::g_state.sp_register.sp_semaphore_reg = 0;
        break;
    }
}

void write_rsp_regb()
{
    switch (address_low())
    {
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        *((unsigned char *)&R4300::g_state.sp_register.w_sp_status_reg + ((address_low() & 3) ^ S8)) =
            R4300::g_state.byte;
    case 0x14:
    case 0x15:
    case 0x16:
    case 0x17:
    case 0x18:
    case 0x19:
    case 0x1a:
    case 0x1b:
        return;
        break;
    }
    *((unsigned char *)R4300::g_state.memory.readrspreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
    switch (address_low())
    {
    case 0x8:
    case 0x9:
    case 0xa:
    case 0xb:
        DMA::sp_write();
        break;
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        DMA::sp_read();
        break;
    case 0x1c:
    case 0x1d:
    case 0x1e:
    case 0x1f:
        R4300::g_state.sp_register.sp_semaphore_reg = 0;
        break;
    }
}

void write_rsp_regh()
{
    switch (address_low())
    {
    case 0x10:
    case 0x12:
        *((uint16_t *)((unsigned char *)&R4300::g_state.sp_register.w_sp_status_reg + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
    case 0x14:
    case 0x16:
    case 0x18:
    case 0x1a:
        return;
        break;
    }
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readrspreg[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
    switch (address_low())
    {
    case 0x8:
    case 0xa:
        DMA::sp_write();
        break;
    case 0xc:
    case 0xe:
        DMA::sp_read();
        break;
    case 0x1c:
    case 0x1e:
        R4300::g_state.sp_register.sp_semaphore_reg = 0;
        break;
    }
}

void write_rsp_regd()
{
    switch (address_low())
    {
    case 0x10:
        R4300::g_state.sp_register.w_sp_status_reg = R4300::g_state.dword >> 32;
        update_SP();
        return;
        break;
    case 0x18:
        R4300::g_state.sp_register.sp_semaphore_reg = 0;
        return;
        break;
    }
    *R4300::g_state.memory.readrspreg[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readrspreg[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
    switch (address_low())
    {
    case 0x8:
        DMA::sp_write();
        DMA::sp_read();
        break;
    }
}

void read_rsp()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readrsp[address_low()]);
}

void read_rspb()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readrsp[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_rsph()
{
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readrsp[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_rspd()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readrsp[address_low()]) << 32) |
                             *R4300::g_state.memory.readrsp[address_low() + 4];
}

void write_rsp()
{
    *R4300::g_state.memory.readrsp[address_low()] = R4300::g_state.word;
    R4300::g_state.rsp_register.rsp_pc &= 0xFFCu;
}

void write_rspb()
{
    *((unsigned char *)R4300::g_state.memory.readrsp[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
    R4300::g_state.rsp_register.rsp_pc &= 0xFFCu;
}

void write_rsph()
{
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readrsp[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
    R4300::g_state.rsp_register.rsp_pc &= 0xFFCu;
}

void write_rspd()
{
    *R4300::g_state.memory.readrsp[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readrsp[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
    R4300::g_state.rsp_register.rsp_pc &= 0xFFCu;
}

void read_dp()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readdp[address_low()]);
}

void read_dpb()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readdp[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_dph()
{
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readdp[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_dpd()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readdp[address_low()]) << 32) |
                             *R4300::g_state.memory.readdp[address_low() + 4];
}

// NOTE: SM64 and HackerSM64 never touch these registers directly. Their display lists go through the RSP.
static constexpr uint32_t dpc_address_mask = 0xFFFFF8;

void write_dp()
{
    switch (address_low())
    {
    case 0xc:
        R4300::g_state.dpc_register.w_dpc_status = R4300::g_state.word;
        update_DPC();
    case 0x8:
    case 0x10:
    case 0x14:
    case 0x18:
    case 0x1c:
        return;
        break;
    }
    *R4300::g_state.memory.readdp[address_low()] = R4300::g_state.word;
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.dpc_register.dpc_start &= dpc_address_mask;
        R4300::g_state.dpc_register.dpc_current = R4300::g_state.dpc_register.dpc_start;
        break;
    case 0x4:
        R4300::g_state.dpc_register.dpc_end &= dpc_address_mask;
        g_params->video_process_rdp_list();
        R4300::g_state.MI_register.mi_intr_reg |= 0x20;
        Interrupt::check_interrupt();
        break;
    }
}

void write_dpb()
{
    switch (address_low())
    {
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        *((unsigned char *)&R4300::g_state.dpc_register.w_dpc_status + ((address_low() & 3) ^ S8)) =
            R4300::g_state.byte;
        update_DPC();
    case 0x8:
    case 0x9:
    case 0xa:
    case 0xb:
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
    case 0x14:
    case 0x15:
    case 0x16:
    case 0x17:
    case 0x18:
    case 0x19:
    case 0x1a:
    case 0x1b:
    case 0x1c:
    case 0x1d:
    case 0x1e:
    case 0x1f:
        return;
        break;
    }
    *((unsigned char *)R4300::g_state.memory.readdp[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
    switch (address_low())
    {
    case 0x0:
    case 0x1:
    case 0x2:
    case 0x3:
        R4300::g_state.dpc_register.dpc_start &= dpc_address_mask;
        R4300::g_state.dpc_register.dpc_current = R4300::g_state.dpc_register.dpc_start;
        break;
    case 0x4:
    case 0x5:
    case 0x6:
    case 0x7:
        R4300::g_state.dpc_register.dpc_end &= dpc_address_mask;
        g_params->video_process_rdp_list();
        R4300::g_state.MI_register.mi_intr_reg |= 0x20;
        Interrupt::check_interrupt();
        break;
    }
}

void write_dph()
{
    switch (address_low())
    {
    case 0xc:
    case 0xe:
        *((uint16_t *)((unsigned char *)&R4300::g_state.dpc_register.w_dpc_status + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
        update_DPC();
    case 0x8:
    case 0xa:
    case 0x10:
    case 0x12:
    case 0x14:
    case 0x16:
    case 0x18:
    case 0x1a:
    case 0x1c:
    case 0x1e:
        return;
        break;
    }
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readdp[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
    switch (address_low())
    {
    case 0x0:
    case 0x2:
        R4300::g_state.dpc_register.dpc_start &= dpc_address_mask;
        R4300::g_state.dpc_register.dpc_current = R4300::g_state.dpc_register.dpc_start;
        break;
    case 0x4:
    case 0x6:
        R4300::g_state.dpc_register.dpc_end &= dpc_address_mask;
        g_params->video_process_rdp_list();
        R4300::g_state.MI_register.mi_intr_reg |= 0x20;
        Interrupt::check_interrupt();
        break;
    }
}

void write_dpd()
{
    switch (address_low())
    {
    case 0x8:
        R4300::g_state.dpc_register.w_dpc_status = R4300::g_state.dword & 0xFFFFFFFF;
        update_DPC();
        return;
        break;
    case 0x10:
    case 0x18:
        return;
        break;
    }
    *R4300::g_state.memory.readdp[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readdp[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.dpc_register.dpc_start &= dpc_address_mask;
        R4300::g_state.dpc_register.dpc_current = R4300::g_state.dpc_register.dpc_start;
        R4300::g_state.dpc_register.dpc_end &= dpc_address_mask;
        g_params->video_process_rdp_list();
        R4300::g_state.MI_register.mi_intr_reg |= 0x20;
        Interrupt::check_interrupt();
        break;
    }
}

void read_dps()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readdps[address_low()]);
}

void read_dpsb()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readdps[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_dpsh()
{
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readdps[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_dpsd()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readdps[address_low()]) << 32) |
                             *R4300::g_state.memory.readdps[address_low() + 4];
}

void write_dps()
{
    *R4300::g_state.memory.readdps[address_low()] = R4300::g_state.word;
}

void write_dpsb()
{
    *((unsigned char *)R4300::g_state.memory.readdps[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
}

void write_dpsh()
{
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readdps[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
}

void write_dpsd()
{
    *R4300::g_state.memory.readdps[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readdps[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
}

void read_mi()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readmi[address_low()]);
}

void read_mib()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readmi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_mih()
{
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readmi[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_mid()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readmi[address_low()]) << 32) |
                             *R4300::g_state.memory.readmi[address_low() + 4];
}

void write_mi()
{
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.MI_register.w_mi_init_mode_reg = R4300::g_state.word;
        update_MI_init_mode_reg();
        break;
    case 0xc:
        R4300::g_state.MI_register.w_mi_intr_mask_reg = R4300::g_state.word;
        update_MI_intr_mask_reg();

        Interrupt::check_interrupt();
        R4300::update_count();
        if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        break;
    }
}

void write_mib()
{
    switch (address_low())
    {
    case 0x0:
    case 0x1:
    case 0x2:
    case 0x3:
        *((unsigned char *)&R4300::g_state.MI_register.w_mi_init_mode_reg + ((address_low() & 3) ^ S8)) =
            R4300::g_state.byte;
        update_MI_init_mode_reg();
        break;
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        *((unsigned char *)&R4300::g_state.MI_register.w_mi_intr_mask_reg + ((address_low() & 3) ^ S8)) =
            R4300::g_state.byte;
        update_MI_intr_mask_reg();

        Interrupt::check_interrupt();
        R4300::update_count();
        if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        break;
    }
}

void write_mih()
{
    switch (address_low())
    {
    case 0x0:
    case 0x2:
        *((uint16_t *)((unsigned char *)&R4300::g_state.MI_register.w_mi_init_mode_reg + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
        update_MI_init_mode_reg();
        break;
    case 0xc:
    case 0xe:
        *((uint16_t *)((unsigned char *)&R4300::g_state.MI_register.w_mi_intr_mask_reg + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
        update_MI_intr_mask_reg();

        Interrupt::check_interrupt();
        R4300::update_count();
        if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        break;
    }
}

void write_mid()
{
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.MI_register.w_mi_init_mode_reg = R4300::g_state.dword >> 32;
        update_MI_init_mode_reg();
        break;
    case 0x8:
        R4300::g_state.MI_register.w_mi_intr_mask_reg = R4300::g_state.dword & 0xFFFFFFFF;
        update_MI_intr_mask_reg();

        Interrupt::check_interrupt();
        R4300::update_count();
        if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        break;
    }
}

void read_vi()
{
    switch (address_low())
    {
    case 0x10:
        R4300::update_count();
        R4300::g_state.vi_register.vi_current =
            (R4300::g_state.vi_register.vi_delay - (R4300::g_state.next_vi - R4300::Count())) / 1500;
        R4300::g_state.vi_register.vi_current =
            (R4300::g_state.vi_register.vi_current & (~1)) | R4300::g_state.vi_field;
        break;
    }
    *R4300::g_state.rdword = *(R4300::g_state.memory.readvi[address_low()]);
}

void read_vib()
{
    switch (address_low())
    {
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        R4300::update_count();
        R4300::g_state.vi_register.vi_current =
            (R4300::g_state.vi_register.vi_delay - (R4300::g_state.next_vi - R4300::Count())) / 1500;
        R4300::g_state.vi_register.vi_current =
            (R4300::g_state.vi_register.vi_current & (~1)) | R4300::g_state.vi_field;
        break;
    }
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readvi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_vih()
{
    switch (address_low())
    {
    case 0x10:
    case 0x12:
        R4300::update_count();
        R4300::g_state.vi_register.vi_current =
            (R4300::g_state.vi_register.vi_delay - (R4300::g_state.next_vi - R4300::Count())) / 1500;
        R4300::g_state.vi_register.vi_current =
            (R4300::g_state.vi_register.vi_current & (~1)) | R4300::g_state.vi_field;
        break;
    }
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readvi[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_vid()
{
    switch (address_low())
    {
    case 0x10:
        R4300::update_count();
        R4300::g_state.vi_register.vi_current =
            (R4300::g_state.vi_register.vi_delay - (R4300::g_state.next_vi - R4300::Count())) / 1500;
        R4300::g_state.vi_register.vi_current =
            (R4300::g_state.vi_register.vi_current & (~1)) | R4300::g_state.vi_field;
        break;
    }
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readvi[address_low()]) << 32) |
                             *R4300::g_state.memory.readvi[address_low() + 4];
}

void write_vi()
{
    switch (address_low())
    {
    case 0x0:
        if (R4300::g_state.vi_register.vi_status != R4300::g_state.word)
        {
            R4300::g_state.vi_register.vi_status = R4300::g_state.word;
            g_params->video_vi_status_changed();
        }
        return;
        break;
    case 0x8:
        if (R4300::g_state.vi_register.vi_width != R4300::g_state.word)
        {
            R4300::g_state.vi_register.vi_width = R4300::g_state.word;
            g_params->video_vi_width_changed();
        }
        return;
        break;
    case 0x10:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFF7;
        Interrupt::check_interrupt();
        return;
        break;
    }
    *R4300::g_state.memory.readvi[address_low()] = R4300::g_state.word;
}

void write_vib()
{
    int32_t temp;
    switch (address_low())
    {
    case 0x0:
    case 0x1:
    case 0x2:
    case 0x3:
        temp = R4300::g_state.vi_register.vi_status;
        *((unsigned char *)&temp + ((address_low() & 3) ^ S8)) = R4300::g_state.byte;
        if (R4300::g_state.vi_register.vi_status != temp)
        {
            R4300::g_state.vi_register.vi_status = temp;
            g_params->video_vi_status_changed();
        }
        return;
        break;
    case 0x8:
    case 0x9:
    case 0xa:
    case 0xb:
        temp = R4300::g_state.vi_register.vi_status;
        *((unsigned char *)&temp + ((address_low() & 3) ^ S8)) = R4300::g_state.byte;
        if (R4300::g_state.vi_register.vi_width != temp)
        {
            R4300::g_state.vi_register.vi_width = temp;
            g_params->video_vi_width_changed();
        }
        return;
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFF7;
        Interrupt::check_interrupt();
        return;
        break;
    }
    *((unsigned char *)R4300::g_state.memory.readvi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
}

void write_vih()
{
    int32_t temp;
    switch (address_low())
    {
    case 0x0:
    case 0x2:
        temp = R4300::g_state.vi_register.vi_status;
        *((uint16_t *)((unsigned char *)&temp + ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
        if (R4300::g_state.vi_register.vi_status != temp)
        {
            R4300::g_state.vi_register.vi_status = temp;
            g_params->video_vi_status_changed();
        }
        return;
        break;
    case 0x8:
    case 0xa:
        temp = R4300::g_state.vi_register.vi_status;
        *((uint16_t *)((unsigned char *)&temp + ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
        if (R4300::g_state.vi_register.vi_width != temp)
        {
            R4300::g_state.vi_register.vi_width = temp;
            g_params->video_vi_width_changed();
        }
        return;
        break;
    case 0x10:
    case 0x12:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFF7;
        Interrupt::check_interrupt();
        return;
        break;
    }
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readvi[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
}

void write_vid()
{
    switch (address_low())
    {
    case 0x0:
        if (R4300::g_state.vi_register.vi_status != R4300::g_state.dword >> 32)
        {
            R4300::g_state.vi_register.vi_status = R4300::g_state.dword >> 32;
            g_params->video_vi_status_changed();
        }
        R4300::g_state.vi_register.vi_origin = R4300::g_state.dword & 0xFFFFFFFF;
        return;
        break;
    case 0x8:
        if (R4300::g_state.vi_register.vi_width != R4300::g_state.dword >> 32)
        {
            R4300::g_state.vi_register.vi_width = R4300::g_state.dword >> 32;
            g_params->video_vi_width_changed();
        }
        R4300::g_state.vi_register.vi_v_intr = R4300::g_state.dword & 0xFFFFFFFF;
        return;
        break;
    case 0x10:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFF7;
        Interrupt::check_interrupt();
        R4300::g_state.vi_register.vi_burst = R4300::g_state.dword & 0xFFFFFFFF;
        return;
        break;
    }
    *R4300::g_state.memory.readvi[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readvi[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
}

void read_ai()
{
    switch (address_low())
    {
    case 0x4:
        R4300::update_count();
        if (R4300::g_state.ai_register.current_delay != 0 && Interrupt::get_event(Interrupt::AI_INT) != 0 &&
            (Interrupt::get_event(Interrupt::AI_INT) - R4300::Count()) < 0x80000000)
            *R4300::g_state.rdword = ((Interrupt::get_event(Interrupt::AI_INT) - R4300::Count()) *
                                         (int64_t)R4300::g_state.ai_register.current_len) /
                                     R4300::g_state.ai_register.current_delay;
        else
            *R4300::g_state.rdword = 0;
        return;
        break;
    }
    *R4300::g_state.rdword = *(R4300::g_state.memory.readai[address_low()]);
}

void read_aib()
{
    uint32_t len;
    switch (address_low())
    {
    case 0x4:
    case 0x5:
    case 0x6:
    case 0x7:
        R4300::update_count();
        if (R4300::g_state.ai_register.current_delay != 0 && Interrupt::get_event(Interrupt::AI_INT) != 0)
            len = ((Interrupt::get_event(Interrupt::AI_INT) - R4300::Count()) *
                      (int64_t)R4300::g_state.ai_register.current_len) /
                  R4300::g_state.ai_register.current_delay;
        else
            len = 0;
        *R4300::g_state.rdword = *((unsigned char *)&len + ((address_low() & 3) ^ S8));
        return;
        break;
    }
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readai[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_aih()
{
    uint32_t len;
    switch (address_low())
    {
    case 0x4:
    case 0x6:
        R4300::update_count();
        if (R4300::g_state.ai_register.current_delay != 0 && Interrupt::get_event(Interrupt::AI_INT) != 0)
            len = ((Interrupt::get_event(Interrupt::AI_INT) - R4300::Count()) *
                      (int64_t)R4300::g_state.ai_register.current_len) /
                  R4300::g_state.ai_register.current_delay;
        else
            len = 0;
        *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)&len + ((address_low() & 3) ^ S16)));
        return;
        break;
    }
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readai[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_aid()
{
    switch (address_low())
    {
    case 0x0:
        R4300::update_count();
        if (R4300::g_state.ai_register.current_delay != 0 && Interrupt::get_event(Interrupt::AI_INT) != 0)
            *R4300::g_state.rdword = ((Interrupt::get_event(Interrupt::AI_INT) - R4300::Count()) *
                                         (int64_t)R4300::g_state.ai_register.current_len) /
                                     R4300::g_state.ai_register.current_delay;
        else
            *R4300::g_state.rdword = 0;
        *R4300::g_state.rdword |= (uint64_t)R4300::g_state.ai_register.ai_dram_addr << 32;
        return;
        break;
    }
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readai[address_low()]) << 32) |
                             *R4300::g_state.memory.readai[address_low() + 4];
}

static void ai_len_written()
{
    AudioStream::queue_dma();
    g_params->audio_ai_len_changed();
    g_params->callbacks.ai_len_changed();
}

static void set_ai_dacrate(uint32_t rate)
{
    if (R4300::g_state.ai_register.ai_dacrate == rate) return;

    AudioStream::before_rate_change();
    R4300::g_state.ai_register.ai_dacrate = rate;
    g_params->audio_ai_dacrate_changed(R4300::g_state.sys_type);
    g_params->callbacks.dacrate_changed(R4300::g_state.sys_type);
}

void write_ai()
{
    uint32_t delay = 0;
    switch (address_low())
    {
    case 0x4:
        R4300::g_state.ai_register.ai_len = R4300::g_state.word;
        ai_len_written();
        switch (R4300::g_state.rom.header.Country_code & 0xFF)
        {
        case 0x44:
        case 0x46:
        case 0x49:
        case 0x50:
        case 0x53:
        case 0x55:
        case 0x58:
        case 0x59: {
            uint32_t f = 49656530 / (R4300::g_state.ai_register.ai_dacrate + 1);
            if (f)
                delay =
                    ((uint64_t)R4300::g_state.ai_register.ai_len * R4300::g_state.vi_register.vi_delay * 50) / (f * 4);
        }
        break;
        case 0x37:
        case 0x41:
        case 0x45:
        case 0x4a: {
            uint32_t f = 48681812 / (R4300::g_state.ai_register.ai_dacrate + 1);
            if (f)
                delay =
                    ((uint64_t)R4300::g_state.ai_register.ai_len * R4300::g_state.vi_register.vi_delay * 60) / (f * 4);
        }
        break;
        }
        if (!g_params->cfg->is_audio_delay_enabled) delay = 0;
        if (R4300::g_state.ai_register.ai_status & 0x40000000) // busy
        {
            R4300::g_state.ai_register.next_delay = delay;
            R4300::g_state.ai_register.next_len = R4300::g_state.ai_register.ai_len;
            R4300::g_state.ai_register.ai_status |= 0x80000000;
        }
        else
        {
            R4300::g_state.ai_register.current_delay = delay;
            R4300::g_state.ai_register.current_len = R4300::g_state.ai_register.ai_len;
            R4300::update_count();
            Interrupt::add_interrupt_event(Interrupt::AI_INT, delay);
            R4300::g_state.ai_register.ai_status |= 0x40000000;
        }
        return;
        break;
    case 0xc:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFB;
        Interrupt::check_interrupt();
        return;
        break;
    case 0x10:
        set_ai_dacrate(R4300::g_state.word);
        return;
        break;
    }
    *R4300::g_state.memory.readai[address_low()] = R4300::g_state.word;
}

void write_aib()
{
    int32_t temp;
    uint32_t delay = 0;
    switch (address_low())
    {
    case 0x4:
    case 0x5:
    case 0x6:
    case 0x7:
        temp = R4300::g_state.ai_register.ai_len;
        *((unsigned char *)&temp + ((address_low() & 3) ^ S8)) = R4300::g_state.byte;
        R4300::g_state.ai_register.ai_len = temp;
        ai_len_written();
        switch (R4300::g_state.rom.header.Country_code & 0xFF)
        {
        case 0x44:
        case 0x46:
        case 0x49:
        case 0x50:
        case 0x53:
        case 0x55:
        case 0x58:
        case 0x59:
            delay = ((uint64_t)R4300::g_state.ai_register.ai_len * (R4300::g_state.ai_register.ai_dacrate + 1) *
                        R4300::g_state.vi_register.vi_delay * 50) /
                    49656530;
            break;
        case 0x37:
        case 0x41:
        case 0x45:
        case 0x4a:
            delay = ((uint64_t)R4300::g_state.ai_register.ai_len * (R4300::g_state.ai_register.ai_dacrate + 1) *
                        R4300::g_state.vi_register.vi_delay * 60) /
                    48681812;
            break;
        }
        // delay = 0;
        if (R4300::g_state.ai_register.ai_status & 0x40000000) // busy
        {
            R4300::g_state.ai_register.next_delay = delay;
            R4300::g_state.ai_register.next_len = R4300::g_state.ai_register.ai_len;
            R4300::g_state.ai_register.ai_status |= 0x80000000;
        }
        else
        {
            R4300::g_state.ai_register.current_delay = delay;
            R4300::g_state.ai_register.current_len = R4300::g_state.ai_register.ai_len;
            R4300::update_count();
            Interrupt::add_interrupt_event(Interrupt::AI_INT, delay / 2);
            R4300::g_state.ai_register.ai_status |= 0x40000000;
        }
        return;
        break;
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFB;
        Interrupt::check_interrupt();
        return;
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        temp = R4300::g_state.ai_register.ai_dacrate;
        *((unsigned char *)&temp + ((address_low() & 3) ^ S8)) = R4300::g_state.byte;
        set_ai_dacrate(temp);
        return;
        break;
    }
    *((unsigned char *)R4300::g_state.memory.readai[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
}

void write_aih()
{
    int32_t temp;
    uint32_t delay = 0;
    switch (address_low())
    {
    case 0x4:
    case 0x6:
        temp = R4300::g_state.ai_register.ai_len;
        *((uint16_t *)((unsigned char *)&temp + ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
        R4300::g_state.ai_register.ai_len = temp;
        ai_len_written();
        switch (R4300::g_state.rom.header.Country_code & 0xFF)
        {
        case 0x44:
        case 0x46:
        case 0x49:
        case 0x50:
        case 0x53:
        case 0x55:
        case 0x58:
        case 0x59:
            delay = ((uint64_t)R4300::g_state.ai_register.ai_len * (R4300::g_state.ai_register.ai_dacrate + 1) *
                        R4300::g_state.vi_register.vi_delay * 50) /
                    49656530;
            break;
        case 0x37:
        case 0x41:
        case 0x45:
        case 0x4a:
            delay = ((uint64_t)R4300::g_state.ai_register.ai_len * (R4300::g_state.ai_register.ai_dacrate + 1) *
                        R4300::g_state.vi_register.vi_delay * 60) /
                    48681812;
            break;
        }
        if (!g_params->cfg->is_audio_delay_enabled) delay = 0;
        if (R4300::g_state.ai_register.ai_status & 0x40000000) // busy
        {
            R4300::g_state.ai_register.next_delay = delay;
            R4300::g_state.ai_register.next_len = R4300::g_state.ai_register.ai_len;
            R4300::g_state.ai_register.ai_status |= 0x80000000;
        }
        else
        {
            R4300::g_state.ai_register.current_delay = delay;
            R4300::g_state.ai_register.current_len = R4300::g_state.ai_register.ai_len;
            R4300::update_count();
            Interrupt::add_interrupt_event(Interrupt::AI_INT, delay / 2);
            R4300::g_state.ai_register.ai_status |= 0x40000000;
        }
        return;
        break;
    case 0xc:
    case 0xe:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFB;
        Interrupt::check_interrupt();
        return;
        break;
    case 0x10:
    case 0x12:
        temp = R4300::g_state.ai_register.ai_dacrate;
        *((uint16_t *)((unsigned char *)&temp + ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
        set_ai_dacrate(temp);
        return;
        break;
    }
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readai[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
}

void write_aid()
{
    uint32_t delay = 0;
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.ai_register.ai_dram_addr = R4300::g_state.dword >> 32;
        R4300::g_state.ai_register.ai_len = R4300::g_state.dword & 0xFFFFFFFF;
        ai_len_written();
        switch (R4300::g_state.rom.header.Country_code & 0xFF)
        {
        case 0x44:
        case 0x46:
        case 0x49:
        case 0x50:
        case 0x53:
        case 0x55:
        case 0x58:
        case 0x59:
            delay = ((uint64_t)R4300::g_state.ai_register.ai_len * (R4300::g_state.ai_register.ai_dacrate + 1) *
                        R4300::g_state.vi_register.vi_delay * 50) /
                    49656530;
            break;
        case 0x37:
        case 0x41:
        case 0x45:
        case 0x4a:
            delay = ((uint64_t)R4300::g_state.ai_register.ai_len * (R4300::g_state.ai_register.ai_dacrate + 1) *
                        R4300::g_state.vi_register.vi_delay * 60) /
                    48681812;
            break;
        }
        if (!g_params->cfg->is_audio_delay_enabled) delay = 0;
        if (R4300::g_state.ai_register.ai_status & 0x40000000) // busy
        {
            R4300::g_state.ai_register.next_delay = delay;
            R4300::g_state.ai_register.next_len = R4300::g_state.ai_register.ai_len;
            R4300::g_state.ai_register.ai_status |= 0x80000000;
        }
        else
        {
            R4300::g_state.ai_register.current_delay = delay;
            R4300::g_state.ai_register.current_len = R4300::g_state.ai_register.ai_len;
            R4300::update_count();
            Interrupt::add_interrupt_event(Interrupt::AI_INT, delay / 2);
            R4300::g_state.ai_register.ai_status |= 0x40000000;
        }
        return;
        break;
    case 0x8:
        R4300::g_state.ai_register.ai_control = R4300::g_state.dword >> 32;
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFB;
        Interrupt::check_interrupt();
        return;
        break;
    case 0x10:
        set_ai_dacrate(R4300::g_state.dword >> 32);
        R4300::g_state.ai_register.ai_bitrate = R4300::g_state.dword & 0xFFFFFFFF;
        return;
        break;
    }
    *R4300::g_state.memory.readai[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readai[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
}

// A write to the ROM area occupies the PI bus for a while. Until it's done, reads return the written value.
// (cf. https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/cart/cart_rom.c#L57-L88)
static bool is_rom_write_pending()
{
    auto &memory = R4300::g_state.memory;
    if (!memory.rom_write_pending) return false;
    // COMPAT: The boot ROM copies this timing from the ROM header to the PI_BSD_DOM1 registers, but ours are 0 at boot.
    // The N64 versions of SM64 never read them, but newer libultra versions skip some writes depending on their values.
    // Initializing them might desync movies of games and hacks using those, so use the header directly instead.
    // (cf. https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/pif/bootrom_hle.c#L109-L116)
    const uint32_t config = *(uint32_t *)R4300::g_state.rom.data;
    const uint32_t latency = config & 0xFF;
    const uint32_t pulse_width = (config >> 8) & 0xFF;
    const uint32_t release = (config >> 20) & 3;
    const uint32_t rcp_cycles = latency + 1 + 2 * (pulse_width + 1 + release + 1);
    memory.rom_write_pending = R4300::peek_count() - memory.rom_write_count < rcp_cycles * 3 / 4;
    return memory.rom_write_pending;
}

void read_pi()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readpi[address_low()]);
    if (address_low() == 0x10 && is_rom_write_pending()) *R4300::g_state.rdword |= 2; // IO busy
}

void read_pib()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readpi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_pih()
{
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readpi[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_pid()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readpi[address_low()]) << 32) |
                             *R4300::g_state.memory.readpi[address_low() + 4];
}

static void clear_pi_interrupt()
{
    R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFEF;
    R4300::g_state.pi_register.read_pi_status_reg &= ~PI_STATUS_INTERRUPT;
}

void write_pi()
{
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.pi_register.pi_dram_addr_reg = R4300::g_state.word & 0x00FFFFFE;
        return;
        break;
    case 0x4:
        R4300::g_state.pi_register.pi_cart_addr_reg = R4300::g_state.word & ~1u;
        return;
        break;
    case 0x8:
        R4300::g_state.pi_register.pi_rd_len_reg = R4300::g_state.word;
        DMA::pi_read();
        return;
        break;
    case 0xc:
        R4300::g_state.pi_register.pi_wr_len_reg = R4300::g_state.word;
        DMA::pi_write();
        return;
        break;
    case 0x10:
        if (R4300::g_state.word & 2) clear_pi_interrupt();
        Interrupt::check_interrupt();
        return;
        break;
    case 0x14:
    case 0x18:
    case 0x1c:
    case 0x20:
    case 0x24:
    case 0x28:
    case 0x2c:
    case 0x30:
        *R4300::g_state.memory.readpi[address_low()] = R4300::g_state.word & 0xFF;
        return;
        break;
    }
    *R4300::g_state.memory.readpi[address_low()] = R4300::g_state.word;
}

void write_pib()
{
    switch (address_low())
    {
    case 0x8:
    case 0x9:
    case 0xa:
    case 0xb:
        *((unsigned char *)&R4300::g_state.pi_register.pi_rd_len_reg + ((address_low() & 3) ^ S8)) =
            R4300::g_state.byte;
        DMA::pi_read();
        return;
        break;
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        *((unsigned char *)&R4300::g_state.pi_register.pi_wr_len_reg + ((address_low() & 3) ^ S8)) =
            R4300::g_state.byte;
        DMA::pi_write();
        return;
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        if (R4300::g_state.word) clear_pi_interrupt();
        Interrupt::check_interrupt();
        return;
        break;
    case 0x14:
    case 0x15:
    case 0x16:
    case 0x18:
    case 0x19:
    case 0x1a:
    case 0x1c:
    case 0x1d:
    case 0x1e:
    case 0x20:
    case 0x21:
    case 0x22:
    case 0x24:
    case 0x25:
    case 0x26:
    case 0x28:
    case 0x29:
    case 0x2a:
    case 0x2c:
    case 0x2d:
    case 0x2e:
    case 0x30:
    case 0x31:
    case 0x32:
        return;
        break;
    }
    *((unsigned char *)R4300::g_state.memory.readpi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
}

void write_pih()
{
    switch (address_low())
    {
    case 0x8:
    case 0xa:
        *((uint16_t *)((unsigned char *)&R4300::g_state.pi_register.pi_rd_len_reg + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
        DMA::pi_read();
        return;
        break;
    case 0xc:
    case 0xe:
        *((uint16_t *)((unsigned char *)&R4300::g_state.pi_register.pi_wr_len_reg + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
        DMA::pi_write();
        return;
        break;
    case 0x10:
    case 0x12:
        if (R4300::g_state.word) clear_pi_interrupt();
        Interrupt::check_interrupt();
        return;
        break;
    case 0x16:
    case 0x1a:
    case 0x1e:
    case 0x22:
    case 0x26:
    case 0x2a:
    case 0x2e:
    case 0x32:
        *((uint16_t *)((unsigned char *)R4300::g_state.memory.readpi[address_low() & 0xfffc] +
                       ((address_low() & 3) ^ S16))) = R4300::g_state.hword & 0xFF;
        return;
        break;
    case 0x14:
    case 0x18:
    case 0x1c:
    case 0x20:
    case 0x24:
    case 0x28:
    case 0x2c:
    case 0x30:
        return;
        break;
    }
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readpi[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
}

void write_pid()
{
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.pi_register.pi_dram_addr_reg = (R4300::g_state.dword >> 32) & 0x00FFFFFE;
        R4300::g_state.pi_register.pi_cart_addr_reg = R4300::g_state.dword & ~1u;
        return;
        break;
    case 0x8:
        R4300::g_state.pi_register.pi_rd_len_reg = R4300::g_state.dword >> 32;
        DMA::pi_read();
        R4300::g_state.pi_register.pi_wr_len_reg = R4300::g_state.dword & 0xFFFFFFFF;
        DMA::pi_write();
        return;
        break;
    case 0x10:
        if (R4300::g_state.word) clear_pi_interrupt();
        Interrupt::check_interrupt();
        *R4300::g_state.memory.readpi[address_low() + 4] = R4300::g_state.dword & 0xFF;
        return;
        break;
    case 0x18:
    case 0x20:
    case 0x28:
    case 0x30:
        *R4300::g_state.memory.readpi[address_low()] = (R4300::g_state.dword >> 32) & 0xFF;
        *R4300::g_state.memory.readpi[address_low() + 4] = R4300::g_state.dword & 0xFF;
        return;
        break;
    }
    *R4300::g_state.memory.readpi[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readpi[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
}

void read_ri()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readri[address_low()]);
}

void read_rib()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readri[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_rih()
{
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readri[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_rid()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readri[address_low()]) << 32) |
                             *R4300::g_state.memory.readri[address_low() + 4];
}

void write_ri()
{
    *R4300::g_state.memory.readri[address_low()] = R4300::g_state.word;
}

void write_rib()
{
    *((unsigned char *)R4300::g_state.memory.readri[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) =
        R4300::g_state.byte;
}

void write_rih()
{
    *((uint16_t *)((unsigned char *)R4300::g_state.memory.readri[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = R4300::g_state.hword;
}

void write_rid()
{
    *R4300::g_state.memory.readri[address_low()] = R4300::g_state.dword >> 32;
    *R4300::g_state.memory.readri[address_low() + 4] = R4300::g_state.dword & 0xFFFFFFFF;
}

void read_si()
{
    *R4300::g_state.rdword = *(R4300::g_state.memory.readsi[address_low()]);
}

void read_sib()
{
    *R4300::g_state.rdword =
        *((unsigned char *)R4300::g_state.memory.readsi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_sih()
{
    *R4300::g_state.rdword = *((uint16_t *)((unsigned char *)R4300::g_state.memory.readsi[address_low() & 0xfffc] +
                                            ((address_low() & 3) ^ S16)));
}

void read_sid()
{
    *R4300::g_state.rdword = ((uint64_t)(*R4300::g_state.memory.readsi[address_low()]) << 32) |
                             *R4300::g_state.memory.readsi[address_low() + 4];
}

// NOTE: Writes that would affect a running SI DMA get rejected. (cf.
// https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/rcp/si/si_controller.c#L44-L48)
// This can't affect SM64 and its decomp hacks, which wait for the interrupt of each SI DMA before starting another one.
// Savestates can resume at the write that started the DMA, so it has to be accepted again.
// COMPAT: The status register doesn't report running DMAs. Exposing them could make games that poll it wait longer.
static bool reject_si_write()
{
    constexpr uint32_t status_offset = 0x18;
    constexpr uint32_t status_dma_error = 0x8;
    if (address_low() >= status_offset || R4300::g_state.savestate_resume.skip_dma ||
        Interrupt::get_event(Interrupt::SI_INT) == 0)
        return false;

    R4300::g_state.si_register.si_status |= status_dma_error;
    return true;
}

void write_si()
{
    if (reject_si_write()) return;
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.si_register.si_dram_addr = R4300::g_state.word & si_dram_addr_mask;
        return;
        break;
    case 0x4:
        R4300::g_state.si_register.si_pif_addr_rd64b = R4300::g_state.word;
        DMA::si_read();
        return;
        break;
    case 0x10:
        R4300::g_state.si_register.si_pif_addr_wr64b = R4300::g_state.word;
        DMA::si_write();
        return;
        break;
    case 0x18:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFD;
        R4300::g_state.si_register.si_status &= ~0x1000;
        Interrupt::check_interrupt();
        return;
        break;
    }
}

void write_sib()
{
    if (reject_si_write()) return;
    switch (address_low())
    {
    case 0x0:
    case 0x1:
    case 0x2:
    case 0x3:
        *((unsigned char *)&R4300::g_state.si_register.si_dram_addr + ((address_low() & 3) ^ S8)) = R4300::g_state.byte;
        R4300::g_state.si_register.si_dram_addr &= si_dram_addr_mask;
        return;
        break;
    case 0x4:
    case 0x5:
    case 0x6:
    case 0x7:
        *((unsigned char *)&R4300::g_state.si_register.si_pif_addr_rd64b + ((address_low() & 3) ^ S8)) =
            R4300::g_state.byte;
        DMA::si_read();
        return;
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        *((unsigned char *)&R4300::g_state.si_register.si_pif_addr_wr64b + ((address_low() & 3) ^ S8)) =
            R4300::g_state.byte;
        DMA::si_write();
        return;
        break;
    case 0x18:
    case 0x19:
    case 0x1a:
    case 0x1b:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFD;
        R4300::g_state.si_register.si_status &= ~0x1000;
        Interrupt::check_interrupt();
        return;
        break;
    }
}

void write_sih()
{
    if (reject_si_write()) return;
    switch (address_low())
    {
    case 0x0:
    case 0x2:
        *((uint16_t *)((unsigned char *)&R4300::g_state.si_register.si_dram_addr + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
        R4300::g_state.si_register.si_dram_addr &= si_dram_addr_mask;
        return;
        break;
    case 0x4:
    case 0x6:
        *((uint16_t *)((unsigned char *)&R4300::g_state.si_register.si_pif_addr_rd64b + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
        DMA::si_read();
        return;
        break;
    case 0x10:
    case 0x12:
        *((uint16_t *)((unsigned char *)&R4300::g_state.si_register.si_pif_addr_wr64b + ((address_low() & 3) ^ S16))) =
            R4300::g_state.hword;
        DMA::si_write();
        return;
        break;
    case 0x18:
    case 0x1a:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFD;
        R4300::g_state.si_register.si_status &= ~0x1000;
        Interrupt::check_interrupt();
        return;
        break;
    }
}

void write_sid()
{
    if (reject_si_write()) return;
    switch (address_low())
    {
    case 0x0:
        R4300::g_state.si_register.si_dram_addr = (R4300::g_state.dword >> 32) & si_dram_addr_mask;
        R4300::g_state.si_register.si_pif_addr_rd64b = R4300::g_state.dword & 0xFFFFFFFF;
        DMA::si_read();
        return;
        break;
    case 0x10:
        R4300::g_state.si_register.si_pif_addr_wr64b = R4300::g_state.dword >> 32;
        DMA::si_write();
        return;
        break;
    case 0x18:
        R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFD;
        R4300::g_state.si_register.si_status &= ~0x1000;
        Interrupt::check_interrupt();
        return;
        break;
    }
}

void read_flashram_status()
{
    if (R4300::g_state.flashram_state.use_flashram != -1 && address_low() == 0)
    {
        *R4300::g_state.rdword = FlashRAM::status();
        R4300::g_state.flashram_state.use_flashram = 1;
    }
    else
    {
        g_params->log_error("unknown read in read_flashram_status");
    }
}

void read_flashram_statusb()
{
    g_params->log_error("read_flashram_statusb");
}

void read_flashram_statush()
{
    g_params->log_error("read_flashram_statush");
}

void read_flashram_statusd()
{
    g_params->log_error("read_flashram_statusd");
}

void write_flashram_dummy()
{
}

void write_flashram_dummyb()
{
}

void write_flashram_dummyh()
{
}

void write_flashram_dummyd()
{
}

void write_flashram_command()
{
    if (R4300::g_state.flashram_state.use_flashram != -1 && address_low() == 0)
    {
        FlashRAM::command(R4300::g_state.word);
        R4300::g_state.flashram_state.use_flashram = 1;
    }
    else
    {
        g_params->log_error("unknown write in write_flashram_command");
    }
}

void write_flashram_commandb()
{
    g_params->log_error("write_flashram_commandb");
}

void write_flashram_commandh()
{
    g_params->log_error("write_flashram_commandh");
}

void write_flashram_commandd()
{
    g_params->log_error("write_flashram_commandd");
}

/// Consumes the value of a pending write to the ROM area, if there is one.
static bool take_pending_rom_write()
{
    const bool pending = is_rom_write_pending();
    R4300::g_state.memory.rom_write_pending = false;
    return pending;
}

void read_rom()
{
    if (take_pending_rom_write())
        *R4300::g_state.rdword = R4300::g_state.memory.rom_last_write;
    else
        *R4300::g_state.rdword = *((uint32_t *)(R4300::g_state.rom.data + (R4300::g_state.address & 0x07FFFFFF)));
}

// COMPAT: On hardware, byte and halfword reads from the second halfword of a ROM word return data from the following
// halfword (address + 2). SM64 and its decomp hacks only read the ROM using DMAs and whole words, but binary hacks that
// were only tested on emulators might rely on this.
void read_romb()
{
    if (take_pending_rom_write())
    {
        *R4300::g_state.rdword = (R4300::g_state.memory.rom_last_write >> (8 * (~R4300::g_state.address & 3))) & 0xFF;
        return;
    }
    *R4300::g_state.rdword = *(R4300::g_state.rom.data + ((R4300::g_state.address ^ S8) & 0x07FFFFFF));
}

void read_romh()
{
    if (take_pending_rom_write())
    {
        *R4300::g_state.rdword = (R4300::g_state.memory.rom_last_write >> (8 * (~R4300::g_state.address & 2))) & 0xFFFF;
        return;
    }
    *R4300::g_state.rdword = *((uint16_t *)(R4300::g_state.rom.data + ((R4300::g_state.address ^ S16) & 0x07FFFFFF)));
}

void read_romd()
{
    *R4300::g_state.rdword =
        ((uint64_t)(*((uint32_t *)(R4300::g_state.rom.data + (R4300::g_state.address & 0x07FFFFFF)))) << 32) |
        *((uint32_t *)(R4300::g_state.rom.data + ((R4300::g_state.address + 4) & 0x07FFFFFF)));
}

static void write_rom_word(uint32_t value)
{
    if (is_rom_write_pending()) return;
    R4300::g_state.memory.rom_last_write = value;
    R4300::g_state.memory.rom_write_count = R4300::peek_count();
    R4300::g_state.memory.rom_write_pending = true;
}

void write_rom()
{
    write_rom_word(R4300::g_state.word);
}

void write_romb()
{
    write_rom_word(bus_word(3));
}

void write_romh()
{
    write_rom_word(bus_word(2));
}

void write_romd()
{
    write_rom_word(R4300::g_state.dword >> 32);
}

void read_pif()
{
    *R4300::g_state.rdword =
        std::byteswap(*((uint32_t *)(R4300::g_state.PIF_RAMb + (R4300::g_state.address & 0x7FF) - 0x7C0)));
}

void read_pifb()
{
    *R4300::g_state.rdword = *(R4300::g_state.PIF_RAMb + ((R4300::g_state.address & 0x7FF) - 0x7C0));
}

void read_pifh()
{
    *R4300::g_state.rdword = (*(R4300::g_state.PIF_RAMb + ((R4300::g_state.address & 0x7FF) - 0x7C0)) << 8) |
                             *(R4300::g_state.PIF_RAMb + (((R4300::g_state.address + 1) & 0x7FF) - 0x7C0));
}

void read_pifd()
{
    *R4300::g_state.rdword =
        ((uint64_t)std::byteswap(*((uint32_t *)(R4300::g_state.PIF_RAMb + (R4300::g_state.address & 0x7FF) - 0x7C0)))
            << 32) |
        std::byteswap(*((uint32_t *)(R4300::g_state.PIF_RAMb + ((R4300::g_state.address + 4) & 0x7FF) - 0x7C0)));
}

static bool is_pif_rom_address()
{
    return (R4300::g_state.address & 0x7FF) < 0x7C0;
}

static void write_pif_word(uint32_t value)
{
    if (is_pif_rom_address()) return;
    const uint32_t offset = (R4300::g_state.address & 0x7FC) - 0x7C0;
    *(uint32_t *)(R4300::g_state.PIF_RAMb + offset) = std::byteswap(value);
    if (offset == 0x3C)
    {
        if (R4300::g_state.PIF_RAMb[0x3F] == 0x08)
        {
            R4300::g_state.PIF_RAMb[0x3F] = 0;
            R4300::update_count();
            Interrupt::add_interrupt_event(Interrupt::SI_INT, /*0x100*/ 0x900);
        }
        else
            Pif::update_write();
    }
}

void write_pif()
{
    write_pif_word(R4300::g_state.word);
}

void write_pifb()
{
    write_pif_word(bus_word(3));
}

void write_pifh()
{
    write_pif_word(bus_word(2));
}

void write_pifd()
{
    if (is_pif_rom_address()) return;
    *((uint32_t *)(R4300::g_state.PIF_RAMb + (R4300::g_state.address & 0x7FF) - 0x7C0)) =
        std::byteswap((uint32_t)(R4300::g_state.dword >> 32));
    *((uint32_t *)(R4300::g_state.PIF_RAMb + (R4300::g_state.address & 0x7FF) - 0x7C0)) =
        std::byteswap((uint32_t)(R4300::g_state.dword & 0xFFFFFFFF));
    if ((R4300::g_state.address & 0x7FF) == 0x7F8)
    {
        if (R4300::g_state.PIF_RAMb[0x3F] == 0x08)
        {
            R4300::g_state.PIF_RAMb[0x3F] = 0;
            R4300::update_count();
            Interrupt::add_interrupt_event(Interrupt::SI_INT, /*0x100*/ 0x900);
        }
        else
            Pif::update_write();
    }
}

void read_sc_reg()
{
    *R4300::g_state.rdword = Summercart::read(R4300::g_state.address);
}

void read_sc_regb()
{
    *R4300::g_state.rdword = Summercart::read(R4300::g_state.address) >> ((R4300::g_state.address & 3) << 3) & 0xFF;
}

void read_sc_regh()
{
    *R4300::g_state.rdword = Summercart::read(R4300::g_state.address) >> ((R4300::g_state.address & 2) << 3) & 0xFFFF;
}

void read_sc_regd()
{
    R4300::critical_stop("read_sc_regd not supported by RCP");
}

void write_sc_reg()
{
    Summercart::write(R4300::g_state.address, R4300::g_state.word);
}

void write_sc_regb()
{
    /* necesito la palabra completa pero no lo tengo en el recompilador */
    Summercart::write(R4300::g_state.address, R4300::g_state.byte << ((~R4300::g_state.address & 3) << 3));
}

void write_sc_regh()
{
    Summercart::write(R4300::g_state.address, R4300::g_state.hword << ((~R4300::g_state.address & 2) << 3));
}

void write_sc_regd()
{
    Summercart::write(R4300::g_state.address, R4300::g_state.dword >> 32);
}
} // namespace Core::Memory
