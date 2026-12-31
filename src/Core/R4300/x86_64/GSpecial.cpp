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
        mov_reg32_reg32(x86::r12, source_register(g_recomp.dst->f.r.rs));
}

static void emit_shift_imm32(asmjit::InstId shift, bool always_non_negative = false)
{
    auto &a = assembler();
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const auto rd = result_register(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = source_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = result_register(result);
    const uint8_t sa = g_recomp.dst->f.r.sa & 31;
    if (!sa)
    {
        emit_word_result(rd, rt);
        return;
    }
    mov_reg32_reg32(rd, rt);
    a.emit(shift, rd.r32(), sa);
    if (!always_non_negative) emit_word_result(rd, rd);
}

void emit_sll()
{
    emit_shift_imm32(Inst::kIdShl);
}

void emit_srl()
{
    emit_shift_imm32(Inst::kIdShr, true);
}

void emit_sra()
{
    auto &a = assembler();
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const auto rd = result_register(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = source_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = result_register(result);
    const uint8_t sa = g_recomp.dst->f.r.sa & 31;
    if (!sa)
    {
        emit_word_result(rd, rt);
        return;
    }
    // VR4300 SRA shifts the full 64-bit source before sign-extending bit 31.
    mov_reg64_reg64(x86::r8, rt);
    a.sar(sized_operand(x86::r8), sa);
    emit_word_result(rd, x86::r8);
}

// Shifts R8 by a guest register.
static void emit_shift_var(asmjit::InstId shift, const x86::Gp &value)
{
    auto &a = assembler();
    const x86::Gp rs = source_register(g_recomp.dst->f.r.rs);
    const x86::Gp rt = source_register(g_recomp.dst->f.r.rt);
    mov_reg64_reg64(x86::r8, rt);
    // The shift amount has to be in CL, which can hold another guest register.
    a.mov(x86::r9, x86::rcx);
    mov_reg32_reg32(x86::rcx, rs);
    a.emit(shift, value, x86::cl);
    a.mov(x86::rcx, x86::r9);
}

static void emit_shift_var32(asmjit::InstId shift)
{
    emit_shift_var(shift, x86::r8d);
    emit_word_result(result_register(g_recomp.dst->f.r.rd), x86::r8);
}

static void emit_shift_var64(asmjit::InstId shift)
{
    emit_shift_var(shift, x86::r8);
    mov_reg64_reg64(result_register(g_recomp.dst->f.r.rd), x86::r8);
}

void emit_sllv()
{
    emit_shift_var32(Inst::kIdShl);
}

void emit_srlv()
{
    emit_shift_var32(Inst::kIdShr);
}

void emit_srav()
{
    auto &a = assembler();
    // VR4300 SRAV shifts the full 64-bit source by (rs & 31) before sign-extending bit 31.
    const x86::Gp rs = source_register(g_recomp.dst->f.r.rs);
    const x86::Gp rt = source_register(g_recomp.dst->f.r.rt);
    mov_reg64_reg64(x86::r8, rt);
    a.mov(x86::r9, x86::rcx);
    mov_reg32_reg32(x86::rcx, rs);
    a.and_(x86::ecx, 0x1F);
    a.sar(sized_operand(x86::r8), x86::cl);
    a.mov(x86::rcx, x86::r9);
    emit_word_result(result_register(g_recomp.dst->f.r.rd), x86::r8);
}

void emit_jr()
{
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
}

void emit_jalr()
{
    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JALR, 1);
        return;
    }

    emit_capture_register_jump_target();

    if (auto *link = g_recomp.dst->f.r.rd; link != R4300::g_state.reg)
    {
        mov_reg64_imm32(result_register(link), static_cast<int32_t>(g_recomp.dst->addr + 8));
        commit_results();
    }
    emit_delay_slot();
    mov_reg32_reg32(x86::rbx, x86::r12);

    emit_register_jump(false);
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
    const x86::Gp hi = source_register(&R4300::g_state.hi);
    const x86::Gp rd = result_register(g_recomp.dst->f.r.rd);
    mov_reg64_reg64(rd, hi);
}

void emit_mthi()
{
    const x86::Gp rs = source_register(g_recomp.dst->f.r.rs);
    const x86::Gp hi = result_register(&R4300::g_state.hi);
    mov_reg64_reg64(hi, rs);
}

void emit_mflo()
{
    const x86::Gp lo = source_register(&R4300::g_state.lo);
    const x86::Gp rd = result_register(g_recomp.dst->f.r.rd);
    mov_reg64_reg64(rd, lo);
}

void emit_mtlo()
{
    const x86::Gp rs = source_register(g_recomp.dst->f.r.rs);
    const x86::Gp lo = result_register(&R4300::g_state.lo);
    mov_reg64_reg64(lo, rs);
}

void emit_dsllv()
{
    emit_shift_var64(Inst::kIdShl);
}

void emit_dsrlv()
{
    emit_shift_var64(Inst::kIdShr);
}

void emit_dsrav()
{
    emit_shift_var64(Inst::kIdSar);
}

// Clobbers R10.
static void emit_word_product()
{
    auto &a = assembler();
    a.movsxd(result_register(&R4300::g_state.lo), x86::r10d);
    a.sar(x86::r10, 32);
    mov_reg64_reg64(result_register(&R4300::g_state.hi), x86::r10);
}

void emit_mult()
{
    // See R4300::mult_word.
    auto &a = assembler();
    mov_reg64_reg64(x86::r10, source_register(g_recomp.dst->f.r.rt));
    a.shl(x86::r10, 29);
    a.sar(x86::r10, 29);
    a.imul(x86::r10, source_register(g_recomp.dst->f.r.rs));
    emit_word_product();
}

void emit_multu()
{
    mov_reg32_reg32(x86::r10, source_register(g_recomp.dst->f.r.rs));
    mov_reg32_reg32(x86::r9, source_register(g_recomp.dst->f.r.rt));
    assembler().imul(x86::r10, x86::r9);
    emit_word_product();
}

// Runs code that needs RAX and RDX, which can hold other guest registers. Gives it rs in R10 and rt in R11, and expects
// LO in RAX and HI in RDX.
template <typename Emit> static void emit_with_rax_rdx(const Emit &emit_operation)
{
    auto &a = assembler();
    const x86::Gp lo = result_register(&R4300::g_state.lo);
    const x86::Gp hi = result_register(&R4300::g_state.hi);
    mov_reg64_reg64(x86::r10, source_register(g_recomp.dst->f.r.rs));
    mov_reg64_reg64(x86::r11, source_register(g_recomp.dst->f.r.rt));
    a.mov(x86::r8, x86::rax);
    a.mov(x86::r9, x86::rdx);
    emit_operation();
    a.mov(x86::r10, x86::rax);
    a.mov(x86::r11, x86::rdx);
    a.mov(x86::rax, x86::r8);
    a.mov(x86::rdx, x86::r9);
    a.mov(lo, x86::r10);
    a.mov(hi, x86::r11);
}

static void emit_div32(bool is_signed)
{
    emit_with_rax_rdx([&] {
        auto &a = assembler();
        a.test(x86::r11d, x86::r11d);
        const auto nonzero = code_label();
        a.short_().jne(nonzero);
        mov_reg32_reg32(x86::rdx, x86::r10);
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
        mov_reg32_reg32(x86::rax, x86::r10);
        if (is_signed)
        {
            // IDIV faults for INT32_MIN / -1. NEG gives the wrapping word result.
            a.cmp(x86::r11d, -1);
            const auto divide = code_label();
            a.short_().jne(divide);
            a.neg(x86::eax);
            a.xor_(x86::edx, x86::edx);
            a.short_().jmp(extend);
            bind(divide);
            a.cdq();
            a.idiv(x86::r11d);
        }
        else
        {
            a.xor_(x86::edx, x86::edx);
            a.div(x86::r11d);
        }
        bind(extend);
        a.movsxd(x86::rax, x86::eax);
        a.movsxd(x86::rdx, x86::edx);
    });
}

void emit_div()
{
    emit_div32(true);
}

void emit_divu()
{
    emit_div32(false);
}

void emit_dmultu()
{
    emit_with_rax_rdx([] {
        assembler().mov(x86::rax, x86::r10);
        assembler().mul(x86::r11);
    });
}

void emit_dmult()
{
    emit_with_rax_rdx([] {
        assembler().mov(x86::rax, x86::r10);
        assembler().imul(x86::r11);
    });
}

static void emit_div64(bool is_signed)
{
    emit_with_rax_rdx([&] {
        auto &a = assembler();
        const auto nonzero = code_label();
        const auto done = code_label();
        a.mov(x86::rax, x86::r10);
        a.test(x86::r11, x86::r11);
        a.short_().jne(nonzero);
        a.mov(x86::rdx, x86::r10);
        if (is_signed)
        {
            // 1 for negative numbers, and -1 otherwise.
            a.sar(x86::rax, 63);
            a.and_(x86::eax, 2);
            a.dec(x86::rax);
        }
        else
            a.mov(x86::rax, -1);
        a.short_().jmp(done);
        bind(nonzero);
        if (is_signed)
        {
            // IDIV faults for INT64_MIN / -1.
            const auto divide = code_label();
            a.cmp(x86::r11, -1);
            a.short_().jne(divide);
            a.neg(x86::rax);
            a.xor_(x86::edx, x86::edx);
            a.short_().jmp(done);
            bind(divide);
            a.cqo();
            a.idiv(x86::r11);
        }
        else
        {
            a.xor_(x86::edx, x86::edx);
            a.div(x86::r11);
        }
        bind(done);
    });
}

void emit_ddiv()
{
    emit_div64(true);
}

void emit_ddivu()
{
    emit_div64(false);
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
            const auto rd = result_register(result);
            a.xor_(rd.r32(), rd.r32());
        }
        else
        {
            const auto input = source_register(source);
            emit_word_result(result_register(result), input);
        }
        return;
    }

    const auto left = source_register(rs);
    const auto right = source_register(rt);
    const auto rd = result_register(result);
    if (rd == left)
        a.add(rd.r32(), right.r32());
    else if (rd == right)
        a.add(rd.r32(), left.r32());
    else
        a.lea(rd.r32(), x86::ptr(left, right));
    emit_word_result(rd, rd);
}

void emit_add()
{
    emit_trapping_alu_reg(Inst::kIdAdd, false);
}

void emit_addu()
{
    emit_add32();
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
        const auto rd = result_register(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    if (rt == R4300::g_state.reg)
    {
        const auto left = source_register(rs);
        emit_word_result(result_register(result), left);
        return;
    }

    const auto right = source_register(rt);
    if (rs == R4300::g_state.reg)
    {
        const auto rd = result_register(result);
        mov_reg32_reg32(rd, right);
        a.neg(rd.r32());
        emit_word_result(rd, rd);
        return;
    }

    const auto left = source_register(rs);
    const auto rd = result_register(result);
    const x86::Gp output = rd == right ? x86::Gp(x86::r10) : rd;
    mov_reg32_reg32(output, left);
    a.sub(output.r32(), right.r32());
    emit_word_result(rd, output);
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
        mov_reg64_imm32(result_register(result), op == Alu64::Nor ? -1 : 0);
        return;
    }

    if (left == R4300::g_state.reg) // Only 0 - rt remains.
    {
        const auto rt = source_register(right);
        const auto rd = result_register(result);
        mov_reg64_reg64(rd, rt);
        a.neg(rd);
        return;
    }

    const auto rs = source_register(left);
    if (right == R4300::g_state.reg || (left == right && op != Alu64::Add))
    {
        const auto rd = result_register(result);
        mov_reg64_reg64(rd, rs);
        if constexpr (op == Alu64::Nor) a.not_(rd);
        return;
    }

    const auto rt = source_register(right);
    const auto rd = result_register(result);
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
        a.emit(instruction, sized_operand(rd), sized_operand(rt));
    }
    if constexpr (op == Alu64::Nor) a.not_(rd);
}

void emit_sub()
{
    emit_trapping_alu_reg(Inst::kIdSub, false);
}

void emit_subu()
{
    emit_sub32();
}

void emit_and()
{
    gen_alu64<Alu64::And>(Inst::kIdAnd);
}

void emit_or()
{
    gen_alu64<Alu64::Or>(Inst::kIdOr);
}

void emit_xor()
{
    gen_alu64<Alu64::Xor>(Inst::kIdXor);
}

void emit_nor()
{
    gen_alu64<Alu64::Nor>(Inst::kIdOr);
}

static void emit_slt_reg(x86::CondCode condition)
{
    auto &a = assembler();
    auto *rs = g_recomp.dst->f.r.rs;
    auto *rt = g_recomp.dst->f.r.rt;
    const auto result = g_recomp.dst->f.r.rd;
    if (rs == rt)
    {
        const auto rd = result_register(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    if (rt == R4300::g_state.reg)
    {
        if (condition == x86::CondCode::kUnsignedLT)
        {
            const auto rd_reg = result_register(result);
            a.xor_(rd_reg.r32(), rd_reg.r32()); // unsigned x < 0 is always false
            return;
        }
        const auto rs_reg = source_register(rs);
        const auto rd_reg = result_register(result);
        a.test(sized_operand(rs_reg), sized_operand(rs_reg));
        set_reg32_cc(rd_reg, x86::CondCode::kSignedLT);
        return;
    }
    if (rs == R4300::g_state.reg)
    {
        const auto rt_reg = source_register(rt);
        const auto rd_reg = result_register(result);
        a.test(sized_operand(rt_reg), sized_operand(rt_reg));
        set_reg32_cc(
            rd_reg, condition == x86::CondCode::kSignedLT ? x86::CondCode::kSignedGT : x86::CondCode::kNotEqual);
        return;
    }

    const auto rs_reg = source_register(rs);
    const auto rt_reg = source_register(rt);
    const auto rd_reg = result_register(result);
    a.cmp(sized_operand(rs_reg), sized_operand(rt_reg));
    set_reg32_cc(rd_reg, condition);
}

void emit_slt()
{
    emit_slt_reg(x86::CondCode::kSignedLT);
}

void emit_sltu()
{
    emit_slt_reg(x86::CondCode::kUnsignedLT);
}

void emit_dadd()
{
    emit_trapping_alu_reg(Inst::kIdAdd, true);
}

void emit_daddu()
{
    gen_alu64<Alu64::Add>(Inst::kIdAdd);
}

void emit_dsub()
{
    emit_trapping_alu_reg(Inst::kIdSub, true);
}

void emit_dsubu()
{
    gen_alu64<Alu64::Subtract>(Inst::kIdSub);
}

static void emit_shift_imm64(asmjit::InstId shift, uint8_t extra_shift)
{
    auto &a = assembler();
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const x86::Gp rd = result_register(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = source_register(g_recomp.dst->f.r.rt);
    const x86::Gp rd = result_register(result);
    mov_reg64_reg64(rd, rt);
    const uint8_t sa = static_cast<uint8_t>((g_recomp.dst->f.r.sa & 31) + extra_shift);
    if (sa) a.emit(shift, rd, sa);
}

void emit_dsll()
{
    emit_shift_imm64(Inst::kIdShl, 0);
}

void emit_dsrl()
{
    emit_shift_imm64(Inst::kIdShr, 0);
}

void emit_dsra()
{
    emit_shift_imm64(Inst::kIdSar, 0);
}

void emit_dsll32()
{
    emit_shift_imm64(Inst::kIdShl, 32);
}

void emit_dsrl32()
{
    emit_shift_imm64(Inst::kIdShr, 32);
}

void emit_dsra32()
{
    emit_shift_imm64(Inst::kIdSar, 32);
}
} // namespace Core::Dynarec
