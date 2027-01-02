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
#include <R4300/BlockCache.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#endif
#include <R4300/Timers.hpp>
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>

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

/**
 * The handlers for all access sizes of a 64 KiB page.
 */
struct PageHandlers
{
    void (*read)();
    void (*readb)();
    void (*readh)();
    void (*readd)();
    void (*write)();
    void (*writeb)();
    void (*writeh)();
    void (*writed)();
};

// Names the handlers of all access sizes after the word handlers.
#define PAGE_HANDLERS(r, w)                                                                                            \
    PageHandlers                                                                                                       \
    {                                                                                                                  \
        r, r##b, r##h, r##d, w, w##b, w##h, w##d                                                                       \
    }

constexpr auto nomem_handlers = PAGE_HANDLERS(read_nomem, write_nomem);
constexpr auto nothing_handlers = PAGE_HANDLERS(read_nothing, write_nothing);
constexpr auto rdram_handlers = PAGE_HANDLERS(read_rdram, write_rdram);
constexpr auto rdram_fb_handlers = PAGE_HANDLERS(read_rdramFB, write_rdramFB);

using RegisterTables = decltype(R4300::R4300State::memory);

/**
 * A device whose registers are accessed through one of the register tables. Its functions handle accesses of any size,
 * and devices with side effects override them.
 */
template <auto Table> struct Registers
{
    template <typename T> static void read();
    template <typename T> static void write();
};

struct RdramRegisters : Registers<&RegisterTables::readrdramreg>
{
    template <typename T> static void write();
};

struct SpRegisters : Registers<&RegisterTables::readrspreg>
{
    template <typename T> static void read();
    template <typename T> static void write();
};

struct RspRegisters : Registers<&RegisterTables::readrsp>
{
    template <typename T> static void write();
};

struct DpcRegisters : Registers<&RegisterTables::readdp>
{
    template <typename T> static void write();
};

using DpsRegisters = Registers<&RegisterTables::readdps>;

struct MiRegisters : Registers<&RegisterTables::readmi>
{
    template <typename T> static void write();
};

struct ViRegisters : Registers<&RegisterTables::readvi>
{
    template <typename T> static void read();
    template <typename T> static void write();
};

struct AiRegisters : Registers<&RegisterTables::readai>
{
    template <typename T> static void read();
    template <typename T> static void write();
};

struct PiRegisters : Registers<&RegisterTables::readpi>
{
    template <typename T> static void read();
    template <typename T> static void write();
};

using RiRegisters = Registers<&RegisterTables::readri>;

struct SiRegisters : Registers<&RegisterTables::readsi>
{
    template <typename T> static void write();
};

template <typename Device>
constexpr PageHandlers device_handlers{Device::template read<uint32_t>, Device::template read<uint8_t>,
    Device::template read<uint16_t>, Device::template read<uint64_t>, Device::template write<uint32_t>,
    Device::template write<uint8_t>, Device::template write<uint16_t>, Device::template write<uint64_t>};

static void set_write_handlers(uint32_t index, const PageHandlers &handlers)
{
    R4300::g_state.writemem[index] = handlers.write;
    R4300::g_state.writememb[index] = handlers.writeb;
    R4300::g_state.writememh[index] = handlers.writeh;
    R4300::g_state.writememd[index] = handlers.writed;
}

static void set_handlers(uint32_t index, const PageHandlers &handlers)
{
    R4300::g_state.readmem[index] = handlers.read;
    R4300::g_state.readmemb[index] = handlers.readb;
    R4300::g_state.readmemh[index] = handlers.readh;
    R4300::g_state.readmemd[index] = handlers.readd;
    set_write_handlers(index, handlers);
}

/**
 * Installs handlers for the pages [first, end) of both KSEG0 and KSEG1. Pages are counted from the segment's start.
 */
static void map_pages(uint32_t first, uint32_t end, const PageHandlers &handlers)
{
    for (uint32_t page = first; page < end; ++page)
    {
        set_handlers(0x8000 + page, handlers);
        set_handlers(0xa000 + page, handlers);
    }
}

static void map_page(uint32_t page, const PageHandlers &handlers)
{
    map_pages(page, page + 1, handlers);
}

/**
 * Points a device's register offsets at its registers, in steps of 4 bytes. All offsets past the last register read as
 * unmapped.
 */
static void map_registers(uint32_t *(&table)[0x10000], std::initializer_list<uint32_t *> registers)
{
    size_t offset = 0;
    for (uint32_t *reg : registers)
    {
        table[offset] = reg;
        offset += 4;
    }
    std::fill(table + offset, table + std::size(table), &R4300::g_state.memory.unmapped_value);
}

/**
 * Calls the function with the bounds of the physical addresses of each framebuffer.
 */
template <typename F> static void for_each_framebuffer(F &&function)
{
    for (const auto &buffer : R4300::g_state.memory.framebuffer_infos)
    {
        if (!buffer.addr) continue;
        const int32_t start = buffer.addr & 0x7FFFFF;
        // The dimensions come from the game, so the framebuffer may not fit into RDRAM.
        const uint64_t bytes = static_cast<uint64_t>(buffer.width) * buffer.height * buffer.size;
        const int32_t end = start + static_cast<int32_t>(std::min<uint64_t>(bytes, rdram_size - start)) - 1;
        function(start, end);
    }
}

int32_t init()
{
    auto &state = R4300::g_state;
    auto &memory = state.memory;
    uint32_t *const unmapped = &memory.unmapped_value;

    state.total_frames = 0;
    state.lag_count = 0;

    for (uint32_t i = 0; i < std::size(state.readmem); ++i) set_handlers(i, nomem_handlers);

#ifdef MUPEN64RR_ENABLE_DYNAREC
    Dynarec::unprotect_all_rdram();
#endif
    std::ranges::fill(state.rdram, 0);
    std::ranges::fill(state.SP_DMEM, 0);
    std::ranges::fill(state.PIF_RAM, 0);

    // RDRAM and the RCP. MI is mapped separately below.
    map_pages(0x000, 0x080, rdram_handlers);
    map_pages(0x080, 0x430, nothing_handlers);
    map_pages(0x431, 0x800, nothing_handlers);
    map_page(0x3f0, device_handlers<RdramRegisters>);
    map_pages(0x400, 0x404, PAGE_HANDLERS(read_rsp_mem, write_rsp_mem));
    map_page(0x404, device_handlers<SpRegisters>);
    map_page(0x408, device_handlers<RspRegisters>);
    map_page(0x410, device_handlers<DpcRegisters>);
    map_page(0x420, device_handlers<DpsRegisters>);
    map_page(0x440, device_handlers<ViRegisters>);
    map_page(0x450, device_handlers<AiRegisters>);
    map_page(0x460, device_handlers<PiRegisters>);
    map_page(0x470, device_handlers<RiRegisters>);
    map_page(0x480, device_handlers<SiRegisters>);

    // COMPAT: MI only handles reads through KSEG1. KSEG0 reads stay unmapped.
    set_handlers(0xa430, device_handlers<MiRegisters>);
    set_write_handlers(0x8430, device_handlers<MiRegisters>);

    // Flashram / SRAM.
    map_page(0x800, PageHandlers{read_flashram_status, read_flashram_statusb, read_flashram_statush,
                        read_flashram_statusd, write_nothing, write_nothingb, write_nothingh, write_nothingd});
    map_page(0x801, PAGE_HANDLERS(read_nothing, write_flashram_command));
    map_pages(0x802, 0x1000, nothing_handlers);

    // Cartridge ROM. Only writes through KSEG1 reach it.
    const uint32_t rom_pages = static_cast<uint32_t>(state.rom.size >> 16);
    map_pages(0x1000, 0x1000 + rom_pages, PAGE_HANDLERS(read_rom, write_nothing));
    for (uint32_t page = 0; page < rom_pages; ++page)
        set_write_handlers(0xb000 + page, PAGE_HANDLERS(read_rom, write_rom));
    map_pages(0x1000 + rom_pages, 0x1fc0, nothing_handlers);

    map_page(0x1fc0, PAGE_HANDLERS(read_pif, write_pif));
    map_pages(0x1fc1, 0x2000, nothing_handlers);

    // ISViewer, used by homebrew and emulator test ROMs such as nemu64-test.
    if (g_params->callbacks.isviewer_output)
    {
        map_page(0x13ff,
            {ISViewer::read_word, ISViewer::read_byte, ISViewer::read_halfword, ISViewer::read_doubleword,
                ISViewer::write_word, ISViewer::write_byte, ISViewer::write_halfword, ISViewer::write_doubleword});
        ISViewer::init();
    }

    if (g_params->cfg->use_summercart)
    {
        map_page(0x1fff, PAGE_HANDLERS(read_sc_reg, write_sc_reg));
        Summercart::init();
    }

    state.rdram_register = {.rdram_config = 0xB4190010}; // read-only on RDRAM chips
    auto &rdr = state.rdram_register;
    map_registers(memory.readrdramreg, {&rdr.rdram_config, &rdr.rdram_device_id, &rdr.rdram_delay, &rdr.rdram_mode,
                                           &rdr.rdram_ref_interval, &rdr.rdram_ref_row, &rdr.rdram_ras_interval,
                                           &rdr.rdram_min_interval, &rdr.rdram_addr_select, &rdr.rdram_device_manuf});

    state.sp_register = {.sp_status_reg = 1, .halt = 1};
    auto &sp = state.sp_register;
    map_registers(
        memory.readrspreg, {&sp.sp_mem_addr_reg, &sp.sp_dram_addr_reg, &sp.sp_rd_len_reg, &sp.sp_wr_len_reg,
                               &sp.sp_status_reg, &sp.sp_dma_full_reg, &sp.sp_dma_busy_reg, &sp.sp_semaphore_reg});

    state.rsp_register = {};
    map_registers(memory.readrsp, {&state.rsp_register.rsp_pc, &state.rsp_register.rsp_ibist});

    state.dpc_register = {};
    auto &dpc = state.dpc_register;
    map_registers(memory.readdp, {&dpc.dpc_start, &dpc.dpc_end, &dpc.dpc_current, &dpc.dpc_status, &dpc.dpc_clock,
                                     &dpc.dpc_bufbusy, &dpc.dpc_pipebusy, &dpc.dpc_tmem});

    state.dps_register = {};
    auto &dps = state.dps_register;
    map_registers(memory.readdps, {&dps.dps_tbist, &dps.dps_test_mode, &dps.dps_buftest_addr, &dps.dps_buftest_data});

    state.MI_register = {.mi_version_reg = 0x02020102};
    auto &mi = state.MI_register;
    map_registers(memory.readmi, {&mi.mi_init_mode_reg, &mi.mi_version_reg, &mi.mi_intr_reg, &mi.mi_intr_mask_reg});

    // vi_delay is not a hardware register, and survives resets.
    state.vi_register = {.vi_delay = state.vi_register.vi_delay};
    auto &vi = state.vi_register;
    map_registers(memory.readvi, {&vi.vi_status, &vi.vi_origin, &vi.vi_width, &vi.vi_v_intr, &vi.vi_current,
                                     &vi.vi_burst, &vi.vi_v_sync, &vi.vi_h_sync, &vi.vi_leap, &vi.vi_h_start,
                                     &vi.vi_v_start, &vi.vi_v_burst, &vi.vi_x_scale, &vi.vi_y_scale});

    state.ai_register = {};
    auto &ai = state.ai_register;
    map_registers(
        memory.readai, {&ai.ai_dram_addr, &ai.ai_len, &ai.ai_control, &ai.ai_status, &ai.ai_dacrate, &ai.ai_bitrate});

    state.pi_register = {};
    auto &pi = state.pi_register;
    map_registers(memory.readpi,
        {&pi.pi_dram_addr_reg, &pi.pi_cart_addr_reg, &pi.pi_rd_len_reg, &pi.pi_wr_len_reg, &pi.read_pi_status_reg,
            &pi.pi_bsd_dom1_lat_reg, &pi.pi_bsd_dom1_pwd_reg, &pi.pi_bsd_dom1_pgs_reg, &pi.pi_bsd_dom1_rls_reg,
            &pi.pi_bsd_dom2_lat_reg, &pi.pi_bsd_dom2_pwd_reg, &pi.pi_bsd_dom2_pgs_reg, &pi.pi_bsd_dom2_rls_reg});

    state.ri_register = {.ri_select = 0x14};
    auto &ri = state.ri_register;
    map_registers(memory.readri, {&ri.ri_mode, &ri.ri_config, &ri.ri_current_load, &ri.ri_select, &ri.ri_refresh,
                                     &ri.ri_latency, &ri.ri_error, &ri.ri_werror});

    state.si_register = {};
    auto &si = state.si_register;
    map_registers(memory.readsi,
        {&si.si_dram_addr, &si.si_pif_addr_rd64b, unmapped, unmapped, &si.si_pif_addr_wr64b, unmapped, &si.si_status});

    memory.rom_write_pending = false;
    state.flashram_state.use_flashram = 0;
    FlashRAM::init();

    memory.framebuffer_infos[0].addr = 0;
    state.fast_memory = 1;
    memory.first_framebuffer_setting = 1;

    g_params->log_info("memory initialized");
    return 0;
}

#undef PAGE_HANDLERS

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
                for_each_framebuffer(
                    [](int32_t start, int32_t end) { map_pages(start >> 16, (end >> 16) + 1, rdram_handlers); });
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
            Interrupt::add_interrupt_event(Interrupt::DP_INT,
                R4300::get_sync_config().accurate_rdp_completion ? dp_int_accurate_delay : sp_int_delay);

            g_params->callbacks.frame();

            // protecting new frame buffers
            if (g_params->video_fb_get_frame_buffer_info && g_params->video_fb_read && g_params->video_fb_write)
            {
                g_params->video_fb_get_frame_buffer_info(R4300::g_state.memory.framebuffer_infos);
            }

            if (g_params->video_fb_get_frame_buffer_info && g_params->video_fb_read && g_params->video_fb_write &&
                R4300::g_state.memory.framebuffer_infos[0].addr)
            {
                for_each_framebuffer([](int32_t start, int32_t end) {
                    map_pages(start >> 16, (end >> 16) + 1, rdram_fb_handlers);
                    for (int32_t page = start >> 12; page <= (end >> 12); page++)
                        R4300::g_state.memory.framebuffer_read[page] = 1;
                    if (R4300::g_state.memory.first_framebuffer_setting)
                    {
                        R4300::g_state.memory.first_framebuffer_setting = 0;
                        R4300::g_state.fast_memory = 0;
                        for (int32_t page = 0; page < 0x100000; page++) R4300::g_state.invalid_code[page] = 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
                        Dynarec::free_blocks();
#endif
                    }
                });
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
        if (R4300::is_compiled_from(R4300::g_state.address))
            R4300::g_state.invalid_code[R4300::g_state.address >> 12] = 1;
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 1);
    if (R4300::g_state.address == 0x00000000) return;
    write_word_in_memory();
}

void write_nomemb()
{
    if (!R4300::g_state.interpcore && !R4300::g_state.invalid_code[R4300::g_state.address >> 12])
        if (R4300::is_compiled_from(R4300::g_state.address))
            R4300::g_state.invalid_code[R4300::g_state.address >> 12] = 1;
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 1);
    if (R4300::g_state.address == 0x00000000) return;
    write_byte_in_memory();
}

void write_nomemh()
{
    if (!R4300::g_state.interpcore && !R4300::g_state.invalid_code[R4300::g_state.address >> 12])
        if (R4300::is_compiled_from(R4300::g_state.address))
            R4300::g_state.invalid_code[R4300::g_state.address >> 12] = 1;
    R4300::g_state.address = TLB::virtual_to_physical_address(R4300::g_state.address, 1);
    if (R4300::g_state.address == 0x00000000) return;
    write_hword_in_memory();
}

void write_nomemd()
{
    if (!R4300::g_state.interpcore && !R4300::g_state.invalid_code[R4300::g_state.address >> 12])
        if (R4300::is_compiled_from(R4300::g_state.address))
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

// Lets the video plugin write the framebuffer page that's about to be read back into RDRAM.
static void sync_framebuffer_read()
{
    for_each_framebuffer([](int32_t start, int32_t end) {
        const uint32_t offset = R4300::g_state.address & 0x7FFFFF;
        if (offset >= start && offset <= end && R4300::g_state.memory.framebuffer_read[offset >> 12])
        {
            g_params->video_fb_read(R4300::g_state.address);
            R4300::g_state.memory.framebuffer_read[offset >> 12] = 0;
        }
    });
}

static void notify_framebuffer_write(uint32_t lane_flip, uint32_t size)
{
    for_each_framebuffer([=](int32_t start, int32_t end) {
        const uint32_t offset = R4300::g_state.address & 0x7FFFFF;
        if (offset >= start && offset <= end) g_params->video_fb_write(R4300::g_state.address ^ lane_flip, size);
    });
}

void read_rdramFB()
{
    sync_framebuffer_read();
    read_rdram();
}

void read_rdramFBb()
{
    sync_framebuffer_read();
    read_rdramb();
}

void read_rdramFBh()
{
    sync_framebuffer_read();
    read_rdramh();
}

void read_rdramFBd()
{
    sync_framebuffer_read();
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
    notify_framebuffer_write(0, 4);
    write_rdram();
}

void write_rdramFBb()
{
    notify_framebuffer_write(S8, 1);
    write_rdramb();
}

void write_rdramFBh()
{
    notify_framebuffer_write(S16, 2);
    write_rdramh();
}

void write_rdramFBd()
{
    notify_framebuffer_write(0, 8);
    write_rdramd();
}

// The value that a store of this size writes.
template <typename T> static T stored_value()
{
    if constexpr (sizeof(T) == 1)
        return R4300::g_state.byte;
    else if constexpr (sizeof(T) == 2)
        return R4300::g_state.hword;
    else if constexpr (sizeof(T) == 4)
        return R4300::g_state.word;
    else
        return R4300::g_state.dword;
}

// The part of a register that an access of up to four bytes covers.
template <typename T> static T &lane(uint32_t &reg)
{
    constexpr uint32_t flip = sizeof(T) == 1 ? S8 : sizeof(T) == 2 ? S16 : 0;
    return *reinterpret_cast<T *>(reinterpret_cast<uint8_t *>(&reg) + ((address_low() & 3) ^ flip));
}

// The offset of the accessed register. Halfword accesses at odd offsets don't match any register.
template <typename T> static uint16_t register_offset()
{
    if constexpr (sizeof(T) == 8)
        return address_low();
    else
        return static_cast<uint16_t>(address_low() & ~(4 - sizeof(T)));
}

// Doubleword accesses cover the register and the one after it.
template <typename T> static void read_register(uint32_t *const (&table)[0x10000])
{
    const uint16_t offset = address_low();
    if constexpr (sizeof(T) == 8)
        *R4300::g_state.rdword = (static_cast<uint64_t>(*table[offset]) << 32) | *table[offset + 4];
    else if constexpr (sizeof(T) == 4)
        *R4300::g_state.rdword = *table[offset];
    else
        *R4300::g_state.rdword = lane<T>(*table[offset & 0xfffc]);
}

template <typename T> static void write_register(uint32_t *const (&table)[0x10000])
{
    const uint16_t offset = address_low();
    if constexpr (sizeof(T) == 8)
    {
        *table[offset] = R4300::g_state.dword >> 32;
        *table[offset + 4] = R4300::g_state.dword & 0xFFFFFFFF;
    }
    else if constexpr (sizeof(T) == 4)
        *table[offset] = R4300::g_state.word;
    else
        lane<T>(*table[offset & 0xfffc]) = stored_value<T>();
}

template <auto Table> template <typename T> void Registers<Table>::read()
{
    read_register<T>(R4300::g_state.memory.*Table);
}

template <auto Table> template <typename T> void Registers<Table>::write()
{
    write_register<T>(R4300::g_state.memory.*Table);
}

template <typename T> void RdramRegisters::write()
{
    clear_repeat_mode();
    Registers::write<T>();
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
    if (!R4300::is_compiled_from(dmem_start + address)) return;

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

template <typename T> void SpRegisters::read()
{
    Registers::read<T>();
    // Reading SP_SEMAPHORE acquires it.
    if (register_offset<T>() == (sizeof(T) == 8 ? 0x18 : 0x1c)) R4300::g_state.sp_register.sp_semaphore_reg = 1;
}

template <typename T> void SpRegisters::write()
{
    auto &sp = R4300::g_state.sp_register;
    if constexpr (sizeof(T) == 8)
    {
        switch (address_low())
        {
        case 0x10:
            sp.w_sp_status_reg = R4300::g_state.dword >> 32;
            update_SP();
            return;
        case 0x18:
            sp.sp_semaphore_reg = 0;
            return;
        }
        Registers::write<T>();
        if (address_low() == 0x8)
        {
            DMA::sp_write();
            DMA::sp_read();
        }
    }
    else
    {
        switch (register_offset<T>())
        {
        case 0x10:
            lane<T>(sp.w_sp_status_reg) = stored_value<T>();
            // COMPAT: Byte and halfword writes don't apply the new status.
            if constexpr (sizeof(T) == 4) update_SP();
            return;
        case 0x14:
        case 0x18:
            return;
        }
        Registers::write<T>();
        switch (register_offset<T>())
        {
        case 0x8:
            DMA::sp_write();
            break;
        case 0xc:
            DMA::sp_read();
            break;
        case 0x1c:
            sp.sp_semaphore_reg = 0;
            break;
        }
    }
}

template <typename T> void RspRegisters::write()
{
    Registers::write<T>();
    R4300::g_state.rsp_register.rsp_pc &= 0xFFCu;
}

// NOTE: SM64 and HackerSM64 never touch these registers directly. Their display lists go through the RSP.
static constexpr uint32_t dpc_address_mask = 0xFFFFF8;

static void set_dpc_start()
{
    R4300::g_state.dpc_register.dpc_start &= dpc_address_mask;
    R4300::g_state.dpc_register.dpc_current = R4300::g_state.dpc_register.dpc_start;
}

static void set_dpc_end()
{
    R4300::g_state.dpc_register.dpc_end &= dpc_address_mask;
    g_params->video_process_rdp_list();
    R4300::g_state.MI_register.mi_intr_reg |= 0x20;
    Interrupt::check_interrupt();
}

template <typename T> void DpcRegisters::write()
{
    auto &dpc = R4300::g_state.dpc_register;
    if constexpr (sizeof(T) == 8)
    {
        switch (address_low())
        {
        case 0x8:
            dpc.w_dpc_status = R4300::g_state.dword & 0xFFFFFFFF;
            update_DPC();
            return;
        case 0x10:
        case 0x18:
            return;
        }
        Registers::write<T>();
        if (address_low() == 0x0)
        {
            set_dpc_start();
            set_dpc_end();
        }
    }
    else
    {
        switch (register_offset<T>())
        {
        case 0xc:
            lane<T>(dpc.w_dpc_status) = stored_value<T>();
            update_DPC();
            return;
        case 0x8:
        case 0x10:
        case 0x14:
        case 0x18:
        case 0x1c:
            return;
        }
        Registers::write<T>();
        if (register_offset<T>() == 0x0) set_dpc_start();
        if (register_offset<T>() == 0x4) set_dpc_end();
    }
}

static void write_mi_intr_mask()
{
    update_MI_intr_mask_reg();

    Interrupt::check_interrupt();
    R4300::update_count();
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

template <typename T> void MiRegisters::write()
{
    auto &mi = R4300::g_state.MI_register;
    if constexpr (sizeof(T) == 8)
    {
        switch (address_low())
        {
        case 0x0:
            mi.w_mi_init_mode_reg = R4300::g_state.dword >> 32;
            update_MI_init_mode_reg();
            break;
        case 0x8:
            mi.w_mi_intr_mask_reg = R4300::g_state.dword & 0xFFFFFFFF;
            write_mi_intr_mask();
            break;
        }
    }
    else
    {
        switch (register_offset<T>())
        {
        case 0x0:
            lane<T>(mi.w_mi_init_mode_reg) = stored_value<T>();
            update_MI_init_mode_reg();
            break;
        case 0xc:
            lane<T>(mi.w_mi_intr_mask_reg) = stored_value<T>();
            write_mi_intr_mask();
            break;
        }
    }
}

template <typename T> void ViRegisters::read()
{
    auto &vi = R4300::g_state.vi_register;
    if (register_offset<T>() == 0x10)
    {
        R4300::update_count();
        vi.vi_current = (vi.vi_delay - (R4300::g_state.next_vi - R4300::Count())) / 1500;
        vi.vi_current = (vi.vi_current & (~1)) | R4300::g_state.vi_field;
    }
    Registers::read<T>();
}

static void set_vi_status(uint32_t status)
{
    if (R4300::g_state.vi_register.vi_status == status) return;
    R4300::g_state.vi_register.vi_status = status;
    g_params->video_vi_status_changed();
}

static void set_vi_width(uint32_t width)
{
    if (R4300::g_state.vi_register.vi_width == width) return;
    R4300::g_state.vi_register.vi_width = width;
    g_params->video_vi_width_changed();
}

static void clear_vi_interrupt()
{
    R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFF7;
    Interrupt::check_interrupt();
}

template <typename T> void ViRegisters::write()
{
    auto &vi = R4300::g_state.vi_register;
    if constexpr (sizeof(T) == 8)
    {
        const uint32_t high = R4300::g_state.dword >> 32;
        const uint32_t low = R4300::g_state.dword & 0xFFFFFFFF;
        switch (address_low())
        {
        case 0x0:
            set_vi_status(high);
            vi.vi_origin = low;
            return;
        case 0x8:
            set_vi_width(high);
            vi.vi_v_intr = low;
            return;
        case 0x10:
            clear_vi_interrupt();
            vi.vi_burst = low;
            return;
        }
        Registers::write<T>();
    }
    else
    {
        switch (register_offset<T>())
        {
        case 0x0: {
            uint32_t status = vi.vi_status;
            lane<T>(status) = stored_value<T>();
            set_vi_status(status);
            return;
        }
        case 0x8: {
            // COMPAT: Byte and halfword writes are merged into VI_STATUS instead of VI_WIDTH.
            uint32_t width = vi.vi_status;
            lane<T>(width) = stored_value<T>();
            set_vi_width(width);
            return;
        }
        case 0x10:
            clear_vi_interrupt();
            return;
        }
        Registers::write<T>();
    }
}

// The number of bytes the current AI DMA has left.
static uint64_t ai_remaining_length(uint32_t end_count)
{
    const auto &ai = R4300::g_state.ai_register;
    return ((end_count - R4300::Count()) * static_cast<int64_t>(ai.current_len)) / ai.current_delay;
}

template <typename T> void AiRegisters::read()
{
    const bool reads_length = register_offset<T>() == (sizeof(T) == 8 ? 0x0 : 0x4);
    if (!reads_length)
    {
        Registers::read<T>();
        return;
    }

    R4300::update_count();
    uint64_t length = 0;
    const uint32_t end_count = Interrupt::get_event(Interrupt::AI_INT);
    // COMPAT: Only word reads report no length once the DMA is overdue.
    if (R4300::g_state.ai_register.current_delay != 0 && end_count != 0 &&
        (sizeof(T) != 4 || end_count - R4300::Count() < 0x80000000))
        length = ai_remaining_length(end_count);

    if constexpr (sizeof(T) == 8)
        *R4300::g_state.rdword = length | static_cast<uint64_t>(R4300::g_state.ai_register.ai_dram_addr) << 32;
    else if constexpr (sizeof(T) == 4)
        *R4300::g_state.rdword = length;
    else
    {
        uint32_t word = length;
        *R4300::g_state.rdword = lane<T>(word);
    }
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

struct VideoClock
{
    uint32_t frequency;
    uint32_t refresh_rate;
};

// The video clock of the console that the ROM is for.
static VideoClock video_clock()
{
    switch (Rom::tv_region(R4300::g_state.rom.header.Country_code))
    {
    case Rom::TvRegion::PAL:
        return {49656530, 50};
    case Rom::TvRegion::NTSC:
        return {48681812, 60};
    default:
        return {};
    }
}

// How long the DMA that was just written to AI_LEN takes, in cycles.
template <typename T> static uint32_t ai_dma_delay()
{
    const auto &ai = R4300::g_state.ai_register;
    const VideoClock clock = video_clock();
    if (!clock.frequency) return 0;

    const uint64_t cycles = static_cast<uint64_t>(ai.ai_len) * R4300::g_state.vi_register.vi_delay;
    // COMPAT: Word writes round the sample rate down first, the other sizes don't. Byte writes also ignore the audio
    // delay option.
    if constexpr (sizeof(T) == 4)
    {
        const auto f = static_cast<uint32_t>(clock.frequency / (static_cast<uint64_t>(ai.ai_dacrate) + 1));
        if (!f || !g_params->cfg->is_audio_delay_enabled) return 0;
        return cycles * clock.refresh_rate / (f * 4);
    }
    else
    {
        if (sizeof(T) != 1 && !g_params->cfg->is_audio_delay_enabled) return 0;
        return static_cast<uint64_t>(ai.ai_len) * (ai.ai_dacrate + 1) * R4300::g_state.vi_register.vi_delay *
               clock.refresh_rate / clock.frequency;
    }
}

// Starts the DMA that was just written to AI_LEN, or queues it if one is running.
template <typename T> static void push_ai_dma()
{
    auto &ai = R4300::g_state.ai_register;
    ai_len_written();
    const uint32_t delay = ai_dma_delay<T>();
    if (ai.ai_status & 0x40000000) // busy
    {
        ai.next_delay = delay;
        ai.next_len = ai.ai_len;
        ai.ai_status |= 0x80000000;
    }
    else
    {
        ai.current_delay = delay;
        ai.current_len = ai.ai_len;
        R4300::update_count();
        // COMPAT: Only word writes schedule the interrupt after the whole delay.
        Interrupt::add_interrupt_event(Interrupt::AI_INT, sizeof(T) == 4 ? delay : delay / 2);
        ai.ai_status |= 0x40000000;
    }
}

static void clear_ai_interrupt()
{
    R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFB;
    Interrupt::check_interrupt();
}

template <typename T> void AiRegisters::write()
{
    auto &ai = R4300::g_state.ai_register;
    if constexpr (sizeof(T) == 8)
    {
        const uint32_t high = R4300::g_state.dword >> 32;
        const uint32_t low = R4300::g_state.dword & 0xFFFFFFFF;
        switch (address_low())
        {
        case 0x0:
            ai.ai_dram_addr = high;
            ai.ai_len = low;
            push_ai_dma<T>();
            return;
        case 0x8:
            ai.ai_control = high;
            clear_ai_interrupt();
            return;
        case 0x10:
            set_ai_dacrate(high);
            ai.ai_bitrate = low;
            return;
        }
        Registers::write<T>();
    }
    else
    {
        switch (register_offset<T>())
        {
        case 0x4:
            lane<T>(ai.ai_len) = stored_value<T>();
            push_ai_dma<T>();
            return;
        case 0xc:
            clear_ai_interrupt();
            return;
        case 0x10: {
            uint32_t rate = ai.ai_dacrate;
            lane<T>(rate) = stored_value<T>();
            set_ai_dacrate(rate);
            return;
        }
        }
        Registers::write<T>();
    }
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

// The cart address register keeps its lowest bit for DMA::pi_write, but games can't see it.
static uint32_t read_pi_register(uint16_t offset)
{
    const uint32_t value = *R4300::g_state.memory.readpi[offset];
    return offset == 0x4 ? value & ~1u : value;
}

template <typename T> void PiRegisters::read()
{
    if constexpr (sizeof(T) == 8)
    {
        *R4300::g_state.rdword =
            (static_cast<uint64_t>(read_pi_register(address_low())) << 32) | read_pi_register(address_low() + 4);
    }
    else if constexpr (sizeof(T) == 4)
    {
        *R4300::g_state.rdword = read_pi_register(address_low());
        if (address_low() == 0x10 && is_rom_write_pending()) *R4300::g_state.rdword |= 2; // IO busy
    }
    else
    {
        uint32_t value = read_pi_register(address_low() & 0xfffc);
        *R4300::g_state.rdword = lane<T>(value);
    }
}

static void clear_pi_interrupt()
{
    R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFEF;
    R4300::g_state.pi_register.read_pi_status_reg &= ~PI_STATUS_INTERRUPT;
}

template <typename T> void PiRegisters::write()
{
    auto &pi = R4300::g_state.pi_register;
    auto &table = R4300::g_state.memory.readpi;
    if constexpr (sizeof(T) == 8)
    {
        const uint32_t high = R4300::g_state.dword >> 32;
        const uint32_t low = R4300::g_state.dword & 0xFFFFFFFF;
        switch (address_low())
        {
        case 0x0:
            pi.pi_dram_addr_reg = high & 0x00FFFFFE;
            pi.pi_cart_addr_reg = low;
            return;
        case 0x8:
            pi.pi_rd_len_reg = high;
            DMA::pi_read();
            pi.pi_wr_len_reg = low;
            DMA::pi_write();
            return;
        case 0x10:
            if (R4300::g_state.word) clear_pi_interrupt();
            Interrupt::check_interrupt();
            *table[address_low() + 4] = low & 0xFF;
            return;
        case 0x18:
        case 0x20:
        case 0x28:
        case 0x30:
            *table[address_low()] = high & 0xFF;
            *table[address_low() + 4] = low & 0xFF;
            return;
        }
        Registers::write<T>();
    }
    else
    {
        switch (register_offset<T>())
        {
        case 0x0:
            if constexpr (sizeof(T) == 4)
            {
                pi.pi_dram_addr_reg = R4300::g_state.word & 0x00FFFFFE;
                return;
            }
            break;
        case 0x8:
            lane<T>(pi.pi_rd_len_reg) = stored_value<T>();
            DMA::pi_read();
            return;
        case 0xc:
            lane<T>(pi.pi_wr_len_reg) = stored_value<T>();
            DMA::pi_write();
            return;
        case 0x10:
            // COMPAT: Byte and halfword writes test the last stored word instead of their value.
            if (sizeof(T) == 4 ? R4300::g_state.word & 2 : R4300::g_state.word) clear_pi_interrupt();
            Interrupt::check_interrupt();
            return;
        }

        // The domain registers are 8 bits wide, so only accesses that cover the lowest byte of their word change them.
        const uint16_t offset = address_low();
        if (offset >= 0x14 && offset < 0x34 && offset % sizeof(T) == 0)
        {
            if ((offset & 3) == 4 - sizeof(T)) lane<T>(*table[offset & 0xfffc]) = stored_value<T>() & 0xFF;
            return;
        }
        Registers::write<T>();
    }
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

static void clear_si_interrupt()
{
    R4300::g_state.MI_register.mi_intr_reg &= 0xFFFFFFFD;
    R4300::g_state.si_register.si_status &= ~0x1000;
    Interrupt::check_interrupt();
}

template <typename T> void SiRegisters::write()
{
    if (reject_si_write()) return;
    auto &si = R4300::g_state.si_register;
    if constexpr (sizeof(T) == 8)
    {
        const uint32_t high = R4300::g_state.dword >> 32;
        switch (address_low())
        {
        case 0x0:
            si.si_dram_addr = high & si_dram_addr_mask;
            si.si_pif_addr_rd64b = R4300::g_state.dword & 0xFFFFFFFF;
            DMA::si_read();
            return;
        case 0x10:
            si.si_pif_addr_wr64b = high;
            DMA::si_write();
            return;
        case 0x18:
            clear_si_interrupt();
            return;
        }
    }
    else
    {
        switch (register_offset<T>())
        {
        case 0x0:
            lane<T>(si.si_dram_addr) = stored_value<T>();
            si.si_dram_addr &= si_dram_addr_mask;
            return;
        case 0x4:
            lane<T>(si.si_pif_addr_rd64b) = stored_value<T>();
            DMA::si_read();
            return;
        case 0x10:
            lane<T>(si.si_pif_addr_wr64b) = stored_value<T>();
            DMA::si_write();
            return;
        case 0x18:
            clear_si_interrupt();
            return;
        }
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

static bool is_pif_rom_address()
{
    return (R4300::g_state.address & 0x7FF) < 0x7C0;
}

// The PIF ROM in front of PIF RAM can't be read after booting. Without this check, games could read the host's memory
// in front of PIF RAM, including pointers.
static bool read_pif_rom()
{
    if (!is_pif_rom_address()) return false;
    *R4300::g_state.rdword = 0;
    return true;
}

void read_pif()
{
    if (read_pif_rom()) return;
    *R4300::g_state.rdword =
        std::byteswap(*((uint32_t *)(R4300::g_state.PIF_RAMb + (R4300::g_state.address & 0x7FF) - 0x7C0)));
}

void read_pifb()
{
    if (read_pif_rom()) return;
    *R4300::g_state.rdword = *(R4300::g_state.PIF_RAMb + ((R4300::g_state.address & 0x7FF) - 0x7C0));
}

void read_pifh()
{
    if (read_pif_rom()) return;
    *R4300::g_state.rdword = (*(R4300::g_state.PIF_RAMb + ((R4300::g_state.address & 0x7FF) - 0x7C0)) << 8) |
                             *(R4300::g_state.PIF_RAMb + (((R4300::g_state.address + 1) & 0x7FF) - 0x7C0));
}

void read_pifd()
{
    if (read_pif_rom()) return;
    *R4300::g_state.rdword =
        ((uint64_t)std::byteswap(*((uint32_t *)(R4300::g_state.PIF_RAMb + (R4300::g_state.address & 0x7FF) - 0x7C0)))
            << 32) |
        std::byteswap(*((uint32_t *)(R4300::g_state.PIF_RAMb + ((R4300::g_state.address + 4) & 0x7FF) - 0x7C0)));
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
    R4300::critical_stop({TextKey::error_read_sc_regd_not_supported});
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
