/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Timers.hpp"
#include "Core/Types.hpp"
#include "R4300/Rom.hpp"

#include <chrono>
#include <cstddef>
#include <format>
#include <mutex>
#include <ratio>
#include <span>
#include <thread>

#include <Core.hpp>
#include <R4300/Timers.hpp>
#include <Core/API.hpp>
#include <Memory/Pif.hpp>
#include <R4300/R4300.hpp>

namespace Core::Timers
{
namespace
{
struct TimerInternal
{
    std::chrono::duration<double, std::nano> last_sleep_error;
    std::chrono::duration<double, std::milli> max_vi_s_ms;

    uint8_t frame_deltas_ptr{};
    uint8_t vi_deltas_ptr{};

    time_point last_vi_time{};
    time_point last_frame_time{};

    CoreTimerDelta frame_deltas[timer_max_deltas]{};
    std::mutex frame_deltas_mtx{};

    CoreTimerDelta vi_deltas[timer_max_deltas]{};
    std::mutex vi_deltas_mtx{};
};

TimerInternal timer;
} // namespace

/**
 * \brief Computes the average rate of entries in the time queue per second (e.g.: FPS from frame deltas)
 * \param times A circular buffer of deltas
 * \return The average rate per second from the delta in the queue
 */
static float get_rate_per_second_from_deltas(const std::span<CoreTimerDelta> &times)
{
    size_t count = 0;
    float sum = 0.0f;
    for (const auto &time : times)
    {
        if (time.count() > 0)
        {
            sum += (float)time.count() / 1000000.0f;
            count++;
        }
    }

    if (count <= 0)
    {
        return 0.0f;
    }

    return 1000.0f / (sum / (float)count);
}

void on_speed_modifier_changed()
{
    const double max_vi_s = g_ctx.vr_get_vis_per_second(R4300::g_state.rom.header.Country_code);
    timer.max_vi_s_ms = std::chrono::duration<double, std::milli>(
        1000.0 / (max_vi_s * static_cast<double>(g_params->cfg->fps_modifier) / 100));

    timer.last_frame_time = std::chrono::high_resolution_clock::now();
    timer.last_vi_time = std::chrono::high_resolution_clock::now();

    for (auto &delta : timer.frame_deltas)
    {
        delta = {};
    }
    for (auto &delta : timer.vi_deltas)
    {
        delta = {};
    }

    timer.frame_deltas_ptr = 0;
    timer.vi_deltas_ptr = 0;
}

void new_frame()
{
    const auto current_frame_time = std::chrono::high_resolution_clock::now();

    timer.frame_deltas_mtx.lock();
    timer.frame_deltas[timer.frame_deltas_ptr] = current_frame_time - timer.last_frame_time;
    timer.frame_deltas_mtx.unlock();
    timer.frame_deltas_ptr = (timer.frame_deltas_ptr + 1) % timer_max_deltas;

    timer.last_frame_time = std::chrono::high_resolution_clock::now();
}

static void sleep(std::chrono::time_point<std::chrono::high_resolution_clock> &current_vi_time)
{
    // if we're playing game normally with no frame advance or ff and overstepping max time between frames,
    // we need to sleep to compensate the additional time
    const auto vi_time_diff = current_vi_time - timer.last_vi_time;
    if (R4300::g_state.frame_advance_outstanding == 0 && vi_time_diff < timer.max_vi_s_ms)
    {
        auto sleep_time = timer.max_vi_s_ms - vi_time_diff;
        if (sleep_time.count() > 0 && sleep_time < std::chrono::milliseconds(700))
        {
            // we try to sleep for the overstepped time, but must account for sleeping inaccuracies
            const auto goal_sleep = timer.max_vi_s_ms - vi_time_diff - timer.last_sleep_error;
            const auto start_sleep = std::chrono::high_resolution_clock::now();
            std::this_thread::sleep_for(goal_sleep);
            const auto end_sleep = std::chrono::high_resolution_clock::now();

            // sleeping inaccuracy is difference between actual time spent sleeping and the goal sleep
            // this value isnt usually too large
            timer.last_sleep_error = end_sleep - start_sleep - goal_sleep;

            // This value is used later to calculate the deltas so we need to reassign it here to cut out the sleep
            // time from the current delta
            current_vi_time = std::chrono::high_resolution_clock::now();
        }
        else
        {
            // sleep time is unreasonable, log it and reset related state
            const auto casted = std::chrono::duration_cast<std::chrono::milliseconds>(sleep_time).count();
            g_params->log_info(std::format("Invalid timer: %lld ms", casted));
            sleep_time = sleep_time.zero();
        }
    }
}

void new_vi()
{
    if (g_params->cfg->max_lag != 0 && R4300::g_state.lag_count >= g_params->cfg->max_lag)
    {
        g_params->callbacks.lag_limit_exceeded();
    }

    auto current_vi_time = std::chrono::high_resolution_clock::now();

    if (R4300::g_state.effective_speed_mode == CoreSpeedMode::Normal) sleep(current_vi_time);

    timer.vi_deltas_mtx.lock();
    timer.vi_deltas[timer.vi_deltas_ptr] = current_vi_time - timer.last_vi_time;
    timer.vi_deltas_mtx.unlock();
    timer.vi_deltas_ptr = (timer.vi_deltas_ptr + 1) % timer_max_deltas;

    timer.last_vi_time = std::chrono::high_resolution_clock::now();
}

void get_timings(float &fps, float &vis)
{
    timer.frame_deltas_mtx.lock();
    fps = get_rate_per_second_from_deltas(timer.frame_deltas);
    timer.frame_deltas_mtx.unlock();

    timer.vi_deltas_mtx.lock();
    vis = get_rate_per_second_from_deltas(timer.vi_deltas);
    timer.vi_deltas_mtx.unlock();
}

time_point last_frame_time()
{
    return timer.last_frame_time;
}
} // namespace Core::Timers
