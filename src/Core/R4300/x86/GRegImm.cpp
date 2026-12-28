/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86/Assemble.hpp>
#include <R4300/x86/RegCache.hpp>

namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using dynarec::bind;
using dynarec::code_label;
using dynarec::emit;
using dynarec::emit_short;
using dynarec::state_mem;
using x86::gpd;

void dynarec_emit_bltz_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs), 0);
        const auto not_taken = code_label();
        emit_short(Inst::kIdJge, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        const auto done = code_label();
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else if (rs_64bit == -1)
    {
        emit(Inst::kIdCmp, state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4), 0);
        const auto not_taken = code_label();
        emit_short(Inst::kIdJge, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        const auto done = code_label();
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else
    {
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs2), 0);
        const auto not_taken = code_label();
        emit_short(Inst::kIdJge, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        const auto done = code_label();
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        bind(done);
    }
}

void dynarec_emit_bgez_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs), 0);
        const auto not_taken = code_label();
        emit_short(Inst::kIdJl, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        const auto done = code_label();
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else if (rs_64bit == -1)
    {
        emit(Inst::kIdCmp, state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4), 0);
        const auto not_taken = code_label();
        emit_short(Inst::kIdJl, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        const auto done = code_label();
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else
    {
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs2), 0);
        const auto not_taken = code_label();
        emit_short(Inst::kIdJl, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        const auto done = code_label();
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        bind(done);
    }
}

void dynarec_emit_branchlink()
{
    int32_t r31_64bit = is64((uint32_t *)&g_r4300.reg[31]);

    if (!r31_64bit)
    {
        int32_t r31 = allocate_register_w((uint32_t *)&g_r4300.reg[31]);

        emit(Inst::kIdMov, gpd(r31), g_recomp.dst->addr + 8);
    }
    else if (r31_64bit == -1)
    {
        emit(Inst::kIdMov, state_mem(&g_r4300.reg[31], 4), g_recomp.dst->addr + 8);
        if (g_recomp.dst->addr & 0x80000000)
            emit(Inst::kIdMov, state_mem(((uint32_t *)&g_r4300.reg[31]) + 1, 4), 0xFFFFFFFF);
        else
            emit(Inst::kIdMov, state_mem(((uint32_t *)&g_r4300.reg[31]) + 1, 4), 0);
    }
    else
    {
        int32_t r311 = allocate_64_register1_w((uint32_t *)&g_r4300.reg[31]);
        int32_t r312 = allocate_64_register2_w((uint32_t *)&g_r4300.reg[31]);

        emit(Inst::kIdMov, gpd(r311), g_recomp.dst->addr + 8);
        if (g_recomp.dst->addr & 0x80000000)
            emit(Inst::kIdMov, gpd(r312), 0xFFFFFFFF);
        else
            emit(Inst::kIdXor, gpd(r312), gpd(r312));
    }
}
