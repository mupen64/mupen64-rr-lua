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
#include <chrono>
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
#include <thread>

namespace Core::Interrupt
{
constexpr uint8_t pool_empty = UINT8_MAX;
constexpr uint8_t pool_in_use = pool_empty - 1;
static_assert(R4300::R4300State::InterruptState::pool_size <= pool_in_use);

static R4300::R4300State::InterruptEvent *pool_alloc()
{
    assert(R4300::g_state.interrupts.free_head != pool_empty && "Interrupt pool exhausted!");

    const uint8_t unused_index = R4300::g_state.interrupts.free_head;
    R4300::g_state.interrupts.free_head = R4300::g_state.interrupts.free_stack[unused_index];
    R4300::g_state.interrupts.free_stack[unused_index] = pool_in_use;

    return &R4300::g_state.interrupts.pool[unused_index];
}

static void pool_free(const R4300::R4300State::InterruptEvent *ptr)
{
    const size_t index_in_pool = ptr - R4300::g_state.interrupts.pool;
    assert(index_in_pool < std::size(R4300::g_state.interrupts.pool) && "Pointer outside of pool!");
    assert(
        R4300::g_state.interrupts.free_stack[index_in_pool] == pool_in_use && "Double free or invalid free detected!");

    R4300::g_state.interrupts.free_stack[index_in_pool] = R4300::g_state.interrupts.free_head;
    R4300::g_state.interrupts.free_head = static_cast<uint8_t>(index_in_pool);
}

static void pool_clear()
{
    const size_t pool_capacity = std::size(R4300::g_state.interrupts.pool);
    for (size_t i = 0; i < pool_capacity - 1; ++i)
    {
        R4300::g_state.interrupts.free_stack[i] = static_cast<uint8_t>(i + 1);
    }

    R4300::g_state.interrupts.free_stack[pool_capacity - 1] = pool_empty;
    R4300::g_state.interrupts.free_head = 0;
}

static void clear_queue()
{
    while (R4300::g_state.interrupts.queue != nullptr)
    {
        R4300::R4300State::InterruptEvent *aux = R4300::g_state.interrupts.queue->next;
        R4300::g_state.interrupts.queue = aux;
    }
    pool_clear();
}

void print_queue()
{
    R4300::R4300State::InterruptEvent *aux;
    g_params->log_info(std::format("------------------ {:#06x}", R4300::Count()));
    aux = R4300::g_state.interrupts.queue;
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
        g_params->log_info(std::format("@{:#06x} {}", aux->count, type));
        aux = aux->next;
    }
    g_params->log_info("------------------");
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
    if (evt1 - R4300::Count() < 0x80000000)
    {
        if (evt2 - R4300::Count() < 0x80000000)
        {
            if ((evt1 - R4300::Count()) < (evt2 - R4300::Count()))
                return 1;
            else
                return 0;
        }
        else
        {
            if ((R4300::Count() - evt2) < 0x10000000)
            {
                switch (type2)
                {
                case SPECIAL_INT:
                    if (R4300::g_state.interrupts.special_done)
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
    if (R4300::g_state.interrupts.free_head == pool_empty)
    {
        R4300::critical_stop("Interrupt pool exhausted");
        return;
    }
    uint32_t count = R4300::Count() + delay /**2*/;
    int32_t special = 0;

    if (type == SPECIAL_INT /*|| type == COMPARE_INT*/) special = 1;
    if (R4300::Count() > 0x80000000) R4300::g_state.interrupts.special_done = 0;

    if (get_event(type))
    {
        g_params->log_info(std::format("two events of type {:#06x} in queue", type));
        print_queue();
    }
    R4300::R4300State::InterruptEvent *aux = R4300::g_state.interrupts.queue;

    if (R4300::g_state.interrupts.queue == NULL)
    {
        R4300::g_state.interrupts.queue = pool_alloc();
        R4300::g_state.interrupts.queue->next = NULL;
        R4300::g_state.interrupts.queue->count = count;
        R4300::g_state.interrupts.queue->type = type;
        R4300::g_state.next_interrupt = R4300::g_state.interrupts.queue->count;
        // print_queue();
        return;
    }

    // finds place in queue to insert the interrupt ( its sorted )
    if (before_event(count, R4300::g_state.interrupts.queue->count, R4300::g_state.interrupts.queue->type) && !special)
    {
        R4300::g_state.interrupts.queue = pool_alloc();
        R4300::g_state.interrupts.queue->next = aux;
        R4300::g_state.interrupts.queue->count = count;
        R4300::g_state.interrupts.queue->type = type;
        R4300::g_state.next_interrupt = R4300::g_state.interrupts.queue->count;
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
        R4300::R4300State::InterruptEvent *aux2;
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
    add_interrupt_event(type, (count - R4300::Count()) /*/2*/);
}

void remove_interrupt_event()
{
    R4300::R4300State::InterruptEvent *aux = R4300::g_state.interrupts.queue->next;
    if (R4300::g_state.interrupts.queue->type == SPECIAL_INT) R4300::g_state.interrupts.special_done = 1;
    pool_free(R4300::g_state.interrupts.queue);
    R4300::g_state.interrupts.queue = aux;
    if (R4300::g_state.interrupts.queue != NULL &&
        (R4300::g_state.interrupts.queue->count > R4300::Count() ||
            (R4300::Count() - R4300::g_state.interrupts.queue->count) < 0x80000000))
        R4300::g_state.next_interrupt = R4300::g_state.interrupts.queue->count;
    else
        R4300::g_state.next_interrupt = 0;
}

/// <summary>
/// Check if event of this type already exists in queue (for some reason this is forbidden)
/// </summary>
/// <param name="type">type of interrupt, see interrupt.hpp</param>
/// <returns></returns>
uint32_t get_event(int32_t type)
{
    R4300::R4300State::InterruptEvent *aux = R4300::g_state.interrupts.queue;
    if (R4300::g_state.interrupts.queue == NULL) return 0;
    if (R4300::g_state.interrupts.queue->type == type) return R4300::g_state.interrupts.queue->count;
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
    R4300::R4300State::InterruptEvent *aux = R4300::g_state.interrupts.queue;
    if (R4300::g_state.interrupts.queue == NULL) return;
    if (R4300::g_state.interrupts.queue->type == type)
    {
        aux = aux->next;
        pool_free(R4300::g_state.interrupts.queue);
        R4300::g_state.interrupts.queue = aux;
        return;
    }
    while (aux->next != NULL && aux->next->type != type) aux = aux->next;
    if (aux->next != NULL) // it's a type int32_t
    {
        R4300::R4300State::InterruptEvent *aux2 = aux->next->next;
        pool_free(aux->next);
        aux->next = aux2;
    }
}

void translate_event_queue(uint32_t base)
{
    R4300::R4300State::InterruptEvent *aux;
    remove_event(COMPARE_INT);
    remove_event(SPECIAL_INT);
    aux = R4300::g_state.interrupts.queue;
    while (aux != NULL)
    {
        aux->count = (aux->count - R4300::Count()) + base;
        aux = aux->next;
    }
    // SPECIAL_INT has to be queued first. A Compare value behind Count then lands after it and waits for Count to wrap
    // around. The other way around, the timer interrupt would fire early.
    // NOTE: This doesn't affect SM64 and its decomp hacks. Only their boot code writes Count, and it writes Compare
    // immediately afterwards, which requeues COMPARE_INT anyway.
    add_interrupt_event_count(SPECIAL_INT, 0);
    add_interrupt_event_count(COMPARE_INT, R4300::Compare());
}

void save_eventqueue_infos(std::vector<uint8_t> &buffer)
{
    for (auto event = R4300::g_state.interrupts.queue; event; event = event->next)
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

void init()
{
    AudioStream::reset();
    R4300::g_state.interrupts.special_done = 1;
    R4300::g_state.next_vi = R4300::g_state.next_interrupt = 5000;
    R4300::g_state.vi_register.vi_delay = R4300::g_state.next_vi;
    R4300::g_state.vi_field = 0;
    clear_queue();
    add_interrupt_event_count(VI_INT, R4300::g_state.next_vi);
    add_interrupt_event_count(SPECIAL_INT, 0);
}

void check_interrupt()
{
    // checks if MI register has any bit set (after masking)
    // if yes, sets the pending RCP bit

    // same thing is done in gen_interrupt, but this is needed so that the bit is cleared properly
    if (R4300::g_state.MI_register.mi_intr_reg & R4300::g_state.MI_register.mi_intr_mask_reg)
        R4300::Cause() |= 0x400u; // 0x400 is CAUSE_IP3 (rcp interrupt pending)
    else
        R4300::Cause() &= ~0x400u;
    if ((R4300::Status() & 7) != 1) return;
    // if any of the interrupts is pending, add a check interrupt
    // (which does nothing itself but makes cpu jump to general exception vector)
    if (R4300::Status() & R4300::Cause() & 0xFF00)
    {
        if (R4300::g_state.interrupts.free_head == pool_empty)
        {
            R4300::critical_stop("Interrupt pool exhausted");
            return;
        }
        if (R4300::g_state.interrupts.queue == NULL)
        {
            R4300::g_state.interrupts.queue = pool_alloc();
            R4300::g_state.interrupts.queue->next = NULL;
            R4300::g_state.interrupts.queue->count = R4300::Count();
            R4300::g_state.interrupts.queue->type = CHECK_INT;
        }
        else
        {
            R4300::R4300State::InterruptEvent *aux = pool_alloc();
            aux->next = R4300::g_state.interrupts.queue;
            aux->count = R4300::Count();
            aux->type = CHECK_INT;
            R4300::g_state.interrupts.queue = aux;
        }
        R4300::g_state.next_interrupt = R4300::Count();
    }
}

void gen_interrupt()
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (R4300::g_state.stop && R4300::g_state.dynacore)
    {
        Dynarec::stop();
    }
#endif

    if (R4300::g_state.skip_jump)
    {
        if (R4300::g_state.interrupts.queue->count > R4300::Count() ||
            (R4300::Count() - R4300::g_state.interrupts.queue->count) < 0x80000000)
            R4300::g_state.next_interrupt = R4300::g_state.interrupts.queue->count;
        else
            R4300::g_state.next_interrupt = 0;
        if (R4300::g_state.interpcore)
        {
            PureInterp::g_state.address = R4300::g_state.skip_jump;
            R4300::g_state.last_addr = PureInterp::g_state.address;
        }
        else
        {
            const uint32_t dest = R4300::g_state.skip_jump;
            R4300::g_state.skip_jump = 0;
            R4300::jump_to(dest);
            R4300::g_state.last_addr = R4300::g_state.PC->addr;
        }
        R4300::g_state.skip_jump = 0;
        return;
    }
    auto type = R4300::g_state.interrupts.queue->type;
    switch (R4300::g_state.interrupts.queue->type)
    {
    case SPECIAL_INT:
        if (R4300::Count() > 0x10000000) return;
        remove_interrupt_event();
        add_interrupt_event_count(SPECIAL_INT, 0);
        return;
    case VI_INT: {
        R4300::g_state.lag_count++;
        AudioStream::on_vi();

        // Count the next graphics task as a new frame.
        R4300::g_state.frame_counted = false;

        // Detecting when a new frame is being presented requires checking if the VI origin changed.
        const bool vi_origin_changed = R4300::g_state.interrupts.last_vi_origin != R4300::g_state.vi_register.vi_origin;

        // Work which the core has to wait for (e.g. starting a capture) must be done before the frontend sees this VI.
        // NOTE: This only takes up host time, so it can't affect sync.
        while (R4300::g_state.wait_counter && !R4300::g_state.stop)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        g_params->callbacks.vi(vi_origin_changed);
        VCR::on_vi();
        Timers::new_vi();

        R4300::g_state.interrupts.last_vi_origin = R4300::g_state.vi_register.vi_origin;

        if (R4300::g_state.vi_register.vi_v_sync == 0)
            R4300::g_state.vi_register.vi_delay = 500000;
        else
        {
            constexpr double max_vi_delay = (std::numeric_limits<uint32_t>::max)();
            const double cpu_delay_value =
                (static_cast<double>(R4300::g_state.vi_register.vi_v_sync) + 1.0) * 1500.0 * g_params->cfg->cpu_cf;
            const uint32_t cpu_delay = std::isfinite(cpu_delay_value)
                                           ? static_cast<uint32_t>(std::clamp(cpu_delay_value, 0.0, max_vi_delay))
                                           : 0;
            if (!g_params->cfg->rcp_lag_emulation) [[likely]]
                R4300::g_state.vi_register.vi_delay = cpu_delay;
            else
            {
                const double rcp_delay_value =
                    static_cast<double>(R4300::g_state.rcp_counter) * g_params->cfg->rcp_lag_factor;
                const uint32_t rcp_delay = std::isfinite(rcp_delay_value)
                                               ? static_cast<uint32_t>(std::clamp(rcp_delay_value, 0.0, max_vi_delay))
                                               : 0;
                R4300::g_state.vi_register.vi_delay = cpu_delay > rcp_delay ? cpu_delay - rcp_delay : 0;
            }
        }
        // this is the place
        R4300::g_state.next_vi += R4300::g_state.vi_register.vi_delay;
        if (R4300::g_state.vi_register.vi_status & 0x40)
            R4300::g_state.vi_field = !R4300::g_state.vi_field;
        else
            R4300::g_state.vi_field = 0;

        remove_interrupt_event();
        add_interrupt_event_count(VI_INT, R4300::g_state.next_vi);
        R4300::g_state.MI_register.mi_intr_reg |= 0x08;
        R4300::g_state.rcp_counter = 1;
        break;
    }
    case COMPARE_INT: // game can set Compare register to some value, and make a timer like that
        // g_core->log_info("COMPARE, count: {:#06x}", q->count);
        remove_interrupt_event();
        R4300::Count() += 2;
        add_interrupt_event_count(COMPARE_INT, R4300::Compare());
        R4300::Count() -= 2;
        break;

    case CHECK_INT: // fake interrupt used to trigger exception handler (when interrupt is pending)
        // g_core->log_info("CHECK, count: {:#06x}", q->count);
        remove_interrupt_event();
        break;

    // serial interface, means that PIF copy/write happened (controllers)
    // notice this is spammed a lot during loading
    case SI_INT:
        // g_core->log_info("SI, count: {:#06x}", q->count);
        R4300::g_state.PIF_RAMb[0x3F] = 0x0;
        remove_interrupt_event();
        R4300::g_state.MI_register.mi_intr_reg |= 0x02;
        R4300::g_state.si_register.si_status |= 0x1000;
        break;

    // peripherial interface, dma between cartridge and rdram finished
    case PI_INT:
        // g_core->log_info("PI, count: {:#06x}", q->count);
        remove_interrupt_event();
        R4300::g_state.MI_register.mi_intr_reg |= 0x10;
        R4300::g_state.pi_register.read_pi_status_reg &= ~3; // PI_STATUS_DMA_BUSY | PI_STATUS_IO_BUSY clear
        R4300::g_state.pi_register.read_pi_status_reg |= Memory::PI_STATUS_INTERRUPT;
        break;

    case AI_INT:
        // g_core->log_info("AI, count: {:#06x}", q->count);
        if (R4300::g_state.ai_register.ai_status & 0x80000000) // full
        {
            uint32_t ai_event = get_event(AI_INT);
            remove_interrupt_event();
            R4300::g_state.ai_register.ai_status &= ~0x80000000;
            R4300::g_state.ai_register.current_delay = R4300::g_state.ai_register.next_delay;
            R4300::g_state.ai_register.current_len = R4300::g_state.ai_register.next_len;
            // add_interrupt_event(AI_INT, ai_register.next_delay/**2*/);
            add_interrupt_event_count(AI_INT, ai_event + R4300::g_state.ai_register.next_delay);

            R4300::g_state.MI_register.mi_intr_reg |= 0x04;
            // apparently this should be moved to when AIlen is changed (when sound start splaying)
        }
        else
        {
            remove_interrupt_event();
            R4300::g_state.ai_register.ai_status &= ~0x40000000;

            //-------
            R4300::g_state.MI_register.mi_intr_reg |= 0x04; // this too
            // return;
        }
        break;

    case SP_INT: // related to rsp
        // g_core->log_info("SP, count: {:#06x}", q->count);
        remove_interrupt_event();
        R4300::g_state.sp_register.sp_status_reg |= 0x303;
        // sp_register.signal1 = 1;
        R4300::g_state.sp_register.signal2 = 1;
        R4300::g_state.sp_register.broke = 1;
        R4300::g_state.sp_register.halt = 1;

        if (!R4300::g_state.sp_register.intr_break) return;
        R4300::g_state.MI_register.mi_intr_reg |= 0x01;
        break;

    case DP_INT:
        remove_interrupt_event();
        R4300::g_state.dpc_register.dpc_status &= ~2;
        R4300::g_state.dpc_register.dpc_status |= 0x81;
        R4300::g_state.MI_register.mi_intr_reg |= 0x20;
        break;

    default:
        // g_core->log_info("!!!!!!!!!!DEFAULT");
        remove_interrupt_event();
        break;
    }

    if (type == COMPARE_INT) R4300::Cause() |= 0x8000u; // COMPARE interrupt to be pending
    if (type != CHECK_INT)
    {
        if (R4300::g_state.MI_register.mi_intr_reg & R4300::g_state.MI_register.mi_intr_mask_reg)
            R4300::Cause() |= 0x400u; // RCP interrupt is pending
        else
            R4300::Cause() &= ~0x400u;
        if ((R4300::Status() & 7) != 1) return; // if interrupts shouldn't be handled, return
        if (!(R4300::Status() & R4300::Cause() & 0xFF00))
            return; // check if there is any pending interrupt that isn't masked away
    }

    R4300::Cause() &= 0x8000FF00u;
    Exception::exception_general();
}
} // namespace Core::Interrupt
