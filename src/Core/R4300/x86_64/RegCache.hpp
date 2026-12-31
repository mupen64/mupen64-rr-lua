/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/x86_64/RegisterPlan.hpp>

#include <asmjit/x86.h>

#include <cstdint>

/** Emits the loads and stores that carry out the register plans, and gives emitters access to the registers. */
namespace Core::Dynarec
{
/** Gets the guest registers that are loaded at the current point in the code. */
const RegisterMap &current_registers();
/** Tells what is loaded at a point in the code that gets reached in another way than from the code in front of it. */
void set_current_registers(const RegisterMap &registers);

/** Has to be called in front of the point where an instruction can be entered. */
void enter_instruction(const InstructionPlan &plan);
/** Loads the inputs of an instruction, and frees the registers for its results. */
void begin_operands(const InstructionPlan &plan);
/** Has to be called after emitting an instruction that isn't a branch. */
void finish_operands();
/**
 * Makes the results of the current instruction a part of the current registers. This happens on its own at the end of
 * the instruction, unless there's more code that needs to know about them.
 */
void commit_results();

// Every loaded GPR, HI and LO holds its architectural 64-bit value, except for words whose upper half can contain
// anything (see RegisterMap::narrow). Instructions only get those as inputs if describe_operands() says that they don't
// need the upper half.
asmjit::x86::Gp source_register(const int64_t *addr);
asmjit::x86::Gp result_register(const int64_t *addr);
asmjit::x86::Gp result_register(GuestValue value);
/** Gets the part of an input that has to be used if all of its bits matter: just the lower half if it's a word. */
asmjit::x86::Gp sized_operand(const asmjit::x86::Gp &source);
/** Writes a word to the current instruction's result, and only sign-extends it if necessary. */
void emit_word_result(const asmjit::x86::Gp &result, const asmjit::x86::Gp &source);
/** Sign-extends an input in a slow path, unless that has already happened. */
void extend_source_for_slow_path(const asmjit::x86::Gp &source);
asmjit::x86::Vec source_fpr(uint8_t fpr, FprWidth width);
asmjit::x86::Vec result_fpr(uint8_t fpr, FprWidth width);

/** Jumps to a label if one of the registers of a map isn't a word, and nothing knows that it is. Clobbers R8. */
void emit_word_checks(
    const RegisterMap &registers, const RegisterMap &target, uint32_t words_needed, const asmjit::Label &mismatch);
/** Loads all registers of a map from the CPU state. */
void emit_register_loads(const RegisterMap &registers);
/** Turns the registers at a branch into the ones that its target expects. */
void emit_register_transfer(const RegisterMap &from, const RegisterMap &to);
/** Writes modified registers back in a slow path. They still count as modified in the code behind it. */
void write_back_registers_for_call();
void reload_registers_after_call();
/** Writes modified registers back, unless the target of a jump also expects them to be modified. */
void clean_registers(const RegisterMap &target = {});
/** Writes modified registers back and drops all of them. */
void flush_registers();
} // namespace Core::Dynarec
