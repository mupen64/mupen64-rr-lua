/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/Dynarec/AsmJitEncoder.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86/Assemble.hpp>

namespace Inst = asmjit::x86::Inst;
using dynarec::emit;
using dynarec::state_mem;

void dynarec_emit_bc1f_test()
{
    emit(Inst::kIdTest, state_mem(&g_r4300.FCR31, 4), 0x800000);
    const auto not_taken = jne_rj();
    emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
    const auto done = jmp_imm_short();
    rj_patch(not_taken);
    emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
    rj_patch(done);
}

void dynarec_emit_bc1t_test()
{
    emit(Inst::kIdTest, state_mem(&g_r4300.FCR31, 4), 0x800000);
    const auto not_taken = je_rj();
    emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
    const auto done = jmp_imm_short();
    rj_patch(not_taken);
    emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
    rj_patch(done);
}
