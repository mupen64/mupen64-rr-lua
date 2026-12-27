/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// #include "../config.h"

#include "Interrupt.hpp"
#include "Dynarec.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <Common/MiscHelpers.hpp>
#include <Core.hpp>
#include <R4300/Interrupt.hpp>
#include <Memory/AudioStream.hpp>
#include <Memory/Memory.hpp>
#include <R4300/Interpreter/PureInterp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Exception.hpp>
#include <R4300/VCR.hpp>
#include <R4300/Timers.hpp>
#include <Memory/Pif.hpp>
#include <format>
#include <iterator>
#include <limits>
#include <string>

constexpr uint8_t pool_empty = UINT8_MAX;
constexpr uint8_t pool_in_use = pool_empty - 1;
static_assert(R4300State::InterruptState::pool_size <= pool_in_use);

static R4300State::InterruptEvent *pool_alloc()
{
    assert(g_r4300.interrupts.free_head != pool_empty && "Interrupt pool exhausted!");

    const uint8_t unused_index = g_r4300.interrupts.free_head;
    g_r4300.interrupts.free_head = g_r4300.interrupts.free_stack[unused_index];
    g_r4300.interrupts.free_stack[unused_index] = pool_in_use;

    return &g_r4300.interrupts.pool[unused_index];
}

static void pool_free(const R4300State::InterruptEvent *ptr)
{
    const size_t index_in_pool = ptr - g_r4300.interrupts.pool;
    assert(index_in_pool < std::size(g_r4300.interrupts.pool) && "Pointer outside of pool!");
    assert(g_r4300.interrupts.free_stack[index_in_pool] == pool_in_use && "Double free or invalid free detected!");

    g_r4300.interrupts.free_stack[index_in_pool] = g_r4300.interrupts.free_head;
    g_r4300.interrupts.free_head = static_cast<uint8_t>(index_in_pool);
}

static void pool_clear()
{
    const size_t pool_capacity = std::size(g_r4300.interrupts.pool);
    for (size_t i = 0; i < pool_capacity - 1; ++i)
    {
        g_r4300.interrupts.free_stack[i] = static_cast<uint8_t>(i + 1);
    }

    g_r4300.interrupts.free_stack[pool_capacity - 1] = pool_empty;
    g_r4300.interrupts.free_head = 0;
}

static void clear_queue()
{
    while (g_r4300.interrupts.queue != nullptr)
    {
        R4300State::InterruptEvent *aux = g_r4300.interrupts.queue->next;
        g_r4300.interrupts.queue = aux;
    }
    pool_clear();
}

void print_queue()
{
    R4300State::InterruptEvent *aux;
    g_core->log_info(std::format("------------------ {:#06x}", core_Count));
    aux = g_r4300.interrupts.queue;
    while (aux != NULL)
    {
        // todo: this can probably even be
        // changed to a std::string_view since everything has static lifetime
        std::string type = "";
        switch (aux->type)
        {
        case VI_INT:
            type = "VI";
            break;
        case COMPARE_INT:
            type = "COMPARE";
            break;
        case CHECK_INT:
            type = "CHECK";
            break;
        case SI_INT:
            type = "SI";
            break;
        case PI_INT:
            type = "PI";
            break;
        case SPECIAL_INT:
            type = "SPECIAL";
            break;
        case AI_INT:
            type = "AI";
            break;
        case SP_INT:
            type = "SP";
            break;
        case DP_INT:
            type = "DP";
            break;
        default:
            type = "UNKNOWN";
            break;
        }
        g_core->log_info(std::format("@{:#06x} {}", aux->count, type));
        aux = aux->next;
    }
    g_core->log_info("------------------");
}

/// <summary>
/// Checks if evt1 will happen before evt2
/// </summary>
/// <param name="evt1"></param>
/// <param name="evt2"></param>
/// <param name="type2"></param>
/// <returns></returns>
int32_t before_event(uint32_t evt1, uint32_t evt2, int32_t type2)
{
    if (evt1 - core_Count < 0x80000000)
    {
        if (evt2 - core_Count < 0x80000000)
        {
            if ((evt1 - core_Count) < (evt2 - core_Count))
                return 1;
            else
                return 0;
        }
        else
        {
            if ((core_Count - evt2) < 0x10000000)
            {
                switch (type2)
                {
                case SPECIAL_INT:
                    if (g_r4300.interrupts.special_done)
                        return 1;
                    else
                        return 0;
                    break;
                default:
                    return 0;
                }
            }
            else
                return 1;
        }
    }
    else
        return 0;
}

/// <summary>
/// Adds interrupt to queue that will fire after certain amount of time (Count register cycles)
/// </summary>
/// <param name="type">type of interrupt</param>
/// <param name="delay">how much to wait</param>
void add_interrupt_event(int32_t type, uint32_t delay)
{
    if (g_r4300.interrupts.free_head == pool_empty)
    {
        critical_stop("Interrupt pool exhausted");
        return;
    }
    uint32_t count = core_Count + delay /**2*/;
    int32_t special = 0;

    if (type == SPECIAL_INT /*|| type == COMPARE_INT*/) special = 1;
    if (core_Count > 0x80000000) g_r4300.interrupts.special_done = 0;

    if (get_event(type))
    {
        g_core->log_info(std::format("two events of type {:#06x} in queue", type));
        print_queue();
    }
    R4300State::InterruptEvent *aux = g_r4300.interrupts.queue;

    if (g_r4300.interrupts.queue == NULL)
    {
        g_r4300.interrupts.queue = pool_alloc();
        g_r4300.interrupts.queue->next = NULL;
        g_r4300.interrupts.queue->count = count;
        g_r4300.interrupts.queue->type = type;
        g_r4300.next_interrupt = g_r4300.interrupts.queue->count;
        // print_queue();
        return;
    }

    // finds place in queue to insert the interrupt ( its sorted )
    if (before_event(count, g_r4300.interrupts.queue->count, g_r4300.interrupts.queue->type) && !special)
    {
        g_r4300.interrupts.queue = pool_alloc();
        g_r4300.interrupts.queue->next = aux;
        g_r4300.interrupts.queue->count = count;
        g_r4300.interrupts.queue->type = type;
        g_r4300.next_interrupt = g_r4300.interrupts.queue->count;
        // print_queue();
        return;
    }

    while (aux->next != NULL && (!before_event(count, aux->next->count, aux->next->type) || special)) aux = aux->next;

    if (aux->next == NULL)
    {
        aux->next = pool_alloc();
        aux = aux->next;
        aux->next = NULL;
        aux->count = count;
        aux->type = type;
    }
    else
    {
        R4300State::InterruptEvent *aux2;
        if (type != SPECIAL_INT)
            while (aux->next != NULL && aux->next->count == count) aux = aux->next;
        aux2 = aux->next;
        aux->next = pool_alloc();
        aux = aux->next;
        aux->next = aux2;
        aux->count = count;
        aux->type = type;
    }
    /*if (q->count > Count || (Count - q->count) < 0x80000000)
      next_interrupt = q->count;
    else
      next_interrupt = 0;*/
    // print_queue();
}

/// <summary>
/// Add new interrupt that will fire when Count register reaches given value
/// See add_interrupt_event for simmilar function
/// </summary>
/// <param name="type">type of interrupt</param>
/// <param name="count">when to make this interrupt happen</param>
void add_interrupt_event_count(int32_t type, uint32_t count)
{
    add_interrupt_event(type, (count - core_Count) /*/2*/);
}

void remove_interrupt_event()
{
    R4300State::InterruptEvent *aux = g_r4300.interrupts.queue->next;
    if (g_r4300.interrupts.queue->type == SPECIAL_INT) g_r4300.interrupts.special_done = 1;
    pool_free(g_r4300.interrupts.queue);
    g_r4300.interrupts.queue = aux;
    if (g_r4300.interrupts.queue != NULL &&
        (g_r4300.interrupts.queue->count > core_Count || (core_Count - g_r4300.interrupts.queue->count) < 0x80000000))
        g_r4300.next_interrupt = g_r4300.interrupts.queue->count;
    else
        g_r4300.next_interrupt = 0;
}

/// <summary>
/// Check if event of this type already exists in queue (for some reason this is forbidden)
/// </summary>
/// <param name="type">type of interrupt, see interrupt.hpp</param>
/// <returns></returns>
uint32_t get_event(int32_t type)
{
    R4300State::InterruptEvent *aux = g_r4300.interrupts.queue;
    if (g_r4300.interrupts.queue == NULL) return 0;
    if (g_r4300.interrupts.queue->type == type) return g_r4300.interrupts.queue->count;
    while (aux->next != NULL && aux->next->type != type) aux = aux->next;
    if (aux->next != NULL) return aux->next->count;
    return 0;
}

/// <summary>
/// finds and removes this type of event from queue
/// </summary>
/// <param name="type">interrupt type to find</param>
void remove_event(int32_t type)
{
    R4300State::InterruptEvent *aux = g_r4300.interrupts.queue;
    if (g_r4300.interrupts.queue == NULL) return;
    if (g_r4300.interrupts.queue->type == type)
    {
        aux = aux->next;
        pool_free(g_r4300.interrupts.queue);
        g_r4300.interrupts.queue = aux;
        return;
    }
    while (aux->next != NULL && aux->next->type != type) aux = aux->next;
    if (aux->next != NULL) // it's a type int32_t
    {
        R4300State::InterruptEvent *aux2 = aux->next->next;
        pool_free(aux->next);
        aux->next = aux2;
    }
}

void translate_event_queue(uint32_t base)
{
    R4300State::InterruptEvent *aux;
    remove_event(COMPARE_INT);
    remove_event(SPECIAL_INT);
    aux = g_r4300.interrupts.queue;
    while (aux != NULL)
    {
        aux->count = (aux->count - core_Count) + base;
        aux = aux->next;
    }
    add_interrupt_event_count(COMPARE_INT, core_Compare);
    add_interrupt_event_count(SPECIAL_INT, 0);
}

void save_eventqueue_infos(std::vector<uint8_t> &buffer)
{
    for (auto event = g_r4300.interrupts.queue; event; event = event->next)
    {
        const int32_t type = event->type;
        MiscHelpers::vecwrite(buffer, &type, sizeof(type));
        MiscHelpers::vecwrite(buffer, &event->count, sizeof(event->count));
    }
    constexpr uint32_t terminator = UINT32_MAX;
    MiscHelpers::vecwrite(buffer, &terminator, sizeof(terminator));
}

void load_eventqueue_infos(std::span<const SavedInterrupt> events)
{
    clear_queue();
    for (const auto &event : events) add_interrupt_event_count(event.type, event.count);
}

void init_interrupt()
{
    AudioStream::reset();
    g_r4300.interrupts.special_done = 1;
    g_r4300.next_vi = g_r4300.next_interrupt = 5000;
    g_r4300.vi_register.vi_delay = g_r4300.next_vi;
    g_r4300.vi_field = 0;
    clear_queue();
    add_interrupt_event_count(VI_INT, g_r4300.next_vi);
    add_interrupt_event_count(SPECIAL_INT, 0);
}

void check_interrupt()
{
    // checks if MI register has any bit set (after masking)
    // if yes, sets the pending RCP bit

    // same thing is done in gen_interrupt, but this is needed so that the bit is cleared properly
    if (g_r4300.MI_register.mi_intr_reg & g_r4300.MI_register.mi_intr_mask_reg)
        core_Cause = (core_Cause | 0x400) & 0xFFFFFF83; // 0x400 is CAUSE_IP3 (rcp interrupt pending)
    else
        core_Cause &= ~0x400;
    if ((core_Status & 7) != 1) return;
    // if any of the interrupts is pending, add a check interrupt
    // (which does nothing itself but makes cpu jump to general exception vector)
    if (core_Status & core_Cause & 0xFF00)
    {
        if (g_r4300.interrupts.free_head == pool_empty)
        {
            critical_stop("Interrupt pool exhausted");
            return;
        }
        if (g_r4300.interrupts.queue == NULL)
        {
            g_r4300.interrupts.queue = pool_alloc();
            g_r4300.interrupts.queue->next = NULL;
            g_r4300.interrupts.queue->count = core_Count;
            g_r4300.interrupts.queue->type = CHECK_INT;
        }
        else
        {
            R4300State::InterruptEvent *aux = pool_alloc();
            aux->next = g_r4300.interrupts.queue;
            aux->count = core_Count;
            aux->type = CHECK_INT;
            g_r4300.interrupts.queue = aux;
        }
        g_r4300.next_interrupt = core_Count;
    }
}

void gen_interrupt()
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.stop)
    {
        dynarec_stop();
    }
#endif

    if (g_r4300.skip_jump)
    {
        if (g_r4300.interrupts.queue->count > core_Count || (core_Count - g_r4300.interrupts.queue->count) < 0x80000000)
            g_r4300.next_interrupt = g_r4300.interrupts.queue->count;
        else
            g_r4300.next_interrupt = 0;
        if (g_r4300.interpcore)
        {
            g_pure_interpreter.address = g_r4300.skip_jump;
            g_r4300.last_addr = g_pure_interpreter.address;
        }
        else
        {
            const uint32_t dest = g_r4300.skip_jump;
            g_r4300.skip_jump = 0;
            jump_to(dest);
            g_r4300.last_addr = g_r4300.PC->addr;
        }
        g_r4300.skip_jump = 0;
        return;
    }
    auto type = g_r4300.interrupts.queue->type;
    switch (g_r4300.interrupts.queue->type)
    {
    case SPECIAL_INT:
        if (core_Count > 0x10000000) return;
        remove_interrupt_event();
        add_interrupt_event_count(SPECIAL_INT, 0);
        return;
    case VI_INT: {
        g_r4300.lag_count++;
        AudioStream::on_vi();

        // Count the next graphics task as a new frame.
        g_r4300.frame_counted = false;

        // Detecting when a new frame is being presented requires checking if the VI origin changed.
        const bool vi_origin_changed = g_r4300.interrupts.last_vi_origin != g_r4300.vi_register.vi_origin;

        g_core->callbacks.vi(vi_origin_changed);
        vcr_on_vi();
        timer_new_vi();

        g_r4300.interrupts.last_vi_origin = g_r4300.vi_register.vi_origin;

        if (g_r4300.vi_register.vi_v_sync == 0)
            g_r4300.vi_register.vi_delay = 500000;
        else
        {
            constexpr double max_vi_delay = (std::numeric_limits<uint32_t>::max)();
            const double cpu_delay_value =
                (static_cast<double>(g_r4300.vi_register.vi_v_sync) + 1.0) * 1500.0 * g_core->cfg->cpu_cf;
            const uint32_t cpu_delay = std::isfinite(cpu_delay_value)
                                           ? static_cast<uint32_t>(std::clamp(cpu_delay_value, 0.0, max_vi_delay))
                                           : 0;
            if (!g_core->cfg->rcp_lag_emulation) [[likely]]
                g_r4300.vi_register.vi_delay = cpu_delay;
            else
            {
                const double rcp_delay_value = static_cast<double>(g_r4300.rcp_counter) * g_core->cfg->rcp_lag_factor;
                const uint32_t rcp_delay = std::isfinite(rcp_delay_value)
                                               ? static_cast<uint32_t>(std::clamp(rcp_delay_value, 0.0, max_vi_delay))
                                               : 0;
                g_r4300.vi_register.vi_delay = cpu_delay > rcp_delay ? cpu_delay - rcp_delay : 0;
            }
        }
        // this is the place
        g_r4300.next_vi += g_r4300.vi_register.vi_delay;
        if (g_r4300.vi_register.vi_status & 0x40)
            g_r4300.vi_field = !g_r4300.vi_field;
        else
            g_r4300.vi_field = 0;

        remove_interrupt_event();
        add_interrupt_event_count(VI_INT, g_r4300.next_vi);
        g_r4300.MI_register.mi_intr_reg |= 0x08;
        g_r4300.rcp_counter = 1;
        break;
    }
    case COMPARE_INT: // game can set Compare register to some value, and make a timer like that
        // g_core->log_info("COMPARE, count: {:#06x}", q->count);
        remove_interrupt_event();
        core_Count += 2;
        add_interrupt_event_count(COMPARE_INT, core_Compare);
        core_Count -= 2;
        break;

    case CHECK_INT: // fake interrupt used to trigger exception handler (when interrupt is pending)
        // g_core->log_info("CHECK, count: {:#06x}", q->count);
        remove_interrupt_event();
        break;

    // serial interface, means that PIF copy/write happened (controllers)
    // notice this is spammed a lot during loading
    case SI_INT:
        // g_core->log_info("SI, count: {:#06x}", q->count);
        g_r4300.PIF_RAMb[0x3F] = 0x0;
        remove_interrupt_event();
        g_r4300.MI_register.mi_intr_reg |= 0x02;
        g_r4300.si_register.si_status |= 0x1000;
        break;

    // peripherial interface, dma between cartridge and rdram finished
    case PI_INT:
        // g_core->log_info("PI, count: {:#06x}", q->count);
        remove_interrupt_event();
        g_r4300.MI_register.mi_intr_reg |= 0x10;
        g_r4300.pi_register.read_pi_status_reg &= ~3; // PI_STATUS_DMA_BUSY | PI_STATUS_IO_BUSY clear
        break;

    case AI_INT:
        // g_core->log_info("AI, count: {:#06x}", q->count);
        if (g_r4300.ai_register.ai_status & 0x80000000) // full
        {
            uint32_t ai_event = get_event(AI_INT);
            remove_interrupt_event();
            g_r4300.ai_register.ai_status &= ~0x80000000;
            g_r4300.ai_register.current_delay = g_r4300.ai_register.next_delay;
            g_r4300.ai_register.current_len = g_r4300.ai_register.next_len;
            // add_interrupt_event(AI_INT, ai_register.next_delay/**2*/);
            add_interrupt_event_count(AI_INT, ai_event + g_r4300.ai_register.next_delay);

            g_r4300.MI_register.mi_intr_reg |= 0x04;
            // apparently this should be moved to when AIlen is changed (when sound start splaying)
        }
        else
        {
            remove_interrupt_event();
            g_r4300.ai_register.ai_status &= ~0x40000000;

            //-------
            g_r4300.MI_register.mi_intr_reg |= 0x04; // this too
            // return;
        }
        break;

    case SP_INT: // related to rsp
        // g_core->log_info("SP, count: {:#06x}", q->count);
        remove_interrupt_event();
        g_r4300.sp_register.sp_status_reg |= 0x303;
        // sp_register.signal1 = 1;
        g_r4300.sp_register.signal2 = 1;
        g_r4300.sp_register.broke = 1;
        g_r4300.sp_register.halt = 1;

        if (!g_r4300.sp_register.intr_break) return;
        g_r4300.MI_register.mi_intr_reg |= 0x01;
        break;

    case DP_INT:
        remove_interrupt_event();
        g_r4300.dpc_register.dpc_status &= ~2;
        g_r4300.dpc_register.dpc_status |= 0x81;
        g_r4300.MI_register.mi_intr_reg |= 0x20;
        break;

    default:
        // g_core->log_info("!!!!!!!!!!DEFAULT");
        remove_interrupt_event();
        break;
    }

    if (type == COMPARE_INT) core_Cause = (core_Cause | 0x8000) & 0xFFFFFF83; // COMPARE interrupt to be pending
    if (type != CHECK_INT)
    {
        if (g_r4300.MI_register.mi_intr_reg & g_r4300.MI_register.mi_intr_mask_reg)
            core_Cause = (core_Cause | 0x400) & 0xFFFFFF83; // RCP interrupt is pending
        else
            return;
        if ((core_Status & 7) != 1) return; // if interrupts shouldn't be handled, return
        if (!(core_Status & core_Cause & 0xFF00))
            return; // check if there is any pending interrupt that isn't masked away
    }

    exception_general();
}
