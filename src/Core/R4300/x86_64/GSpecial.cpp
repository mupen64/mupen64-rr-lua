/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/Exception.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <cstdint>
#include <utility>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;

static void emit_capture_register_jump_target()
{
    if (g_recomp.dst->f.r.rs == R4300::g_state.reg)
        assembler().xor_(x86::r12d, x86::r12d);
    else
        mov_reg64_reg64(x86::r12, allocate_register(g_recomp.dst->f.r.rs));
}

static void emit_shift_imm32(asmjit::InstId shift, bool always_non_negative = false)
{
    auto &a = assembler();
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const auto rd = allocate_register_w(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = allocate_register_w(result);
    const uint8_t sa = g_recomp.dst->f.r.sa & 31;
    if (!sa)
    {
        a.movsxd(rd, rt.r32());
        return;
    }
    mov_reg32_reg32(rd, rt);
    a.emit(shift, rd.r32(), sa);
    if (!always_non_negative) a.movsxd(rd, rd.r32());
}

void emit_sll()
{
#ifdef INTERPRET_SLL
    emit_interpreter_call((uintptr_t)R4300::SLL, 0);
#else
    emit_shift_imm32(Inst::kIdShl);
#endif
}

void emit_srl()
{
#ifdef INTERPRET_SRL
    emit_interpreter_call((uintptr_t)R4300::SRL, 0);
#else
    emit_shift_imm32(Inst::kIdShr, true);
#endif
}

void emit_sra()
{
    auto &a = assembler();
#ifdef INTERPRET_SRA
    emit_interpreter_call((uintptr_t)R4300::SRA, 0);
#else
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const auto rd = allocate_register_w(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = allocate_register_w(result);
    const uint8_t sa = g_recomp.dst->f.r.sa & 31;
    if (!sa)
    {
        a.movsxd(rd, rt.r32());
        return;
    }
    // VR4300 SRA shifts the full 64-bit source before sign-extending bit 31.
    mov_reg64_reg64(x86::r8, rt);
    a.sar(x86::r8, sa);
    a.movsxd(rd, x86::r8d);
#endif
}

static void emit_shift_var32(asmjit::InstId shift)
{
    auto &a = assembler();
    allocate_register_manually(x86::rcx, g_recomp.dst->f.r.rs);
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = allocate_register_w(g_recomp.dst->f.r.rd);

    if (rd != x86::rcx)
    {
        mov_reg32_reg32(rd, rt);
        a.emit(shift, rd.r32(), x86::cl);
        a.movsxd(rd, rd.r32());
    }
    else
    {
        mov_reg32_reg32(x86::r8, rt);
        a.emit(shift, x86::r8d, x86::cl);
        a.movsxd(rd, x86::r8d);
    }
}

void emit_sllv()
{
#ifdef INTERPRET_SLLV
    emit_interpreter_call((uintptr_t)R4300::SLLV, 0);
#else
    emit_shift_var32(Inst::kIdShl);
#endif
}

void emit_srlv()
{
#ifdef INTERPRET_SRLV
    emit_interpreter_call((uintptr_t)R4300::SRLV, 0);
#else
    emit_shift_var32(Inst::kIdShr);
#endif
}

void emit_srav()
{
    auto &a = assembler();
#ifdef INTERPRET_SRAV
    emit_interpreter_call((uintptr_t)R4300::SRAV, 0);
#else
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const auto rd = allocate_register_w(g_recomp.dst->f.r.rd);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    // VR4300 SRAV shifts the full 64-bit source by (rs & 31) before sign-extending bit 31.
    const x86::Gp rs = allocate_register(g_recomp.dst->f.r.rs);
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = allocate_register_w(g_recomp.dst->f.r.rd);
    mov_reg64_reg64(x86::r8, rt);
    a.mov(x86::r9, x86::rcx);
    mov_reg32_reg32(x86::rcx, rs);
    a.and_(x86::ecx, 0x1F);
    a.sar(x86::r8, x86::cl);
    a.mov(x86::rcx, x86::r9);
    a.movsxd(rd, x86::r8d);
#endif
}

void emit_jr()
{
#ifdef INTERPRET_JR
    emit_interpreter_call((uintptr_t)R4300::JR, 1);
#else
    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JR, 1);
        return;
    }

    const bool returns_via_ra = g_recomp.dst->f.r.rs == &R4300::g_state.reg[31];
    emit_capture_register_jump_target();

    emit_delay_slot();
    mov_reg32_reg32(x86::rbx, x86::r12);

    emit_register_jump(returns_via_ra);
#endif
}

void emit_jalr()
{
#ifdef INTERPRET_JALR
    emit_interpreter_call((uintptr_t)R4300::JALR, 0);
#else
    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JALR, 1);
        return;
    }

    emit_capture_register_jump_target();

    if (auto *link = g_recomp.dst->f.r.rd; link != R4300::g_state.reg)
        mov_reg64_imm32(allocate_register_w(link), static_cast<int32_t>(g_recomp.dst->addr + 8));
    emit_delay_slot();
    mov_reg32_reg32(x86::rbx, x86::r12);

    emit_register_jump(false);
#endif
}

void emit_syscall()
{
    emit_interpreter_call((uintptr_t)R4300::SYSCALL, 0);
}

void emit_sync()
{
#ifdef LUA_BREAKPOINTSYNC_DYNA

#endif
}

void emit_mfhi()
{
#ifdef INTERPRET_MFHI
    emit_interpreter_call((uintptr_t)R4300::MFHI, 0);
#else
    const x86::Gp hi = allocate_register(&R4300::g_state.hi);
    const x86::Gp rd = allocate_register_w(g_recomp.dst->f.r.rd);
    mov_reg64_reg64(rd, hi);
#endif
}

void emit_mthi()
{
#ifdef INTERPRET_MTHI
    emit_interpreter_call((uintptr_t)R4300::MTHI, 0);
#else
    const x86::Gp rs = allocate_register(g_recomp.dst->f.r.rs);
    const x86::Gp hi = allocate_register_w(&R4300::g_state.hi);
    mov_reg64_reg64(hi, rs);
#endif
}

void emit_mflo()
{
#ifdef INTERPRET_MFLO
    emit_interpreter_call((uintptr_t)R4300::MFLO, 0);
#else
    const x86::Gp lo = allocate_register(&R4300::g_state.lo);
    const x86::Gp rd = allocate_register_w(g_recomp.dst->f.r.rd);
    mov_reg64_reg64(rd, lo);
#endif
}

void emit_mtlo()
{
#ifdef INTERPRET_MTLO
    emit_interpreter_call((uintptr_t)R4300::MTLO, 0);
#else
    const x86::Gp rs = allocate_register(g_recomp.dst->f.r.rs);
    const x86::Gp lo = allocate_register_w(&R4300::g_state.lo);
    mov_reg64_reg64(lo, rs);
#endif
}

static void emit_shift_var64(asmjit::InstId shift)
{
    auto &a = assembler();
    allocate_register_manually(x86::rcx, g_recomp.dst->f.r.rs);
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = allocate_register_w(g_recomp.dst->f.r.rd);

    if (rd != x86::rcx)
    {
        mov_reg64_reg64(rd, rt);
        a.emit(shift, rd, x86::cl);
    }
    else
    {
        mov_reg64_reg64(x86::r8, rt);
        a.emit(shift, x86::r8, x86::cl);
        mov_reg64_reg64(rd, x86::r8);
    }
}

void emit_dsllv()
{
#ifdef INTERPRET_DSLLV
    emit_interpreter_call((uintptr_t)R4300::DSLLV, 0);
#else
    emit_shift_var64(Inst::kIdShl);
#endif
}

void emit_dsrlv()
{
#ifdef INTERPRET_DSRLV
    emit_interpreter_call((uintptr_t)R4300::DSRLV, 0);
#else
    emit_shift_var64(Inst::kIdShr);
#endif
}

void emit_dsrav()
{
#ifdef INTERPRET_DSRAV
    emit_interpreter_call((uintptr_t)R4300::DSRAV, 0);
#else
    emit_shift_var64(Inst::kIdSar);
#endif
}

void emit_mult()
{
#ifdef INTERPRET_MULT
    emit_interpreter_call((uintptr_t)R4300::MULT, 0);
#else
    // See R4300::mult_word.
    auto &a = assembler();
    allocate_register_manually_w(x86::rax, &R4300::g_state.lo, false);
    allocate_register_manually_w(x86::rdx, &R4300::g_state.hi, false);
    const x86::Gp rs = allocate_register(g_recomp.dst->f.r.rs);
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    mov_reg64_reg64(x86::rax, rt);
    a.shl(x86::rax, 29);
    a.sar(x86::rax, 29);
    a.imul(x86::rax, rs);
    mov_reg64_reg64(x86::rdx, x86::rax);
    a.sar(x86::rdx, 32);
    a.movsxd(x86::rax, x86::eax);
#endif
}

void emit_multu()
{
#ifdef INTERPRET_MULTU
    emit_interpreter_call((uintptr_t)R4300::MULTU, 0);
#else
    auto &a = assembler();
    allocate_register_manually_w(x86::rax, &R4300::g_state.lo, false);
    allocate_register_manually_w(x86::rdx, &R4300::g_state.hi, false);
    const x86::Gp rs = allocate_register(g_recomp.dst->f.r.rs);
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    mov_reg32_reg32(x86::rax, rs);
    a.mul(rt.r32());
    a.movsxd(x86::rax, x86::eax);
    a.movsxd(x86::rdx, x86::edx);
#endif
}

static void emit_div32(bool is_signed)
{
    auto &a = assembler();
    allocate_register_manually_w(x86::rax, &R4300::g_state.lo, false);
    allocate_register_manually_w(x86::rdx, &R4300::g_state.hi, false);
    const x86::Gp rs = allocate_register(g_recomp.dst->f.r.rs);
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    a.test(rt.r32(), rt.r32());
    const auto nonzero = code_label();
    a.short_().jne(nonzero);
    mov_reg32_reg32(x86::rdx, rs);
    a.mov(x86::eax, -1);
    if (is_signed)
    {
        a.test(x86::edx, x86::edx);
        const auto pos = code_label();
        a.short_().jns(pos);
        a.mov(x86::eax, 1);
        bind(pos);
    }
    const auto extend = code_label();
    a.short_().jmp(extend);
    bind(nonzero);
    mov_reg32_reg32(x86::rax, rs);
    if (is_signed)
    {
        // IDIV faults for INT32_MIN / -1. NEG gives the wrapping word result.
        a.cmp(rt.r32(), -1);
        const auto divide = code_label();
        a.short_().jne(divide);
        a.neg(x86::eax);
        a.xor_(x86::edx, x86::edx);
        a.short_().jmp(extend);
        bind(divide);
        a.cdq();
        a.idiv(rt.r32());
    }
    else
    {
        a.xor_(x86::edx, x86::edx);
        a.div(rt.r32());
    }
    bind(extend);
    a.movsxd(x86::rax, x86::eax);
    a.movsxd(x86::rdx, x86::edx);
}

void emit_div()
{
#ifdef INTERPRET_DIV
    emit_interpreter_call((uintptr_t)R4300::DIV, 0);
#else
    emit_div32(true);
#endif
}

void emit_divu()
{
#ifdef INTERPRET_DIVU
    emit_interpreter_call((uintptr_t)R4300::DIVU, 0);
#else
    emit_div32(false);
#endif
}

void emit_dmultu()
{
#ifdef INTERPRET_DMULTU
    emit_interpreter_call((uintptr_t)R4300::DMULTU, 0);
#else
    allocate_register_manually_w(x86::rax, &R4300::g_state.lo, false);
    allocate_register_manually_w(x86::rdx, &R4300::g_state.hi, false);
    const x86::Gp rs = allocate_register(g_recomp.dst->f.r.rs);
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    mov_reg64_reg64(x86::rax, rs);
    assembler().mul(rt);
#endif
}

static void emit_add32()
{
    auto &a = assembler();
    auto *rs = g_recomp.dst->f.r.rs;
    auto *rt = g_recomp.dst->f.r.rt;
    const auto result = g_recomp.dst->f.r.rd;
    if (result == R4300::g_state.reg) return;
    if (rs == R4300::g_state.reg || rt == R4300::g_state.reg)
    {
        auto *source = rs == R4300::g_state.reg ? rt : rs;
        if (source == R4300::g_state.reg)
        {
            const auto rd = allocate_register_w(result);
            a.xor_(rd.r32(), rd.r32());
        }
        else
        {
            const auto input = allocate_register(source);
            a.movsxd(allocate_register_w(result), input.r32());
        }
        return;
    }

    const auto left = allocate_register(rs);
    const auto right = allocate_register(rt);
    const auto rd = allocate_register_w(result);
    if (rd == left)
        a.add(rd.r32(), right.r32());
    else if (rd == right)
        a.add(rd.r32(), left.r32());
    else
        a.lea(rd.r32(), x86::ptr(left, right));
    a.movsxd(rd, rd.r32());
}

void emit_add()
{
#ifdef INTERPRET_ADD
    emit_interpreter_call((uintptr_t)R4300::ADD, 0);
#else
    emit_trapping_alu_reg(Inst::kIdAdd, false);
#endif
}

void emit_addu()
{
#ifdef INTERPRET_ADDU
    emit_interpreter_call((uintptr_t)R4300::ADDU, 0);
#else
    emit_add32();
#endif
}

static void emit_sub32()
{
    auto &a = assembler();
    auto *rs = g_recomp.dst->f.r.rs;
    auto *rt = g_recomp.dst->f.r.rt;
    const auto result = g_recomp.dst->f.r.rd;
    if (result == R4300::g_state.reg) return;
    if (rs == rt)
    {
        const auto rd = allocate_register_w(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    if (rt == R4300::g_state.reg)
    {
        const auto left = allocate_register(rs);
        a.movsxd(allocate_register_w(result), left.r32());
        return;
    }

    const auto right = allocate_register(rt);
    if (rs == R4300::g_state.reg)
    {
        const auto rd = allocate_register_w(result);
        mov_reg32_reg32(rd, right);
        a.neg(rd.r32());
        a.movsxd(rd, rd.r32());
        return;
    }

    const auto left = allocate_register(rs);
    const auto rd = allocate_register_w(result);
    const x86::Gp output = rd == right ? x86::Gp(x86::r10) : rd;
    mov_reg32_reg32(output, left);
    a.sub(output.r32(), right.r32());
    a.movsxd(rd, output.r32());
}

enum class Alu64
{
    Add,
    Subtract,
    And,
    Or,
    Xor,
    Nor,
};

template <Alu64 op> static void gen_alu64(asmjit::InstId instruction)
{
    auto &a = assembler();
    auto *left = g_recomp.dst->f.r.rs;
    auto *right = g_recomp.dst->f.r.rt;
    auto *result = g_recomp.dst->f.r.rd;

    if constexpr (op != Alu64::Subtract)
    {
        // Keep the destination on the left for two-operand instructions.
        if (right == result || left == R4300::g_state.reg) std::swap(left, right);
    }

    if ((left == R4300::g_state.reg && right == R4300::g_state.reg) ||
        (op == Alu64::And && right == R4300::g_state.reg) ||
        ((op == Alu64::Subtract || op == Alu64::Xor) && left == right))
    {
        mov_reg64_imm32(allocate_register_w(result), op == Alu64::Nor ? -1 : 0);
        return;
    }

    if (left == R4300::g_state.reg) // Only 0 - rt remains.
    {
        const auto rt = allocate_register(right);
        const auto rd = allocate_register_w(result);
        mov_reg64_reg64(rd, rt);
        a.neg(rd);
        return;
    }

    const auto rs = allocate_register(left);
    if (right == R4300::g_state.reg || (left == right && op != Alu64::Add))
    {
        const auto rd = allocate_register_w(result);
        mov_reg64_reg64(rd, rs);
        if constexpr (op == Alu64::Nor) a.not_(rd);
        return;
    }

    const auto rt = allocate_register(right);
    const auto rd = allocate_register_w(result);
    if (op == Alu64::Add && rd != rs)
        a.lea(rd, x86::ptr(rs, rt));
    else if (op == Alu64::Subtract && rd == rt)
    {
        a.neg(rd);
        a.add(rd, rs);
    }
    else
    {
        mov_reg64_reg64(rd, rs);
        a.emit(instruction, rd, rt);
    }
    if constexpr (op == Alu64::Nor) a.not_(rd);
}

void emit_sub()
{
#ifdef INTERPRET_SUB
    emit_interpreter_call((uintptr_t)R4300::SUB, 0);
#else
    emit_trapping_alu_reg(Inst::kIdSub, false);
#endif
}

void emit_subu()
{
#ifdef INTERPRET_SUBU
    emit_interpreter_call((uintptr_t)R4300::SUBU, 0);
#else
    emit_sub32();
#endif
}

void emit_and()
{
#ifdef INTERPRET_AND
    emit_interpreter_call((uintptr_t)R4300::AND, 0);
#else
    gen_alu64<Alu64::And>(Inst::kIdAnd);
#endif
}

void emit_or()
{
#ifdef INTERPRET_OR
    emit_interpreter_call((uintptr_t)R4300::OR, 0);
#else
    gen_alu64<Alu64::Or>(Inst::kIdOr);
#endif
}

void emit_xor()
{
#ifdef INTERPRET_XOR
    emit_interpreter_call((uintptr_t)R4300::XOR, 0);
#else
    gen_alu64<Alu64::Xor>(Inst::kIdXor);
#endif
}

void emit_nor()
{
#ifdef INTERPRET_NOR
    emit_interpreter_call((uintptr_t)R4300::NOR, 0);
#else
    gen_alu64<Alu64::Nor>(Inst::kIdOr);
#endif
}

static void emit_slt_reg(x86::CondCode condition)
{
    auto &a = assembler();
    auto *rs = g_recomp.dst->f.r.rs;
    auto *rt = g_recomp.dst->f.r.rt;
    const auto result = g_recomp.dst->f.r.rd;
    if (rs == rt)
    {
        const auto rd = allocate_register_w(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    if (rt == R4300::g_state.reg)
    {
        if (condition == x86::CondCode::kUnsignedLT)
        {
            const auto rd_reg = allocate_register_w(result);
            a.xor_(rd_reg.r32(), rd_reg.r32()); // unsigned x < 0 is always false
            return;
        }
        const auto rs_reg = allocate_register(rs);
        const auto rd_reg = allocate_register_w(result);
        a.test(rs_reg, rs_reg);
        set_reg32_cc(rd_reg, x86::CondCode::kSignedLT);
        return;
    }
    if (rs == R4300::g_state.reg)
    {
        const auto rt_reg = allocate_register(rt);
        const auto rd_reg = allocate_register_w(result);
        a.test(rt_reg, rt_reg);
        set_reg32_cc(
            rd_reg, condition == x86::CondCode::kSignedLT ? x86::CondCode::kSignedGT : x86::CondCode::kNotEqual);
        return;
    }

    const auto rs_reg = allocate_register(rs);
    const auto rt_reg = allocate_register(rt);
    const auto rd_reg = allocate_register_w(result);
    a.cmp(rs_reg, rt_reg);
    set_reg32_cc(rd_reg, condition);
}

void emit_slt()
{
#ifdef INTERPRET_SLT
    emit_interpreter_call((uintptr_t)R4300::SLT, 0);
#else
    emit_slt_reg(x86::CondCode::kSignedLT);
#endif
}

void emit_sltu()
{
#ifdef INTERPRET_SLTU
    emit_interpreter_call((uintptr_t)R4300::SLTU, 0);
#else
    emit_slt_reg(x86::CondCode::kUnsignedLT);
#endif
}

void emit_dadd()
{
#ifdef INTERPRET_DADD
    emit_interpreter_call((uintptr_t)R4300::DADD, 0);
#else
    emit_trapping_alu_reg(Inst::kIdAdd, true);
#endif
}

void emit_daddu()
{
#ifdef INTERPRET_DADDU
    emit_interpreter_call((uintptr_t)R4300::DADDU, 0);
#else
    gen_alu64<Alu64::Add>(Inst::kIdAdd);
#endif
}

void emit_dsub()
{
#ifdef INTERPRET_DSUB
    emit_interpreter_call((uintptr_t)R4300::DSUB, 0);
#else
    emit_trapping_alu_reg(Inst::kIdSub, true);
#endif
}

void emit_dsubu()
{
#ifdef INTERPRET_DSUBU
    emit_interpreter_call((uintptr_t)R4300::DSUBU, 0);
#else
    gen_alu64<Alu64::Subtract>(Inst::kIdSub);
#endif
}

static void emit_shift_imm64(asmjit::InstId shift, uint8_t extra_shift)
{
    auto &a = assembler();
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const x86::Gp rd = allocate_register_w(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = allocate_register_w(result);
    mov_reg64_reg64(rd, rt);
    const uint8_t sa = static_cast<uint8_t>((g_recomp.dst->f.r.sa & 31) + extra_shift);
    if (sa) a.emit(shift, rd, sa);
}

void emit_dsll()
{
#ifdef INTERPRET_DSLL
    emit_interpreter_call((uintptr_t)R4300::DSLL, 0);
#else
    emit_shift_imm64(Inst::kIdShl, 0);
#endif
}

void emit_dsrl()
{
#ifdef INTERPRET_DSRL
    emit_interpreter_call((uintptr_t)R4300::DSRL, 0);
#else
    emit_shift_imm64(Inst::kIdShr, 0);
#endif
}

void emit_dsra()
{
#ifdef INTERPRET_DSRA
    emit_interpreter_call((uintptr_t)R4300::DSRA, 0);
#else
    emit_shift_imm64(Inst::kIdSar, 0);
#endif
}

void emit_dsll32()
{
#ifdef INTERPRET_DSLL32
    emit_interpreter_call((uintptr_t)R4300::DSLL32, 0);
#else
    emit_shift_imm64(Inst::kIdShl, 32);
#endif
}

void emit_dsrl32()
{
#ifdef INTERPRET_DSRL32
    emit_interpreter_call((uintptr_t)R4300::DSRL32, 0);
#else
    emit_shift_imm64(Inst::kIdShr, 32);
#endif
}

void emit_dsra32()
{
#ifdef INTERPRET_DSRA32
    emit_interpreter_call((uintptr_t)R4300::DSRA32, 0);
#else
    emit_shift_imm64(Inst::kIdSar, 32);
#endif
}
} // namespace Core::Dynarec
