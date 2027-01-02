/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "PortInput.hpp"

namespace BuiltinTAS::TASInput_Qt6
{

// The input guards no other data, so relaxed ordering is enough for it.

void PortInput::set(Core::CoreButtons buttons)
{
    m_state.store(buttons.value, std::memory_order_relaxed);
}

void PortInput::setButton(uint32_t button, bool pressed)
{
    if (pressed)
        m_state.fetch_or(button, std::memory_order_relaxed);
    else
        m_state.fetch_and(~button, std::memory_order_relaxed);
}

void PortInput::setStick(int8_t x, int8_t y)
{
    // through uint8_t, so that a negative axis doesn't fill the bits above it
    const uint32_t stick = static_cast<uint32_t>(static_cast<uint8_t>(x)) << STICK_X_SHIFT |
                           static_cast<uint32_t>(static_cast<uint8_t>(y)) << STICK_Y_SHIFT;

    // retries with the current value if anything else changes the input in between
    uint32_t state = m_state.load(std::memory_order_relaxed);
    while (!m_state.compare_exchange_weak(state, (state & ~STICK_MASK) | stick, std::memory_order_relaxed))
    {
    }
}

void PortInput::setAutofire(uint32_t button, bool enabled)
{
    if (enabled)
        m_autofire.fetch_or(button, std::memory_order_relaxed);
    else
        m_autofire.fetch_and(~button, std::memory_order_relaxed);
}

Core::CoreButtons PortInput::poll()
{
    const uint32_t autofire = m_autofire.load(std::memory_order_relaxed);
    // fetch_xor() returns the input from before the toggle
    return {.value = m_state.fetch_xor(autofire, std::memory_order_relaxed) ^ autofire};
}

bool PortInput::hasAutofire() const
{
    return m_autofire.load(std::memory_order_relaxed) != 0;
}

void PortInput::reset()
{
    m_state.store(0, std::memory_order_relaxed);
    m_autofire.store(0, std::memory_order_relaxed);
    m_update_queued.store(false, std::memory_order_relaxed);
}

bool PortInput::requestUpdate()
{
    // release: takeUpdate() must see the input that was set before this
    return !m_update_queued.exchange(true, std::memory_order_release);
}

Core::CoreButtons PortInput::takeUpdate()
{
    // cleared before reading, so that an input set after the read requests another update
    m_update_queued.exchange(false, std::memory_order_acquire);
    return {.value = m_state.load(std::memory_order_relaxed)};
}

} // namespace BuiltinTAS::TASInput_Qt6
