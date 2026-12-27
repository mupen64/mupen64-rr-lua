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

namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using dynarec::emit;
using x86::gpq;

static void dynarec_emit_sign_test(X64Condition condition)
{
    const auto host = allocate_register(g_recomp.dst->f.i.rs);
    emit(Inst::kIdTest, gpq(host), gpq(host));
    set_reg8_cc(branch_result_reg, condition);
}

void dynarec_emit_bltz_test()
{
    dynarec_emit_sign_test(X64Condition::Less);
}

void dynarec_emit_bgez_test()
{
    dynarec_emit_sign_test(X64Condition::GreaterEqual);
}

void dynarec_emit_branchlink()
{
    const int32_t r31 = allocate_register_w(&g_r4300.reg[31]);
    mov_reg64_imm32(r31, static_cast<int32_t>(g_recomp.dst->addr + 8));
}
