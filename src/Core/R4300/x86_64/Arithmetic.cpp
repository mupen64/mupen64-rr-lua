/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/Exception.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Emitters.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <cassert>
#include <cstdint>
#include <cstring>

namespace Core::Dynarec
{
static void emit_trapping_add_imm(bool is_64bit);

static void emit_add_imm32()
{
    auto &a = assembler();
    const auto imm = g_recomp.dst->f.i.immediate;
    const auto result = g_recomp.dst->f.i.rt;
    if (result == R4300::g_state.reg) return;
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(result_register(result), imm);
        return;
    }

    const auto rs = source_register(g_recomp.dst->f.i.rs);
    const auto rt = result_register(result);
    if (!imm)
    {
        a.movsxd(rt, rs.r32());
        return;
    }
    if (rt == rs)
        a.add(rt.r32(), static_cast<int32_t>(imm));
    else
        lea_reg32_reg32_imm32(rt, rs, imm);
    a.movsxd(rt, rt.r32());
}

void emit_addi()
{
    emit_trapping_add_imm(false);
}

void emit_addiu()
{
    emit_add_imm32();
}

static void emit_slt_imm(x86::CondCode condition)
{
    auto *rs = g_recomp.dst->f.i.rs;
    const auto result = g_recomp.dst->f.i.rt;
    const int32_t imm = g_recomp.dst->f.i.immediate;
    if (rs == R4300::g_state.reg)
    {
        const bool less = condition == x86::CondCode::kSignedLT ? (0 < imm) : (0u < static_cast<uint32_t>(imm));
        mov_reg64_imm32(result_register(result), less ? 1 : 0);
        return;
    }

    const auto rs_reg = source_register(rs);
    const auto rt_reg = result_register(result);
    cmp_reg64_imm32(rs_reg, imm);
    set_reg32_cc(rt_reg, condition);
}

void emit_slti()
{
    emit_slt_imm(x86::CondCode::kSignedLT);
}

void emit_sltiu()
{
    emit_slt_imm(x86::CondCode::kUnsignedLT);
}

void emit_andi()
{
    auto &a = assembler();
    const auto result = g_recomp.dst->f.i.rt;
    const auto imm = static_cast<uint16_t>(g_recomp.dst->f.i.immediate);
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg || !imm)
    {
        const auto rt = result_register(result);
        a.xor_(rt.r32(), rt.r32());
        return;
    }

    const auto rs = source_register(g_recomp.dst->f.i.rs);
    const auto rt = result_register(result);
    mov_reg32_reg32(rt, rs);
    a.and_(rt.r32(), static_cast<int32_t>(imm));
}

static void emit_add_imm64()
{
    const auto imm = g_recomp.dst->f.i.immediate;
    const auto result = g_recomp.dst->f.i.rt;
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(result_register(result), imm);
        return;
    }

    const auto src = source_register(g_recomp.dst->f.i.rs);
    const auto rt = result_register(result);
    if (!imm)
        mov_reg64_reg64(rt, src);
    else if (rt == src)
        assembler().add(rt, static_cast<int32_t>(imm));
    else
        assembler().lea(rt, x86::ptr(src, imm, 0));
}

static void emit_bitwise_imm(uint16_t imm, asmjit::InstId instruction)
{
    auto *rs = g_recomp.dst->f.i.rs;
    const auto result = g_recomp.dst->f.i.rt;
    if (rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(result_register(result), imm);
        return;
    }

    const auto src = source_register(rs);
    const auto rt = result_register(result);
    mov_reg64_reg64(rt, src);
    if (imm) assembler().emit(instruction, rt, imm);
}

void emit_ori()
{
    emit_bitwise_imm(static_cast<uint16_t>(g_recomp.dst->f.i.immediate), x86::Inst::kIdOr);
}

void emit_xori()
{
    emit_bitwise_imm(static_cast<uint16_t>(g_recomp.dst->f.i.immediate), x86::Inst::kIdXor);
}

void emit_lui()
{
    const auto rt = result_register(g_recomp.dst->f.i.rt);
    mov_reg64_imm32(rt, static_cast<int32_t>(static_cast<uint32_t>(g_recomp.dst->f.i.immediate) << 16));
}

void emit_daddi()
{
    emit_trapping_add_imm(true);
}

void emit_daddiu()
{
    emit_add_imm64();
}

// Works in R10 so that the destination is still intact if the result overflows.
static void emit_trapping_alu(asmjit::InstId instruction, const asmjit::Operand &right, bool is_64bit, int64_t *result)
{
    auto &a = assembler();
    const auto left = source_register(g_recomp.dst->f.r.rs);
    const bool write_result = result != R4300::g_state.reg;
    const x86::Gp dst = write_result ? result_register(result) : x86::Gp();
    mov_reg64_reg64(x86::r10, left);
    a.emit(instruction, is_64bit ? x86::Gp(x86::r10) : x86::Gp(x86::r10d), right);
    const auto overflow = code_label();
    a.jo(overflow);
    {
        const SlowPath path{overflow};
        emit_slow_path_call(reinterpret_cast<uintptr_t>(Exception::integer_overflow_exception));
    }
    if (!write_result) return;
    if (is_64bit)
        mov_reg64_reg64(dst, x86::r10);
    else
        a.movsxd(dst, x86::r10d);
}

void emit_trapping_alu_reg(asmjit::InstId instruction, bool is_64bit)
{
    const auto right = source_register(g_recomp.dst->f.r.rt);
    emit_trapping_alu(instruction, is_64bit ? right : right.r32(), is_64bit, g_recomp.dst->f.r.rd);
}

static void emit_trapping_add_imm(bool is_64bit)
{
    emit_trapping_alu(x86::Inst::kIdAdd, asmjit::imm(g_recomp.dst->f.i.immediate), is_64bit, g_recomp.dst->f.i.rt);
}
} // namespace Core::Dynarec
