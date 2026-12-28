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
    return static_cast<uint16_t>(g_r4300.address);
}

static const int32_t MemoryMaxCount = 0x10000;

int32_t init_memory()
{
    g_r4300.total_frames = 0;
    g_r4300.lag_count = 0;

    int32_t i;

    // init hash tables
    for (i = 0; i < MemoryMaxCount; i++)
    {
        g_r4300.readmem[i] = read_nomem;
        g_r4300.readmemb[i] = read_nomemb;
        g_r4300.readmemd[i] = read_nomemd;
        g_r4300.readmemh[i] = read_nomemh;
        g_r4300.writemem[i] = write_nomem;
        g_r4300.writememb[i] = write_nomemb;
        g_r4300.writememd[i] = write_nomemd;
        g_r4300.writememh[i] = write_nomemh;
    }

    // init RDRAM
#ifdef MUPEN64RR_ENABLE_DYNAREC
    dynarec_unprotect_all_rdram();
#endif
    for (i = 0; i < (0x800000 / 4); i++) g_r4300.rdram[i] = 0;
    for (i = 0; i < /*0x40*/ 0x80; i++)
    {
        g_r4300.readmem[(0x8000 + i)] = read_rdram;
        g_r4300.readmem[(0xa000 + i)] = read_rdram;
        g_r4300.readmemb[(0x8000 + i)] = read_rdramb;
        g_r4300.readmemb[(0xa000 + i)] = read_rdramb;
        g_r4300.readmemh[(0x8000 + i)] = read_rdramh;
        g_r4300.readmemh[(0xa000 + i)] = read_rdramh;
        g_r4300.readmemd[(0x8000 + i)] = read_rdramd;
        g_r4300.readmemd[(0xa000 + i)] = read_rdramd;
        g_r4300.writemem[(0x8000 + i)] = write_rdram;
        g_r4300.writemem[(0xa000 + i)] = write_rdram;
        g_r4300.writememb[(0x8000 + i)] = write_rdramb;
        g_r4300.writememb[(0xa000 + i)] = write_rdramb;
        g_r4300.writememh[(0x8000 + i)] = write_rdramh;
        g_r4300.writememh[(0xa000 + i)] = write_rdramh;
        g_r4300.writememd[(0x8000 + i)] = write_rdramd;
        g_r4300.writememd[(0xa000 + i)] = write_rdramd;
    }

    for (i = /*0x40*/ 0x80; i < 0x3F0; i++)
    {
        g_r4300.readmem[0x8000 + i] = read_nothing;
        g_r4300.readmem[0xa000 + i] = read_nothing;
        g_r4300.readmemb[0x8000 + i] = read_nothingb;
        g_r4300.readmemb[0xa000 + i] = read_nothingb;
        g_r4300.readmemh[0x8000 + i] = read_nothingh;
        g_r4300.readmemh[0xa000 + i] = read_nothingh;
        g_r4300.readmemd[0x8000 + i] = read_nothingd;
        g_r4300.readmemd[0xa000 + i] = read_nothingd;
        g_r4300.writemem[0x8000 + i] = write_nothing;
        g_r4300.writemem[0xa000 + i] = write_nothing;
        g_r4300.writememb[0x8000 + i] = write_nothingb;
        g_r4300.writememb[0xa000 + i] = write_nothingb;
        g_r4300.writememh[0x8000 + i] = write_nothingh;
        g_r4300.writememh[0xa000 + i] = write_nothingh;
        g_r4300.writememd[0x8000 + i] = write_nothingd;
        g_r4300.writememd[0xa000 + i] = write_nothingd;
    }

    // init RDRAM registers
    g_r4300.readmem[0x83f0] = read_rdramreg;
    g_r4300.readmem[0xa3f0] = read_rdramreg;
    g_r4300.readmemb[0x83f0] = read_rdramregb;
    g_r4300.readmemb[0xa3f0] = read_rdramregb;
    g_r4300.readmemh[0x83f0] = read_rdramregh;
    g_r4300.readmemh[0xa3f0] = read_rdramregh;
    g_r4300.readmemd[0x83f0] = read_rdramregd;
    g_r4300.readmemd[0xa3f0] = read_rdramregd;
    g_r4300.writemem[0x83f0] = write_rdramreg;
    g_r4300.writemem[0xa3f0] = write_rdramreg;
    g_r4300.writememb[0x83f0] = write_rdramregb;
    g_r4300.writememb[0xa3f0] = write_rdramregb;
    g_r4300.writememh[0x83f0] = write_rdramregh;
    g_r4300.writememh[0xa3f0] = write_rdramregh;
    g_r4300.writememd[0x83f0] = write_rdramregd;
    g_r4300.writememd[0xa3f0] = write_rdramregd;
    g_r4300.rdram_register.rdram_config = 0;
    g_r4300.rdram_register.rdram_device_id = 0;
    g_r4300.rdram_register.rdram_delay = 0;
    g_r4300.rdram_register.rdram_mode = 0;
    g_r4300.rdram_register.rdram_ref_interval = 0;
    g_r4300.rdram_register.rdram_ref_row = 0;
    g_r4300.rdram_register.rdram_ras_interval = 0;
    g_r4300.rdram_register.rdram_min_interval = 0;
    g_r4300.rdram_register.rdram_addr_select = 0;
    g_r4300.rdram_register.rdram_device_manuf = 0;
    g_r4300.memory.readrdramreg[0x0] = &g_r4300.rdram_register.rdram_config;
    g_r4300.memory.readrdramreg[0x4] = &g_r4300.rdram_register.rdram_device_id;
    g_r4300.memory.readrdramreg[0x8] = &g_r4300.rdram_register.rdram_delay;
    g_r4300.memory.readrdramreg[0xc] = &g_r4300.rdram_register.rdram_mode;
    g_r4300.memory.readrdramreg[0x10] = &g_r4300.rdram_register.rdram_ref_interval;
    g_r4300.memory.readrdramreg[0x14] = &g_r4300.rdram_register.rdram_ref_row;
    g_r4300.memory.readrdramreg[0x18] = &g_r4300.rdram_register.rdram_ras_interval;
    g_r4300.memory.readrdramreg[0x1c] = &g_r4300.rdram_register.rdram_min_interval;
    g_r4300.memory.readrdramreg[0x20] = &g_r4300.rdram_register.rdram_addr_select;
    g_r4300.memory.readrdramreg[0x24] = &g_r4300.rdram_register.rdram_device_manuf;

    for (i = 0x28; i < MemoryMaxCount; i++) g_r4300.memory.readrdramreg[i] = &g_r4300.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        g_r4300.readmem[0x83f0 + i] = read_nothing;
        g_r4300.readmem[0xa3f0 + i] = read_nothing;
        g_r4300.readmemb[0x83f0 + i] = read_nothingb;
        g_r4300.readmemb[0xa3f0 + i] = read_nothingb;
        g_r4300.readmemh[0x83f0 + i] = read_nothingh;
        g_r4300.readmemh[0xa3f0 + i] = read_nothingh;
        g_r4300.readmemd[0x83f0 + i] = read_nothingd;
        g_r4300.readmemd[0xa3f0 + i] = read_nothingd;
        g_r4300.writemem[0x83f0 + i] = write_nothing;
        g_r4300.writemem[0xa3f0 + i] = write_nothing;
        g_r4300.writememb[0x83f0 + i] = write_nothingb;
        g_r4300.writememb[0xa3f0 + i] = write_nothingb;
        g_r4300.writememh[0x83f0 + i] = write_nothingh;
        g_r4300.writememh[0xa3f0 + i] = write_nothingh;
        g_r4300.writememd[0x83f0 + i] = write_nothingd;
        g_r4300.writememd[0xa3f0 + i] = write_nothingd;
    }

    // init RSP memory
    g_r4300.readmem[0x8400] = read_rsp_mem;
    g_r4300.readmem[0xa400] = read_rsp_mem;
    g_r4300.readmemb[0x8400] = read_rsp_memb;
    g_r4300.readmemb[0xa400] = read_rsp_memb;
    g_r4300.readmemh[0x8400] = read_rsp_memh;
    g_r4300.readmemh[0xa400] = read_rsp_memh;
    g_r4300.readmemd[0x8400] = read_rsp_memd;
    g_r4300.readmemd[0xa400] = read_rsp_memd;
    g_r4300.writemem[0x8400] = write_rsp_mem;
    g_r4300.writemem[0xa400] = write_rsp_mem;
    g_r4300.writememb[0x8400] = write_rsp_memb;
    g_r4300.writememb[0xa400] = write_rsp_memb;
    g_r4300.writememh[0x8400] = write_rsp_memh;
    g_r4300.writememh[0xa400] = write_rsp_memh;
    g_r4300.writememd[0x8400] = write_rsp_memd;
    g_r4300.writememd[0xa400] = write_rsp_memd;
    for (i = 0; i < (0x1000 / 4); i++) g_r4300.SP_DMEM[i] = 0;
    for (i = 0; i < (0x1000 / 4); i++) g_r4300.SP_IMEM[i] = 0;

    for (i = 1; i < 0x4; i++)
    {
        g_r4300.readmem[0x8400 + i] = read_nothing;
        g_r4300.readmem[0xa400 + i] = read_nothing;
        g_r4300.readmemb[0x8400 + i] = read_nothingb;
        g_r4300.readmemb[0xa400 + i] = read_nothingb;
        g_r4300.readmemh[0x8400 + i] = read_nothingh;
        g_r4300.readmemh[0xa400 + i] = read_nothingh;
        g_r4300.readmemd[0x8400 + i] = read_nothingd;
        g_r4300.readmemd[0xa400 + i] = read_nothingd;
        g_r4300.writemem[0x8400 + i] = write_nothing;
        g_r4300.writemem[0xa400 + i] = write_nothing;
        g_r4300.writememb[0x8400 + i] = write_nothingb;
        g_r4300.writememb[0xa400 + i] = write_nothingb;
        g_r4300.writememh[0x8400 + i] = write_nothingh;
        g_r4300.writememh[0xa400 + i] = write_nothingh;
        g_r4300.writememd[0x8400 + i] = write_nothingd;
        g_r4300.writememd[0xa400 + i] = write_nothingd;
    }

    // init RSP registers
    g_r4300.readmem[0x8404] = read_rsp_reg;
    g_r4300.readmem[0xa404] = read_rsp_reg;
    g_r4300.readmemb[0x8404] = read_rsp_regb;
    g_r4300.readmemb[0xa404] = read_rsp_regb;
    g_r4300.readmemh[0x8404] = read_rsp_regh;
    g_r4300.readmemh[0xa404] = read_rsp_regh;
    g_r4300.readmemd[0x8404] = read_rsp_regd;
    g_r4300.readmemd[0xa404] = read_rsp_regd;
    g_r4300.writemem[0x8404] = write_rsp_reg;
    g_r4300.writemem[0xa404] = write_rsp_reg;
    g_r4300.writememb[0x8404] = write_rsp_regb;
    g_r4300.writememb[0xa404] = write_rsp_regb;
    g_r4300.writememh[0x8404] = write_rsp_regh;
    g_r4300.writememh[0xa404] = write_rsp_regh;
    g_r4300.writememd[0x8404] = write_rsp_regd;
    g_r4300.writememd[0xa404] = write_rsp_regd;
    g_r4300.sp_register.sp_mem_addr_reg = 0;
    g_r4300.sp_register.sp_dram_addr_reg = 0;
    g_r4300.sp_register.sp_rd_len_reg = 0;
    g_r4300.sp_register.sp_wr_len_reg = 0;
    g_r4300.sp_register.sp_status_reg = 1;
    g_r4300.sp_register.w_sp_status_reg = 0;
    g_r4300.sp_register.halt = 1;
    g_r4300.sp_register.broke = 0;
    g_r4300.sp_register.dma_busy = 0;
    g_r4300.sp_register.dma_full = 0;
    g_r4300.sp_register.io_full = 0;
    g_r4300.sp_register.single_step = 0;
    g_r4300.sp_register.intr_break = 0;
    g_r4300.sp_register.signal0 = 0;
    g_r4300.sp_register.signal1 = 0;
    g_r4300.sp_register.signal2 = 0;
    g_r4300.sp_register.signal3 = 0;
    g_r4300.sp_register.signal4 = 0;
    g_r4300.sp_register.signal5 = 0;
    g_r4300.sp_register.signal6 = 0;
    g_r4300.sp_register.signal7 = 0;
    g_r4300.sp_register.sp_dma_full_reg = 0;
    g_r4300.sp_register.sp_dma_busy_reg = 0;
    g_r4300.sp_register.sp_semaphore_reg = 0;
    g_r4300.memory.readrspreg[0x0] = &g_r4300.sp_register.sp_mem_addr_reg;
    g_r4300.memory.readrspreg[0x4] = &g_r4300.sp_register.sp_dram_addr_reg;
    g_r4300.memory.readrspreg[0x8] = &g_r4300.sp_register.sp_rd_len_reg;
    g_r4300.memory.readrspreg[0xc] = &g_r4300.sp_register.sp_wr_len_reg;
    g_r4300.memory.readrspreg[0x10] = &g_r4300.sp_register.sp_status_reg;
    g_r4300.memory.readrspreg[0x14] = &g_r4300.sp_register.sp_dma_full_reg;
    g_r4300.memory.readrspreg[0x18] = &g_r4300.sp_register.sp_dma_busy_reg;
    g_r4300.memory.readrspreg[0x1c] = &g_r4300.sp_register.sp_semaphore_reg;

    for (i = 0x20; i < MemoryMaxCount; i++) g_r4300.memory.readrspreg[i] = &g_r4300.memory.unmapped_value;
    for (i = 5; i < 8; i++)
    {
        g_r4300.readmem[0x8400 + i] = read_nothing;
        g_r4300.readmem[0xa400 + i] = read_nothing;
        g_r4300.readmemb[0x8400 + i] = read_nothingb;
        g_r4300.readmemb[0xa400 + i] = read_nothingb;
        g_r4300.readmemh[0x8400 + i] = read_nothingh;
        g_r4300.readmemh[0xa400 + i] = read_nothingh;
        g_r4300.readmemd[0x8400 + i] = read_nothingd;
        g_r4300.readmemd[0xa400 + i] = read_nothingd;
        g_r4300.writemem[0x8400 + i] = write_nothing;
        g_r4300.writemem[0xa400 + i] = write_nothing;
        g_r4300.writememb[0x8400 + i] = write_nothingb;
        g_r4300.writememb[0xa400 + i] = write_nothingb;
        g_r4300.writememh[0x8400 + i] = write_nothingh;
        g_r4300.writememh[0xa400 + i] = write_nothingh;
        g_r4300.writememd[0x8400 + i] = write_nothingd;
        g_r4300.writememd[0xa400 + i] = write_nothingd;
    }

    g_r4300.readmem[0x8408] = read_rsp;
    g_r4300.readmem[0xa408] = read_rsp;
    g_r4300.readmemb[0x8408] = read_rspb;
    g_r4300.readmemb[0xa408] = read_rspb;
    g_r4300.readmemh[0x8408] = read_rsph;
    g_r4300.readmemh[0xa408] = read_rsph;
    g_r4300.readmemd[0x8408] = read_rspd;
    g_r4300.readmemd[0xa408] = read_rspd;
    g_r4300.writemem[0x8408] = write_rsp;
    g_r4300.writemem[0xa408] = write_rsp;
    g_r4300.writememb[0x8408] = write_rspb;
    g_r4300.writememb[0xa408] = write_rspb;
    g_r4300.writememh[0x8408] = write_rsph;
    g_r4300.writememh[0xa408] = write_rsph;
    g_r4300.writememd[0x8408] = write_rspd;
    g_r4300.writememd[0xa408] = write_rspd;
    g_r4300.rsp_register.rsp_pc = 0;
    g_r4300.rsp_register.rsp_ibist = 0;
    g_r4300.memory.readrsp[0x0] = &g_r4300.rsp_register.rsp_pc;
    g_r4300.memory.readrsp[0x4] = &g_r4300.rsp_register.rsp_ibist;

    for (i = 0x8; i < MemoryMaxCount; i++) g_r4300.memory.readrsp[i] = &g_r4300.memory.unmapped_value;
    for (i = 9; i < 0x10; i++)
    {
        g_r4300.readmem[0x8400 + i] = read_nothing;
        g_r4300.readmem[0xa400 + i] = read_nothing;
        g_r4300.readmemb[0x8400 + i] = read_nothingb;
        g_r4300.readmemb[0xa400 + i] = read_nothingb;
        g_r4300.readmemh[0x8400 + i] = read_nothingh;
        g_r4300.readmemh[0xa400 + i] = read_nothingh;
        g_r4300.readmemd[0x8400 + i] = read_nothingd;
        g_r4300.readmemd[0xa400 + i] = read_nothingd;
        g_r4300.writemem[0x8400 + i] = write_nothing;
        g_r4300.writemem[0xa400 + i] = write_nothing;
        g_r4300.writememb[0x8400 + i] = write_nothingb;
        g_r4300.writememb[0xa400 + i] = write_nothingb;
        g_r4300.writememh[0x8400 + i] = write_nothingh;
        g_r4300.writememh[0xa400 + i] = write_nothingh;
        g_r4300.writememd[0x8400 + i] = write_nothingd;
        g_r4300.writememd[0xa400 + i] = write_nothingd;
    }

    // init rdp command registers
    g_r4300.readmem[0x8410] = read_dp;
    g_r4300.readmem[0xa410] = read_dp;
    g_r4300.readmemb[0x8410] = read_dpb;
    g_r4300.readmemb[0xa410] = read_dpb;
    g_r4300.readmemh[0x8410] = read_dph;
    g_r4300.readmemh[0xa410] = read_dph;
    g_r4300.readmemd[0x8410] = read_dpd;
    g_r4300.readmemd[0xa410] = read_dpd;
    g_r4300.writemem[0x8410] = write_dp;
    g_r4300.writemem[0xa410] = write_dp;
    g_r4300.writememb[0x8410] = write_dpb;
    g_r4300.writememb[0xa410] = write_dpb;
    g_r4300.writememh[0x8410] = write_dph;
    g_r4300.writememh[0xa410] = write_dph;
    g_r4300.writememd[0x8410] = write_dpd;
    g_r4300.writememd[0xa410] = write_dpd;
    g_r4300.dpc_register.dpc_start = 0;
    g_r4300.dpc_register.dpc_end = 0;
    g_r4300.dpc_register.dpc_current = 0;
    g_r4300.dpc_register.w_dpc_status = 0;
    g_r4300.dpc_register.dpc_status = 0;
    g_r4300.dpc_register.xbus_dmem_dma = 0;
    g_r4300.dpc_register.freeze = 0;
    g_r4300.dpc_register.flush = 0;
    g_r4300.dpc_register.start_glck = 0;
    g_r4300.dpc_register.tmem_busy = 0;
    g_r4300.dpc_register.pipe_busy = 0;
    g_r4300.dpc_register.cmd_busy = 0;
    g_r4300.dpc_register.cbuf_busy = 0;
    g_r4300.dpc_register.dma_busy = 0;
    g_r4300.dpc_register.end_valid = 0;
    g_r4300.dpc_register.start_valid = 0;
    g_r4300.dpc_register.dpc_clock = 0;
    g_r4300.dpc_register.dpc_bufbusy = 0;
    g_r4300.dpc_register.dpc_pipebusy = 0;
    g_r4300.dpc_register.dpc_tmem = 0;
    g_r4300.memory.readdp[0x0] = &g_r4300.dpc_register.dpc_start;
    g_r4300.memory.readdp[0x4] = &g_r4300.dpc_register.dpc_end;
    g_r4300.memory.readdp[0x8] = &g_r4300.dpc_register.dpc_current;
    g_r4300.memory.readdp[0xc] = &g_r4300.dpc_register.dpc_status;
    g_r4300.memory.readdp[0x10] = &g_r4300.dpc_register.dpc_clock;
    g_r4300.memory.readdp[0x14] = &g_r4300.dpc_register.dpc_bufbusy;
    g_r4300.memory.readdp[0x18] = &g_r4300.dpc_register.dpc_pipebusy;
    g_r4300.memory.readdp[0x1c] = &g_r4300.dpc_register.dpc_tmem;

    for (i = 0x20; i < MemoryMaxCount; i++) g_r4300.memory.readdp[i] = &g_r4300.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        g_r4300.readmem[0x8410 + i] = read_nothing;
        g_r4300.readmem[0xa410 + i] = read_nothing;
        g_r4300.readmemb[0x8410 + i] = read_nothingb;
        g_r4300.readmemb[0xa410 + i] = read_nothingb;
        g_r4300.readmemh[0x8410 + i] = read_nothingh;
        g_r4300.readmemh[0xa410 + i] = read_nothingh;
        g_r4300.readmemd[0x8410 + i] = read_nothingd;
        g_r4300.readmemd[0xa410 + i] = read_nothingd;
        g_r4300.writemem[0x8410 + i] = write_nothing;
        g_r4300.writemem[0xa410 + i] = write_nothing;
        g_r4300.writememb[0x8410 + i] = write_nothingb;
        g_r4300.writememb[0xa410 + i] = write_nothingb;
        g_r4300.writememh[0x8410 + i] = write_nothingh;
        g_r4300.writememh[0xa410 + i] = write_nothingh;
        g_r4300.writememd[0x8410 + i] = write_nothingd;
        g_r4300.writememd[0xa410 + i] = write_nothingd;
    }

    // init rsp span registers
    g_r4300.readmem[0x8420] = read_dps;
    g_r4300.readmem[0xa420] = read_dps;
    g_r4300.readmemb[0x8420] = read_dpsb;
    g_r4300.readmemb[0xa420] = read_dpsb;
    g_r4300.readmemh[0x8420] = read_dpsh;
    g_r4300.readmemh[0xa420] = read_dpsh;
    g_r4300.readmemd[0x8420] = read_dpsd;
    g_r4300.readmemd[0xa420] = read_dpsd;
    g_r4300.writemem[0x8420] = write_dps;
    g_r4300.writemem[0xa420] = write_dps;
    g_r4300.writememb[0x8420] = write_dpsb;
    g_r4300.writememb[0xa420] = write_dpsb;
    g_r4300.writememh[0x8420] = write_dpsh;
    g_r4300.writememh[0xa420] = write_dpsh;
    g_r4300.writememd[0x8420] = write_dpsd;
    g_r4300.writememd[0xa420] = write_dpsd;
    g_r4300.dps_register.dps_tbist = 0;
    g_r4300.dps_register.dps_test_mode = 0;
    g_r4300.dps_register.dps_buftest_addr = 0;
    g_r4300.dps_register.dps_buftest_data = 0;
    g_r4300.memory.readdps[0x0] = &g_r4300.dps_register.dps_tbist;
    g_r4300.memory.readdps[0x4] = &g_r4300.dps_register.dps_test_mode;
    g_r4300.memory.readdps[0x8] = &g_r4300.dps_register.dps_buftest_addr;
    g_r4300.memory.readdps[0xc] = &g_r4300.dps_register.dps_buftest_data;

    for (i = 0x10; i < MemoryMaxCount; i++) g_r4300.memory.readdps[i] = &g_r4300.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        g_r4300.readmem[0x8420 + i] = read_nothing;
        g_r4300.readmem[0xa420 + i] = read_nothing;
        g_r4300.readmemb[0x8420 + i] = read_nothingb;
        g_r4300.readmemb[0xa420 + i] = read_nothingb;
        g_r4300.readmemh[0x8420 + i] = read_nothingh;
        g_r4300.readmemh[0xa420 + i] = read_nothingh;
        g_r4300.readmemd[0x8420 + i] = read_nothingd;
        g_r4300.readmemd[0xa420 + i] = read_nothingd;
        g_r4300.writemem[0x8420 + i] = write_nothing;
        g_r4300.writemem[0xa420 + i] = write_nothing;
        g_r4300.writememb[0x8420 + i] = write_nothingb;
        g_r4300.writememb[0xa420 + i] = write_nothingb;
        g_r4300.writememh[0x8420 + i] = write_nothingh;
        g_r4300.writememh[0xa420 + i] = write_nothingh;
        g_r4300.writememd[0x8420 + i] = write_nothingd;
        g_r4300.writememd[0xa420 + i] = write_nothingd;
    }

    // init mips registers
    g_r4300.readmem[0xa830] = read_mi;
    g_r4300.readmem[0xa430] = read_mi;
    g_r4300.readmemb[0xa830] = read_mib;
    g_r4300.readmemb[0xa430] = read_mib;
    g_r4300.readmemh[0xa830] = read_mih;
    g_r4300.readmemh[0xa430] = read_mih;
    g_r4300.readmemd[0xa830] = read_mid;
    g_r4300.readmemd[0xa430] = read_mid;
    g_r4300.writemem[0x8430] = write_mi;
    g_r4300.writemem[0xa430] = write_mi;
    g_r4300.writememb[0x8430] = write_mib;
    g_r4300.writememb[0xa430] = write_mib;
    g_r4300.writememh[0x8430] = write_mih;
    g_r4300.writememh[0xa430] = write_mih;
    g_r4300.writememd[0x8430] = write_mid;
    g_r4300.writememd[0xa430] = write_mid;
    g_r4300.MI_register.w_mi_init_mode_reg = 0;
    g_r4300.MI_register.mi_init_mode_reg = 0;
    g_r4300.MI_register.init_length = 0;
    g_r4300.MI_register.init_mode = 0;
    g_r4300.MI_register.ebus_test_mode = 0;
    g_r4300.MI_register.RDRAM_reg_mode = 0;
    g_r4300.MI_register.mi_version_reg = 0x02020102;
    g_r4300.MI_register.mi_intr_reg = 0;
    g_r4300.MI_register.w_mi_intr_mask_reg = 0;
    g_r4300.MI_register.mi_intr_mask_reg = 0;
    g_r4300.MI_register.SP_intr_mask = 0;
    g_r4300.MI_register.SI_intr_mask = 0;
    g_r4300.MI_register.AI_intr_mask = 0;
    g_r4300.MI_register.VI_intr_mask = 0;
    g_r4300.MI_register.PI_intr_mask = 0;
    g_r4300.MI_register.DP_intr_mask = 0;
    g_r4300.memory.readmi[0x0] = &g_r4300.MI_register.mi_init_mode_reg;
    g_r4300.memory.readmi[0x4] = &g_r4300.MI_register.mi_version_reg;
    g_r4300.memory.readmi[0x8] = &g_r4300.MI_register.mi_intr_reg;
    g_r4300.memory.readmi[0xc] = &g_r4300.MI_register.mi_intr_mask_reg;

    for (i = 0x10; i < MemoryMaxCount; i++) g_r4300.memory.readmi[i] = &g_r4300.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        g_r4300.readmem[0x8430 + i] = read_nothing;
        g_r4300.readmem[0xa430 + i] = read_nothing;
        g_r4300.readmemb[0x8430 + i] = read_nothingb;
        g_r4300.readmemb[0xa430 + i] = read_nothingb;
        g_r4300.readmemh[0x8430 + i] = read_nothingh;
        g_r4300.readmemh[0xa430 + i] = read_nothingh;
        g_r4300.readmemd[0x8430 + i] = read_nothingd;
        g_r4300.readmemd[0xa430 + i] = read_nothingd;
        g_r4300.writemem[0x8430 + i] = write_nothing;
        g_r4300.writemem[0xa430 + i] = write_nothing;
        g_r4300.writememb[0x8430 + i] = write_nothingb;
        g_r4300.writememb[0xa430 + i] = write_nothingb;
        g_r4300.writememh[0x8430 + i] = write_nothingh;
        g_r4300.writememh[0xa430 + i] = write_nothingh;
        g_r4300.writememd[0x8430 + i] = write_nothingd;
        g_r4300.writememd[0xa430 + i] = write_nothingd;
    }

    // init VI registers
    g_r4300.readmem[0x8440] = read_vi;
    g_r4300.readmem[0xa440] = read_vi;
    g_r4300.readmemb[0x8440] = read_vib;
    g_r4300.readmemb[0xa440] = read_vib;
    g_r4300.readmemh[0x8440] = read_vih;
    g_r4300.readmemh[0xa440] = read_vih;
    g_r4300.readmemd[0x8440] = read_vid;
    g_r4300.readmemd[0xa440] = read_vid;
    g_r4300.writemem[0x8440] = write_vi;
    g_r4300.writemem[0xa440] = write_vi;
    g_r4300.writememb[0x8440] = write_vib;
    g_r4300.writememb[0xa440] = write_vib;
    g_r4300.writememh[0x8440] = write_vih;
    g_r4300.writememh[0xa440] = write_vih;
    g_r4300.writememd[0x8440] = write_vid;
    g_r4300.writememd[0xa440] = write_vid;
    g_r4300.vi_register.vi_status = 0;
    g_r4300.vi_register.vi_origin = 0;
    g_r4300.vi_register.vi_width = 0;
    g_r4300.vi_register.vi_v_intr = 0;
    g_r4300.vi_register.vi_current = 0;
    g_r4300.vi_register.vi_burst = 0;
    g_r4300.vi_register.vi_v_sync = 0;
    g_r4300.vi_register.vi_h_sync = 0;
    g_r4300.vi_register.vi_leap = 0;
    g_r4300.vi_register.vi_h_start = 0;
    g_r4300.vi_register.vi_v_start = 0;
    g_r4300.vi_register.vi_v_burst = 0;
    g_r4300.vi_register.vi_x_scale = 0;
    g_r4300.vi_register.vi_y_scale = 0;
    g_r4300.memory.readvi[0x0] = &g_r4300.vi_register.vi_status;
    g_r4300.memory.readvi[0x4] = &g_r4300.vi_register.vi_origin;
    g_r4300.memory.readvi[0x8] = &g_r4300.vi_register.vi_width;
    g_r4300.memory.readvi[0xc] = &g_r4300.vi_register.vi_v_intr;
    g_r4300.memory.readvi[0x10] = &g_r4300.vi_register.vi_current;
    g_r4300.memory.readvi[0x14] = &g_r4300.vi_register.vi_burst;
    g_r4300.memory.readvi[0x18] = &g_r4300.vi_register.vi_v_sync;
    g_r4300.memory.readvi[0x1c] = &g_r4300.vi_register.vi_h_sync;
    g_r4300.memory.readvi[0x20] = &g_r4300.vi_register.vi_leap;
    g_r4300.memory.readvi[0x24] = &g_r4300.vi_register.vi_h_start;
    g_r4300.memory.readvi[0x28] = &g_r4300.vi_register.vi_v_start;
    g_r4300.memory.readvi[0x2c] = &g_r4300.vi_register.vi_v_burst;
    g_r4300.memory.readvi[0x30] = &g_r4300.vi_register.vi_x_scale;
    g_r4300.memory.readvi[0x34] = &g_r4300.vi_register.vi_y_scale;

    for (i = 0x38; i < MemoryMaxCount; i++) g_r4300.memory.readvi[i] = &g_r4300.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        g_r4300.readmem[0x8440 + i] = read_nothing;
        g_r4300.readmem[0xa440 + i] = read_nothing;
        g_r4300.readmemb[0x8440 + i] = read_nothingb;
        g_r4300.readmemb[0xa440 + i] = read_nothingb;
        g_r4300.readmemh[0x8440 + i] = read_nothingh;
        g_r4300.readmemh[0xa440 + i] = read_nothingh;
        g_r4300.readmemd[0x8440 + i] = read_nothingd;
        g_r4300.readmemd[0xa440 + i] = read_nothingd;
        g_r4300.writemem[0x8440 + i] = write_nothing;
        g_r4300.writemem[0xa440 + i] = write_nothing;
        g_r4300.writememb[0x8440 + i] = write_nothingb;
        g_r4300.writememb[0xa440 + i] = write_nothingb;
        g_r4300.writememh[0x8440 + i] = write_nothingh;
        g_r4300.writememh[0xa440 + i] = write_nothingh;
        g_r4300.writememd[0x8440 + i] = write_nothingd;
        g_r4300.writememd[0xa440 + i] = write_nothingd;
    }

    // init AI registers
    g_r4300.readmem[0x8450] = read_ai;
    g_r4300.readmem[0xa450] = read_ai;
    g_r4300.readmemb[0x8450] = read_aib;
    g_r4300.readmemb[0xa450] = read_aib;
    g_r4300.readmemh[0x8450] = read_aih;
    g_r4300.readmemh[0xa450] = read_aih;
    g_r4300.readmemd[0x8450] = read_aid;
    g_r4300.readmemd[0xa450] = read_aid;
    g_r4300.writemem[0x8450] = write_ai;
    g_r4300.writemem[0xa450] = write_ai;
    g_r4300.writememb[0x8450] = write_aib;
    g_r4300.writememb[0xa450] = write_aib;
    g_r4300.writememh[0x8450] = write_aih;
    g_r4300.writememh[0xa450] = write_aih;
    g_r4300.writememd[0x8450] = write_aid;
    g_r4300.writememd[0xa450] = write_aid;
    g_r4300.ai_register.ai_dram_addr = 0;
    g_r4300.ai_register.ai_len = 0;
    g_r4300.ai_register.ai_control = 0;
    g_r4300.ai_register.ai_status = 0;
    g_r4300.ai_register.ai_dacrate = 0;
    g_r4300.ai_register.ai_bitrate = 0;
    g_r4300.ai_register.next_delay = 0;
    g_r4300.ai_register.next_len = 0;
    g_r4300.ai_register.current_delay = 0;
    g_r4300.ai_register.current_len = 0;
    g_r4300.memory.readai[0x0] = &g_r4300.ai_register.ai_dram_addr;
    g_r4300.memory.readai[0x4] = &g_r4300.ai_register.ai_len;
    g_r4300.memory.readai[0x8] = &g_r4300.ai_register.ai_control;
    g_r4300.memory.readai[0xc] = &g_r4300.ai_register.ai_status;
    g_r4300.memory.readai[0x10] = &g_r4300.ai_register.ai_dacrate;
    g_r4300.memory.readai[0x14] = &g_r4300.ai_register.ai_bitrate;

    for (i = 0x18; i < MemoryMaxCount; i++) g_r4300.memory.readai[i] = &g_r4300.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        g_r4300.readmem[0x8450 + i] = read_nothing;
        g_r4300.readmem[0xa450 + i] = read_nothing;
        g_r4300.readmemb[0x8450 + i] = read_nothingb;
        g_r4300.readmemb[0xa450 + i] = read_nothingb;
        g_r4300.readmemh[0x8450 + i] = read_nothingh;
        g_r4300.readmemh[0xa450 + i] = read_nothingh;
        g_r4300.readmemd[0x8450 + i] = read_nothingd;
        g_r4300.readmemd[0xa450 + i] = read_nothingd;
        g_r4300.writemem[0x8450 + i] = write_nothing;
        g_r4300.writemem[0xa450 + i] = write_nothing;
        g_r4300.writememb[0x8450 + i] = write_nothingb;
        g_r4300.writememb[0xa450 + i] = write_nothingb;
        g_r4300.writememh[0x8450 + i] = write_nothingh;
        g_r4300.writememh[0xa450 + i] = write_nothingh;
        g_r4300.writememd[0x8450 + i] = write_nothingd;
        g_r4300.writememd[0xa450 + i] = write_nothingd;
    }

    // init PI registers
    g_r4300.readmem[0x8460] = read_pi;
    g_r4300.readmem[0xa460] = read_pi;
    g_r4300.readmemb[0x8460] = read_pib;
    g_r4300.readmemb[0xa460] = read_pib;
    g_r4300.readmemh[0x8460] = read_pih;
    g_r4300.readmemh[0xa460] = read_pih;
    g_r4300.readmemd[0x8460] = read_pid;
    g_r4300.readmemd[0xa460] = read_pid;
    g_r4300.writemem[0x8460] = write_pi;
    g_r4300.writemem[0xa460] = write_pi;
    g_r4300.writememb[0x8460] = write_pib;
    g_r4300.writememb[0xa460] = write_pib;
    g_r4300.writememh[0x8460] = write_pih;
    g_r4300.writememh[0xa460] = write_pih;
    g_r4300.writememd[0x8460] = write_pid;
    g_r4300.writememd[0xa460] = write_pid;
    g_r4300.pi_register.pi_dram_addr_reg = 0;
    g_r4300.pi_register.pi_cart_addr_reg = 0;
    g_r4300.pi_register.pi_rd_len_reg = 0;
    g_r4300.pi_register.pi_wr_len_reg = 0;
    g_r4300.pi_register.read_pi_status_reg = 0;
    g_r4300.pi_register.pi_bsd_dom1_lat_reg = 0;
    g_r4300.pi_register.pi_bsd_dom1_pwd_reg = 0;
    g_r4300.pi_register.pi_bsd_dom1_pgs_reg = 0;
    g_r4300.pi_register.pi_bsd_dom1_rls_reg = 0;
    g_r4300.pi_register.pi_bsd_dom2_lat_reg = 0;
    g_r4300.pi_register.pi_bsd_dom2_pwd_reg = 0;
    g_r4300.pi_register.pi_bsd_dom2_pgs_reg = 0;
    g_r4300.pi_register.pi_bsd_dom2_rls_reg = 0;
    g_r4300.memory.readpi[0x0] = &g_r4300.pi_register.pi_dram_addr_reg;
    g_r4300.memory.readpi[0x4] = &g_r4300.pi_register.pi_cart_addr_reg;
    g_r4300.memory.readpi[0x8] = &g_r4300.pi_register.pi_rd_len_reg;
    g_r4300.memory.readpi[0xc] = &g_r4300.pi_register.pi_wr_len_reg;
    g_r4300.memory.readpi[0x10] = &g_r4300.pi_register.read_pi_status_reg;
    g_r4300.memory.readpi[0x14] = &g_r4300.pi_register.pi_bsd_dom1_lat_reg;
    g_r4300.memory.readpi[0x18] = &g_r4300.pi_register.pi_bsd_dom1_pwd_reg;
    g_r4300.memory.readpi[0x1c] = &g_r4300.pi_register.pi_bsd_dom1_pgs_reg;
    g_r4300.memory.readpi[0x20] = &g_r4300.pi_register.pi_bsd_dom1_rls_reg;
    g_r4300.memory.readpi[0x24] = &g_r4300.pi_register.pi_bsd_dom2_lat_reg;
    g_r4300.memory.readpi[0x28] = &g_r4300.pi_register.pi_bsd_dom2_pwd_reg;
    g_r4300.memory.readpi[0x2c] = &g_r4300.pi_register.pi_bsd_dom2_pgs_reg;
    g_r4300.memory.readpi[0x30] = &g_r4300.pi_register.pi_bsd_dom2_rls_reg;

    for (i = 0x34; i < MemoryMaxCount; i++) g_r4300.memory.readpi[i] = &g_r4300.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        g_r4300.readmem[0x8460 + i] = read_nothing;
        g_r4300.readmem[0xa460 + i] = read_nothing;
        g_r4300.readmemb[0x8460 + i] = read_nothingb;
        g_r4300.readmemb[0xa460 + i] = read_nothingb;
        g_r4300.readmemh[0x8460 + i] = read_nothingh;
        g_r4300.readmemh[0xa460 + i] = read_nothingh;
        g_r4300.readmemd[0x8460 + i] = read_nothingd;
        g_r4300.readmemd[0xa460 + i] = read_nothingd;
        g_r4300.writemem[0x8460 + i] = write_nothing;
        g_r4300.writemem[0xa460 + i] = write_nothing;
        g_r4300.writememb[0x8460 + i] = write_nothingb;
        g_r4300.writememb[0xa460 + i] = write_nothingb;
        g_r4300.writememh[0x8460 + i] = write_nothingh;
        g_r4300.writememh[0xa460 + i] = write_nothingh;
        g_r4300.writememd[0x8460 + i] = write_nothingd;
        g_r4300.writememd[0xa460 + i] = write_nothingd;
    }

    // init RI registers
    g_r4300.readmem[0x8470] = read_ri;
    g_r4300.readmem[0xa470] = read_ri;
    g_r4300.readmemb[0x8470] = read_rib;
    g_r4300.readmemb[0xa470] = read_rib;
    g_r4300.readmemh[0x8470] = read_rih;
    g_r4300.readmemh[0xa470] = read_rih;
    g_r4300.readmemd[0x8470] = read_rid;
    g_r4300.readmemd[0xa470] = read_rid;
    g_r4300.writemem[0x8470] = write_ri;
    g_r4300.writemem[0xa470] = write_ri;
    g_r4300.writememb[0x8470] = write_rib;
    g_r4300.writememb[0xa470] = write_rib;
    g_r4300.writememh[0x8470] = write_rih;
    g_r4300.writememh[0xa470] = write_rih;
    g_r4300.writememd[0x8470] = write_rid;
    g_r4300.writememd[0xa470] = write_rid;
    g_r4300.ri_register.ri_mode = 0;
    g_r4300.ri_register.ri_config = 0;
    g_r4300.ri_register.ri_select = 0x14;
    g_r4300.ri_register.ri_current_load = 0;
    g_r4300.ri_register.ri_refresh = 0;
    g_r4300.ri_register.ri_latency = 0;
    g_r4300.ri_register.ri_error = 0;
    g_r4300.ri_register.ri_werror = 0;
    g_r4300.memory.readri[0x0] = &g_r4300.ri_register.ri_mode;
    g_r4300.memory.readri[0x4] = &g_r4300.ri_register.ri_config;
    g_r4300.memory.readri[0x8] = &g_r4300.ri_register.ri_current_load;
    g_r4300.memory.readri[0xc] = &g_r4300.ri_register.ri_select;
    g_r4300.memory.readri[0x10] = &g_r4300.ri_register.ri_refresh;
    g_r4300.memory.readri[0x14] = &g_r4300.ri_register.ri_latency;
    g_r4300.memory.readri[0x18] = &g_r4300.ri_register.ri_error;
    g_r4300.memory.readri[0x1c] = &g_r4300.ri_register.ri_werror;

    for (i = 0x20; i < MemoryMaxCount; i++) g_r4300.memory.readri[i] = &g_r4300.memory.unmapped_value;
    for (i = 1; i < 0x10; i++)
    {
        g_r4300.readmem[0x8470 + i] = read_nothing;
        g_r4300.readmem[0xa470 + i] = read_nothing;
        g_r4300.readmemb[0x8470 + i] = read_nothingb;
        g_r4300.readmemb[0xa470 + i] = read_nothingb;
        g_r4300.readmemh[0x8470 + i] = read_nothingh;
        g_r4300.readmemh[0xa470 + i] = read_nothingh;
        g_r4300.readmemd[0x8470 + i] = read_nothingd;
        g_r4300.readmemd[0xa470 + i] = read_nothingd;
        g_r4300.writemem[0x8470 + i] = write_nothing;
        g_r4300.writemem[0xa470 + i] = write_nothing;
        g_r4300.writememb[0x8470 + i] = write_nothingb;
        g_r4300.writememb[0xa470 + i] = write_nothingb;
        g_r4300.writememh[0x8470 + i] = write_nothingh;
        g_r4300.writememh[0xa470 + i] = write_nothingh;
        g_r4300.writememd[0x8470 + i] = write_nothingd;
        g_r4300.writememd[0xa470 + i] = write_nothingd;
    }

    // init SI registers
    g_r4300.readmem[0x8480] = read_si;
    g_r4300.readmem[0xa480] = read_si;
    g_r4300.readmemb[0x8480] = read_sib;
    g_r4300.readmemb[0xa480] = read_sib;
    g_r4300.readmemh[0x8480] = read_sih;
    g_r4300.readmemh[0xa480] = read_sih;
    g_r4300.readmemd[0x8480] = read_sid;
    g_r4300.readmemd[0xa480] = read_sid;
    g_r4300.writemem[0x8480] = write_si;
    g_r4300.writemem[0xa480] = write_si;
    g_r4300.writememb[0x8480] = write_sib;
    g_r4300.writememb[0xa480] = write_sib;
    g_r4300.writememh[0x8480] = write_sih;
    g_r4300.writememh[0xa480] = write_sih;
    g_r4300.writememd[0x8480] = write_sid;
    g_r4300.writememd[0xa480] = write_sid;
    g_r4300.si_register.si_dram_addr = 0;
    g_r4300.si_register.si_pif_addr_rd64b = 0;
    g_r4300.si_register.si_pif_addr_wr64b = 0;
    g_r4300.si_register.si_status = 0;
    g_r4300.memory.readsi[0x0] = &g_r4300.si_register.si_dram_addr;
    g_r4300.memory.readsi[0x4] = &g_r4300.si_register.si_pif_addr_rd64b;
    g_r4300.memory.readsi[0x8] = &g_r4300.memory.unmapped_value;
    g_r4300.memory.readsi[0x10] = &g_r4300.si_register.si_pif_addr_wr64b;
    g_r4300.memory.readsi[0x14] = &g_r4300.memory.unmapped_value;
    g_r4300.memory.readsi[0x18] = &g_r4300.si_register.si_status;

    for (i = 0x1c; i < MemoryMaxCount; i++) g_r4300.memory.readsi[i] = &g_r4300.memory.unmapped_value;
    for (i = 0x481; i < 0x800; i++)
    {
        g_r4300.readmem[0x8000 + i] = read_nothing;
        g_r4300.readmem[0xa000 + i] = read_nothing;
        g_r4300.readmemb[0x8000 + i] = read_nothingb;
        g_r4300.readmemb[0xa000 + i] = read_nothingb;
        g_r4300.readmemh[0x8000 + i] = read_nothingh;
        g_r4300.readmemh[0xa000 + i] = read_nothingh;
        g_r4300.readmemd[0x8000 + i] = read_nothingd;
        g_r4300.readmemd[0xa000 + i] = read_nothingd;
        g_r4300.writemem[0x8000 + i] = write_nothing;
        g_r4300.writemem[0xa000 + i] = write_nothing;
        g_r4300.writememb[0x8000 + i] = write_nothingb;
        g_r4300.writememb[0xa000 + i] = write_nothingb;
        g_r4300.writememh[0x8000 + i] = write_nothingh;
        g_r4300.writememh[0xa000 + i] = write_nothingh;
        g_r4300.writememd[0x8000 + i] = write_nothingd;
        g_r4300.writememd[0xa000 + i] = write_nothingd;
    }

    // init flashram / sram
    g_r4300.readmem[0x8800] = read_flashram_status;
    g_r4300.readmem[0xa800] = read_flashram_status;
    g_r4300.readmemb[0x8800] = read_flashram_statusb;
    g_r4300.readmemb[0xa800] = read_flashram_statusb;
    g_r4300.readmemh[0x8800] = read_flashram_statush;
    g_r4300.readmemh[0xa800] = read_flashram_statush;
    g_r4300.readmemd[0x8800] = read_flashram_statusd;
    g_r4300.readmemd[0xa800] = read_flashram_statusd;
    g_r4300.writemem[0x8800] = write_flashram_dummy;
    g_r4300.writemem[0xa800] = write_flashram_dummy;
    g_r4300.writememb[0x8800] = write_flashram_dummyb;
    g_r4300.writememb[0xa800] = write_flashram_dummyb;
    g_r4300.writememh[0x8800] = write_flashram_dummyh;
    g_r4300.writememh[0xa800] = write_flashram_dummyh;
    g_r4300.writememd[0x8800] = write_flashram_dummyd;
    g_r4300.writememd[0xa800] = write_flashram_dummyd;
    g_r4300.readmem[0x8801] = read_nothing;
    g_r4300.readmem[0xa801] = read_nothing;
    g_r4300.readmemb[0x8801] = read_nothingb;
    g_r4300.readmemb[0xa801] = read_nothingb;
    g_r4300.readmemh[0x8801] = read_nothingh;
    g_r4300.readmemh[0xa801] = read_nothingh;
    g_r4300.readmemd[0x8801] = read_nothingd;
    g_r4300.readmemd[0xa801] = read_nothingd;
    g_r4300.writemem[0x8801] = write_flashram_command;
    g_r4300.writemem[0xa801] = write_flashram_command;
    g_r4300.writememb[0x8801] = write_flashram_commandb;
    g_r4300.writememb[0xa801] = write_flashram_commandb;
    g_r4300.writememh[0x8801] = write_flashram_commandh;
    g_r4300.writememh[0xa801] = write_flashram_commandh;
    g_r4300.writememd[0x8801] = write_flashram_commandd;
    g_r4300.writememd[0xa801] = write_flashram_commandd;

    for (i = 0x802; i < 0x1000; i++)
    {
        g_r4300.readmem[0x8000 + i] = read_nothing;
        g_r4300.readmem[0xa000 + i] = read_nothing;
        g_r4300.readmemb[0x8000 + i] = read_nothingb;
        g_r4300.readmemb[0xa000 + i] = read_nothingb;
        g_r4300.readmemh[0x8000 + i] = read_nothingh;
        g_r4300.readmemh[0xa000 + i] = read_nothingh;
        g_r4300.readmemd[0x8000 + i] = read_nothingd;
        g_r4300.readmemd[0xa000 + i] = read_nothingd;
        g_r4300.writemem[0x8000 + i] = write_nothing;
        g_r4300.writemem[0xa000 + i] = write_nothing;
        g_r4300.writememb[0x8000 + i] = write_nothingb;
        g_r4300.writememb[0xa000 + i] = write_nothingb;
        g_r4300.writememh[0x8000 + i] = write_nothingh;
        g_r4300.writememh[0xa000 + i] = write_nothingh;
        g_r4300.writememd[0x8000 + i] = write_nothingd;
        g_r4300.writememd[0xa000 + i] = write_nothingd;
    }

    // init rom area
    for (i = 0; i < (g_r4300.rom.size >> 16); i++)
    {
        g_r4300.readmem[0x9000 + i] = read_rom;
        g_r4300.readmem[0xb000 + i] = read_rom;
        g_r4300.readmemb[0x9000 + i] = read_romb;
        g_r4300.readmemb[0xb000 + i] = read_romb;
        g_r4300.readmemh[0x9000 + i] = read_romh;
        g_r4300.readmemh[0xb000 + i] = read_romh;
        g_r4300.readmemd[0x9000 + i] = read_romd;
        g_r4300.readmemd[0xb000 + i] = read_romd;
        g_r4300.writemem[0x9000 + i] = write_nothing;
        g_r4300.writemem[0xb000 + i] = write_rom;
        g_r4300.writememb[0x9000 + i] = write_nothingb;
        g_r4300.writememb[0xb000 + i] = write_nothingb;
        g_r4300.writememh[0x9000 + i] = write_nothingh;
        g_r4300.writememh[0xb000 + i] = write_nothingh;
        g_r4300.writememd[0x9000 + i] = write_nothingd;
        g_r4300.writememd[0xb000 + i] = write_nothingd;
    }
    for (i = (g_r4300.rom.size >> 16); i < 0xfc0; i++)
    {
        g_r4300.readmem[0x9000 + i] = read_nothing;
        g_r4300.readmem[0xb000 + i] = read_nothing;
        g_r4300.readmemb[0x9000 + i] = read_nothingb;
        g_r4300.readmemb[0xb000 + i] = read_nothingb;
        g_r4300.readmemh[0x9000 + i] = read_nothingh;
        g_r4300.readmemh[0xb000 + i] = read_nothingh;
        g_r4300.readmemd[0x9000 + i] = read_nothingd;
        g_r4300.readmemd[0xb000 + i] = read_nothingd;
        g_r4300.writemem[0x9000 + i] = write_nothing;
        g_r4300.writemem[0xb000 + i] = write_nothing;
        g_r4300.writememb[0x9000 + i] = write_nothingb;
        g_r4300.writememb[0xb000 + i] = write_nothingb;
        g_r4300.writememh[0x9000 + i] = write_nothingh;
        g_r4300.writememh[0xb000 + i] = write_nothingh;
        g_r4300.writememd[0x9000 + i] = write_nothingd;
        g_r4300.writememd[0xb000 + i] = write_nothingd;
    }

    // init PIF_RAM
    g_r4300.readmem[0x9fc0] = read_pif;
    g_r4300.readmem[0xbfc0] = read_pif;
    g_r4300.readmemb[0x9fc0] = read_pifb;
    g_r4300.readmemb[0xbfc0] = read_pifb;
    g_r4300.readmemh[0x9fc0] = read_pifh;
    g_r4300.readmemh[0xbfc0] = read_pifh;
    g_r4300.readmemd[0x9fc0] = read_pifd;
    g_r4300.readmemd[0xbfc0] = read_pifd;
    g_r4300.writemem[0x9fc0] = write_pif;
    g_r4300.writemem[0xbfc0] = write_pif;
    g_r4300.writememb[0x9fc0] = write_pifb;
    g_r4300.writememb[0xbfc0] = write_pifb;
    g_r4300.writememh[0x9fc0] = write_pifh;
    g_r4300.writememh[0xbfc0] = write_pifh;
    g_r4300.writememd[0x9fc0] = write_pifd;
    g_r4300.writememd[0xbfc0] = write_pifd;
    for (i = 0; i < (0x40 / 4); i++) g_r4300.PIF_RAM[i] = 0;

    for (i = 0xfc1; i < 0x1000; i++)
    {
        g_r4300.readmem[0x9000 + i] = read_nothing;
        g_r4300.readmem[0xb000 + i] = read_nothing;
        g_r4300.readmemb[0x9000 + i] = read_nothingb;
        g_r4300.readmemb[0xb000 + i] = read_nothingb;
        g_r4300.readmemh[0x9000 + i] = read_nothingh;
        g_r4300.readmemh[0xb000 + i] = read_nothingh;
        g_r4300.readmemd[0x9000 + i] = read_nothingd;
        g_r4300.readmemd[0xb000 + i] = read_nothingd;
        g_r4300.writemem[0x9000 + i] = write_nothing;
        g_r4300.writemem[0xb000 + i] = write_nothing;
        g_r4300.writememb[0x9000 + i] = write_nothingb;
        g_r4300.writememb[0xb000 + i] = write_nothingb;
        g_r4300.writememh[0x9000 + i] = write_nothingh;
        g_r4300.writememh[0xb000 + i] = write_nothingh;
        g_r4300.writememd[0x9000 + i] = write_nothingd;
        g_r4300.writememd[0xb000 + i] = write_nothingd;
    }

    // init ISViewer (used by homebrew/emulator test ROMs such as nemu64-test)
    if (g_core->callbacks.isviewer_output)
    {
        g_r4300.readmem[0x93ff] = read_isviewer;
        g_r4300.readmem[0xb3ff] = read_isviewer;
        g_r4300.readmemb[0x93ff] = read_isviewerb;
        g_r4300.readmemb[0xb3ff] = read_isviewerb;
        g_r4300.readmemh[0x93ff] = read_isviewerh;
        g_r4300.readmemh[0xb3ff] = read_isviewerh;
        g_r4300.readmemd[0x93ff] = read_isviewerd;
        g_r4300.readmemd[0xb3ff] = read_isviewerd;
        g_r4300.writemem[0x93ff] = write_isviewer;
        g_r4300.writemem[0xb3ff] = write_isviewer;
        g_r4300.writememb[0x93ff] = write_isviewerb;
        g_r4300.writememb[0xb3ff] = write_isviewerb;
        g_r4300.writememh[0x93ff] = write_isviewerh;
        g_r4300.writememh[0xb3ff] = write_isviewerh;
        g_r4300.writememd[0x93ff] = write_isviewerd;
        g_r4300.writememd[0xb3ff] = write_isviewerd;
        init_isviewer();
    }

    // init SUMMERCART
    if (g_core->cfg->use_summercart)
    {
        g_r4300.readmem[0x9fff] = read_sc_reg;
        g_r4300.readmem[0xbfff] = read_sc_reg;
        g_r4300.readmemb[0x9fff] = read_sc_regb;
        g_r4300.readmemb[0xbfff] = read_sc_regb;
        g_r4300.readmemh[0x9fff] = read_sc_regh;
        g_r4300.readmemh[0xbfff] = read_sc_regh;
        g_r4300.readmemd[0x9fff] = read_sc_regd;
        g_r4300.readmemd[0xbfff] = read_sc_regd;
        g_r4300.writemem[0x9fff] = write_sc_reg;
        g_r4300.writemem[0xbfff] = write_sc_reg;
        g_r4300.writememb[0x9fff] = write_sc_regb;
        g_r4300.writememb[0xbfff] = write_sc_regb;
        g_r4300.writememh[0x9fff] = write_sc_regh;
        g_r4300.writememh[0xbfff] = write_sc_regh;
        g_r4300.writememd[0x9fff] = write_sc_regd;
        g_r4300.writememd[0xbfff] = write_sc_regd;
        init_summercart();
    }

    g_r4300.flashram_state.use_flashram = 0;
    init_flashram();

    g_r4300.memory.framebuffer_infos[0].addr = 0;
    g_r4300.fast_memory = 1;
    g_r4300.memory.first_framebuffer_setting = 1;

    g_core->log_info("memory initialized");
    return 0;
}

static void update_MI_init_mode_reg()
{
    g_r4300.MI_register.init_length = g_r4300.MI_register.w_mi_init_mode_reg & 0x7F;
    if (g_r4300.MI_register.w_mi_init_mode_reg & 0x80) g_r4300.MI_register.init_mode = 0;
    if (g_r4300.MI_register.w_mi_init_mode_reg & 0x100) g_r4300.MI_register.init_mode = 1;
    if (g_r4300.MI_register.w_mi_init_mode_reg & 0x200) g_r4300.MI_register.ebus_test_mode = 0;
    if (g_r4300.MI_register.w_mi_init_mode_reg & 0x400) g_r4300.MI_register.ebus_test_mode = 1;
    if (g_r4300.MI_register.w_mi_init_mode_reg & 0x800)
    {
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFDF;
        check_interrupt();
    }
    if (g_r4300.MI_register.w_mi_init_mode_reg & 0x1000) g_r4300.MI_register.RDRAM_reg_mode = 0;
    if (g_r4300.MI_register.w_mi_init_mode_reg & 0x2000) g_r4300.MI_register.RDRAM_reg_mode = 1;
    g_r4300.MI_register.mi_init_mode_reg =
        ((g_r4300.MI_register.init_length) | (g_r4300.MI_register.init_mode << 7) |
            (g_r4300.MI_register.ebus_test_mode << 8) | (g_r4300.MI_register.RDRAM_reg_mode << 9));
}

static void update_MI_intr_mask_reg()
{
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x1) g_r4300.MI_register.SP_intr_mask = 0;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x2) g_r4300.MI_register.SP_intr_mask = 1;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x4) g_r4300.MI_register.SI_intr_mask = 0;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x8) g_r4300.MI_register.SI_intr_mask = 1;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x10) g_r4300.MI_register.AI_intr_mask = 0;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x20) g_r4300.MI_register.AI_intr_mask = 1;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x40) g_r4300.MI_register.VI_intr_mask = 0;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x80) g_r4300.MI_register.VI_intr_mask = 1;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x100) g_r4300.MI_register.PI_intr_mask = 0;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x200) g_r4300.MI_register.PI_intr_mask = 1;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x400) g_r4300.MI_register.DP_intr_mask = 0;
    if (g_r4300.MI_register.w_mi_intr_mask_reg & 0x800) g_r4300.MI_register.DP_intr_mask = 1;
    g_r4300.MI_register.mi_intr_mask_reg =
        ((g_r4300.MI_register.SP_intr_mask) | (g_r4300.MI_register.SI_intr_mask << 1) |
            (g_r4300.MI_register.AI_intr_mask << 2) | (g_r4300.MI_register.VI_intr_mask << 3) |
            (g_r4300.MI_register.PI_intr_mask << 4) | (g_r4300.MI_register.DP_intr_mask << 5));
}

void update_SP()
{
    if (g_r4300.sp_register.w_sp_status_reg & 0x1) g_r4300.sp_register.halt = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x2) g_r4300.sp_register.halt = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x4) g_r4300.sp_register.broke = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x8)
    {
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFE;
        check_interrupt();
    }
    if (g_r4300.sp_register.w_sp_status_reg & 0x10)
    {
        g_r4300.MI_register.mi_intr_reg |= 1;
        check_interrupt();
    }
    if (g_r4300.sp_register.w_sp_status_reg & 0x20) g_r4300.sp_register.single_step = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x40) g_r4300.sp_register.single_step = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x80) g_r4300.sp_register.intr_break = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x100) g_r4300.sp_register.intr_break = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x200) g_r4300.sp_register.signal0 = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x400) g_r4300.sp_register.signal0 = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x800) g_r4300.sp_register.signal1 = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x1000) g_r4300.sp_register.signal1 = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x2000) g_r4300.sp_register.signal2 = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x4000) g_r4300.sp_register.signal2 = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x8000) g_r4300.sp_register.signal3 = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x10000) g_r4300.sp_register.signal3 = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x20000) g_r4300.sp_register.signal4 = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x40000) g_r4300.sp_register.signal4 = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x80000) g_r4300.sp_register.signal5 = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x100000) g_r4300.sp_register.signal5 = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x200000) g_r4300.sp_register.signal6 = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x400000) g_r4300.sp_register.signal6 = 1;
    if (g_r4300.sp_register.w_sp_status_reg & 0x800000) g_r4300.sp_register.signal7 = 0;
    if (g_r4300.sp_register.w_sp_status_reg & 0x1000000) g_r4300.sp_register.signal7 = 1;
    g_r4300.sp_register.sp_status_reg =
        ((g_r4300.sp_register.halt) | (g_r4300.sp_register.broke << 1) | (g_r4300.sp_register.dma_busy << 2) |
            (g_r4300.sp_register.dma_full << 3) | (g_r4300.sp_register.io_full << 4) |
            (g_r4300.sp_register.single_step << 5) | (g_r4300.sp_register.intr_break << 6) |
            (g_r4300.sp_register.signal0 << 7) | (g_r4300.sp_register.signal1 << 8) |
            (g_r4300.sp_register.signal2 << 9) | (g_r4300.sp_register.signal3 << 10) |
            (g_r4300.sp_register.signal4 << 11) | (g_r4300.sp_register.signal5 << 12) |
            (g_r4300.sp_register.signal6 << 13) | (g_r4300.sp_register.signal7 << 14));
    // if (get_event(SP_INT)) return;
    if (!(g_r4300.sp_register.w_sp_status_reg & 0x1) && !(g_r4300.sp_register.w_sp_status_reg & 0x4)) return;
    if (!g_r4300.sp_register.halt && !g_r4300.sp_register.broke)
    {
        int32_t save_pc = g_r4300.rsp_register.rsp_pc & ~0xFFF;
        if (g_r4300.SP_DMEM[0xFC0 / 4] == 1)
        {
            // unprotecting old frame buffers
            if (g_core->video_fb_get_frame_buffer_info && g_core->video_fb_read && g_core->video_fb_write &&
                g_r4300.memory.framebuffer_infos[0].addr)
            {
                int32_t i;
                for (i = 0; i < 6; i++)
                {
                    if (g_r4300.memory.framebuffer_infos[i].addr)
                    {
                        int32_t j;
                        int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
                        int32_t end = start +
                                      g_r4300.memory.framebuffer_infos[i].width *
                                          g_r4300.memory.framebuffer_infos[i].height *
                                          g_r4300.memory.framebuffer_infos[i].size -
                                      1;
                        start = start >> 16;
                        end = end >> 16;
                        for (j = start; j <= end; j++)
                        {
                            g_r4300.readmem[0x8000 + j] = read_rdram;
                            g_r4300.readmem[0xa000 + j] = read_rdram;
                            g_r4300.readmemb[0x8000 + j] = read_rdramb;
                            g_r4300.readmemb[0xa000 + j] = read_rdramb;
                            g_r4300.readmemh[0x8000 + j] = read_rdramh;
                            g_r4300.readmemh[0xa000 + j] = read_rdramh;
                            g_r4300.readmemd[0x8000 + j] = read_rdramd;
                            g_r4300.readmemd[0xa000 + j] = read_rdramd;
                            g_r4300.writemem[0x8000 + j] = write_rdram;
                            g_r4300.writemem[0xa000 + j] = write_rdram;
                            g_r4300.writememb[0x8000 + j] = write_rdramb;
                            g_r4300.writememb[0xa000 + j] = write_rdramb;
                            g_r4300.writememh[0x8000 + j] = write_rdramh;
                            g_r4300.writememh[0xa000 + j] = write_rdramh;
                            g_r4300.writememd[0x8000 + j] = write_rdramd;
                            g_r4300.writememd[0xa000 + j] = write_rdramd;
                        }
                    }
                }
            }

            g_r4300.rsp_register.rsp_pc &= 0xFFF;

            if (!g_r4300.frame_counted)
            {
                g_r4300.frame_counted = true;
                g_r4300.total_frames++;
                g_core->cfg->total_frames++;
                timer_new_frame();
            }

            g_core->rsp_do_rsp_cycles(100);

            g_r4300.rsp_register.rsp_pc |= save_pc;

            g_r4300.MI_register.mi_intr_reg &= ~0x21;
            g_r4300.sp_register.sp_status_reg &= ~0x303;
            update_count();
            // The RDP consumes the RSP's output, so on hardware its completion always comes after the RSP's.
            // Signalling both at the same instant breaks games that chain several RSP tasks per frame: they
            // release their queue slot before the chain reaches the task that arms the display.
            // The legacy timing stays the default because changing it desynchronizes existing movies.
            add_interrupt_event(SP_INT, sp_int_delay);
            add_interrupt_event(DP_INT, g_core->cfg->accurate_rdp_completion ? dp_int_accurate_delay : sp_int_delay);

            g_core->callbacks.frame();

            // protecting new frame buffers
            if (g_core->video_fb_get_frame_buffer_info && g_core->video_fb_read && g_core->video_fb_write)
            {
                g_core->video_fb_get_frame_buffer_info(g_r4300.memory.framebuffer_infos);
            }

            if (g_core->video_fb_get_frame_buffer_info && g_core->video_fb_read && g_core->video_fb_write &&
                g_r4300.memory.framebuffer_infos[0].addr)
            {
                int32_t i;
                for (i = 0; i < 6; i++)
                {
                    if (g_r4300.memory.framebuffer_infos[i].addr)
                    {
                        int32_t j;
                        int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
                        int32_t end = start +
                                      g_r4300.memory.framebuffer_infos[i].width *
                                          g_r4300.memory.framebuffer_infos[i].height *
                                          g_r4300.memory.framebuffer_infos[i].size -
                                      1;
                        const int32_t first_page = start >> 12;
                        const int32_t last_page = end >> 12;
                        start >>= 16;
                        end >>= 16;
                        for (j = start; j <= end; j++)
                        {
                            g_r4300.readmem[0x8000 + j] = read_rdramFB;
                            g_r4300.readmem[0xa000 + j] = read_rdramFB;
                            g_r4300.readmemb[0x8000 + j] = read_rdramFBb;
                            g_r4300.readmemb[0xa000 + j] = read_rdramFBb;
                            g_r4300.readmemh[0x8000 + j] = read_rdramFBh;
                            g_r4300.readmemh[0xa000 + j] = read_rdramFBh;
                            g_r4300.readmemd[0x8000 + j] = read_rdramFBd;
                            g_r4300.readmemd[0xa000 + j] = read_rdramFBd;
                            g_r4300.writemem[0x8000 + j] = write_rdramFB;
                            g_r4300.writemem[0xa000 + j] = write_rdramFB;
                            g_r4300.writememb[0x8000 + j] = write_rdramFBb;
                            g_r4300.writememb[0xa000 + j] = write_rdramFBb;
                            g_r4300.writememh[0x8000 + j] = write_rdramFBh;
                            g_r4300.writememh[0xa000 + j] = write_rdramFBh;
                            g_r4300.writememd[0x8000 + j] = write_rdramFBd;
                            g_r4300.writememd[0xa000 + j] = write_rdramFBd;
                        }
                        for (j = first_page; j <= last_page; j++) g_r4300.memory.framebuffer_read[j] = 1;
                        if (g_r4300.memory.first_framebuffer_setting)
                        {
                            g_r4300.memory.first_framebuffer_setting = 0;
                            g_r4300.fast_memory = 0;
                            for (j = 0; j < 0x100000; j++) g_r4300.invalid_code[j] = 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
                            dynarec_free_blocks();
#endif
                        }
                    }
                }
            }
        }
        else if (g_r4300.SP_DMEM[0xFC0 / 4] == 2)
        {
            // processAList();
            g_r4300.rsp_register.rsp_pc &= 0xFFF;

            g_core->rsp_do_rsp_cycles(100);
            g_r4300.rsp_register.rsp_pc |= save_pc;

            g_r4300.MI_register.mi_intr_reg &= ~0x1;
            g_r4300.sp_register.sp_status_reg &= ~0x303;
            update_count();
            // add_interrupt_event(SP_INT, 500);
            add_interrupt_event(SP_INT, 4000);
        }
        else
        {
            // g_core->log_info("other task");
            g_r4300.rsp_register.rsp_pc &= 0xFFF;
            g_core->rsp_do_rsp_cycles(100);
            g_r4300.rsp_register.rsp_pc |= save_pc;

            g_r4300.MI_register.mi_intr_reg &= ~0x1;
            g_r4300.sp_register.sp_status_reg &= ~0x203;
            update_count();
            add_interrupt_event(SP_INT, 0 /*100*/);
        }
        // g_core->log_info("unknown task type");
    }
}

void update_DPC()
{
    if (g_r4300.dpc_register.w_dpc_status & 0x1) g_r4300.dpc_register.xbus_dmem_dma = 0;
    if (g_r4300.dpc_register.w_dpc_status & 0x2) g_r4300.dpc_register.xbus_dmem_dma = 1;
    if (g_r4300.dpc_register.w_dpc_status & 0x4) g_r4300.dpc_register.freeze = 0;
    if (g_r4300.dpc_register.w_dpc_status & 0x8) g_r4300.dpc_register.freeze = 1;
    if (g_r4300.dpc_register.w_dpc_status & 0x10) g_r4300.dpc_register.flush = 0;
    if (g_r4300.dpc_register.w_dpc_status & 0x20) g_r4300.dpc_register.flush = 1;
    g_r4300.dpc_register.dpc_status =
        ((g_r4300.dpc_register.xbus_dmem_dma) | (g_r4300.dpc_register.freeze << 1) | (g_r4300.dpc_register.flush << 2) |
            (g_r4300.dpc_register.start_glck << 3) | (g_r4300.dpc_register.tmem_busy << 4) |
            (g_r4300.dpc_register.pipe_busy << 5) | (g_r4300.dpc_register.cmd_busy << 6) |
            (g_r4300.dpc_register.cbuf_busy << 7) | (g_r4300.dpc_register.dma_busy << 8) |
            (g_r4300.dpc_register.end_valid << 9) | (g_r4300.dpc_register.start_valid << 10));
}

bool check_register_validity(const CoreSIReg *si_reg)
{
    return si_reg->si_dram_addr <= sizeof(g_r4300.rdram) - 64;
}

void read_nothing()
{
    if (g_r4300.address == 0xa5000508)
        *g_r4300.rdword = 0xFFFFFFFF;
    else
        *g_r4300.rdword = 0;
}

void read_nothingb()
{
    *g_r4300.rdword = 0;
}

void read_nothingh()
{
    *g_r4300.rdword = 0;
}

void read_nothingd()
{
    *g_r4300.rdword = 0;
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
    g_r4300.address = virtual_to_physical_address(g_r4300.address, 0);
    if (g_r4300.address == 0x00000000) return;
    read_word_in_memory();
}

void read_nomemb()
{
    g_r4300.address = virtual_to_physical_address(g_r4300.address, 0);
    if (g_r4300.address == 0x00000000) return;
    read_byte_in_memory();
}

void read_nomemh()
{
    g_r4300.address = virtual_to_physical_address(g_r4300.address, 0);
    if (g_r4300.address == 0x00000000) return;
    read_hword_in_memory();
}

void read_nomemd()
{
    g_r4300.address = virtual_to_physical_address(g_r4300.address, 0);
    if (g_r4300.address == 0x00000000) return;
    read_dword_in_memory();
}

void write_nomem()
{
    if (!g_r4300.interpcore && !g_r4300.invalid_code[g_r4300.address >> 12])
        if (g_r4300.blocks[g_r4300.address >> 12]->block[(g_r4300.address & 0xFFF) / 4].ops != NOTCOMPILED)
            g_r4300.invalid_code[g_r4300.address >> 12] = 1;
    g_r4300.address = virtual_to_physical_address(g_r4300.address, 1);
    if (g_r4300.address == 0x00000000) return;
    write_word_in_memory();
}

void write_nomemb()
{
    if (!g_r4300.interpcore && !g_r4300.invalid_code[g_r4300.address >> 12])
        if (g_r4300.blocks[g_r4300.address >> 12]->block[(g_r4300.address & 0xFFF) / 4].ops != NOTCOMPILED)
            g_r4300.invalid_code[g_r4300.address >> 12] = 1;
    g_r4300.address = virtual_to_physical_address(g_r4300.address, 1);
    if (g_r4300.address == 0x00000000) return;
    write_byte_in_memory();
}

void write_nomemh()
{
    if (!g_r4300.interpcore && !g_r4300.invalid_code[g_r4300.address >> 12])
        if (g_r4300.blocks[g_r4300.address >> 12]->block[(g_r4300.address & 0xFFF) / 4].ops != NOTCOMPILED)
            g_r4300.invalid_code[g_r4300.address >> 12] = 1;
    g_r4300.address = virtual_to_physical_address(g_r4300.address, 1);
    if (g_r4300.address == 0x00000000) return;
    write_hword_in_memory();
}

void write_nomemd()
{
    if (!g_r4300.interpcore && !g_r4300.invalid_code[g_r4300.address >> 12])
        if (g_r4300.blocks[g_r4300.address >> 12]->block[(g_r4300.address & 0xFFF) / 4].ops != NOTCOMPILED)
            g_r4300.invalid_code[g_r4300.address >> 12] = 1;
    g_r4300.address = virtual_to_physical_address(g_r4300.address, 1);
    if (g_r4300.address == 0x00000000) return;
    write_dword_in_memory();
}

void read_rdram()
{
    ;
    *g_r4300.rdword = *((uint32_t *)(g_r4300.rdramb + (g_r4300.address & 0xFFFFFF)));
}

void read_rdramb()
{
    *g_r4300.rdword = *(g_r4300.rdramb + ((g_r4300.address & 0xFFFFFF) ^ S8));
}

void read_rdramh()
{
    *g_r4300.rdword = *((uint16_t *)(g_r4300.rdramb + ((g_r4300.address & 0xFFFFFF) ^ S16)));
}

void read_rdramd()
{
    *g_r4300.rdword = ((uint64_t)(*(uint32_t *)(g_r4300.rdramb + (g_r4300.address & 0xFFFFFF))) << 32) |
                      ((*(uint32_t *)(g_r4300.rdramb + (g_r4300.address & 0xFFFFFF) + 4)));
}

void sync_rdram_framebuffers()
{
    if (!g_core->video_fb_read || !g_core->video_fb_write || !g_core->video_fb_get_frame_buffer_info) return;

    CoreFBInfo buffers[6]{};
    g_core->video_fb_get_frame_buffer_info(buffers);
    for (const auto &buffer : buffers)
    {
        const auto start = buffer.addr & addr_mask;
        const auto end = start + static_cast<uint64_t>(buffer.width) * buffer.height * buffer.size;
        if (!buffer.addr || end <= start || end > core_rdram_size) continue;

        for (auto addr = start; addr < end; addr = (addr & ~0xFFFU) + 0x1000) g_core->video_fb_read(addr | 0x80000000);
    }
}

void read_rdramFB()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (g_r4300.memory.framebuffer_infos[i].addr)
        {
            int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          g_r4300.memory.framebuffer_infos[i].width * g_r4300.memory.framebuffer_infos[i].height *
                              g_r4300.memory.framebuffer_infos[i].size -
                          1;
            if ((g_r4300.address & 0x7FFFFF) >= start && (g_r4300.address & 0x7FFFFF) <= end &&
                g_r4300.memory.framebuffer_read[(g_r4300.address & 0x7FFFFF) >> 12])
            {
                g_core->video_fb_read(g_r4300.address);
                g_r4300.memory.framebuffer_read[(g_r4300.address & 0x7FFFFF) >> 12] = 0;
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
        if (g_r4300.memory.framebuffer_infos[i].addr)
        {
            int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          g_r4300.memory.framebuffer_infos[i].width * g_r4300.memory.framebuffer_infos[i].height *
                              g_r4300.memory.framebuffer_infos[i].size -
                          1;
            if ((g_r4300.address & 0x7FFFFF) >= start && (g_r4300.address & 0x7FFFFF) <= end &&
                g_r4300.memory.framebuffer_read[(g_r4300.address & 0x7FFFFF) >> 12])
            {
                g_core->video_fb_read(g_r4300.address);
                g_r4300.memory.framebuffer_read[(g_r4300.address & 0x7FFFFF) >> 12] = 0;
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
        if (g_r4300.memory.framebuffer_infos[i].addr)
        {
            int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          g_r4300.memory.framebuffer_infos[i].width * g_r4300.memory.framebuffer_infos[i].height *
                              g_r4300.memory.framebuffer_infos[i].size -
                          1;
            if ((g_r4300.address & 0x7FFFFF) >= start && (g_r4300.address & 0x7FFFFF) <= end &&
                g_r4300.memory.framebuffer_read[(g_r4300.address & 0x7FFFFF) >> 12])
            {
                g_core->video_fb_read(g_r4300.address);
                g_r4300.memory.framebuffer_read[(g_r4300.address & 0x7FFFFF) >> 12] = 0;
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
        if (g_r4300.memory.framebuffer_infos[i].addr)
        {
            int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          g_r4300.memory.framebuffer_infos[i].width * g_r4300.memory.framebuffer_infos[i].height *
                              g_r4300.memory.framebuffer_infos[i].size -
                          1;
            if ((g_r4300.address & 0x7FFFFF) >= start && (g_r4300.address & 0x7FFFFF) <= end &&
                g_r4300.memory.framebuffer_read[(g_r4300.address & 0x7FFFFF) >> 12])
            {
                g_core->video_fb_read(g_r4300.address);
                g_r4300.memory.framebuffer_read[(g_r4300.address & 0x7FFFFF) >> 12] = 0;
            }
        }
    }
    read_rdramd();
}

void write_rdram()
{
    *((uint32_t *)(g_r4300.rdramb + (g_r4300.address & 0xFFFFFF))) = g_r4300.word;
}

void write_rdramb()
{
    *((g_r4300.rdramb + ((g_r4300.address & 0xFFFFFF) ^ S8))) = g_r4300.byte;
}

void write_rdramh()
{
    *(uint16_t *)((g_r4300.rdramb + ((g_r4300.address & 0xFFFFFF) ^ S16))) = g_r4300.hword;
}

void write_rdramd()
{
    *((uint32_t *)(g_r4300.rdramb + (g_r4300.address & 0xFFFFFF))) = g_r4300.dword >> 32;
    *((uint32_t *)(g_r4300.rdramb + (g_r4300.address & 0xFFFFFF) + 4)) = g_r4300.dword & 0xFFFFFFFF;
}

void write_rdramFB()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (g_r4300.memory.framebuffer_infos[i].addr)
        {
            int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          g_r4300.memory.framebuffer_infos[i].width * g_r4300.memory.framebuffer_infos[i].height *
                              g_r4300.memory.framebuffer_infos[i].size -
                          1;
            if ((g_r4300.address & 0x7FFFFF) >= start && (g_r4300.address & 0x7FFFFF) <= end)
                g_core->video_fb_write(g_r4300.address, 4);
        }
    }
    write_rdram();
}

void write_rdramFBb()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (g_r4300.memory.framebuffer_infos[i].addr)
        {
            int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          g_r4300.memory.framebuffer_infos[i].width * g_r4300.memory.framebuffer_infos[i].height *
                              g_r4300.memory.framebuffer_infos[i].size -
                          1;
            if ((g_r4300.address & 0x7FFFFF) >= start && (g_r4300.address & 0x7FFFFF) <= end)
                g_core->video_fb_write(g_r4300.address ^ S8, 1);
        }
    }
    write_rdramb();
}

void write_rdramFBh()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (g_r4300.memory.framebuffer_infos[i].addr)
        {
            int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          g_r4300.memory.framebuffer_infos[i].width * g_r4300.memory.framebuffer_infos[i].height *
                              g_r4300.memory.framebuffer_infos[i].size -
                          1;
            if ((g_r4300.address & 0x7FFFFF) >= start && (g_r4300.address & 0x7FFFFF) <= end)
                g_core->video_fb_write(g_r4300.address ^ S16, 2);
        }
    }
    write_rdramh();
}

void write_rdramFBd()
{
    int32_t i;
    for (i = 0; i < 6; i++)
    {
        if (g_r4300.memory.framebuffer_infos[i].addr)
        {
            int32_t start = g_r4300.memory.framebuffer_infos[i].addr & 0x7FFFFF;
            int32_t end = start +
                          g_r4300.memory.framebuffer_infos[i].width * g_r4300.memory.framebuffer_infos[i].height *
                              g_r4300.memory.framebuffer_infos[i].size -
                          1;
            if ((g_r4300.address & 0x7FFFFF) >= start && (g_r4300.address & 0x7FFFFF) <= end)
                g_core->video_fb_write(g_r4300.address, 8);
        }
    }
    write_rdramd();
}

void read_rdramreg()
{
    *g_r4300.rdword = *(g_r4300.memory.readrdramreg[address_low()]);
}

void read_rdramregb()
{
    *g_r4300.rdword =
        *((unsigned char *)g_r4300.memory.readrdramreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_rdramregh()
{
    *g_r4300.rdword = *((uint16_t *)((unsigned char *)g_r4300.memory.readrdramreg[address_low() & 0xfffc] +
                                     ((address_low() & 3) ^ S16)));
}

void read_rdramregd()
{
    *g_r4300.rdword = ((uint64_t)(*g_r4300.memory.readrdramreg[address_low()]) << 32) |
                      *g_r4300.memory.readrdramreg[address_low() + 4];
}

void write_rdramreg()
{
    *g_r4300.memory.readrdramreg[address_low()] = g_r4300.word;
}

void write_rdramregb()
{
    *((unsigned char *)g_r4300.memory.readrdramreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
}

void write_rdramregh()
{
    *((uint16_t *)((unsigned char *)g_r4300.memory.readrdramreg[address_low() & 0xfffc] +
                   ((address_low() & 3) ^ S16))) = g_r4300.hword;
}

void write_rdramregd()
{
    *g_r4300.memory.readrdramreg[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readrdramreg[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
}

void read_rsp_mem()
{
    if (address_low() < 0x1000)
        *g_r4300.rdword = *((uint32_t *)(g_r4300.SP_DMEMb + (address_low())));
    else if (address_low() < 0x2000)
        *g_r4300.rdword = *((uint32_t *)(g_r4300.SP_IMEMb + (address_low() & 0xFFF)));
    else
        read_nomem();
}

void read_rsp_memb()
{
    if (address_low() < 0x1000)
        *g_r4300.rdword = *(g_r4300.SP_DMEMb + (address_low() ^ S8));
    else if (address_low() < 0x2000)
        *g_r4300.rdword = *(g_r4300.SP_IMEMb + ((address_low() & 0xFFF) ^ S8));
    else
        read_nomemb();
}

void read_rsp_memh()
{
    if (address_low() < 0x1000)
        *g_r4300.rdword = *((uint16_t *)(g_r4300.SP_DMEMb + (address_low() ^ S16)));
    else if (address_low() < 0x2000)
        *g_r4300.rdword = *((uint16_t *)(g_r4300.SP_IMEMb + ((address_low() & 0xFFF) ^ S16)));
    else
        read_nomemh();
}

void read_rsp_memd()
{
    if (address_low() < 0x1000)
    {
        *g_r4300.rdword = ((uint64_t)(*(uint32_t *)(g_r4300.SP_DMEMb + (address_low()))) << 32) |
                          ((*(uint32_t *)(g_r4300.SP_DMEMb + (address_low()) + 4)));
    }
    else if (address_low() < 0x2000)
    {
        *g_r4300.rdword = ((uint64_t)(*(uint32_t *)(g_r4300.SP_IMEMb + (address_low() & 0xFFF))) << 32) |
                          ((*(uint32_t *)(g_r4300.SP_IMEMb + (address_low() & 0xFFF) + 4)));
    }
    else
        read_nomemd();
}

void write_rsp_mem()
{
    if (address_low() < 0x1000)
        *((uint32_t *)(g_r4300.SP_DMEMb + (address_low()))) = g_r4300.word;
    else if (address_low() < 0x2000)
        *((uint32_t *)(g_r4300.SP_IMEMb + (address_low() & 0xFFF))) = g_r4300.word;
    else
        write_nomem();
}

void write_rsp_memb()
{
    if (address_low() < 0x1000)
        *(g_r4300.SP_DMEMb + (address_low() ^ S8)) = g_r4300.byte;
    else if (address_low() < 0x2000)
        *(g_r4300.SP_IMEMb + ((address_low() & 0xFFF) ^ S8)) = g_r4300.byte;
    else
        write_nomemb();
}

void write_rsp_memh()
{
    if (address_low() < 0x1000)
        *((uint16_t *)(g_r4300.SP_DMEMb + (address_low() ^ S16))) = g_r4300.hword;
    else if (address_low() < 0x2000)
        *((uint16_t *)(g_r4300.SP_IMEMb + ((address_low() & 0xFFF) ^ S16))) = g_r4300.hword;
    else
        write_nomemh();
}

void write_rsp_memd()
{
    if (address_low() < 0x1000)
    {
        *((uint32_t *)(g_r4300.SP_DMEMb + address_low())) = g_r4300.dword >> 32;
        *((uint32_t *)(g_r4300.SP_DMEMb + address_low() + 4)) = g_r4300.dword & 0xFFFFFFFF;
    }
    else if (address_low() < 0x2000)
    {
        *((uint32_t *)(g_r4300.SP_IMEMb + (address_low() & 0xFFF))) = g_r4300.dword >> 32;
        *((uint32_t *)(g_r4300.SP_IMEMb + (address_low() & 0xFFF) + 4)) = g_r4300.dword & 0xFFFFFFFF;
    }
    else
        read_nomemd();
}

void read_rsp_reg()
{
    *g_r4300.rdword = *(g_r4300.memory.readrspreg[address_low()]);
    switch (address_low())
    {
    case 0x1c:
        g_r4300.sp_register.sp_semaphore_reg = 1;
        break;
    }
}

void read_rsp_regb()
{
    *g_r4300.rdword =
        *((unsigned char *)g_r4300.memory.readrspreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
    switch (address_low())
    {
    case 0x1c:
    case 0x1d:
    case 0x1e:
    case 0x1f:
        g_r4300.sp_register.sp_semaphore_reg = 1;
        break;
    }
}

void read_rsp_regh()
{
    *g_r4300.rdword = *(
        (uint16_t *)((unsigned char *)g_r4300.memory.readrspreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
    switch (address_low())
    {
    case 0x1c:
    case 0x1e:
        g_r4300.sp_register.sp_semaphore_reg = 1;
        break;
    }
}

void read_rsp_regd()
{
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readrspreg[address_low()]) << 32) | *g_r4300.memory.readrspreg[address_low() + 4];
    switch (address_low())
    {
    case 0x18:
        g_r4300.sp_register.sp_semaphore_reg = 1;
        break;
    }
}

void write_rsp_reg()
{
    switch (address_low())
    {
    case 0x10:
        g_r4300.sp_register.w_sp_status_reg = g_r4300.word;
        update_SP();
    case 0x14:
    case 0x18:
        return;
        break;
    }
    *g_r4300.memory.readrspreg[address_low()] = g_r4300.word;
    switch (address_low())
    {
    case 0x8:
        dma_sp_write();
        break;
    case 0xc:
        dma_sp_read();
        break;
    case 0x1c:
        g_r4300.sp_register.sp_semaphore_reg = 0;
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
        *((unsigned char *)&g_r4300.sp_register.w_sp_status_reg + ((address_low() & 3) ^ S8)) = g_r4300.byte;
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
    *((unsigned char *)g_r4300.memory.readrspreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
    switch (address_low())
    {
    case 0x8:
    case 0x9:
    case 0xa:
    case 0xb:
        dma_sp_write();
        break;
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        dma_sp_read();
        break;
    case 0x1c:
    case 0x1d:
    case 0x1e:
    case 0x1f:
        g_r4300.sp_register.sp_semaphore_reg = 0;
        break;
    }
}

void write_rsp_regh()
{
    switch (address_low())
    {
    case 0x10:
    case 0x12:
        *((uint16_t *)((unsigned char *)&g_r4300.sp_register.w_sp_status_reg + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
    case 0x14:
    case 0x16:
    case 0x18:
    case 0x1a:
        return;
        break;
    }
    *((uint16_t *)((unsigned char *)g_r4300.memory.readrspreg[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
        g_r4300.hword;
    switch (address_low())
    {
    case 0x8:
    case 0xa:
        dma_sp_write();
        break;
    case 0xc:
    case 0xe:
        dma_sp_read();
        break;
    case 0x1c:
    case 0x1e:
        g_r4300.sp_register.sp_semaphore_reg = 0;
        break;
    }
}

void write_rsp_regd()
{
    switch (address_low())
    {
    case 0x10:
        g_r4300.sp_register.w_sp_status_reg = g_r4300.dword >> 32;
        update_SP();
        return;
        break;
    case 0x18:
        g_r4300.sp_register.sp_semaphore_reg = 0;
        return;
        break;
    }
    *g_r4300.memory.readrspreg[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readrspreg[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
    switch (address_low())
    {
    case 0x8:
        dma_sp_write();
        dma_sp_read();
        break;
    }
}

void read_rsp()
{
    *g_r4300.rdword = *(g_r4300.memory.readrsp[address_low()]);
}

void read_rspb()
{
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readrsp[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_rsph()
{
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readrsp[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_rspd()
{
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readrsp[address_low()]) << 32) | *g_r4300.memory.readrsp[address_low() + 4];
}

void write_rsp()
{
    *g_r4300.memory.readrsp[address_low()] = g_r4300.word;
    g_r4300.rsp_register.rsp_pc &= 0xFFCu;
}

void write_rspb()
{
    *((unsigned char *)g_r4300.memory.readrsp[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
    g_r4300.rsp_register.rsp_pc &= 0xFFCu;
}

void write_rsph()
{
    *((uint16_t *)((unsigned char *)g_r4300.memory.readrsp[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
        g_r4300.hword;
    g_r4300.rsp_register.rsp_pc &= 0xFFCu;
}

void write_rspd()
{
    *g_r4300.memory.readrsp[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readrsp[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
    g_r4300.rsp_register.rsp_pc &= 0xFFCu;
}

void read_dp()
{
    *g_r4300.rdword = *(g_r4300.memory.readdp[address_low()]);
}

void read_dpb()
{
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readdp[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_dph()
{
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readdp[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_dpd()
{
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readdp[address_low()]) << 32) | *g_r4300.memory.readdp[address_low() + 4];
}

void write_dp()
{
    switch (address_low())
    {
    case 0xc:
        g_r4300.dpc_register.w_dpc_status = g_r4300.word;
        update_DPC();
    case 0x8:
    case 0x10:
    case 0x14:
    case 0x18:
    case 0x1c:
        return;
        break;
    }
    *g_r4300.memory.readdp[address_low()] = g_r4300.word;
    switch (address_low())
    {
    case 0x0:
        g_r4300.dpc_register.dpc_current = g_r4300.dpc_register.dpc_start;
        break;
    case 0x4:
        g_core->video_process_rdp_list();
        g_r4300.MI_register.mi_intr_reg |= 0x20;
        check_interrupt();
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
        *((unsigned char *)&g_r4300.dpc_register.w_dpc_status + ((address_low() & 3) ^ S8)) = g_r4300.byte;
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
    *((unsigned char *)g_r4300.memory.readdp[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
    switch (address_low())
    {
    case 0x0:
    case 0x1:
    case 0x2:
    case 0x3:
        g_r4300.dpc_register.dpc_current = g_r4300.dpc_register.dpc_start;
        break;
    case 0x4:
    case 0x5:
    case 0x6:
    case 0x7:
        g_core->video_process_rdp_list();
        g_r4300.MI_register.mi_intr_reg |= 0x20;
        check_interrupt();
        break;
    }
}

void write_dph()
{
    switch (address_low())
    {
    case 0xc:
    case 0xe:
        *((uint16_t *)((unsigned char *)&g_r4300.dpc_register.w_dpc_status + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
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
    *((uint16_t *)((unsigned char *)g_r4300.memory.readdp[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
        g_r4300.hword;
    switch (address_low())
    {
    case 0x0:
    case 0x2:
        g_r4300.dpc_register.dpc_current = g_r4300.dpc_register.dpc_start;
        break;
    case 0x4:
    case 0x6:
        g_core->video_process_rdp_list();
        g_r4300.MI_register.mi_intr_reg |= 0x20;
        check_interrupt();
        break;
    }
}

void write_dpd()
{
    switch (address_low())
    {
    case 0x8:
        g_r4300.dpc_register.w_dpc_status = g_r4300.dword & 0xFFFFFFFF;
        update_DPC();
        return;
        break;
    case 0x10:
    case 0x18:
        return;
        break;
    }
    *g_r4300.memory.readdp[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readdp[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
    switch (address_low())
    {
    case 0x0:
        g_r4300.dpc_register.dpc_current = g_r4300.dpc_register.dpc_start;
        g_core->video_process_rdp_list();
        g_r4300.MI_register.mi_intr_reg |= 0x20;
        check_interrupt();
        break;
    }
}

void read_dps()
{
    *g_r4300.rdword = *(g_r4300.memory.readdps[address_low()]);
}

void read_dpsb()
{
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readdps[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_dpsh()
{
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readdps[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_dpsd()
{
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readdps[address_low()]) << 32) | *g_r4300.memory.readdps[address_low() + 4];
}

void write_dps()
{
    *g_r4300.memory.readdps[address_low()] = g_r4300.word;
}

void write_dpsb()
{
    *((unsigned char *)g_r4300.memory.readdps[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
}

void write_dpsh()
{
    *((uint16_t *)((unsigned char *)g_r4300.memory.readdps[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
        g_r4300.hword;
}

void write_dpsd()
{
    *g_r4300.memory.readdps[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readdps[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
}

void read_mi()
{
    *g_r4300.rdword = *(g_r4300.memory.readmi[address_low()]);
}

void read_mib()
{
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readmi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_mih()
{
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readmi[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_mid()
{
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readmi[address_low()]) << 32) | *g_r4300.memory.readmi[address_low() + 4];
}

void write_mi()
{
    switch (address_low())
    {
    case 0x0:
        g_r4300.MI_register.w_mi_init_mode_reg = g_r4300.word;
        update_MI_init_mode_reg();
        break;
    case 0xc:
        g_r4300.MI_register.w_mi_intr_mask_reg = g_r4300.word;
        update_MI_intr_mask_reg();

        check_interrupt();
        update_count();
        if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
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
        *((unsigned char *)&g_r4300.MI_register.w_mi_init_mode_reg + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        update_MI_init_mode_reg();
        break;
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        *((unsigned char *)&g_r4300.MI_register.w_mi_intr_mask_reg + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        update_MI_intr_mask_reg();

        check_interrupt();
        update_count();
        if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
        break;
    }
}

void write_mih()
{
    switch (address_low())
    {
    case 0x0:
    case 0x2:
        *((uint16_t *)((unsigned char *)&g_r4300.MI_register.w_mi_init_mode_reg + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
        update_MI_init_mode_reg();
        break;
    case 0xc:
    case 0xe:
        *((uint16_t *)((unsigned char *)&g_r4300.MI_register.w_mi_intr_mask_reg + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
        update_MI_intr_mask_reg();

        check_interrupt();
        update_count();
        if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
        break;
    }
}

void write_mid()
{
    switch (address_low())
    {
    case 0x0:
        g_r4300.MI_register.w_mi_init_mode_reg = g_r4300.dword >> 32;
        update_MI_init_mode_reg();
        break;
    case 0x8:
        g_r4300.MI_register.w_mi_intr_mask_reg = g_r4300.dword & 0xFFFFFFFF;
        update_MI_intr_mask_reg();

        check_interrupt();
        update_count();
        if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
        break;
    }
}

void read_vi()
{
    switch (address_low())
    {
    case 0x10:
        update_count();
        g_r4300.vi_register.vi_current = (g_r4300.vi_register.vi_delay - (g_r4300.next_vi - core_Count)) / 1500;
        g_r4300.vi_register.vi_current = (g_r4300.vi_register.vi_current & (~1)) | g_r4300.vi_field;
        break;
    }
    *g_r4300.rdword = *(g_r4300.memory.readvi[address_low()]);
}

void read_vib()
{
    switch (address_low())
    {
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        update_count();
        g_r4300.vi_register.vi_current = (g_r4300.vi_register.vi_delay - (g_r4300.next_vi - core_Count)) / 1500;
        g_r4300.vi_register.vi_current = (g_r4300.vi_register.vi_current & (~1)) | g_r4300.vi_field;
        break;
    }
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readvi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_vih()
{
    switch (address_low())
    {
    case 0x10:
    case 0x12:
        update_count();
        g_r4300.vi_register.vi_current = (g_r4300.vi_register.vi_delay - (g_r4300.next_vi - core_Count)) / 1500;
        g_r4300.vi_register.vi_current = (g_r4300.vi_register.vi_current & (~1)) | g_r4300.vi_field;
        break;
    }
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readvi[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_vid()
{
    switch (address_low())
    {
    case 0x10:
        update_count();
        g_r4300.vi_register.vi_current = (g_r4300.vi_register.vi_delay - (g_r4300.next_vi - core_Count)) / 1500;
        g_r4300.vi_register.vi_current = (g_r4300.vi_register.vi_current & (~1)) | g_r4300.vi_field;
        break;
    }
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readvi[address_low()]) << 32) | *g_r4300.memory.readvi[address_low() + 4];
}

void write_vi()
{
    switch (address_low())
    {
    case 0x0:
        if (g_r4300.vi_register.vi_status != g_r4300.word)
        {
            g_r4300.vi_register.vi_status = g_r4300.word;
            g_core->video_vi_status_changed();
        }
        return;
        break;
    case 0x8:
        if (g_r4300.vi_register.vi_width != g_r4300.word)
        {
            g_r4300.vi_register.vi_width = g_r4300.word;
            g_core->video_vi_width_changed();
        }
        return;
        break;
    case 0x10:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFF7;
        check_interrupt();
        return;
        break;
    }
    *g_r4300.memory.readvi[address_low()] = g_r4300.word;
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
        temp = g_r4300.vi_register.vi_status;
        *((unsigned char *)&temp + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        if (g_r4300.vi_register.vi_status != temp)
        {
            g_r4300.vi_register.vi_status = temp;
            g_core->video_vi_status_changed();
        }
        return;
        break;
    case 0x8:
    case 0x9:
    case 0xa:
    case 0xb:
        temp = g_r4300.vi_register.vi_status;
        *((unsigned char *)&temp + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        if (g_r4300.vi_register.vi_width != temp)
        {
            g_r4300.vi_register.vi_width = temp;
            g_core->video_vi_width_changed();
        }
        return;
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFF7;
        check_interrupt();
        return;
        break;
    }
    *((unsigned char *)g_r4300.memory.readvi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
}

void write_vih()
{
    int32_t temp;
    switch (address_low())
    {
    case 0x0:
    case 0x2:
        temp = g_r4300.vi_register.vi_status;
        *((uint16_t *)((unsigned char *)&temp + ((address_low() & 3) ^ S16))) = g_r4300.hword;
        if (g_r4300.vi_register.vi_status != temp)
        {
            g_r4300.vi_register.vi_status = temp;
            g_core->video_vi_status_changed();
        }
        return;
        break;
    case 0x8:
    case 0xa:
        temp = g_r4300.vi_register.vi_status;
        *((uint16_t *)((unsigned char *)&temp + ((address_low() & 3) ^ S16))) = g_r4300.hword;
        if (g_r4300.vi_register.vi_width != temp)
        {
            g_r4300.vi_register.vi_width = temp;
            g_core->video_vi_width_changed();
        }
        return;
        break;
    case 0x10:
    case 0x12:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFF7;
        check_interrupt();
        return;
        break;
    }
    *((uint16_t *)((unsigned char *)g_r4300.memory.readvi[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
        g_r4300.hword;
}

void write_vid()
{
    switch (address_low())
    {
    case 0x0:
        if (g_r4300.vi_register.vi_status != g_r4300.dword >> 32)
        {
            g_r4300.vi_register.vi_status = g_r4300.dword >> 32;
            g_core->video_vi_status_changed();
        }
        g_r4300.vi_register.vi_origin = g_r4300.dword & 0xFFFFFFFF;
        return;
        break;
    case 0x8:
        if (g_r4300.vi_register.vi_width != g_r4300.dword >> 32)
        {
            g_r4300.vi_register.vi_width = g_r4300.dword >> 32;
            g_core->video_vi_width_changed();
        }
        g_r4300.vi_register.vi_v_intr = g_r4300.dword & 0xFFFFFFFF;
        return;
        break;
    case 0x10:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFF7;
        check_interrupt();
        g_r4300.vi_register.vi_burst = g_r4300.dword & 0xFFFFFFFF;
        return;
        break;
    }
    *g_r4300.memory.readvi[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readvi[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
}

void read_ai()
{
    switch (address_low())
    {
    case 0x4:
        update_count();
        if (g_r4300.ai_register.current_delay != 0 && get_event(AI_INT) != 0 &&
            (get_event(AI_INT) - core_Count) < 0x80000000)
            *g_r4300.rdword = ((get_event(AI_INT) - core_Count) * (int64_t)g_r4300.ai_register.current_len) /
                              g_r4300.ai_register.current_delay;
        else
            *g_r4300.rdword = 0;
        return;
        break;
    }
    *g_r4300.rdword = *(g_r4300.memory.readai[address_low()]);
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
        update_count();
        if (g_r4300.ai_register.current_delay != 0 && get_event(AI_INT) != 0)
            len = ((get_event(AI_INT) - core_Count) * (int64_t)g_r4300.ai_register.current_len) /
                  g_r4300.ai_register.current_delay;
        else
            len = 0;
        *g_r4300.rdword = *((unsigned char *)&len + ((address_low() & 3) ^ S8));
        return;
        break;
    }
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readai[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_aih()
{
    uint32_t len;
    switch (address_low())
    {
    case 0x4:
    case 0x6:
        update_count();
        if (g_r4300.ai_register.current_delay != 0 && get_event(AI_INT) != 0)
            len = ((get_event(AI_INT) - core_Count) * (int64_t)g_r4300.ai_register.current_len) /
                  g_r4300.ai_register.current_delay;
        else
            len = 0;
        *g_r4300.rdword = *((uint16_t *)((unsigned char *)&len + ((address_low() & 3) ^ S16)));
        return;
        break;
    }
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readai[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_aid()
{
    switch (address_low())
    {
    case 0x0:
        update_count();
        if (g_r4300.ai_register.current_delay != 0 && get_event(AI_INT) != 0)
            *g_r4300.rdword = ((get_event(AI_INT) - core_Count) * (int64_t)g_r4300.ai_register.current_len) /
                              g_r4300.ai_register.current_delay;
        else
            *g_r4300.rdword = 0;
        *g_r4300.rdword |= (uint64_t)g_r4300.ai_register.ai_dram_addr << 32;
        return;
        break;
    }
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readai[address_low()]) << 32) | *g_r4300.memory.readai[address_low() + 4];
}

static void ai_len_written()
{
    AudioStream::queue_dma();
    g_core->audio_ai_len_changed();
    g_core->callbacks.ai_len_changed();
}

static void set_ai_dacrate(uint32_t rate)
{
    if (g_r4300.ai_register.ai_dacrate == rate) return;

    AudioStream::before_rate_change();
    g_r4300.ai_register.ai_dacrate = rate;
    g_core->audio_ai_dacrate_changed(g_r4300.sys_type);
    g_core->callbacks.dacrate_changed(g_r4300.sys_type);
}

void write_ai()
{
    uint32_t delay = 0;
    switch (address_low())
    {
    case 0x4:
        g_r4300.ai_register.ai_len = g_r4300.word;
        ai_len_written();
        switch (g_r4300.rom.header.Country_code & 0xFF)
        {
        case 0x44:
        case 0x46:
        case 0x49:
        case 0x50:
        case 0x53:
        case 0x55:
        case 0x58:
        case 0x59: {
            uint32_t f = 49656530 / (g_r4300.ai_register.ai_dacrate + 1);
            if (f) delay = ((uint64_t)g_r4300.ai_register.ai_len * g_r4300.vi_register.vi_delay * 50) / (f * 4);
        }
        break;
        case 0x37:
        case 0x41:
        case 0x45:
        case 0x4a: {
            uint32_t f = 48681812 / (g_r4300.ai_register.ai_dacrate + 1);
            if (f) delay = ((uint64_t)g_r4300.ai_register.ai_len * g_r4300.vi_register.vi_delay * 60) / (f * 4);
        }
        break;
        }
        if (!g_core->cfg->is_audio_delay_enabled) delay = 0;
        if (g_r4300.ai_register.ai_status & 0x40000000) // busy
        {
            g_r4300.ai_register.next_delay = delay;
            g_r4300.ai_register.next_len = g_r4300.ai_register.ai_len;
            g_r4300.ai_register.ai_status |= 0x80000000;
        }
        else
        {
            g_r4300.ai_register.current_delay = delay;
            g_r4300.ai_register.current_len = g_r4300.ai_register.ai_len;
            update_count();
            add_interrupt_event(AI_INT, delay);
            g_r4300.ai_register.ai_status |= 0x40000000;
        }
        return;
        break;
    case 0xc:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFB;
        check_interrupt();
        return;
        break;
    case 0x10:
        set_ai_dacrate(g_r4300.word);
        return;
        break;
    }
    *g_r4300.memory.readai[address_low()] = g_r4300.word;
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
        temp = g_r4300.ai_register.ai_len;
        *((unsigned char *)&temp + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        g_r4300.ai_register.ai_len = temp;
        ai_len_written();
        switch (g_r4300.rom.header.Country_code & 0xFF)
        {
        case 0x44:
        case 0x46:
        case 0x49:
        case 0x50:
        case 0x53:
        case 0x55:
        case 0x58:
        case 0x59:
            delay = ((uint64_t)g_r4300.ai_register.ai_len * (g_r4300.ai_register.ai_dacrate + 1) *
                        g_r4300.vi_register.vi_delay * 50) /
                    49656530;
            break;
        case 0x37:
        case 0x41:
        case 0x45:
        case 0x4a:
            delay = ((uint64_t)g_r4300.ai_register.ai_len * (g_r4300.ai_register.ai_dacrate + 1) *
                        g_r4300.vi_register.vi_delay * 60) /
                    48681812;
            break;
        }
        // delay = 0;
        if (g_r4300.ai_register.ai_status & 0x40000000) // busy
        {
            g_r4300.ai_register.next_delay = delay;
            g_r4300.ai_register.next_len = g_r4300.ai_register.ai_len;
            g_r4300.ai_register.ai_status |= 0x80000000;
        }
        else
        {
            g_r4300.ai_register.current_delay = delay;
            g_r4300.ai_register.current_len = g_r4300.ai_register.ai_len;
            update_count();
            add_interrupt_event(AI_INT, delay / 2);
            g_r4300.ai_register.ai_status |= 0x40000000;
        }
        return;
        break;
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFB;
        check_interrupt();
        return;
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        temp = g_r4300.ai_register.ai_dacrate;
        *((unsigned char *)&temp + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        set_ai_dacrate(temp);
        return;
        break;
    }
    *((unsigned char *)g_r4300.memory.readai[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
}

void write_aih()
{
    int32_t temp;
    uint32_t delay = 0;
    switch (address_low())
    {
    case 0x4:
    case 0x6:
        temp = g_r4300.ai_register.ai_len;
        *((uint16_t *)((unsigned char *)&temp + ((address_low() & 3) ^ S16))) = g_r4300.hword;
        g_r4300.ai_register.ai_len = temp;
        ai_len_written();
        switch (g_r4300.rom.header.Country_code & 0xFF)
        {
        case 0x44:
        case 0x46:
        case 0x49:
        case 0x50:
        case 0x53:
        case 0x55:
        case 0x58:
        case 0x59:
            delay = ((uint64_t)g_r4300.ai_register.ai_len * (g_r4300.ai_register.ai_dacrate + 1) *
                        g_r4300.vi_register.vi_delay * 50) /
                    49656530;
            break;
        case 0x37:
        case 0x41:
        case 0x45:
        case 0x4a:
            delay = ((uint64_t)g_r4300.ai_register.ai_len * (g_r4300.ai_register.ai_dacrate + 1) *
                        g_r4300.vi_register.vi_delay * 60) /
                    48681812;
            break;
        }
        if (!g_core->cfg->is_audio_delay_enabled) delay = 0;
        if (g_r4300.ai_register.ai_status & 0x40000000) // busy
        {
            g_r4300.ai_register.next_delay = delay;
            g_r4300.ai_register.next_len = g_r4300.ai_register.ai_len;
            g_r4300.ai_register.ai_status |= 0x80000000;
        }
        else
        {
            g_r4300.ai_register.current_delay = delay;
            g_r4300.ai_register.current_len = g_r4300.ai_register.ai_len;
            update_count();
            add_interrupt_event(AI_INT, delay / 2);
            g_r4300.ai_register.ai_status |= 0x40000000;
        }
        return;
        break;
    case 0xc:
    case 0xe:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFB;
        check_interrupt();
        return;
        break;
    case 0x10:
    case 0x12:
        temp = g_r4300.ai_register.ai_dacrate;
        *((uint16_t *)((unsigned char *)&temp + ((address_low() & 3) ^ S16))) = g_r4300.hword;
        set_ai_dacrate(temp);
        return;
        break;
    }
    *((uint16_t *)((unsigned char *)g_r4300.memory.readai[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
        g_r4300.hword;
}

void write_aid()
{
    uint32_t delay = 0;
    switch (address_low())
    {
    case 0x0:
        g_r4300.ai_register.ai_dram_addr = g_r4300.dword >> 32;
        g_r4300.ai_register.ai_len = g_r4300.dword & 0xFFFFFFFF;
        ai_len_written();
        switch (g_r4300.rom.header.Country_code & 0xFF)
        {
        case 0x44:
        case 0x46:
        case 0x49:
        case 0x50:
        case 0x53:
        case 0x55:
        case 0x58:
        case 0x59:
            delay = ((uint64_t)g_r4300.ai_register.ai_len * (g_r4300.ai_register.ai_dacrate + 1) *
                        g_r4300.vi_register.vi_delay * 50) /
                    49656530;
            break;
        case 0x37:
        case 0x41:
        case 0x45:
        case 0x4a:
            delay = ((uint64_t)g_r4300.ai_register.ai_len * (g_r4300.ai_register.ai_dacrate + 1) *
                        g_r4300.vi_register.vi_delay * 60) /
                    48681812;
            break;
        }
        if (!g_core->cfg->is_audio_delay_enabled) delay = 0;
        if (g_r4300.ai_register.ai_status & 0x40000000) // busy
        {
            g_r4300.ai_register.next_delay = delay;
            g_r4300.ai_register.next_len = g_r4300.ai_register.ai_len;
            g_r4300.ai_register.ai_status |= 0x80000000;
        }
        else
        {
            g_r4300.ai_register.current_delay = delay;
            g_r4300.ai_register.current_len = g_r4300.ai_register.ai_len;
            update_count();
            add_interrupt_event(AI_INT, delay / 2);
            g_r4300.ai_register.ai_status |= 0x40000000;
        }
        return;
        break;
    case 0x8:
        g_r4300.ai_register.ai_control = g_r4300.dword >> 32;
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFB;
        check_interrupt();
        return;
        break;
    case 0x10:
        set_ai_dacrate(g_r4300.dword >> 32);
        g_r4300.ai_register.ai_bitrate = g_r4300.dword & 0xFFFFFFFF;
        return;
        break;
    }
    *g_r4300.memory.readai[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readai[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
}

void read_pi()
{
    *g_r4300.rdword = *(g_r4300.memory.readpi[address_low()]);
}

void read_pib()
{
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readpi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_pih()
{
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readpi[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_pid()
{
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readpi[address_low()]) << 32) | *g_r4300.memory.readpi[address_low() + 4];
}

void write_pi()
{
    switch (address_low())
    {
    case 0x0:
        g_r4300.pi_register.pi_dram_addr_reg = g_r4300.word & 0x00FFFFFE;
        return;
        break;
    case 0x8:
        g_r4300.pi_register.pi_rd_len_reg = g_r4300.word;
        dma_pi_read();
        return;
        break;
    case 0xc:
        g_r4300.pi_register.pi_wr_len_reg = g_r4300.word;
        dma_pi_write();
        return;
        break;
    case 0x10:
        if (g_r4300.word & 2) g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFEF;
        check_interrupt();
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
        *g_r4300.memory.readpi[address_low()] = g_r4300.word & 0xFF;
        return;
        break;
    }
    *g_r4300.memory.readpi[address_low()] = g_r4300.word;
}

void write_pib()
{
    switch (address_low())
    {
    case 0x8:
    case 0x9:
    case 0xa:
    case 0xb:
        *((unsigned char *)&g_r4300.pi_register.pi_rd_len_reg + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        dma_pi_read();
        return;
        break;
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
        *((unsigned char *)&g_r4300.pi_register.pi_wr_len_reg + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        dma_pi_write();
        return;
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        if (g_r4300.word) g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFEF;
        check_interrupt();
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
    *((unsigned char *)g_r4300.memory.readpi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
}

void write_pih()
{
    switch (address_low())
    {
    case 0x8:
    case 0xa:
        *((uint16_t *)((unsigned char *)&g_r4300.pi_register.pi_rd_len_reg + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
        dma_pi_read();
        return;
        break;
    case 0xc:
    case 0xe:
        *((uint16_t *)((unsigned char *)&g_r4300.pi_register.pi_wr_len_reg + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
        dma_pi_write();
        return;
        break;
    case 0x10:
    case 0x12:
        if (g_r4300.word) g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFEF;
        check_interrupt();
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
        *((uint16_t *)((unsigned char *)g_r4300.memory.readpi[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
            g_r4300.hword & 0xFF;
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
    *((uint16_t *)((unsigned char *)g_r4300.memory.readpi[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
        g_r4300.hword;
}

void write_pid()
{
    switch (address_low())
    {
    case 0x8:
        g_r4300.pi_register.pi_rd_len_reg = g_r4300.dword >> 32;
        dma_pi_read();
        g_r4300.pi_register.pi_wr_len_reg = g_r4300.dword & 0xFFFFFFFF;
        dma_pi_write();
        return;
        break;
    case 0x10:
        if (g_r4300.word) g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFEF;
        check_interrupt();
        *g_r4300.memory.readpi[address_low() + 4] = g_r4300.dword & 0xFF;
        return;
        break;
    case 0x18:
    case 0x20:
    case 0x28:
    case 0x30:
        *g_r4300.memory.readpi[address_low()] = (g_r4300.dword >> 32) & 0xFF;
        *g_r4300.memory.readpi[address_low() + 4] = g_r4300.dword & 0xFF;
        return;
        break;
    }
    *g_r4300.memory.readpi[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readpi[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
}

void read_ri()
{
    *g_r4300.rdword = *(g_r4300.memory.readri[address_low()]);
}

void read_rib()
{
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readri[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_rih()
{
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readri[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_rid()
{
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readri[address_low()]) << 32) | *g_r4300.memory.readri[address_low() + 4];
}

void write_ri()
{
    *g_r4300.memory.readri[address_low()] = g_r4300.word;
}

void write_rib()
{
    *((unsigned char *)g_r4300.memory.readri[address_low() & 0xfffc] + ((address_low() & 3) ^ S8)) = g_r4300.byte;
}

void write_rih()
{
    *((uint16_t *)((unsigned char *)g_r4300.memory.readri[address_low() & 0xfffc] + ((address_low() & 3) ^ S16))) =
        g_r4300.hword;
}

void write_rid()
{
    *g_r4300.memory.readri[address_low()] = g_r4300.dword >> 32;
    *g_r4300.memory.readri[address_low() + 4] = g_r4300.dword & 0xFFFFFFFF;
}

void read_si()
{
    *g_r4300.rdword = *(g_r4300.memory.readsi[address_low()]);
}

void read_sib()
{
    *g_r4300.rdword = *((unsigned char *)g_r4300.memory.readsi[address_low() & 0xfffc] + ((address_low() & 3) ^ S8));
}

void read_sih()
{
    *g_r4300.rdword =
        *((uint16_t *)((unsigned char *)g_r4300.memory.readsi[address_low() & 0xfffc] + ((address_low() & 3) ^ S16)));
}

void read_sid()
{
    *g_r4300.rdword =
        ((uint64_t)(*g_r4300.memory.readsi[address_low()]) << 32) | *g_r4300.memory.readsi[address_low() + 4];
}

void write_si()
{
    switch (address_low())
    {
    case 0x0:
        g_r4300.si_register.si_dram_addr = g_r4300.word;
        return;
        break;
    case 0x4:
        g_r4300.si_register.si_pif_addr_rd64b = g_r4300.word;
        dma_si_read();
        return;
        break;
    case 0x10:
        g_r4300.si_register.si_pif_addr_wr64b = g_r4300.word;
        dma_si_write();
        return;
        break;
    case 0x18:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFD;
        g_r4300.si_register.si_status &= ~0x1000;
        check_interrupt();
        return;
        break;
    }
}

void write_sib()
{
    switch (address_low())
    {
    case 0x0:
    case 0x1:
    case 0x2:
    case 0x3:
        *((unsigned char *)&g_r4300.si_register.si_dram_addr + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        return;
        break;
    case 0x4:
    case 0x5:
    case 0x6:
    case 0x7:
        *((unsigned char *)&g_r4300.si_register.si_pif_addr_rd64b + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        dma_si_read();
        return;
        break;
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        *((unsigned char *)&g_r4300.si_register.si_pif_addr_wr64b + ((address_low() & 3) ^ S8)) = g_r4300.byte;
        dma_si_write();
        return;
        break;
    case 0x18:
    case 0x19:
    case 0x1a:
    case 0x1b:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFD;
        g_r4300.si_register.si_status &= ~0x1000;
        check_interrupt();
        return;
        break;
    }
}

void write_sih()
{
    switch (address_low())
    {
    case 0x0:
    case 0x2:
        *((uint16_t *)((unsigned char *)&g_r4300.si_register.si_dram_addr + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
        return;
        break;
    case 0x4:
    case 0x6:
        *((uint16_t *)((unsigned char *)&g_r4300.si_register.si_pif_addr_rd64b + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
        dma_si_read();
        return;
        break;
    case 0x10:
    case 0x12:
        *((uint16_t *)((unsigned char *)&g_r4300.si_register.si_pif_addr_wr64b + ((address_low() & 3) ^ S16))) =
            g_r4300.hword;
        dma_si_write();
        return;
        break;
    case 0x18:
    case 0x1a:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFD;
        g_r4300.si_register.si_status &= ~0x1000;
        check_interrupt();
        return;
        break;
    }
}

void write_sid()
{
    switch (address_low())
    {
    case 0x0:
        g_r4300.si_register.si_dram_addr = g_r4300.dword >> 32;
        g_r4300.si_register.si_pif_addr_rd64b = g_r4300.dword & 0xFFFFFFFF;
        dma_si_read();
        return;
        break;
    case 0x10:
        g_r4300.si_register.si_pif_addr_wr64b = g_r4300.dword >> 32;
        dma_si_write();
        return;
        break;
    case 0x18:
        g_r4300.MI_register.mi_intr_reg &= 0xFFFFFFFD;
        g_r4300.si_register.si_status &= ~0x1000;
        check_interrupt();
        return;
        break;
    }
}

void read_flashram_status()
{
    if (g_r4300.flashram_state.use_flashram != -1 && address_low() == 0)
    {
        *g_r4300.rdword = flashram_status();
        g_r4300.flashram_state.use_flashram = 1;
    }
    else
    {
        g_core->log_error("unknown read in read_flashram_status");
    }
}

void read_flashram_statusb()
{
    g_core->log_error("read_flashram_statusb");
}

void read_flashram_statush()
{
    g_core->log_error("read_flashram_statush");
}

void read_flashram_statusd()
{
    g_core->log_error("read_flashram_statusd");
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
    if (g_r4300.flashram_state.use_flashram != -1 && address_low() == 0)
    {
        flashram_command(g_r4300.word);
        g_r4300.flashram_state.use_flashram = 1;
    }
    else
    {
        g_core->log_error("unknown write in write_flashram_command");
    }
}

void write_flashram_commandb()
{
    g_core->log_error("write_flashram_commandb");
}

void write_flashram_commandh()
{
    g_core->log_error("write_flashram_commandh");
}

void write_flashram_commandd()
{
    g_core->log_error("write_flashram_commandd");
}

void read_rom()
{
    if (g_r4300.memory.rom_last_write)
    {
        *g_r4300.rdword = g_r4300.memory.rom_last_write;
        g_r4300.memory.rom_last_write = 0;
    }
    else
        *g_r4300.rdword = *((uint32_t *)(g_r4300.rom.data + (g_r4300.address & 0x07FFFFFF)));
}

void read_romb()
{
    *g_r4300.rdword = *(g_r4300.rom.data + ((g_r4300.address ^ S8) & 0x07FFFFFF));
}

void read_romh()
{
    *g_r4300.rdword = *((uint16_t *)(g_r4300.rom.data + ((g_r4300.address ^ S16) & 0x07FFFFFF)));
}

void read_romd()
{
    *g_r4300.rdword = ((uint64_t)(*((uint32_t *)(g_r4300.rom.data + (g_r4300.address & 0x07FFFFFF)))) << 32) |
                      *((uint32_t *)(g_r4300.rom.data + ((g_r4300.address + 4) & 0x07FFFFFF)));
}

void write_rom()
{
    g_r4300.memory.rom_last_write = g_r4300.word;
}

void read_pif()
{
    *g_r4300.rdword = std::byteswap(*((uint32_t *)(g_r4300.PIF_RAMb + (g_r4300.address & 0x7FF) - 0x7C0)));
}

void read_pifb()
{
    *g_r4300.rdword = *(g_r4300.PIF_RAMb + ((g_r4300.address & 0x7FF) - 0x7C0));
}

void read_pifh()
{
    *g_r4300.rdword = (*(g_r4300.PIF_RAMb + ((g_r4300.address & 0x7FF) - 0x7C0)) << 8) |
                      *(g_r4300.PIF_RAMb + (((g_r4300.address + 1) & 0x7FF) - 0x7C0));
}

void read_pifd()
{
    *g_r4300.rdword =
        ((uint64_t)std::byteswap(*((uint32_t *)(g_r4300.PIF_RAMb + (g_r4300.address & 0x7FF) - 0x7C0))) << 32) |
        std::byteswap(*((uint32_t *)(g_r4300.PIF_RAMb + ((g_r4300.address + 4) & 0x7FF) - 0x7C0)));
}

void write_pif()
{
    *((uint32_t *)(g_r4300.PIF_RAMb + (g_r4300.address & 0x7FF) - 0x7C0)) = std::byteswap(g_r4300.word);
    if ((g_r4300.address & 0x7FF) == 0x7FC)
    {
        if (g_r4300.PIF_RAMb[0x3F] == 0x08)
        {
            g_r4300.PIF_RAMb[0x3F] = 0;
            update_count();
            add_interrupt_event(SI_INT, /*0x100*/ 0x900);
        }
        else
            update_pif_write();
    }
}

void write_pifb()
{
    *(g_r4300.PIF_RAMb + (g_r4300.address & 0x7FF) - 0x7C0) = g_r4300.byte;
    if ((g_r4300.address & 0x7FF) == 0x7FF)
    {
        if (g_r4300.PIF_RAMb[0x3F] == 0x08)
        {
            g_r4300.PIF_RAMb[0x3F] = 0;
            update_count();
            add_interrupt_event(SI_INT, /*0x100*/ 0x900);
        }
        else
            update_pif_write();
    }
}

void write_pifh()
{
    *(g_r4300.PIF_RAMb + (g_r4300.address & 0x7FF) - 0x7C0) = g_r4300.hword >> 8;
    *(g_r4300.PIF_RAMb + ((g_r4300.address + 1) & 0x7FF) - 0x7C0) = g_r4300.hword & 0xFF;
    if ((g_r4300.address & 0x7FF) == 0x7FE)
    {
        if (g_r4300.PIF_RAMb[0x3F] == 0x08)
        {
            g_r4300.PIF_RAMb[0x3F] = 0;
            update_count();
            add_interrupt_event(SI_INT, /*0x100*/ 0x900);
        }
        else
            update_pif_write();
    }
}

void write_pifd()
{
    *((uint32_t *)(g_r4300.PIF_RAMb + (g_r4300.address & 0x7FF) - 0x7C0)) =
        std::byteswap((uint32_t)(g_r4300.dword >> 32));
    *((uint32_t *)(g_r4300.PIF_RAMb + (g_r4300.address & 0x7FF) - 0x7C0)) =
        std::byteswap((uint32_t)(g_r4300.dword & 0xFFFFFFFF));
    if ((g_r4300.address & 0x7FF) == 0x7F8)
    {
        if (g_r4300.PIF_RAMb[0x3F] == 0x08)
        {
            g_r4300.PIF_RAMb[0x3F] = 0;
            update_count();
            add_interrupt_event(SI_INT, /*0x100*/ 0x900);
        }
        else
            update_pif_write();
    }
}

void read_sc_reg()
{
    *g_r4300.rdword = read_summercart(g_r4300.address);
}

void read_sc_regb()
{
    *g_r4300.rdword = read_summercart(g_r4300.address) >> ((g_r4300.address & 3) << 3) & 0xFF;
}

void read_sc_regh()
{
    *g_r4300.rdword = read_summercart(g_r4300.address) >> ((g_r4300.address & 2) << 3) & 0xFFFF;
}

void read_sc_regd()
{
    critical_stop("read_sc_regd not supported by RCP");
}

void write_sc_reg()
{
    write_summercart(g_r4300.address, g_r4300.word);
}

void write_sc_regb()
{
    /* necesito la palabra completa pero no lo tengo en el recompilador */
    write_summercart(g_r4300.address, g_r4300.byte << ((~g_r4300.address & 3) << 3));
}

void write_sc_regh()
{
    write_summercart(g_r4300.address, g_r4300.hword << ((~g_r4300.address & 2) << 3));
}

void write_sc_regd()
{
    write_summercart(g_r4300.address, g_r4300.dword >> 32);
}
