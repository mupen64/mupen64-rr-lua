/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::R4300
{
struct precomp_instr;

enum class InstructionOpcode : uint16_t
{
#define OP(opcode, ...) opcode,
#define BRANCH(opcode, ...) opcode, opcode##_IDLE, opcode##_OUT,
#include "InstructionTable.inc"
#undef BRANCH
#undef OP
    Count,
};

InstructionOpcode identify_opcode(uint32_t word);
InstructionOpcode decode_instruction(precomp_instr &instruction, uint32_t word);
} // namespace Core::R4300
