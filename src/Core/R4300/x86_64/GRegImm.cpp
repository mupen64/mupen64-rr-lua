/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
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

static void emit_sign_test(x86::CondCode condition)
{
    auto &a = assembler();
    const auto host = allocate_register(g_recomp.dst->f.i.rs);
    a.test(host, host);
    a.set(condition, branch_result_reg.r8());
}

void emit_bltz_test()
{
    emit_sign_test(x86::CondCode::kSignedLT);
}

void emit_bgez_test()
{
    emit_sign_test(x86::CondCode::kSignedGE);
}

void emit_branchlink()
{
    const x86::Gp r31 = allocate_register_w(&R4300::g_state.reg[31]);
    mov_reg64_imm32(r31, static_cast<int32_t>(g_recomp.dst->addr + 8));
}
} // namespace Core::Dynarec
