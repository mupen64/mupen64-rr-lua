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
using x86::gpd;
using x86::gpq;

static void emit_shift_imm32(asmjit::InstId shift, bool always_non_negative = false)
{
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const auto rd = allocate_register_w(result);
        emit(Inst::kIdXor, gpd(rd), gpd(rd));
        return;
    }

    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    const int32_t rd = allocate_register_w(result);
    const uint8_t sa = g_recomp.dst->f.r.sa & 31;
    if (!sa)
    {
        emit(Inst::kIdMovsxd, gpq(rd), gpd(rt));
        return;
    }
    mov_reg32_reg32(rd, rt);
    emit(shift, gpd(rd), sa);
    if (!always_non_negative) emit(Inst::kIdMovsxd, gpq(rd), gpd(rd));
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
#ifdef INTERPRET_SRA
    emit_interpreter_call((uintptr_t)R4300::SRA, 0);
#else
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const auto rd = allocate_register_w(result);
        emit(Inst::kIdXor, gpd(rd), gpd(rd));
        return;
    }

    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    const int32_t rd = allocate_register_w(result);
    const uint8_t sa = g_recomp.dst->f.r.sa & 31;
    if (!sa)
    {
        emit(Inst::kIdMovsxd, gpq(rd), gpd(rt));
        return;
    }
    // VR4300 SRA shifts the full 64-bit source before sign-extending bit 31.
    mov_reg64_reg64(R8, rt);
    emit(Inst::kIdSar, x86::r8, sa);
    emit(Inst::kIdMovsxd, gpq(rd), x86::r8d);
#endif
}

static void emit_shift_var32(asmjit::InstId shift)
{
    allocate_register_manually(ECX, g_recomp.dst->f.r.rs);
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    const int32_t rd = allocate_register_w(g_recomp.dst->f.r.rd);

    if (rd != ECX)
    {
        mov_reg32_reg32(rd, rt);
        emit(shift, gpd(rd), x86::cl);
        emit(Inst::kIdMovsxd, gpq(rd), gpd(rd));
    }
    else
    {
        mov_reg32_reg32(R8, rt);
        emit(shift, x86::r8d, x86::cl);
        emit(Inst::kIdMovsxd, gpq(rd), x86::r8d);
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
#ifdef INTERPRET_SRAV
    emit_interpreter_call((uintptr_t)R4300::SRAV, 0);
#else
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const auto rd = allocate_register_w(g_recomp.dst->f.r.rd);
        emit(Inst::kIdXor, gpd(rd), gpd(rd));
        return;
    }

    // VR4300 SRAV shifts the full 64-bit source by (rs & 31) before sign-extending bit 31.
    const int32_t rs = allocate_register(g_recomp.dst->f.r.rs);
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    const int32_t rd = allocate_register_w(g_recomp.dst->f.r.rd);
    mov_reg64_reg64(R8, rt);
    emit(Inst::kIdMov, x86::r9, x86::rcx);
    mov_reg32_reg32(ECX, rs);
    emit(Inst::kIdAnd, x86::ecx, 0x1F);
    emit(Inst::kIdSar, x86::r8, x86::cl);
    emit(Inst::kIdMov, x86::rcx, x86::r9);
    emit(Inst::kIdMovsxd, gpq(rd), x86::r8d);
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

    free_all_registers();
    simplify_access();
    if (g_recomp.dst->f.r.rs == R4300::g_state.reg)
        emit(Inst::kIdXor, x86::eax, x86::eax);
    else
        emit(Inst::kIdMov, x86::eax, state_mem(reinterpret_cast<uint32_t *>(g_recomp.dst->f.r.rs), 4));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.local_rs, 4), x86::eax);

    emit_delay_slot();

    emit_register_jump();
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

    free_all_registers();
    simplify_access();
    if (g_recomp.dst->f.r.rs == R4300::g_state.reg)
        emit(Inst::kIdXor, x86::eax, x86::eax);
    else
        emit(Inst::kIdMov, x86::eax, state_mem(reinterpret_cast<uint32_t *>(g_recomp.dst->f.r.rs), 4));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.local_rs, 4), x86::eax);

    emit_delay_slot();

    if (auto *link = (g_recomp.dst - 1)->f.r.rd; link != R4300::g_state.reg)
        mov_m64_imm64(link, static_cast<int32_t>(g_recomp.dst->addr + 4));

    emit_register_jump();
#endif
}

void emit_syscall()
{
#ifdef INTERPRET_SYSCALL
    emit_interpreter_call((uintptr_t)R4300::SYSCALL, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, state_mem(&R4300::Cause(), 4), 8 << 2);
    emit_interpreter_call((uintptr_t)Exception::exception_general, 0);
#endif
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
    const int32_t hi = allocate_register(&R4300::g_state.hi);
    const int32_t rd = allocate_register_w(g_recomp.dst->f.r.rd);
    mov_reg64_reg64(rd, hi);
#endif
}

void emit_mthi()
{
#ifdef INTERPRET_MTHI
    emit_interpreter_call((uintptr_t)R4300::MTHI, 0);
#else
    const int32_t rs = allocate_register(g_recomp.dst->f.r.rs);
    const int32_t hi = allocate_register_w(&R4300::g_state.hi);
    mov_reg64_reg64(hi, rs);
#endif
}

void emit_mflo()
{
#ifdef INTERPRET_MFLO
    emit_interpreter_call((uintptr_t)R4300::MFLO, 0);
#else
    const int32_t lo = allocate_register(&R4300::g_state.lo);
    const int32_t rd = allocate_register_w(g_recomp.dst->f.r.rd);
    mov_reg64_reg64(rd, lo);
#endif
}

void emit_mtlo()
{
#ifdef INTERPRET_MTLO
    emit_interpreter_call((uintptr_t)R4300::MTLO, 0);
#else
    const int32_t rs = allocate_register(g_recomp.dst->f.r.rs);
    const int32_t lo = allocate_register_w(&R4300::g_state.lo);
    mov_reg64_reg64(lo, rs);
#endif
}

static void emit_shift_var64(asmjit::InstId shift)
{
    allocate_register_manually(ECX, g_recomp.dst->f.r.rs);
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    const int32_t rd = allocate_register_w(g_recomp.dst->f.r.rd);

    if (rd != ECX)
    {
        mov_reg64_reg64(rd, rt);
        emit(shift, gpq(rd), x86::cl);
    }
    else
    {
        mov_reg64_reg64(R8, rt);
        emit(shift, x86::r8, x86::cl);
        mov_reg64_reg64(rd, R8);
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

static void emit_mult32(asmjit::InstId multiply)
{
    allocate_register_manually_w(EAX, &R4300::g_state.lo, false);
    allocate_register_manually_w(EDX, &R4300::g_state.hi, false);
    const int32_t rs = allocate_register(g_recomp.dst->f.r.rs);
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    mov_reg32_reg32(EAX, rs);
    emit(multiply, gpd(rt));
    emit(Inst::kIdMovsxd, x86::rax, x86::eax);
    emit(Inst::kIdMovsxd, x86::rdx, x86::edx);
}

void emit_mult()
{
#ifdef INTERPRET_MULT
    emit_interpreter_call((uintptr_t)R4300::MULT, 0);
#else
    emit_mult32(Inst::kIdImul);
#endif
}

void emit_multu()
{
#ifdef INTERPRET_MULTU
    emit_interpreter_call((uintptr_t)R4300::MULTU, 0);
#else
    emit_mult32(Inst::kIdMul);
#endif
}

static void emit_div32(bool is_signed)
{
    allocate_register_manually_w(EAX, &R4300::g_state.lo, false);
    allocate_register_manually_w(EDX, &R4300::g_state.hi, false);
    const int32_t rs = allocate_register(g_recomp.dst->f.r.rs);
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    emit(Inst::kIdTest, gpd(rt), gpd(rt));
    const auto nonzero = code_label();
    emit_short(Inst::kIdJne, nonzero);
    mov_reg32_reg32(EDX, rs);
    emit(Inst::kIdMov, x86::eax, -1);
    if (is_signed)
    {
        emit(Inst::kIdTest, x86::edx, x86::edx);
        const auto pos = code_label();
        emit_short(Inst::kIdJns, pos);
        emit(Inst::kIdMov, x86::eax, 1);
        bind(pos);
    }
    const auto extend = code_label();
    emit_short(Inst::kIdJmp, extend);
    bind(nonzero);
    mov_reg32_reg32(EAX, rs);
    if (is_signed)
    {
        // IDIV faults for INT32_MIN / -1. NEG gives the wrapping word result.
        cmp_reg32_imm32(rt, -1);
        const auto divide = code_label();
        emit_short(Inst::kIdJne, divide);
        emit(Inst::kIdNeg, x86::eax);
        emit(Inst::kIdXor, x86::edx, x86::edx);
        emit_short(Inst::kIdJmp, extend);
        bind(divide);
        emit(Inst::kIdCdq);
        emit(Inst::kIdIdiv, gpd(rt));
    }
    else
    {
        emit(Inst::kIdXor, x86::edx, x86::edx);
        emit(Inst::kIdDiv, gpd(rt));
    }
    bind(extend);
    emit(Inst::kIdMovsxd, x86::rax, x86::eax);
    emit(Inst::kIdMovsxd, x86::rdx, x86::edx);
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
    allocate_register_manually_w(EAX, &R4300::g_state.lo, false);
    allocate_register_manually_w(EDX, &R4300::g_state.hi, false);
    const int32_t rs = allocate_register(g_recomp.dst->f.r.rs);
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    mov_reg64_reg64(EAX, rs);
    emit(Inst::kIdMul, gpq(rt));
#endif
}

static void emit_add32()
{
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
            emit(Inst::kIdXor, gpd(rd), gpd(rd));
        }
        else
        {
            const auto input = allocate_register(source);
            emit(Inst::kIdMovsxd, gpq(allocate_register_w(result)), gpd(input));
        }
        return;
    }

    const auto left = allocate_register(rs);
    const auto right = allocate_register(rt);
    const auto rd = allocate_register_w(result);
    if (rd == left)
        emit(Inst::kIdAdd, gpd(rd), gpd(right));
    else if (rd == right)
        emit(Inst::kIdAdd, gpd(rd), gpd(left));
    else
        emit(Inst::kIdLea, gpd(rd), x86::ptr(gpq(left), gpq(right)));
    emit(Inst::kIdMovsxd, gpq(rd), gpd(rd));
}

void emit_add()
{
#ifdef INTERPRET_ADD
    emit_interpreter_call((uintptr_t)R4300::ADD, 0);
#else
    emit_add32();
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
    auto *rs = g_recomp.dst->f.r.rs;
    auto *rt = g_recomp.dst->f.r.rt;
    const auto result = g_recomp.dst->f.r.rd;
    if (result == R4300::g_state.reg) return;
    if (rs == rt)
    {
        const auto rd = allocate_register_w(result);
        emit(Inst::kIdXor, gpd(rd), gpd(rd));
        return;
    }

    if (rt == R4300::g_state.reg)
    {
        const auto left = allocate_register(rs);
        emit(Inst::kIdMovsxd, gpq(allocate_register_w(result)), gpd(left));
        return;
    }

    const auto right = allocate_register(rt);
    if (rs == R4300::g_state.reg)
    {
        const auto rd = allocate_register_w(result);
        mov_reg32_reg32(rd, right);
        emit(Inst::kIdNeg, gpd(rd));
        emit(Inst::kIdMovsxd, gpq(rd), gpd(rd));
        return;
    }

    const auto left = allocate_register(rs);
    const auto rd = allocate_register_w(result);
    const auto output = rd == right ? R10 : rd;
    mov_reg32_reg32(output, left);
    emit(Inst::kIdSub, gpd(output), gpd(right));
    emit(Inst::kIdMovsxd, gpq(rd), gpd(output));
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
        emit(Inst::kIdNeg, gpq(rd));
        return;
    }

    const auto rs = allocate_register(left);
    if (right == R4300::g_state.reg || (left == right && op != Alu64::Add))
    {
        const auto rd = allocate_register_w(result);
        mov_reg64_reg64(rd, rs);
        if constexpr (op == Alu64::Nor) emit(Inst::kIdNot, gpq(rd));
        return;
    }

    const auto rt = allocate_register(right);
    const auto rd = allocate_register_w(result);
    if (op == Alu64::Add && rd != rs)
        emit(Inst::kIdLea, gpq(rd), x86::ptr(gpq(rs), gpq(rt)));
    else if (op == Alu64::Subtract && rd == rt)
    {
        emit(Inst::kIdNeg, gpq(rd));
        emit(Inst::kIdAdd, gpq(rd), gpq(rs));
    }
    else
    {
        mov_reg64_reg64(rd, rs);
        emit(instruction, gpq(rd), gpq(rt));
    }
    if constexpr (op == Alu64::Nor) emit(Inst::kIdNot, gpq(rd));
}

void emit_sub()
{
#ifdef INTERPRET_SUB
    emit_interpreter_call((uintptr_t)R4300::SUB, 0);
#else
    emit_sub32();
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

static void emit_slt_reg(X64Condition condition)
{
    auto *rs = g_recomp.dst->f.r.rs;
    auto *rt = g_recomp.dst->f.r.rt;
    const auto result = g_recomp.dst->f.r.rd;
    if (rs == rt)
    {
        const auto rd = allocate_register_w(result);
        emit(Inst::kIdXor, gpd(rd), gpd(rd));
        return;
    }

    if (rt == R4300::g_state.reg)
    {
        if (condition == X64Condition::Below)
        {
            const auto rd_reg = allocate_register_w(result);
            emit(Inst::kIdXor, gpd(rd_reg), gpd(rd_reg)); // unsigned x < 0 is always false
            return;
        }
        const auto rs_reg = allocate_register(rs);
        const auto rd_reg = allocate_register_w(result);
        emit(Inst::kIdTest, gpq(rs_reg), gpq(rs_reg));
        set_reg32_cc(rd_reg, X64Condition::Less);
        return;
    }
    if (rs == R4300::g_state.reg)
    {
        const auto rt_reg = allocate_register(rt);
        const auto rd_reg = allocate_register_w(result);
        emit(Inst::kIdTest, gpq(rt_reg), gpq(rt_reg));
        set_reg32_cc(rd_reg, condition == X64Condition::Less ? X64Condition::Greater : X64Condition::NotEqual);
        return;
    }

    const auto rs_reg = allocate_register(rs);
    const auto rt_reg = allocate_register(rt);
    const auto rd_reg = allocate_register_w(result);
    emit(Inst::kIdCmp, gpq(rs_reg), gpq(rt_reg));
    set_reg32_cc(rd_reg, condition);
}

void emit_slt()
{
#ifdef INTERPRET_SLT
    emit_interpreter_call((uintptr_t)R4300::SLT, 0);
#else
    emit_slt_reg(X64Condition::Less);
#endif
}

void emit_sltu()
{
#ifdef INTERPRET_SLTU
    emit_interpreter_call((uintptr_t)R4300::SLTU, 0);
#else
    emit_slt_reg(X64Condition::Below);
#endif
}

void emit_dadd()
{
#ifdef INTERPRET_DADD
    emit_interpreter_call((uintptr_t)R4300::DADD, 0);
#else
    if (g_recomp.dst->f.r.rd == R4300::g_state.reg) return;
    gen_alu64<Alu64::Add>(Inst::kIdAdd);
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
    if (g_recomp.dst->f.r.rd == R4300::g_state.reg) return;
    gen_alu64<Alu64::Subtract>(Inst::kIdSub);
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

static void emit_shift_imm64(void (*shift)(int32_t, uint8_t), uint8_t extra_shift)
{
    const auto result = g_recomp.dst->f.r.rd;
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg)
    {
        const int32_t rd = allocate_register_w(result);
        emit(Inst::kIdXor, gpd(rd), gpd(rd));
        return;
    }

    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    const int32_t rd = allocate_register_w(result);
    mov_reg64_reg64(rd, rt);
    const uint8_t sa = static_cast<uint8_t>((g_recomp.dst->f.r.sa & 31) + extra_shift);
    if (sa) shift(rd, sa);
}

void emit_dsll()
{
#ifdef INTERPRET_DSLL
    emit_interpreter_call((uintptr_t)R4300::DSLL, 0);
#else
    emit_shift_imm64(shl_reg64_imm8, 0);
#endif
}

void emit_dsrl()
{
#ifdef INTERPRET_DSRL
    emit_interpreter_call((uintptr_t)R4300::DSRL, 0);
#else
    emit_shift_imm64(shr_reg64_imm8, 0);
#endif
}

void emit_dsra()
{
#ifdef INTERPRET_DSRA
    emit_interpreter_call((uintptr_t)R4300::DSRA, 0);
#else
    emit_shift_imm64(sar_reg64_imm8, 0);
#endif
}

void emit_dsll32()
{
#ifdef INTERPRET_DSLL32
    emit_interpreter_call((uintptr_t)R4300::DSLL32, 0);
#else
    emit_shift_imm64(shl_reg64_imm8, 32);
#endif
}

void emit_dsrl32()
{
#ifdef INTERPRET_DSRL32
    emit_interpreter_call((uintptr_t)R4300::DSRL32, 0);
#else
    emit_shift_imm64(shr_reg64_imm8, 32);
#endif
}

void emit_dsra32()
{
#ifdef INTERPRET_DSRA32
    emit_interpreter_call((uintptr_t)R4300::DSRA32, 0);
#else
    emit_shift_imm64(sar_reg64_imm8, 32);
#endif
}
} // namespace Core::Dynarec
