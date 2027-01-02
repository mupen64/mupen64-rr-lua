/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/InstructionDecode.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Core::Dynarec
{
bool perf_map_enabled();
void perf_map_record(const void *addr, size_t size, std::string_view name);
void perf_map_flush();
std::string_view opcode_name(R4300::InstructionOpcode opcode);
} // namespace Core::Dynarec
