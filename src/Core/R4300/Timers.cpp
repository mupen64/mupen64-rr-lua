/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Timers.hpp"
#include "Core/Types.hpp"
#include "R4300/Rom.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <thread>

#include <Core.hpp>
#include <Core/API.hpp>
#include <R4300/R4300.hpp>

namespace Core::Timers
{
namespace
{
using clock = std::chrono::steady_clock;

class RateMeter
{
  public:
    bool tick(clock::time_point now);
    void restart();
    [[nodiscard]] float rate() const;

  private:
    struct Bucket
    {
        clock::duration elapsed{};
        uint32_t events{};
    };

    static constexpr clock::duration bucket_duration = std::chrono::milliseconds(125);

    std::array<Bucket, 16> m_buckets{};
    size_t m_current{};
    Bucket m_total{};
    std::optional<clock::time_point> m_last_event{};
};

bool RateMeter::tick(const clock::time_point now)
{
    if (!m_last_event)
    {
        m_last_event = now;
        return false;
    }

    if (m_buckets[m_current].elapsed >= bucket_duration)
    {
        m_current = (m_current + 1) % m_buckets.size();
        m_total.elapsed -= m_buckets[m_current].elapsed;
        m_total.events -= m_buckets[m_current].events;
        m_buckets[m_current] = {};
    }

    const auto elapsed = now - *m_last_event;
    m_last_event = now;

    m_buckets[m_current].elapsed += elapsed;
    m_buckets[m_current].events++;
    m_total.elapsed += elapsed;
    m_total.events++;

    return m_buckets[m_current].elapsed >= bucket_duration;
}

void RateMeter::restart()
{
    *this = {};
}

float RateMeter::rate() const
{
    if (m_total.elapsed <= clock::duration::zero()) return 0.0f;
    return static_cast<float>(m_total.events / std::chrono::duration<double>(m_total.elapsed).count());
}

struct TimerState
{
    RateMeter frame_meter{};
    RateMeter vi_meter{};
    clock::time_point vi_deadline{};
    CoreSpeedMode last_speed_mode{CoreSpeedMode::Normal};

    std::atomic<clock::duration> vi_period{clock::duration::zero()};
    std::atomic<bool> restart_requested{false};
    std::atomic<float> fps{0.0f};
    std::atomic<float> vis{0.0f};
};

TimerState g_timer;

void restart_measurement()
{
    g_timer.frame_meter.restart();
    g_timer.vi_meter.restart();
    g_timer.vi_deadline = clock::now();
}

clock::time_point throttle()
{
    const auto now = clock::now();
    const auto period = g_timer.vi_period.load();

    if (g_timer.last_speed_mode != CoreSpeedMode::Normal || R4300::g_state.frame_advance_outstanding != 0 ||
        period <= clock::duration::zero())
    {
        g_timer.vi_deadline = now;
        return now;
    }

    g_timer.vi_deadline += period;

    if (now < g_timer.vi_deadline)
    {
        std::this_thread::sleep_until(g_timer.vi_deadline);
        return clock::now();
    }

    if (now - g_timer.vi_deadline > period)
    {
        g_timer.vi_deadline = now;
    }

    return now;
}
} // namespace

void on_speed_modifier_changed()
{
    const double vis_per_second = g_ctx.vr_get_vis_per_second(R4300::g_state.rom.header.Country_code);
    const double target_vis = vis_per_second * g_params->cfg->fps_modifier / 100.0;

    g_timer.vi_period =
        target_vis > 0.0 ? std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / target_vis))
                         : clock::duration::zero();
    g_timer.fps = 0.0f;
    g_timer.vis = 0.0f;
    g_timer.restart_requested = true;
}

void on_resumed()
{
    restart_measurement();
}

void new_frame()
{
    if (g_timer.frame_meter.tick(clock::now())) g_timer.fps = g_timer.frame_meter.rate();
}

void new_vi()
{
    if (g_params->cfg->max_lag != 0 && R4300::g_state.lag_count >= g_params->cfg->max_lag)
    {
        g_params->callbacks.lag_limit_exceeded();
    }

    const CoreSpeedMode speed_mode = R4300::g_state.effective_speed_mode;
    const bool speed_mode_changed = speed_mode != g_timer.last_speed_mode;
    g_timer.last_speed_mode = speed_mode;

    const bool restart_requested = g_timer.restart_requested && g_timer.restart_requested.exchange(false);
    if (restart_requested || speed_mode_changed) restart_measurement();

    if (g_timer.vi_meter.tick(throttle())) g_timer.vis = g_timer.vi_meter.rate();
}

void get_timings(float &fps, float &vis)
{
    fps = g_timer.fps;
    vis = g_timer.vis;
}
} // namespace Core::Timers
