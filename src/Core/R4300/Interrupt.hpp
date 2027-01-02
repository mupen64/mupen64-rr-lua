/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace Core::Interrupt
{
void print_queue();
void compare_interrupt();
void gen_dp();
void init();

void gen_interrupt();
void check_interrupt();

void translate_event_queue(uint32_t base);
void remove_event(int32_t type);
void add_interrupt_event_count(int32_t type, uint32_t count);
void add_interrupt_event(int32_t type, uint32_t delay);
uint32_t get_event(int32_t type);

struct SavedInterrupt
{
    int32_t type;
    uint32_t count;
};

void save_eventqueue_infos(std::vector<uint8_t> &buffer);
void load_eventqueue_infos(std::span<const SavedInterrupt> events);

inline constexpr int VI_INT = 0x001;
inline constexpr int COMPARE_INT = 0x002;
inline constexpr int CHECK_INT = 0x004;
inline constexpr int SI_INT = 0x008;
inline constexpr int PI_INT = 0x010;
inline constexpr int SPECIAL_INT = 0x020;
inline constexpr int AI_INT = 0x040;
inline constexpr int SP_INT = 0x080;
inline constexpr int DP_INT = 0x100;
} // namespace Core::Interrupt
