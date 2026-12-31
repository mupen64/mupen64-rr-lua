/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <R4300/InstructionDecode.hpp>

#include <R4300/Ops.hpp>

namespace Core::Dynarec
{
template <void (*Handler)(), int32_t Jump = 0> static void emit_fallback(const R4300::precomp_instr &instr)
{
    emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(Handler), Jump);
}

void emit_instruction(const R4300::precomp_instr &instr, R4300::InstructionOpcode opcode)
{
    static constexpr Emitter emitters[] = {
#define OP(opcode, handler, emitter, format, zero) emitter,
#define BRANCH(opcode, handler, emitter, format, idle, idle_emitter, outside, outside_emitter)                         \
    emitter, idle_emitter, outside_emitter,
#include "R4300/InstructionTable.inc"
#undef BRANCH
#undef OP
    };
    static_assert(sizeof(emitters) / sizeof(*emitters) == static_cast<unsigned>(R4300::InstructionOpcode::Count));
    emitters[static_cast<unsigned>(opcode)](instr);
}
} // namespace Core::Dynarec
