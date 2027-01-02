/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <cstdint>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;

void emit_branchlink(const R4300::precomp_instr &instr)
{
    const x86::Gp r31 = result_register(&R4300::g_state.reg[31]);
    mov_reg64_imm32(r31, static_cast<int32_t>(instr.addr + 8));
    commit_results();
}
} // namespace Core::Dynarec
