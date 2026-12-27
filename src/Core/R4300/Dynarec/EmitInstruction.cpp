/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <R4300/InstructionDecode.hpp>

#if defined(_M_X64) || defined(__x86_64__)
#include <R4300/x86_64/GCop1.hpp>
#elif defined(_M_IX86) || defined(__i386__)
#include <R4300/x86/GCop1.hpp>
#endif

static void dynarec_emit_sub_zero()
{
    dynarec_emit_nop();
    dynarec_emit_sub();
}

static void dynarec_emit_nor_zero()
{
    dynarec_emit_nop();
    dynarec_emit_nor();
}

void dynarec_emit_instruction(InstructionOpcode opcode)
{
    static constexpr void (*emitters[])() = {
#define OP(opcode, handler, emitter, format, zero) emitter,
#define BRANCH(opcode, handler, emitter, format, idle, idle_emitter, outside, outside_emitter)                         \
    emitter, idle_emitter, outside_emitter,
#include "R4300/InstructionTable.inc"
#undef BRANCH
#undef OP
    };
    static_assert(sizeof(emitters) / sizeof(*emitters) == static_cast<unsigned>(InstructionOpcode::Count));
    emitters[static_cast<unsigned>(opcode)]();
}
