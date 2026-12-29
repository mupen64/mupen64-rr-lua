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
namespace Inst = x86::Inst;
using x86::gpq;

static void emit_sign_test(X64Condition condition)
{
    const auto host = allocate_register(g_recomp.dst->f.i.rs);
    emit(Inst::kIdTest, gpq(host), gpq(host));
    set_reg8_cc(branch_result_reg, condition);
}

void emit_bltz_test()
{
    emit_sign_test(X64Condition::Less);
}

void emit_bgez_test()
{
    emit_sign_test(X64Condition::GreaterEqual);
}

void emit_branchlink()
{
    const int32_t r31 = allocate_register_w(&R4300::g_state.reg[31]);
    mov_reg64_imm32(r31, static_cast<int32_t>(g_recomp.dst->addr + 8));
}
} // namespace Core::Dynarec
