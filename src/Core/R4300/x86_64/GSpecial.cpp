/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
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

static void emit_capture_register_jump_target(const R4300::precomp_instr &instr)
{
    if (instr.f.r.rs == R4300::g_state.reg)
        assembler().xor_(x86::r12d, x86::r12d);
    else
        mov_reg32_reg32(x86::r12, source_register(instr.f.r.rs));
}

static void emit_shift_imm32(const R4300::precomp_instr &instr, asmjit::InstId shift, bool always_non_negative = false)
{
    auto &a = assembler();
    const auto result = instr.f.r.rd;
    if (instr.f.r.rt == R4300::g_state.reg)
    {
        const auto rd = result_register(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = source_register(instr.f.r.rt);
    const x86::Gp rd = result_register(result);
    const uint8_t sa = instr.f.r.sa & 31;
    if (!sa)
    {
        a.movsxd(rd, rt.r32());
        return;
    }
    mov_reg32_reg32(rd, rt);
    a.emit(shift, rd.r32(), sa);
    if (!always_non_negative) a.movsxd(rd, rd.r32());
}

void emit_sll(const R4300::precomp_instr &instr)
{
    emit_shift_imm32(instr, Inst::kIdShl);
}

void emit_srl(const R4300::precomp_instr &instr)
{
    emit_shift_imm32(instr, Inst::kIdShr, true);
}

void emit_sra(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    const auto result = instr.f.r.rd;
    if (instr.f.r.rt == R4300::g_state.reg)
    {
        const auto rd = result_register(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = source_register(instr.f.r.rt);
    const x86::Gp rd = result_register(result);
    const uint8_t sa = instr.f.r.sa & 31;
    if (!sa)
    {
        a.movsxd(rd, rt.r32());
        return;
    }
    // VR4300 SRA shifts the full 64-bit source before sign-extending bit 31.
    mov_reg64_reg64(x86::r8, rt);
    a.sar(x86::r8, sa);
    a.movsxd(rd, x86::r8d);
}

// Shifts R8 by a guest register.
static void emit_shift_var(const R4300::precomp_instr &instr, asmjit::InstId shift, const x86::Gp &value)
{
    auto &a = assembler();
    const x86::Gp rs = source_register(instr.f.r.rs);
    const x86::Gp rt = source_register(instr.f.r.rt);
    mov_reg64_reg64(x86::r8, rt);
    // The shift amount has to be in CL, which can hold another guest register.
    a.mov(x86::r9, x86::rcx);
    mov_reg32_reg32(x86::rcx, rs);
    a.emit(shift, value, x86::cl);
    a.mov(x86::rcx, x86::r9);
}

static void emit_shift_var32(const R4300::precomp_instr &instr, asmjit::InstId shift)
{
    emit_shift_var(instr, shift, x86::r8d);
    assembler().movsxd(result_register(instr.f.r.rd), x86::r8d);
}

static void emit_shift_var64(const R4300::precomp_instr &instr, asmjit::InstId shift)
{
    emit_shift_var(instr, shift, x86::r8);
    mov_reg64_reg64(result_register(instr.f.r.rd), x86::r8);
}

void emit_sllv(const R4300::precomp_instr &instr)
{
    emit_shift_var32(instr, Inst::kIdShl);
}

void emit_srlv(const R4300::precomp_instr &instr)
{
    emit_shift_var32(instr, Inst::kIdShr);
}

void emit_srav(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    // VR4300 SRAV shifts the full 64-bit source by (rs & 31) before sign-extending bit 31.
    const x86::Gp rs = source_register(instr.f.r.rs);
    const x86::Gp rt = source_register(instr.f.r.rt);
    mov_reg64_reg64(x86::r8, rt);
    a.mov(x86::r9, x86::rcx);
    mov_reg32_reg32(x86::rcx, rs);
    a.and_(x86::ecx, 0x1F);
    a.sar(x86::r8, x86::cl);
    a.mov(x86::rcx, x86::r9);
    a.movsxd(result_register(instr.f.r.rd), x86::r8d);
}

void emit_jr(const R4300::precomp_instr &instr)
{
    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, (uintptr_t)R4300::JR, 1);
        return;
    }

    const bool returns_via_ra = instr.f.r.rs == &R4300::g_state.reg[31];
    emit_capture_register_jump_target(instr);

    emit_delay_slot(instr);
    mov_reg32_reg32(x86::rbx, x86::r12);

    emit_register_jump(instr, returns_via_ra);
}

void emit_jalr(const R4300::precomp_instr &instr)
{
    if (!can_compile_jump(instr))
    {
        emit_interpreter_call(instr, (uintptr_t)R4300::JALR, 1);
        return;
    }

    emit_capture_register_jump_target(instr);

    if (auto *link = instr.f.r.rd; link != R4300::g_state.reg)
    {
        mov_reg64_imm32(result_register(link), static_cast<int32_t>(instr.addr + 8));
        commit_results();
    }
    emit_delay_slot(instr);
    mov_reg32_reg32(x86::rbx, x86::r12);

    emit_register_jump(instr, false);
}

void emit_syscall(const R4300::precomp_instr &instr)
{
    emit_interpreter_call(instr, (uintptr_t)R4300::SYSCALL, 0);
}

void emit_sync(const R4300::precomp_instr &)
{
#ifdef LUA_BREAKPOINTSYNC_DYNA

#endif
}

void emit_mfhi(const R4300::precomp_instr &instr)
{
    const x86::Gp hi = source_register(&R4300::g_state.hi);
    const x86::Gp rd = result_register(instr.f.r.rd);
    mov_reg64_reg64(rd, hi);
}

void emit_mthi(const R4300::precomp_instr &instr)
{
    const x86::Gp rs = source_register(instr.f.r.rs);
    const x86::Gp hi = result_register(&R4300::g_state.hi);
    mov_reg64_reg64(hi, rs);
}

void emit_mflo(const R4300::precomp_instr &instr)
{
    const x86::Gp lo = source_register(&R4300::g_state.lo);
    const x86::Gp rd = result_register(instr.f.r.rd);
    mov_reg64_reg64(rd, lo);
}

void emit_mtlo(const R4300::precomp_instr &instr)
{
    const x86::Gp rs = source_register(instr.f.r.rs);
    const x86::Gp lo = result_register(&R4300::g_state.lo);
    mov_reg64_reg64(lo, rs);
}

void emit_dsllv(const R4300::precomp_instr &instr)
{
    emit_shift_var64(instr, Inst::kIdShl);
}

void emit_dsrlv(const R4300::precomp_instr &instr)
{
    emit_shift_var64(instr, Inst::kIdShr);
}

void emit_dsrav(const R4300::precomp_instr &instr)
{
    emit_shift_var64(instr, Inst::kIdSar);
}

// Clobbers R10.
static void emit_word_product()
{
    auto &a = assembler();
    a.movsxd(result_register(&R4300::g_state.lo), x86::r10d);
    a.sar(x86::r10, 32);
    mov_reg64_reg64(result_register(&R4300::g_state.hi), x86::r10);
}

void emit_mult(const R4300::precomp_instr &instr)
{
    // See R4300::mult_word.
    auto &a = assembler();
    mov_reg64_reg64(x86::r10, source_register(instr.f.r.rt));
    a.shl(x86::r10, 29);
    a.sar(x86::r10, 29);
    a.imul(x86::r10, source_register(instr.f.r.rs));
    emit_word_product();
}

void emit_multu(const R4300::precomp_instr &instr)
{
    mov_reg32_reg32(x86::r10, source_register(instr.f.r.rs));
    mov_reg32_reg32(x86::r9, source_register(instr.f.r.rt));
    assembler().imul(x86::r10, x86::r9);
    emit_word_product();
}

// Runs code that needs RAX and RDX, which can hold other guest registers. Gives it rs in R10 and rt in R11, and expects
// LO in RAX and HI in RDX.
template <typename Emit> static void emit_with_rax_rdx(const R4300::precomp_instr &instr, const Emit &emit_operation)
{
    auto &a = assembler();
    const x86::Gp lo = result_register(&R4300::g_state.lo);
    const x86::Gp hi = result_register(&R4300::g_state.hi);
    mov_reg64_reg64(x86::r10, source_register(instr.f.r.rs));
    mov_reg64_reg64(x86::r11, source_register(instr.f.r.rt));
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

static void emit_divide(const R4300::precomp_instr &instr, bool is_signed, bool is_64bit)
{
    emit_with_rax_rdx(instr, [&] {
        auto &a = assembler();
        const auto sized = [&](const x86::Gp &reg) { return is_64bit ? reg : x86::Gp(reg.r32()); };
        const auto quotient = sized(x86::rax);
        const auto remainder = sized(x86::rdx);
        const auto dividend = sized(x86::r10);
        const auto divisor = sized(x86::r11);
        const auto nonzero = code_label();
        const auto done = code_label();
        a.test(divisor, divisor);
        a.short_().jne(nonzero);
        a.mov(remainder, dividend);
        a.mov(quotient, -1);
        if (is_signed)
        {
            a.test(remainder, remainder);
            a.short_().jns(done);
            a.mov(quotient, 1);
        }
        a.short_().jmp(done);
        bind(nonzero);
        a.mov(quotient, dividend);
        if (is_signed)
        {
            // IDIV faults if the quotient overflows, which only -1 can cause. NEG gives the wrapping result.
            const auto divide = code_label();
            a.cmp(divisor, -1);
            a.short_().jne(divide);
            a.neg(quotient);
            a.xor_(x86::edx, x86::edx);
            a.short_().jmp(done);
            bind(divide);
            a.emit(is_64bit ? Inst::kIdCqo : Inst::kIdCdq);
            a.idiv(divisor);
        }
        else
        {
            a.xor_(x86::edx, x86::edx);
            a.div(divisor);
        }
        bind(done);
        if (is_64bit) return;
        a.movsxd(x86::rax, x86::eax);
        a.movsxd(x86::rdx, x86::edx);
    });
}

void emit_div(const R4300::precomp_instr &instr)
{
    emit_divide(instr, true, false);
}

void emit_divu(const R4300::precomp_instr &instr)
{
    emit_divide(instr, false, false);
}

void emit_dmultu(const R4300::precomp_instr &instr)
{
    emit_with_rax_rdx(instr, [] {
        assembler().mov(x86::rax, x86::r10);
        assembler().mul(x86::r11);
    });
}

void emit_dmult(const R4300::precomp_instr &instr)
{
    emit_with_rax_rdx(instr, [] {
        assembler().mov(x86::rax, x86::r10);
        assembler().imul(x86::r11);
    });
}

void emit_ddiv(const R4300::precomp_instr &instr)
{
    emit_divide(instr, true, true);
}

void emit_ddivu(const R4300::precomp_instr &instr)
{
    emit_divide(instr, false, true);
}

static void emit_add32(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    auto *rs = instr.f.r.rs;
    auto *rt = instr.f.r.rt;
    const auto result = instr.f.r.rd;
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
            a.movsxd(result_register(result), input.r32());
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
    a.movsxd(rd, rd.r32());
}

void emit_add(const R4300::precomp_instr &instr)
{
    emit_trapping_alu_reg(instr, Inst::kIdAdd, false);
}

void emit_addu(const R4300::precomp_instr &instr)
{
    emit_add32(instr);
}

static void emit_sub32(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    auto *rs = instr.f.r.rs;
    auto *rt = instr.f.r.rt;
    const auto result = instr.f.r.rd;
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
        a.movsxd(result_register(result), left.r32());
        return;
    }

    const auto right = source_register(rt);
    if (rs == R4300::g_state.reg)
    {
        const auto rd = result_register(result);
        mov_reg32_reg32(rd, right);
        a.neg(rd.r32());
        a.movsxd(rd, rd.r32());
        return;
    }

    const auto left = source_register(rs);
    const auto rd = result_register(result);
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

template <Alu64 op> static void gen_alu64(const R4300::precomp_instr &instr, asmjit::InstId instruction)
{
    auto &a = assembler();
    auto *left = instr.f.r.rs;
    auto *right = instr.f.r.rt;
    auto *result = instr.f.r.rd;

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
        a.emit(instruction, rd, rt);
    }
    if constexpr (op == Alu64::Nor) a.not_(rd);
}

void emit_sub(const R4300::precomp_instr &instr)
{
    emit_trapping_alu_reg(instr, Inst::kIdSub, false);
}

void emit_subu(const R4300::precomp_instr &instr)
{
    emit_sub32(instr);
}

void emit_and(const R4300::precomp_instr &instr)
{
    gen_alu64<Alu64::And>(instr, Inst::kIdAnd);
}

void emit_or(const R4300::precomp_instr &instr)
{
    gen_alu64<Alu64::Or>(instr, Inst::kIdOr);
}

void emit_xor(const R4300::precomp_instr &instr)
{
    gen_alu64<Alu64::Xor>(instr, Inst::kIdXor);
}

void emit_nor(const R4300::precomp_instr &instr)
{
    gen_alu64<Alu64::Nor>(instr, Inst::kIdOr);
}

static void emit_slt_reg(const R4300::precomp_instr &instr, x86::CondCode condition)
{
    auto &a = assembler();
    auto *rs = instr.f.r.rs;
    auto *rt = instr.f.r.rt;
    const auto result = instr.f.r.rd;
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
        a.test(rs_reg, rs_reg);
        set_reg32_cc(rd_reg, x86::CondCode::kSignedLT);
        return;
    }
    if (rs == R4300::g_state.reg)
    {
        const auto rt_reg = source_register(rt);
        const auto rd_reg = result_register(result);
        a.test(rt_reg, rt_reg);
        set_reg32_cc(
            rd_reg, condition == x86::CondCode::kSignedLT ? x86::CondCode::kSignedGT : x86::CondCode::kNotEqual);
        return;
    }

    const auto rs_reg = source_register(rs);
    const auto rt_reg = source_register(rt);
    const auto rd_reg = result_register(result);
    a.cmp(rs_reg, rt_reg);
    set_reg32_cc(rd_reg, condition);
}

void emit_slt(const R4300::precomp_instr &instr)
{
    emit_slt_reg(instr, x86::CondCode::kSignedLT);
}

void emit_sltu(const R4300::precomp_instr &instr)
{
    emit_slt_reg(instr, x86::CondCode::kUnsignedLT);
}

void emit_dadd(const R4300::precomp_instr &instr)
{
    emit_trapping_alu_reg(instr, Inst::kIdAdd, true);
}

void emit_daddu(const R4300::precomp_instr &instr)
{
    gen_alu64<Alu64::Add>(instr, Inst::kIdAdd);
}

void emit_dsub(const R4300::precomp_instr &instr)
{
    emit_trapping_alu_reg(instr, Inst::kIdSub, true);
}

void emit_dsubu(const R4300::precomp_instr &instr)
{
    gen_alu64<Alu64::Subtract>(instr, Inst::kIdSub);
}

static void emit_shift_imm64(const R4300::precomp_instr &instr, asmjit::InstId shift, uint8_t extra_shift)
{
    auto &a = assembler();
    const auto result = instr.f.r.rd;
    if (instr.f.r.rt == R4300::g_state.reg)
    {
        const x86::Gp rd = result_register(result);
        a.xor_(rd.r32(), rd.r32());
        return;
    }

    const x86::Gp rt = source_register(instr.f.r.rt);
    const x86::Gp rd = result_register(result);
    mov_reg64_reg64(rd, rt);
    const uint8_t sa = static_cast<uint8_t>((instr.f.r.sa & 31) + extra_shift);
    if (sa) a.emit(shift, rd, sa);
}

void emit_dsll(const R4300::precomp_instr &instr)
{
    emit_shift_imm64(instr, Inst::kIdShl, 0);
}

void emit_dsrl(const R4300::precomp_instr &instr)
{
    emit_shift_imm64(instr, Inst::kIdShr, 0);
}

void emit_dsra(const R4300::precomp_instr &instr)
{
    emit_shift_imm64(instr, Inst::kIdSar, 0);
}

void emit_dsll32(const R4300::precomp_instr &instr)
{
    emit_shift_imm64(instr, Inst::kIdShl, 32);
}

void emit_dsrl32(const R4300::precomp_instr &instr)
{
    emit_shift_imm64(instr, Inst::kIdShr, 32);
}

void emit_dsra32(const R4300::precomp_instr &instr)
{
    emit_shift_imm64(instr, Inst::kIdSar, 32);
}
} // namespace Core::Dynarec
