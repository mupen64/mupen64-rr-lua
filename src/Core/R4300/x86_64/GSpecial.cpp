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

void dynarec_emit_sll()
{
#ifdef INTERPRET_SLL
    dynarec_emit_interpreter_call((uintptr_t)SLL, 0);
#else
    int32_t rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    shl_reg32_imm8(rd, g_recomp.dst->f.r.sa);
#endif
}

void dynarec_emit_srl()
{
#ifdef INTERPRET_SRL
    dynarec_emit_interpreter_call((uintptr_t)SRL, 0);
#else
    int32_t rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    shr_reg32_imm8(rd, g_recomp.dst->f.r.sa);
#endif
}

void dynarec_emit_sra()
{
#ifdef INTERPRET_SRA
    dynarec_emit_interpreter_call((uintptr_t)SRA, 0);
#else
    int32_t rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    sar_reg32_imm8(rd, g_recomp.dst->f.r.sa);
#endif
}

void dynarec_emit_sllv()
{
#ifdef INTERPRET_SLLV
    dynarec_emit_interpreter_call((uintptr_t)SLLV, 0);
#else
    int32_t rt, rd;
    allocate_register_manually(ECX, (uintptr_t)g_recomp.dst->f.r.rs);

    rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    if (rd != ECX)
    {
        mov_reg32_reg32(rd, rt);
        shl_reg32_cl(rd);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rt);
        shl_reg32_cl(temp);
        mov_reg32_reg32(rd, temp);
    }
#endif
}

void dynarec_emit_srlv()
{
#ifdef INTERPRET_SRLV
    dynarec_emit_interpreter_call((uintptr_t)SRLV, 0);
#else
    int32_t rt, rd;
    allocate_register_manually(ECX, (uintptr_t)g_recomp.dst->f.r.rs);

    rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    if (rd != ECX)
    {
        mov_reg32_reg32(rd, rt);
        shr_reg32_cl(rd);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rt);
        shr_reg32_cl(temp);
        mov_reg32_reg32(rd, temp);
    }
#endif
}

void dynarec_emit_srav()
{
#ifdef INTERPRET_SRAV
    dynarec_emit_interpreter_call((uintptr_t)SRAV, 0);
#else
    int32_t rt, rd;
    allocate_register_manually(ECX, (uintptr_t)g_recomp.dst->f.r.rs);

    rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    if (rd != ECX)
    {
        mov_reg32_reg32(rd, rt);
        sar_reg32_cl(rd);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rt);
        sar_reg32_cl(temp);
        mov_reg32_reg32(rd, temp);
    }
#endif
}

void dynarec_emit_jr()
{
#ifdef INTERPRET_JR
    dynarec_emit_interpreter_call((uintptr_t)JR, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uintptr_t)JR, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    if (g_recomp.dst->f.r.rs == g_r4300.reg)
        xor_reg32_reg32(EAX, EAX);
    else
        mov_eax_memoffs32(reinterpret_cast<uint32_t *>(g_recomp.dst->f.r.rs));
    mov_memoffs32_eax((uint32_t *)&g_r4300.local_rs);

    dynarec_emit_delay_slot();

    dynarec_emit_register_jump();
#endif
}

void dynarec_emit_jalr()
{
#ifdef INTERPRET_JALR
    dynarec_emit_interpreter_call((uintptr_t)JALR, 0);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uintptr_t)JALR, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    if (g_recomp.dst->f.r.rs == g_r4300.reg)
        xor_reg32_reg32(EAX, EAX);
    else
        mov_eax_memoffs32(reinterpret_cast<uint32_t *>(g_recomp.dst->f.r.rs));
    mov_memoffs32_eax((uint32_t *)&g_r4300.local_rs);

    dynarec_emit_delay_slot();

    if (auto *link = (g_recomp.dst - 1)->f.r.rd; link != g_r4300.reg)
        mov_m64_imm64(link, static_cast<int32_t>(g_recomp.dst->addr + 4));

    dynarec_emit_register_jump();
#endif
}

void dynarec_emit_syscall()
{
#ifdef INTERPRET_SYSCALL
    dynarec_emit_interpreter_call((uintptr_t)SYSCALL, 0);
#else
    free_all_registers();
    simplify_access();
    mov_m32_imm32(&core_Cause, 8 << 2);
    dynarec_emit_interpreter_call((uintptr_t)exception_general, 0);
#endif
}

void dynarec_emit_sync()
{
#ifdef LUA_BREAKPOINTSYNC_DYNA

#endif
}

void dynarec_emit_mfhi()
{
#ifdef INTERPRET_MFHI
    dynarec_emit_interpreter_call((uintptr_t)MFHI, 0);
#else
    int32_t rd1 = allocate_64_register1_w((uintptr_t)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uintptr_t)g_recomp.dst->f.r.rd);
    int32_t hi1 = allocate_64_register1((uintptr_t)&g_r4300.hi);
    int32_t hi2 = allocate_64_register2((uintptr_t)&g_r4300.hi);

    mov_reg32_reg32(rd1, hi1);
    mov_reg32_reg32(rd2, hi2);
#endif
}

void dynarec_emit_mthi()
{
#ifdef INTERPRET_MTHI
    dynarec_emit_interpreter_call((uintptr_t)MTHI, 0);
#else
    int32_t hi1 = allocate_64_register1_w((uintptr_t)&g_r4300.hi);
    int32_t hi2 = allocate_64_register2_w((uintptr_t)&g_r4300.hi);
    int32_t rs1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rs);

    mov_reg32_reg32(hi1, rs1);
    mov_reg32_reg32(hi2, rs2);
#endif
}

void dynarec_emit_mflo()
{
#ifdef INTERPRET_MFLO
    dynarec_emit_interpreter_call((uintptr_t)MFLO, 0);
#else
    int32_t rd1 = allocate_64_register1_w((uintptr_t)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uintptr_t)g_recomp.dst->f.r.rd);
    int32_t lo1 = allocate_64_register1((uintptr_t)&g_r4300.lo);
    int32_t lo2 = allocate_64_register2((uintptr_t)&g_r4300.lo);

    mov_reg32_reg32(rd1, lo1);
    mov_reg32_reg32(rd2, lo2);
#endif
}

void dynarec_emit_mtlo()
{
#ifdef INTERPRET_MTLO
    dynarec_emit_interpreter_call((uintptr_t)MTLO, 0);
#else
    int32_t lo1 = allocate_64_register1_w((uintptr_t)&g_r4300.lo);
    int32_t lo2 = allocate_64_register2_w((uintptr_t)&g_r4300.lo);
    int32_t rs1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rs);

    mov_reg32_reg32(lo1, rs1);
    mov_reg32_reg32(lo2, rs2);
#endif
}

void dynarec_emit_dsllv()
{
#ifdef INTERPRET_DSLLV
    dynarec_emit_interpreter_call((uintptr_t)DSLLV, 0);
#else
    int32_t rt1, rt2, rd1, rd2;
    allocate_register_manually(ECX, (uintptr_t)g_recomp.dst->f.r.rs);

    rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    rd1 = allocate_64_register1_w((uintptr_t)g_recomp.dst->f.r.rd);
    rd2 = allocate_64_register2_w((uintptr_t)g_recomp.dst->f.r.rd);

    if (rd1 != ECX && rd2 != ECX)
    {
        mov_reg32_reg32(rd1, rt1);
        mov_reg32_reg32(rd2, rt2);
        shld_reg32_reg32_cl(rd2, rd1);
        shl_reg32_cl(rd1);
        test_reg32_imm32(ECX, 0x20);
        je_rj(0);
        const int32_t skip = g_dynarec.assembler.code_length - 1;
        mov_reg32_reg32(rd2, rd1);
        xor_reg32_reg32(rd1, rd1);
        rj_patch(skip);
    }
    else
    {
        int32_t temp1, temp2;
        force_32(ECX);
        temp1 = lru_register();
        temp2 = lru_register_exc1(temp1);
        free_register(temp1);
        free_register(temp2);

        mov_reg32_reg32(temp1, rt1);
        mov_reg32_reg32(temp2, rt2);
        shld_reg32_reg32_cl(temp2, temp1);
        shl_reg32_cl(temp1);
        test_reg32_imm32(ECX, 0x20);
        je_rj(0);
        const int32_t skip = g_dynarec.assembler.code_length - 1;
        mov_reg32_reg32(temp2, temp1);
        xor_reg32_reg32(temp1, temp1);
        rj_patch(skip);

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void dynarec_emit_dsrlv()
{
#ifdef INTERPRET_DSRLV
    dynarec_emit_interpreter_call((uintptr_t)DSRLV, 0);
#else
    int32_t rt1, rt2, rd1, rd2;
    allocate_register_manually(ECX, (uintptr_t)g_recomp.dst->f.r.rs);

    rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    rd1 = allocate_64_register1_w((uintptr_t)g_recomp.dst->f.r.rd);
    rd2 = allocate_64_register2_w((uintptr_t)g_recomp.dst->f.r.rd);

    if (rd1 != ECX && rd2 != ECX)
    {
        mov_reg32_reg32(rd1, rt1);
        mov_reg32_reg32(rd2, rt2);
        shrd_reg32_reg32_cl(rd1, rd2);
        shr_reg32_cl(rd2);
        test_reg32_imm32(ECX, 0x20);
        je_rj(0);
        const int32_t skip = g_dynarec.assembler.code_length - 1;
        mov_reg32_reg32(rd1, rd2);
        xor_reg32_reg32(rd2, rd2);
        rj_patch(skip);
    }
    else
    {
        int32_t temp1, temp2;
        force_32(ECX);
        temp1 = lru_register();
        temp2 = lru_register_exc1(temp1);
        free_register(temp1);
        free_register(temp2);

        mov_reg32_reg32(temp1, rt1);
        mov_reg32_reg32(temp2, rt2);
        shrd_reg32_reg32_cl(temp1, temp2);
        shr_reg32_cl(temp2);
        test_reg32_imm32(ECX, 0x20);
        je_rj(0);
        const int32_t skip = g_dynarec.assembler.code_length - 1;
        mov_reg32_reg32(temp1, temp2);
        xor_reg32_reg32(temp2, temp2);
        rj_patch(skip);

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void dynarec_emit_dsrav()
{
#ifdef INTERPRET_DSRAV
    dynarec_emit_interpreter_call((uintptr_t)DSRAV, 0);
#else
    int32_t rt1, rt2, rd1, rd2;
    allocate_register_manually(ECX, (uintptr_t)g_recomp.dst->f.r.rs);

    rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    rd1 = allocate_64_register1_w((uintptr_t)g_recomp.dst->f.r.rd);
    rd2 = allocate_64_register2_w((uintptr_t)g_recomp.dst->f.r.rd);

    if (rd1 != ECX && rd2 != ECX)
    {
        mov_reg32_reg32(rd1, rt1);
        mov_reg32_reg32(rd2, rt2);
        shrd_reg32_reg32_cl(rd1, rd2);
        sar_reg32_cl(rd2);
        test_reg32_imm32(ECX, 0x20);
        je_rj(0);
        const int32_t skip = g_dynarec.assembler.code_length - 1;
        mov_reg32_reg32(rd1, rd2);
        sar_reg32_imm8(rd2, 31);
        rj_patch(skip);
    }
    else
    {
        int32_t temp1, temp2;
        force_32(ECX);
        temp1 = lru_register();
        temp2 = lru_register_exc1(temp1);
        free_register(temp1);
        free_register(temp2);

        mov_reg32_reg32(temp1, rt1);
        mov_reg32_reg32(temp2, rt2);
        shrd_reg32_reg32_cl(temp1, temp2);
        sar_reg32_cl(temp2);
        test_reg32_imm32(ECX, 0x20);
        je_rj(0);
        const int32_t skip = g_dynarec.assembler.code_length - 1;
        mov_reg32_reg32(temp1, temp2);
        sar_reg32_imm8(temp2, 31);
        rj_patch(skip);

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void dynarec_emit_mult()
{
#ifdef INTERPRET_MULT
    dynarec_emit_interpreter_call((uintptr_t)MULT, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uintptr_t)&g_r4300.lo, 0);
    allocate_register_manually_w(EDX, (uintptr_t)&g_r4300.hi, 0);
    rs = allocate_register((uintptr_t)g_recomp.dst->f.r.rs);
    rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    mov_reg32_reg32(EAX, rs);
    imul_reg32(rt);
#endif
}

void dynarec_emit_multu()
{
#ifdef INTERPRET_MULTU
    dynarec_emit_interpreter_call((uintptr_t)MULTU, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uintptr_t)&g_r4300.lo, 0);
    allocate_register_manually_w(EDX, (uintptr_t)&g_r4300.hi, 0);
    rs = allocate_register((uintptr_t)g_recomp.dst->f.r.rs);
    rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    mov_reg32_reg32(EAX, rs);
    mul_reg32(rt);
#endif
}

void dynarec_emit_div()
{
#ifdef INTERPRET_DIV
    dynarec_emit_interpreter_call((uintptr_t)DIV, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uintptr_t)&g_r4300.lo, 0);
    allocate_register_manually_w(EDX, (uintptr_t)&g_r4300.hi, 0);
    rs = allocate_register((uintptr_t)g_recomp.dst->f.r.rs);
    rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    cmp_reg32_imm32(rt, 0);
    je_rj((rs == EAX ? 0 : 2) + 1 + 2);
    mov_reg32_reg32(EAX, rs); // 0 or 2
    cdq();                    // 1
    idiv_reg32(rt);           // 2
#endif
}

void dynarec_emit_divu()
{
#ifdef INTERPRET_DIVU
    dynarec_emit_interpreter_call((uintptr_t)DIVU, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uintptr_t)&g_r4300.lo, 0);
    allocate_register_manually_w(EDX, (uintptr_t)&g_r4300.hi, 0);
    rs = allocate_register((uintptr_t)g_recomp.dst->f.r.rs);
    rt = allocate_register((uintptr_t)g_recomp.dst->f.r.rt);
    cmp_reg32_imm32(rt, 0);
    je_rj((rs == EAX ? 0 : 2) + 2 + 2);
    mov_reg32_reg32(EAX, rs);  // 0 or 2
    xor_reg32_reg32(EDX, EDX); // 2
    div_reg32(rt);             // 2
#endif
}

void dynarec_emit_dmult()
{
    dynarec_emit_interpreter_call((uintptr_t)DMULT, 0);
}

void dynarec_emit_dmultu()
{
#ifdef INTERPRET_DMULTU
    dynarec_emit_interpreter_call((uintptr_t)DMULTU, 0);
#else
    free_all_registers();
    simplify_access();

    mov_reg64_m64(EAX, g_recomp.dst->f.r.rs);
    mul_m64(g_recomp.dst->f.r.rt);
    mov_m64_reg64(&g_r4300.lo, EAX);
    mov_m64_reg64(&g_r4300.hi, EDX);
#endif
}

void dynarec_emit_ddiv()
{
    dynarec_emit_interpreter_call((uintptr_t)DDIV, 0);
}

void dynarec_emit_ddivu()
{
    dynarec_emit_interpreter_call((uintptr_t)DDIVU, 0);
}

static void dynarec_emit_add32()
{
    const auto *rs = g_recomp.dst->f.r.rs;
    const auto *rt = g_recomp.dst->f.r.rt;
    const auto result = reinterpret_cast<uintptr_t>(g_recomp.dst->f.r.rd);
    if (rs == g_r4300.reg || rt == g_r4300.reg)
    {
        const auto *source = rs == g_r4300.reg ? rt : rs;
        if (source == g_r4300.reg)
        {
            const auto rd = allocate_register_w(result);
            xor_reg32_reg32(rd, rd);
        }
        else
        {
            const auto input = allocate_register(reinterpret_cast<uintptr_t>(source));
            mov_reg32_reg32(allocate_register_w(result), input);
        }
        return;
    }

    const auto left = allocate_register(reinterpret_cast<uintptr_t>(rs));
    const auto right = allocate_register(reinterpret_cast<uintptr_t>(rt));
    const auto rd = allocate_register_w(result);
    if (rd == left)
        add_reg32_reg32(rd, right);
    else if (rd == right)
        add_reg32_reg32(rd, left);
    else
        lea_reg32_reg32_reg32(rd, left, right);
}

void dynarec_emit_add()
{
#ifdef INTERPRET_ADD
    dynarec_emit_interpreter_call((uintptr_t)ADD, 0);
#else
    dynarec_emit_add32();
#endif
}

void dynarec_emit_addu()
{
#ifdef INTERPRET_ADDU
    dynarec_emit_interpreter_call((uintptr_t)ADDU, 0);
#else
    dynarec_emit_add32();
#endif
}

static void dynarec_emit_sub32()
{
    const auto *rs = g_recomp.dst->f.r.rs;
    const auto *rt = g_recomp.dst->f.r.rt;
    const auto result = reinterpret_cast<uintptr_t>(g_recomp.dst->f.r.rd);
    if (rs == rt)
    {
        const auto rd = allocate_register_w(result);
        xor_reg32_reg32(rd, rd);
        return;
    }

    if (rt == g_r4300.reg)
    {
        const auto left = allocate_register(reinterpret_cast<uintptr_t>(rs));
        mov_reg32_reg32(allocate_register_w(result), left);
        return;
    }

    const auto right = allocate_register(reinterpret_cast<uintptr_t>(rt));
    if (rs == g_r4300.reg)
    {
        const auto rd = allocate_register_w(result);
        mov_reg32_reg32(rd, right);
        neg_reg32(rd);
        return;
    }

    const auto left = allocate_register(reinterpret_cast<uintptr_t>(rs));
    const auto rd = allocate_register_w(result);
    const auto output = rd == right ? R10 : rd;
    mov_reg32_reg32(output, left);
    sub_reg32_reg32(output, right);
    mov_reg32_reg32(rd, output);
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

template <Alu64 op> static void gen_alu64(auto low_op, auto high_op)
{
    const auto *left = g_recomp.dst->f.r.rs;
    const auto *right = g_recomp.dst->f.r.rt;
    const auto *result = g_recomp.dst->f.r.rd;
    constexpr bool commutative = op != Alu64::Subtract;
    if (commutative && (right == result || left == g_r4300.reg)) std::swap(left, right);

    const bool clear = (op == Alu64::And && (left == g_r4300.reg || right == g_r4300.reg)) ||
                       ((op == Alu64::Subtract || op == Alu64::Xor) && left == right) ||
                       (left == g_r4300.reg && right == g_r4300.reg);
    if (clear)
    {
        int32_t low, high;
        allocate_64_register_overwrite(reinterpret_cast<uintptr_t>(result), low, high);
        if constexpr (op == Alu64::Nor)
        {
            mov_reg32_imm32(low, UINT32_MAX);
            mov_reg32_imm32(high, UINT32_MAX);
        }
        else
        {
            xor_reg32_reg32(low, low);
            xor_reg32_reg32(high, high);
        }
        return;
    }

    const auto left_addr = reinterpret_cast<uintptr_t>(left);
    const auto left_low = left == g_r4300.reg ? -1 : allocate_64_register1(left_addr);
    const auto left_high = left == g_r4300.reg ? -1 : allocate_64_register2(left_addr);
    const bool use_right =
        right != g_r4300.reg && (left != right || (op != Alu64::And && op != Alu64::Or && op != Alu64::Nor));
    const auto right_addr = reinterpret_cast<uintptr_t>(right);
    const auto right_low = use_right ? allocate_64_register1(right_addr) : -1;
    const auto right_high = use_right ? allocate_64_register2(right_addr) : -1;

    int32_t low, high;
    allocate_64_register_overwrite(reinterpret_cast<uintptr_t>(result), low, high);

    const auto out_low = low == right_low && low != left_low ? R8 : low;
    const auto out_high = high == right_high && high != left_high ? R9 : high;
    if (left == g_r4300.reg)
    {
        xor_reg32_reg32(out_low, out_low);
        xor_reg32_reg32(out_high, out_high);
    }
    else
    {
        mov_reg32_reg32(out_low, left_low);
        mov_reg32_reg32(out_high, left_high);
    }
    if (use_right)
    {
        low_op(out_low, right_low);
        high_op(out_high, right_high);
    }
    if constexpr (op == Alu64::Nor)
    {
        not_reg32(out_low);
        not_reg32(out_high);
    }
    mov_reg32_reg32(low, out_low);
    mov_reg32_reg32(high, out_high);
}

void dynarec_emit_sub()
{
#ifdef INTERPRET_SUB
    dynarec_emit_interpreter_call((uintptr_t)SUB, 0);
#else
    dynarec_emit_sub32();
#endif
}

void dynarec_emit_subu()
{
#ifdef INTERPRET_SUBU
    dynarec_emit_interpreter_call((uintptr_t)SUBU, 0);
#else
    dynarec_emit_sub32();
#endif
}

void dynarec_emit_and()
{
#ifdef INTERPRET_AND
    dynarec_emit_interpreter_call((uintptr_t)AND, 0);
#else
    gen_alu64<Alu64::And>(and_reg32_reg32, and_reg32_reg32);
#endif
}

void dynarec_emit_or()
{
#ifdef INTERPRET_OR
    dynarec_emit_interpreter_call((uintptr_t)OR, 0);
#else
    gen_alu64<Alu64::Or>(or_reg32_reg32, or_reg32_reg32);
#endif
}

void dynarec_emit_xor()
{
#ifdef INTERPRET_XOR
    dynarec_emit_interpreter_call((uintptr_t)XOR, 0);
#else
    gen_alu64<Alu64::Xor>(xor_reg32_reg32, xor_reg32_reg32);
#endif
}

void dynarec_emit_nor()
{
#ifdef INTERPRET_NOR
    dynarec_emit_interpreter_call((uintptr_t)NOR, 0);
#else
    gen_alu64<Alu64::Nor>(or_reg32_reg32, or_reg32_reg32);
#endif
}

void dynarec_emit_slt()
{
#ifdef INTERPRET_SLT
    dynarec_emit_interpreter_call((uintptr_t)SLT, 0);
#else
    int32_t rs1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    cmp_reg32_reg32(rs2, rt2);
    jne_rj(0);
    const int32_t high_differs = g_dynarec.assembler.code_length - 1;
    cmp_reg32_reg32(rs1, rt1);
    rj_patch(high_differs);
    set_reg32_cc(rd, X64Condition::Less);
#endif
}

void dynarec_emit_sltu()
{
#ifdef INTERPRET_SLTU
    dynarec_emit_interpreter_call((uintptr_t)SLTU, 0);
#else
    int32_t rs1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    cmp_reg32_reg32(rs2, rt2);
    jne_rj(0);
    const int32_t high_differs = g_dynarec.assembler.code_length - 1;
    cmp_reg32_reg32(rs1, rt1);
    rj_patch(high_differs);
    set_reg32_cc(rd, X64Condition::Below);
#endif
}

void dynarec_emit_dadd()
{
#ifdef INTERPRET_DADD
    dynarec_emit_interpreter_call((uintptr_t)DADD, 0);
#else
    gen_alu64<Alu64::Add>(add_reg32_reg32, adc_reg32_reg32);
#endif
}

void dynarec_emit_daddu()
{
#ifdef INTERPRET_DADDU
    dynarec_emit_interpreter_call((uintptr_t)DADDU, 0);
#else
    gen_alu64<Alu64::Add>(add_reg32_reg32, adc_reg32_reg32);
#endif
}

void dynarec_emit_dsub()
{
#ifdef INTERPRET_DSUB
    dynarec_emit_interpreter_call((uintptr_t)DSUB, 0);
#else
    gen_alu64<Alu64::Subtract>(sub_reg32_reg32, sbb_reg32_reg32);
#endif
}

void dynarec_emit_dsubu()
{
#ifdef INTERPRET_DSUBU
    dynarec_emit_interpreter_call((uintptr_t)DSUBU, 0);
#else
    gen_alu64<Alu64::Subtract>(sub_reg32_reg32, sbb_reg32_reg32);
#endif
}

void dynarec_emit_teq()
{
    dynarec_emit_interpreter_call((uintptr_t)TEQ, 0);
}

void dynarec_emit_dsll()
{
#ifdef INTERPRET_DSLL
    dynarec_emit_interpreter_call((uintptr_t)DSLL, 0);
#else
    int32_t rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd1, rd2;
    allocate_64_register_overwrite(reinterpret_cast<uintptr_t>(g_recomp.dst->f.r.rd), rd1, rd2);

    mov_reg32_reg32(rd1, rt1);
    mov_reg32_reg32(rd2, rt2);
    shld_reg32_reg32_imm8(rd2, rd1, g_recomp.dst->f.r.sa);
    shl_reg32_imm8(rd1, g_recomp.dst->f.r.sa);
    if (g_recomp.dst->f.r.sa & 0x20)
    {
        mov_reg32_reg32(rd2, rd1);
        xor_reg32_reg32(rd1, rd1);
    }
#endif
}

void dynarec_emit_dsrl()
{
#ifdef INTERPRET_DSRL
    dynarec_emit_interpreter_call((uintptr_t)DSRL, 0);
#else
    int32_t rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd1, rd2;
    allocate_64_register_overwrite(reinterpret_cast<uintptr_t>(g_recomp.dst->f.r.rd), rd1, rd2);

    mov_reg32_reg32(rd1, rt1);
    mov_reg32_reg32(rd2, rt2);
    shrd_reg32_reg32_imm8(rd1, rd2, g_recomp.dst->f.r.sa);
    shr_reg32_imm8(rd2, g_recomp.dst->f.r.sa);
    if (g_recomp.dst->f.r.sa & 0x20)
    {
        mov_reg32_reg32(rd1, rd2);
        xor_reg32_reg32(rd2, rd2);
    }
#endif
}

void dynarec_emit_dsra()
{
#ifdef INTERPRET_DSRA
    dynarec_emit_interpreter_call((uintptr_t)DSRA, 0);
#else
    int32_t rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd1, rd2;
    allocate_64_register_overwrite(reinterpret_cast<uintptr_t>(g_recomp.dst->f.r.rd), rd1, rd2);

    mov_reg32_reg32(rd1, rt1);
    mov_reg32_reg32(rd2, rt2);
    shrd_reg32_reg32_imm8(rd1, rd2, g_recomp.dst->f.r.sa);
    sar_reg32_imm8(rd2, g_recomp.dst->f.r.sa);
    if (g_recomp.dst->f.r.sa & 0x20)
    {
        mov_reg32_reg32(rd1, rd2);
        sar_reg32_imm8(rd2, 31);
    }
#endif
}

void dynarec_emit_dsll32()
{
#ifdef INTERPRET_DSLL32
    dynarec_emit_interpreter_call((uintptr_t)DSLL32, 0);
#else
    int32_t rt1 = allocate_64_register1((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd1, rd2;
    allocate_64_register_overwrite(reinterpret_cast<uintptr_t>(g_recomp.dst->f.r.rd), rd1, rd2);

    mov_reg32_reg32(rd2, rt1);
    shl_reg32_imm8(rd2, g_recomp.dst->f.r.sa);
    xor_reg32_reg32(rd1, rd1);
#endif
}

void dynarec_emit_dsrl32()
{
#ifdef INTERPRET_DSRL32
    dynarec_emit_interpreter_call((uintptr_t)DSRL32, 0);
#else
    int32_t rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd1, rd2;
    allocate_64_register_overwrite(reinterpret_cast<uintptr_t>(g_recomp.dst->f.r.rd), rd1, rd2);

    mov_reg32_reg32(rd1, rt2);
    shr_reg32_imm8(rd1, g_recomp.dst->f.r.sa);
    xor_reg32_reg32(rd2, rd2);
#endif
}

void dynarec_emit_dsra32()
{
#ifdef INTERPRET_DSRA32
    dynarec_emit_interpreter_call((uintptr_t)DSRA32, 0);
#else
    int32_t rt2 = allocate_64_register2((uintptr_t)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uintptr_t)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt2);
    sar_reg32_imm8(rd, g_recomp.dst->f.r.sa);
#endif
}
