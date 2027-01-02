/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once
#include <atomic>
#include <cstdint>

#include <Core/Types.hpp>

namespace BuiltinTAS::TASInput_Qt6
{

// Bits of CoreButtons::value; its bitfields have the same order on x86_64 and AArch64.
inline constexpr uint32_t BUTTON_DR = 1u << 0;
inline constexpr uint32_t BUTTON_DL = 1u << 1;
inline constexpr uint32_t BUTTON_DD = 1u << 2;
inline constexpr uint32_t BUTTON_DU = 1u << 3;
inline constexpr uint32_t BUTTON_S = 1u << 4;
inline constexpr uint32_t BUTTON_Z = 1u << 5;
inline constexpr uint32_t BUTTON_B = 1u << 6;
inline constexpr uint32_t BUTTON_A = 1u << 7;
inline constexpr uint32_t BUTTON_CR = 1u << 8;
inline constexpr uint32_t BUTTON_CL = 1u << 9;
inline constexpr uint32_t BUTTON_CD = 1u << 10;
inline constexpr uint32_t BUTTON_CU = 1u << 11;
inline constexpr uint32_t BUTTON_R = 1u << 12;
inline constexpr uint32_t BUTTON_L = 1u << 13;

inline constexpr uint32_t STICK_X_SHIFT = 16;
inline constexpr uint32_t STICK_Y_SHIFT = 24;
inline constexpr uint32_t STICK_MASK = 0xFFu << STICK_X_SHIFT | 0xFFu << STICK_Y_SHIFT;

static_assert(sizeof(Core::CoreButtons) == sizeof(uint32_t));
static_assert(std::atomic<uint32_t>::is_always_lock_free);

/**
 * @brief A controller port's input, shared between the core and the UI thread. Every function is thread-safe and
 * never waits for another thread.
 */
class PortInput
{
  public:
    // Input
    // ============================================

    /** @brief Replaces the whole input. */
    void set(Core::CoreButtons buttons);

    /** @brief Presses or releases a button, leaving the rest of the input as it is. */
    void setButton(uint32_t button, bool pressed);

    /** @brief Moves the stick; both axes change at once. */
    void setStick(int8_t x, int8_t y);

    /** @brief Sets whether poll() toggles a button. */
    void setAutofire(uint32_t button, bool enabled);

    /** @brief Toggles the autofire buttons, then returns the input. Call once per controller poll. */
    Core::CoreButtons poll();

    /** @brief Whether poll() toggles any buttons. */
    bool hasAutofire() const;

    /** @brief Clears the input, autofire and any requested window update. */
    void reset();

    // Window updates
    // ============================================

    /**
     * @brief Requests that the window show the current input.
     * @return Whether the caller must queue a call to takeUpdate(); false if one is already queued.
     */
    [[nodiscard]] bool requestUpdate();

    /** @brief Completes the requested update and returns the input to show. */
    Core::CoreButtons takeUpdate();

  private:
    // CoreButtons::value; an integer, so that single buttons can be changed with bitwise operations
    std::atomic<uint32_t> m_state{0};
    // buttons that poll() toggles
    std::atomic<uint32_t> m_autofire{0};
    std::atomic<bool> m_update_queued{false};
};

} // namespace BuiltinTAS::TASInput_Qt6
