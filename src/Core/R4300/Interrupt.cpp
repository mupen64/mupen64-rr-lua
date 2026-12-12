/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// #include "../config.h"

#include "Interrupt.hpp"
#include "R4300/Recomp.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <Core.hpp>
#include <R4300/Interrupt.hpp>
#include <Memory/AudioStream.hpp>
#include <Memory/Memory.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Exception.hpp>
#include <R4300/VCR.hpp>
#include <R4300/Timers.hpp>
#include <Memory/Pif.hpp>
#include <format>
#include <iterator>
#include <limits>
#include <string>

typedef struct _interrupt_queue
{
    int32_t type;
    uint32_t count;
    struct _interrupt_queue *next;
} interrupt_queue;

static interrupt_queue *q = NULL;
uint32_t last_vi_origin{};

constexpr size_t pool_size = 128;
constexpr size_t pool_sentinel = SIZE_MAX - 1;
static interrupt_queue g_pool[pool_size]{};
static size_t g_pool_free_stack[pool_size];
static size_t g_pool_free_head = 0;

static interrupt_queue *pool_alloc()
{
    assert(g_pool_free_head != SIZE_MAX && "Interrupt pool exhausted!");

    const size_t unused_index = g_pool_free_head;
    g_pool_free_head = g_pool_free_stack[unused_index];
    g_pool_free_stack[unused_index] = pool_sentinel;

    return &g_pool[unused_index];
}

static void pool_free(const interrupt_queue *ptr)
{
    const size_t index_in_pool = ptr - g_pool;
    assert(index_in_pool < std::size(g_pool) && "Pointer outside of pool!");
    assert(g_pool_free_stack[index_in_pool] == pool_sentinel && "Double free or invalid free detected!");

    g_pool_free_stack[index_in_pool] = g_pool_free_head;
    g_pool_free_head = index_in_pool;
}

static void pool_clear()
{
    const size_t pool_capacity = std::size(g_pool);
    for (size_t i = 0; i < pool_capacity - 1; ++i)
    {
        g_pool_free_stack[i] = i + 1;
    }

    g_pool_free_stack[pool_capacity - 1] = SIZE_MAX;
    g_pool_free_head = 0;
}

static void clear_queue()
{
    while (q != nullptr)
    {
        interrupt_queue *aux = q->next;
        q = aux;
    }
    pool_clear();
}

void print_queue()
{
    interrupt_queue *aux;
    g_core->log_info(std::format("------------------ {:#06x}", core_Count));
    aux = q;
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

static int32_t SPECIAL_done = 0;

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
                    if (SPECIAL_done)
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
    uint32_t count = core_Count + delay /**2*/;
    int32_t special = 0;

    if (type == SPECIAL_INT /*|| type == COMPARE_INT*/) special = 1;
    if (core_Count > 0x80000000) SPECIAL_done = 0;

    if (get_event(type))
    {
        g_core->log_info(std::format("two events of type {:#06x} in queue", type));
        print_queue();
    }
    interrupt_queue *aux = q;

    // if (type == PI_INT)
    //{
    // delay = 0;
    // count = Count + delay/**2*/;
    // }

    if (q == NULL)
    {
        q = pool_alloc();
        q->next = NULL;
        q->count = count;
        q->type = type;
        next_interrupt = q->count;
        // print_queue();
        return;
    }

    // finds place in queue to insert the interrupt ( its sorted )
    if (before_event(count, q->count, q->type) && !special)
    {
        q = pool_alloc();
        q->next = aux;
        q->count = count;
        q->type = type;
        next_interrupt = q->count;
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
        interrupt_queue *aux2;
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
    interrupt_queue *aux = q->next;
    if (q->type == SPECIAL_INT) SPECIAL_done = 1;
    pool_free(q);
    q = aux;
    if (q != NULL && (q->count > core_Count || (core_Count - q->count) < 0x80000000))
        next_interrupt = q->count;
    else
        next_interrupt = 0;
}

/// <summary>
/// Check if event of this type already exists in queue (for some reason this is forbidden)
/// </summary>
/// <param name="type">type of interrupt, see interrupt.hpp</param>
/// <returns></returns>
uint32_t get_event(int32_t type)
{
    interrupt_queue *aux = q;
    if (q == NULL) return 0;
    if (q->type == type) return q->count;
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
    interrupt_queue *aux = q;
    if (q == NULL) return;
    if (q->type == type)
    {
        aux = aux->next;
        pool_free(q);
        q = aux;
        return;
    }
    while (aux->next != NULL && aux->next->type != type) aux = aux->next;
    if (aux->next != NULL) // it's a type int32_t
    {
        interrupt_queue *aux2 = aux->next->next;
        pool_free(aux->next);
        aux->next = aux2;
    }
}

void translate_event_queue(uint32_t base)
{
    interrupt_queue *aux;
    remove_event(COMPARE_INT);
    remove_event(SPECIAL_INT);
    aux = q;
    while (aux != NULL)
    {
        aux->count = (aux->count - core_Count) + base;
        aux = aux->next;
    }
    add_interrupt_event_count(COMPARE_INT, core_Compare);
    add_interrupt_event_count(SPECIAL_INT, 0);
}

int32_t save_eventqueue_infos(char *buf)
{
#ifdef _DEBUG
    if (get_event(SI_INT))
        g_core->log_info("SI_INT in queue, good");
    else
        g_core->log_info("SI_INT not found");
#endif
    int32_t len = 0;
    interrupt_queue *aux = q;
    if (q == NULL)
    {
        *((uint32_t *)&buf[0]) = 0xFFFFFFFF;
        return 4;
    }
    while (aux != NULL)
    {
        memcpy(buf + len, &aux->type, 4);
        memcpy(buf + len + 4, &aux->count, 4);
        len += 8;
        aux = aux->next;
    }
    *((uint32_t *)&buf[len]) = 0xFFFFFFFF;
    return len + 4;
}

void load_eventqueue_infos(char *buf)
{
    int32_t len = 0;
    clear_queue();
    while (*((uint32_t *)&buf[len]) != 0xFFFFFFFF)
    {
        int32_t type = *((uint32_t *)&buf[len]);
        uint32_t count = *((uint32_t *)&buf[len + 4]);
        add_interrupt_event_count(type, count);
        len += 8;
    }
}

void init_interrupt()
{
    AudioStream::reset();
    SPECIAL_done = 1;
    next_vi = next_interrupt = 5000;
    vi_register.vi_delay = next_vi;
    vi_field = 0;
    clear_queue();
    add_interrupt_event_count(VI_INT, next_vi);
    add_interrupt_event_count(SPECIAL_INT, 0);
}

void check_interrupt()
{
    // checks if MI register has any bit set (after masking)
    // if yes, sets the pending RCP bit

    // same thing is done in gen_interrupt, but this is needed so that the bit is cleared properly
    if (MI_register.mi_intr_reg & MI_register.mi_intr_mask_reg)
        core_Cause = (core_Cause | 0x400) & 0xFFFFFF83; // 0x400 is CAUSE_IP3 (rcp interrupt pending)
    else
        core_Cause &= ~0x400;
    if ((core_Status & 7) != 1) return;
    // if any of the interrupts is pending, add a check interrupt
    // (which does nothing itself but makes cpu jump to general exception vector)
    if (core_Status & core_Cause & 0xFF00)
    {
        if (q == NULL)
        {
            q = pool_alloc();
            q->next = NULL;
            q->count = core_Count;
            q->type = CHECK_INT;
        }
        else
        {
            interrupt_queue *aux = pool_alloc();
            aux->next = q;
            aux->count = core_Count;
            aux->type = CHECK_INT;
            q = aux;
        }
        next_interrupt = core_Count;
    }
}

void gen_interrupt()
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (stop)
    {
        dyna_stop();
    }
#endif

    if (skip_jump)
    {
        if (q->count > core_Count || (core_Count - q->count) < 0x80000000)
            next_interrupt = q->count;
        else
            next_interrupt = 0;
        if (interpcore)
        {
            interp_addr = skip_jump;
            last_addr = interp_addr;
        }
        else
        {
            const uint32_t dest = skip_jump;
            skip_jump = 0;
            jump_to(dest);
            last_addr = PC->addr;
        }
        skip_jump = 0;
        return;
    }
    auto type = q->type;
    switch (q->type)
    {
    case SPECIAL_INT:
        if (core_Count > 0x10000000) return;
        remove_interrupt_event();
        add_interrupt_event_count(SPECIAL_INT, 0);
        return;
    case VI_INT: {
        lag_count++;
        AudioStream::on_vi();

        // The next graphics task starts a new frame. See the frame_counted comment in dma_sp_write's caller.
        g_r4300.frame_counted = false;

        // NOTE: It's ok to not update screen when lagging, doesn't cause any obvious issues
        const auto skip = g_r4300.frame_skipped;

        // Special case: a frame advance operation ending forces an invalidation, because we want to guarantee that the
        // graphics will be visible.
        const bool last_frame_advance = g_r4300.frame_advance_outstanding == 1;
        const bool needs_update = g_r4300.screen_invalidated_vi || last_frame_advance;
        const bool update = !g_core->cfg->render_throttling || (needs_update && !skip);

        if (update)
        {
            g_core->update_screen();
            g_r4300.screen_invalidated_vi = false;
        }

        // Detecting when a new frame is being presented requires checking if the VI origin changed.
        const bool vi_origin_changed = last_vi_origin != vi_register.vi_origin;

        g_core->callbacks.vi(vi_origin_changed);
        vcr_on_vi();
        timer_new_vi();

        last_vi_origin = vi_register.vi_origin;

        if (vi_register.vi_v_sync == 0)
            vi_register.vi_delay = 500000;
        else
        {
            constexpr double max_vi_delay = (std::numeric_limits<uint32_t>::max)();
            const double cpu_delay_value =
                (static_cast<double>(vi_register.vi_v_sync) + 1.0) * 1500.0 * g_core->cfg->cpu_cf;
            const uint32_t cpu_delay = std::isfinite(cpu_delay_value)
                                           ? static_cast<uint32_t>(std::clamp(cpu_delay_value, 0.0, max_vi_delay))
                                           : 0;
            if (!g_core->cfg->rcp_lag_emulation) [[likely]]
                vi_register.vi_delay = cpu_delay;
            else
            {
                const double rcp_delay_value = static_cast<double>(g_r4300.rcp_counter) * g_core->cfg->rcp_lag_factor;
                const uint32_t rcp_delay = std::isfinite(rcp_delay_value)
                                               ? static_cast<uint32_t>(std::clamp(rcp_delay_value, 0.0, max_vi_delay))
                                               : 0;
                vi_register.vi_delay = cpu_delay > rcp_delay ? cpu_delay - rcp_delay : 0;
            }
        }
        // this is the place
        next_vi += vi_register.vi_delay;
        if (vi_register.vi_status & 0x40)
            vi_field = 1 - vi_field;
        else
            vi_field = 0;

        remove_interrupt_event();
        add_interrupt_event_count(VI_INT, next_vi);
        MI_register.mi_intr_reg |= 0x08;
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
        PIF_RAMb[0x3F] = 0x0;
        remove_interrupt_event();
        MI_register.mi_intr_reg |= 0x02;
        si_register.si_status |= 0x1000;
        break;

    // peripherial interface, dma between cartridge and rdram finished
    case PI_INT:
        // g_core->log_info("PI, count: {:#06x}", q->count);
        remove_interrupt_event();
        MI_register.mi_intr_reg |= 0x10;
        pi_register.read_pi_status_reg &= ~3; // PI_STATUS_DMA_BUSY | PI_STATUS_IO_BUSY clear
        break;

    case AI_INT:
        // g_core->log_info("AI, count: {:#06x}", q->count);
        if (ai_register.ai_status & 0x80000000) // full
        {
            uint32_t ai_event = get_event(AI_INT);
            remove_interrupt_event();
            ai_register.ai_status &= ~0x80000000;
            ai_register.current_delay = ai_register.next_delay;
            ai_register.current_len = ai_register.next_len;
            // add_interrupt_event(AI_INT, ai_register.next_delay/**2*/);
            add_interrupt_event_count(AI_INT, ai_event + ai_register.next_delay);

            MI_register.mi_intr_reg |= 0x04;
            // apparently this should be moved to when AIlen is changed (when sound start splaying)
        }
        else
        {
            remove_interrupt_event();
            ai_register.ai_status &= ~0x40000000;

            //-------
            MI_register.mi_intr_reg |= 0x04; // this too
            // return;
        }
        break;

    case SP_INT: // related to rsp
        // g_core->log_info("SP, count: {:#06x}", q->count);
        remove_interrupt_event();
        sp_register.sp_status_reg |= 0x303;
        // sp_register.signal1 = 1;
        sp_register.signal2 = 1;
        sp_register.broke = 1;
        sp_register.halt = 1;

        if (!sp_register.intr_break) return;
        MI_register.mi_intr_reg |= 0x01;
        break;

    case DP_INT:
        remove_interrupt_event();
        dpc_register.dpc_status &= ~2;
        dpc_register.dpc_status |= 0x81;
        MI_register.mi_intr_reg |= 0x20;
        break;

    default:
        // g_core->log_info("!!!!!!!!!!DEFAULT");
        remove_interrupt_event();
        break;
    }

    if (type == COMPARE_INT) core_Cause = (core_Cause | 0x8000) & 0xFFFFFF83; // COMPARE interrupt to be pending
    if (type != CHECK_INT)
    {
        if (MI_register.mi_intr_reg & MI_register.mi_intr_mask_reg)
            core_Cause = (core_Cause | 0x400) & 0xFFFFFF83; // RCP interrupt is pending
        else
            return;
        if ((core_Status & 7) != 1) return; // if interrupts shouldn't be handled, return
        if (!(core_Status & core_Cause & 0xFF00))
            return; // check if there is any pending interrupt that isn't masked away
    }

    exception_general();
}
