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
#include <R4300/x86/Assemble.hpp>
#include <R4300/x86/RegCache.hpp>

void dynarec_emit_sll()
{
#ifdef INTERPRET_SLL
    dynarec_emit_interpreter_call((uint32_t)SLL, 0);
#else
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    shl_reg32_imm8(rd, g_recomp.dst->f.r.sa);
#endif
}

void dynarec_emit_srl()
{
#ifdef INTERPRET_SRL
    dynarec_emit_interpreter_call((uint32_t)SRL, 0);
#else
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    shr_reg32_imm8(rd, g_recomp.dst->f.r.sa);
#endif
}

void dynarec_emit_sra()
{
#ifdef INTERPRET_SRA
    dynarec_emit_interpreter_call((uint32_t)SRA, 0);
#else
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    sar_reg32_imm8(rd, g_recomp.dst->f.r.sa);
#endif
}

void dynarec_emit_sllv()
{
#ifdef INTERPRET_SLLV
    dynarec_emit_interpreter_call((uint32_t)SLLV, 0);
#else
    int32_t rt, rd;
    allocate_register_manually(ECX, (uint32_t *)g_recomp.dst->f.r.rs);

    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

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
    dynarec_emit_interpreter_call((uint32_t)SRLV, 0);
#else
    int32_t rt, rd;
    allocate_register_manually(ECX, (uint32_t *)g_recomp.dst->f.r.rs);

    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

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
    dynarec_emit_interpreter_call((uint32_t)SRAV, 0);
#else
    int32_t rt, rd;
    allocate_register_manually(ECX, (uint32_t *)g_recomp.dst->f.r.rs);

    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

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
    dynarec_emit_interpreter_call((uint32_t)JR, 1);
#else
    static constexpr uint32_t precomp_instr_size = sizeof(precomp_instr);
    uint32_t diff = (uint32_t)(&g_recomp.dst->local_addr) - (uint32_t)(g_recomp.dst);
    uint32_t diff_need = (uint32_t)(&g_recomp.dst->reg_cache_infos.need_map) - (uint32_t)(g_recomp.dst);
    uint32_t diff_wrap = (uint32_t)(&g_recomp.dst->reg_cache_infos.jump_wrapper) - (uint32_t)(g_recomp.dst);

    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)JR, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    mov_memoffs32_eax((uint32_t *)&g_r4300.local_rs);

    dynarec_emit_delay_slot();

    mov_eax_memoffs32((uint32_t *)&g_r4300.local_rs);
    mov_memoffs32_eax((uint32_t *)&g_r4300.last_addr);

    dynarec_emit_check_interrupt_reg();

    mov_eax_memoffs32((uint32_t *)&g_r4300.local_rs);
    mov_reg32_reg32(EBX, EAX);
    and_eax_imm32(0xFFFFF000);
    cmp_eax_imm32(g_recomp.dst_block->start & 0xFFFFF000);
    je_rj(0);
    const int32_t in_block = g_dynarec.assembler.code_length - 1;

    mov_m32_reg32(&g_r4300.jump_to_address, EBX);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));
    mov_reg32_imm32(EAX, (uint32_t)jump_to_func);
    call_reg32(EAX);

    rj_patch(in_block);

    mov_reg32_reg32(EAX, EBX);
    sub_eax_imm32(g_recomp.dst_block->start);
    shr_reg32_imm8(EAX, 2);
    mul_m32((uint32_t *)(&precomp_instr_size));

    cmp_preg32pimm32_imm8(EAX, (uint32_t)(g_recomp.dst_block->block) + diff_need, 1);
    jne_rj(7);

    add_eax_imm32((uint32_t)(g_recomp.dst_block->block) + diff_wrap); // 5
    jmp_reg32(EAX);                                          // 2

    mov_reg32_preg32pimm32(EAX, EAX, (uint32_t)(g_recomp.dst_block->block) + diff);
    add_reg32_m32(EAX, (uint32_t *)(&g_recomp.dst_block->code));

    jmp_reg32(EAX);
#endif
}

void dynarec_emit_jalr()
{
#ifdef INTERPRET_JALR
    dynarec_emit_interpreter_call((uint32_t)JALR, 0);
#else
    static constexpr uint32_t precomp_instr_size = sizeof(precomp_instr);
    uint32_t diff = (uint32_t)(&g_recomp.dst->local_addr) - (uint32_t)(g_recomp.dst);
    uint32_t diff_need = (uint32_t)(&g_recomp.dst->reg_cache_infos.need_map) - (uint32_t)(g_recomp.dst);
    uint32_t diff_wrap = (uint32_t)(&g_recomp.dst->reg_cache_infos.jump_wrapper) - (uint32_t)(g_recomp.dst);

    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)JALR, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.r.rs);
    mov_memoffs32_eax((uint32_t *)&g_r4300.local_rs);

    dynarec_emit_delay_slot();

    mov_m32_imm32((uint32_t *)(g_recomp.dst - 1)->f.r.rd, g_recomp.dst->addr + 4);
    if ((g_recomp.dst->addr + 4) & 0x80000000)
        mov_m32_imm32(((uint32_t *)(g_recomp.dst - 1)->f.r.rd) + 1, 0xFFFFFFFF);
    else
        mov_m32_imm32(((uint32_t *)(g_recomp.dst - 1)->f.r.rd) + 1, 0);

    mov_eax_memoffs32((uint32_t *)&g_r4300.local_rs);
    mov_memoffs32_eax((uint32_t *)&g_r4300.last_addr);

    dynarec_emit_check_interrupt_reg();

    mov_eax_memoffs32((uint32_t *)&g_r4300.local_rs);
    mov_reg32_reg32(EBX, EAX);
    and_eax_imm32(0xFFFFF000);
    cmp_eax_imm32(g_recomp.dst_block->start & 0xFFFFF000);
    je_rj(0);
    const int32_t in_block = g_dynarec.assembler.code_length - 1;

    mov_m32_reg32(&g_r4300.jump_to_address, EBX);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));
    mov_reg32_imm32(EAX, (uint32_t)jump_to_func);
    call_reg32(EAX);

    rj_patch(in_block);

    mov_reg32_reg32(EAX, EBX);
    sub_eax_imm32(g_recomp.dst_block->start);
    shr_reg32_imm8(EAX, 2);
    mul_m32((uint32_t *)(&precomp_instr_size));

    cmp_preg32pimm32_imm8(EAX, (uint32_t)(g_recomp.dst_block->block) + diff_need, 1);
    jne_rj(7);

    add_eax_imm32((uint32_t)(g_recomp.dst_block->block) + diff_wrap); // 5
    jmp_reg32(EAX);                                          // 2

    mov_reg32_preg32pimm32(EAX, EAX, (uint32_t)(g_recomp.dst_block->block) + diff);
    add_reg32_m32(EAX, (uint32_t *)(&g_recomp.dst_block->code));

    jmp_reg32(EAX);
#endif
}

void dynarec_emit_syscall()
{
#ifdef INTERPRET_SYSCALL
    dynarec_emit_interpreter_call((uint32_t)SYSCALL, 0);
#else
    free_all_registers();
    simplify_access();
    mov_m32_imm32(&core_Cause, 8 << 2);
    dynarec_emit_interpreter_call((uint32_t)exception_general, 0);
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
    dynarec_emit_interpreter_call((uint32_t)MFHI, 0);
#else
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t hi1 = allocate_64_register1((uint32_t *)&g_r4300.hi);
    int32_t hi2 = allocate_64_register2((uint32_t *)&g_r4300.hi);

    mov_reg32_reg32(rd1, hi1);
    mov_reg32_reg32(rd2, hi2);
#endif
}

void dynarec_emit_mthi()
{
#ifdef INTERPRET_MTHI
    dynarec_emit_interpreter_call((uint32_t)MTHI, 0);
#else
    int32_t hi1 = allocate_64_register1_w((uint32_t *)&g_r4300.hi);
    int32_t hi2 = allocate_64_register2_w((uint32_t *)&g_r4300.hi);
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);

    mov_reg32_reg32(hi1, rs1);
    mov_reg32_reg32(hi2, rs2);
#endif
}

void dynarec_emit_mflo()
{
#ifdef INTERPRET_MFLO
    dynarec_emit_interpreter_call((uint32_t)MFLO, 0);
#else
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t lo1 = allocate_64_register1((uint32_t *)&g_r4300.lo);
    int32_t lo2 = allocate_64_register2((uint32_t *)&g_r4300.lo);

    mov_reg32_reg32(rd1, lo1);
    mov_reg32_reg32(rd2, lo2);
#endif
}

void dynarec_emit_mtlo()
{
#ifdef INTERPRET_MTLO
    dynarec_emit_interpreter_call((uint32_t)MTLO, 0);
#else
    int32_t lo1 = allocate_64_register1_w((uint32_t *)&g_r4300.lo);
    int32_t lo2 = allocate_64_register2_w((uint32_t *)&g_r4300.lo);
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);

    mov_reg32_reg32(lo1, rs1);
    mov_reg32_reg32(lo2, rs2);
#endif
}

void dynarec_emit_dsllv()
{
#ifdef INTERPRET_DSLLV
    dynarec_emit_interpreter_call((uint32_t)DSLLV, 0);
#else
    int32_t rt1, rt2, rd1, rd2;
    allocate_register_manually(ECX, (uint32_t *)g_recomp.dst->f.r.rs);

    rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rd1 != ECX && rd2 != ECX)
    {
        mov_reg32_reg32(rd1, rt1);
        mov_reg32_reg32(rd2, rt2);
        shld_reg32_reg32_cl(rd2, rd1);
        shl_reg32_cl(rd1);
        test_reg32_imm32(ECX, 0x20);
        je_rj(4);
        mov_reg32_reg32(rd2, rd1); // 2
        xor_reg32_reg32(rd1, rd1); // 2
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
        je_rj(4);
        mov_reg32_reg32(temp2, temp1); // 2
        xor_reg32_reg32(temp1, temp1); // 2

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void dynarec_emit_dsrlv()
{
#ifdef INTERPRET_DSRLV
    dynarec_emit_interpreter_call((uint32_t)DSRLV, 0);
#else
    int32_t rt1, rt2, rd1, rd2;
    allocate_register_manually(ECX, (uint32_t *)g_recomp.dst->f.r.rs);

    rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rd1 != ECX && rd2 != ECX)
    {
        mov_reg32_reg32(rd1, rt1);
        mov_reg32_reg32(rd2, rt2);
        shrd_reg32_reg32_cl(rd1, rd2);
        shr_reg32_cl(rd2);
        test_reg32_imm32(ECX, 0x20);
        je_rj(4);
        mov_reg32_reg32(rd1, rd2); // 2
        xor_reg32_reg32(rd2, rd2); // 2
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
        je_rj(4);
        mov_reg32_reg32(temp1, temp2); // 2
        xor_reg32_reg32(temp2, temp2); // 2

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void dynarec_emit_dsrav()
{
#ifdef INTERPRET_DSRAV
    dynarec_emit_interpreter_call((uint32_t)DSRAV, 0);
#else
    int32_t rt1, rt2, rd1, rd2;
    allocate_register_manually(ECX, (uint32_t *)g_recomp.dst->f.r.rs);

    rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rd1 != ECX && rd2 != ECX)
    {
        mov_reg32_reg32(rd1, rt1);
        mov_reg32_reg32(rd2, rt2);
        shrd_reg32_reg32_cl(rd1, rd2);
        sar_reg32_cl(rd2);
        test_reg32_imm32(ECX, 0x20);
        je_rj(5);
        mov_reg32_reg32(rd1, rd2); // 2
        sar_reg32_imm8(rd2, 31);   // 3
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
        je_rj(5);
        mov_reg32_reg32(temp1, temp2); // 2
        sar_reg32_imm8(temp2, 31);     // 3

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void dynarec_emit_mult()
{
#ifdef INTERPRET_MULT
    dynarec_emit_interpreter_call((uint32_t)MULT, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uint32_t *)&g_r4300.lo, 0);
    allocate_register_manually_w(EDX, (uint32_t *)&g_r4300.hi, 0);
    rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    mov_reg32_reg32(EAX, rs);
    imul_reg32(rt);
#endif
}

void dynarec_emit_multu()
{
#ifdef INTERPRET_MULTU
    dynarec_emit_interpreter_call((uint32_t)MULTU, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uint32_t *)&g_r4300.lo, 0);
    allocate_register_manually_w(EDX, (uint32_t *)&g_r4300.hi, 0);
    rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    mov_reg32_reg32(EAX, rs);
    mul_reg32(rt);
#endif
}

void dynarec_emit_div()
{
#ifdef INTERPRET_DIV
    dynarec_emit_interpreter_call((uint32_t)DIV, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uint32_t *)&g_r4300.lo, 0);
    allocate_register_manually_w(EDX, (uint32_t *)&g_r4300.hi, 0);
    rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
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
    dynarec_emit_interpreter_call((uint32_t)DIVU, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uint32_t *)&g_r4300.lo, 0);
    allocate_register_manually_w(EDX, (uint32_t *)&g_r4300.hi, 0);
    rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    cmp_reg32_imm32(rt, 0);
    je_rj((rs == EAX ? 0 : 2) + 2 + 2);
    mov_reg32_reg32(EAX, rs);  // 0 or 2
    xor_reg32_reg32(EDX, EDX); // 2
    div_reg32(rt);             // 2
#endif
}

void dynarec_emit_dmult()
{
    dynarec_emit_interpreter_call((uint32_t)DMULT, 0);
}

void dynarec_emit_dmultu()
{
#ifdef INTERPRET_DMULTU
    dynarec_emit_interpreter_call((uint32_t)DMULTU, 0);
#else
    free_all_registers();
    simplify_access();

    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.r.rs);
    mul_m32((uint32_t *)g_recomp.dst->f.r.rt); // EDX:EAX = temp1
    mov_memoffs32_eax((uint32_t *)(&g_r4300.lo));

    mov_reg32_reg32(EBX, EDX); // EBX = temp1>>32
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.r.rs);
    mul_m32((uint32_t *)(g_recomp.dst->f.r.rt) + 1);
    add_reg32_reg32(EBX, EAX);
    adc_reg32_imm32(EDX, 0);
    mov_reg32_reg32(ECX, EDX); // ECX:EBX = temp2

    mov_eax_memoffs32((uint32_t *)(g_recomp.dst->f.r.rs) + 1);
    mul_m32((uint32_t *)g_recomp.dst->f.r.rt); // EDX:EAX = temp3

    add_reg32_reg32(EBX, EAX);
    adc_reg32_imm32(ECX, 0); // ECX:EBX = result2
    mov_m32_reg32((uint32_t *)(&g_r4300.lo) + 1, EBX);

    mov_reg32_reg32(ESI, EDX); // ESI = temp3>>32
    mov_eax_memoffs32((uint32_t *)(g_recomp.dst->f.r.rs) + 1);
    mul_m32((uint32_t *)(g_recomp.dst->f.r.rt) + 1);
    add_reg32_reg32(EAX, ESI);
    adc_reg32_imm32(EDX, 0); // EDX:EAX = temp4

    add_reg32_reg32(EAX, ECX);
    adc_reg32_imm32(EDX, 0); // EDX:EAX = result3
    mov_memoffs32_eax((uint32_t *)(&g_r4300.hi));
    mov_m32_reg32((uint32_t *)(&g_r4300.hi) + 1, EDX);
#endif
}

void dynarec_emit_ddiv()
{
    dynarec_emit_interpreter_call((uint32_t)DDIV, 0);
}

void dynarec_emit_ddivu()
{
    dynarec_emit_interpreter_call((uint32_t)DDIVU, 0);
}

void dynarec_emit_add()
{
#ifdef INTERPRET_ADD
    dynarec_emit_interpreter_call((uint32_t)ADD, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt != rd && rs != rd)
    {
        mov_reg32_reg32(rd, rs);
        add_reg32_reg32(rd, rt);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs);
        add_reg32_reg32(temp, rt);
        mov_reg32_reg32(rd, temp);
    }
#endif
}

void dynarec_emit_addu()
{
#ifdef INTERPRET_ADDU
    dynarec_emit_interpreter_call((uint32_t)ADDU, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt != rd && rs != rd)
    {
        mov_reg32_reg32(rd, rs);
        add_reg32_reg32(rd, rt);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs);
        add_reg32_reg32(temp, rt);
        mov_reg32_reg32(rd, temp);
    }
#endif
}

void dynarec_emit_sub()
{
#ifdef INTERPRET_SUB
    dynarec_emit_interpreter_call((uint32_t)SUB, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt != rd && rs != rd)
    {
        mov_reg32_reg32(rd, rs);
        sub_reg32_reg32(rd, rt);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs);
        sub_reg32_reg32(temp, rt);
        mov_reg32_reg32(rd, temp);
    }
#endif
}

void dynarec_emit_subu()
{
#ifdef INTERPRET_SUBU
    dynarec_emit_interpreter_call((uint32_t)SUBU, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt != rd && rs != rd)
    {
        mov_reg32_reg32(rd, rs);
        sub_reg32_reg32(rd, rt);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs);
        sub_reg32_reg32(temp, rt);
        mov_reg32_reg32(rd, temp);
    }
#endif
}

void dynarec_emit_and()
{
#ifdef INTERPRET_AND
    dynarec_emit_interpreter_call((uint32_t)AND, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt1 != rd1 && rs1 != rd1)
    {
        mov_reg32_reg32(rd1, rs1);
        mov_reg32_reg32(rd2, rs2);
        and_reg32_reg32(rd1, rt1);
        and_reg32_reg32(rd2, rt2);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        and_reg32_reg32(temp, rt1);
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        and_reg32_reg32(temp, rt2);
        mov_reg32_reg32(rd2, temp);
    }
#endif
}

void dynarec_emit_or()
{
#ifdef INTERPRET_OR
    dynarec_emit_interpreter_call((uint32_t)OR, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt1 != rd1 && rs1 != rd1)
    {
        mov_reg32_reg32(rd1, rs1);
        mov_reg32_reg32(rd2, rs2);
        or_reg32_reg32(rd1, rt1);
        or_reg32_reg32(rd2, rt2);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        or_reg32_reg32(temp, rt1);
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        or_reg32_reg32(temp, rt2);
        mov_reg32_reg32(rd2, temp);
    }
#endif
}

void dynarec_emit_xor()
{
#ifdef INTERPRET_XOR
    dynarec_emit_interpreter_call((uint32_t)XOR, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt1 != rd1 && rs1 != rd1)
    {
        mov_reg32_reg32(rd1, rs1);
        mov_reg32_reg32(rd2, rs2);
        xor_reg32_reg32(rd1, rt1);
        xor_reg32_reg32(rd2, rt2);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        xor_reg32_reg32(temp, rt1);
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        xor_reg32_reg32(temp, rt2);
        mov_reg32_reg32(rd2, temp);
    }
#endif
}

void dynarec_emit_nor()
{
#ifdef INTERPRET_NOR
    dynarec_emit_interpreter_call((uint32_t)NOR, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt1 != rd1 && rs1 != rd1)
    {
        mov_reg32_reg32(rd1, rs1);
        mov_reg32_reg32(rd2, rs2);
        or_reg32_reg32(rd1, rt1);
        or_reg32_reg32(rd2, rt2);
        not_reg32(rd1);
        not_reg32(rd2);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        or_reg32_reg32(temp, rt1);
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        or_reg32_reg32(temp, rt2);
        mov_reg32_reg32(rd2, temp);
        not_reg32(rd1);
        not_reg32(rd2);
    }
#endif
}

void dynarec_emit_slt()
{
#ifdef INTERPRET_SLT
    dynarec_emit_interpreter_call((uint32_t)SLT, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    cmp_reg32_reg32(rs2, rt2);
    jl_rj(10);
    jne_rj(4);                 // 2
    cmp_reg32_reg32(rs1, rt1); // 2
    jl_rj(4);                  // 2
    xor_reg32_reg32(rd, rd);   // 2
    jmp_imm_short(5);          // 2
    mov_reg32_imm32(rd, 1);    // 5
#endif
}

void dynarec_emit_sltu()
{
#ifdef INTERPRET_SLTU
    dynarec_emit_interpreter_call((uint32_t)SLTU, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    cmp_reg32_reg32(rs2, rt2);
    jb_rj(10);
    jne_rj(4);                 // 2
    cmp_reg32_reg32(rs1, rt1); // 2
    jb_rj(4);                  // 2
    xor_reg32_reg32(rd, rd);   // 2
    jmp_imm_short(5);          // 2
    mov_reg32_imm32(rd, 1);    // 5
#endif
}

void dynarec_emit_dadd()
{
#ifdef INTERPRET_DADD
    dynarec_emit_interpreter_call((uint32_t)DADD, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt1 != rd1 && rs1 != rd1)
    {
        mov_reg32_reg32(rd1, rs1);
        mov_reg32_reg32(rd2, rs2);
        add_reg32_reg32(rd1, rt1);
        adc_reg32_reg32(rd2, rt2);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        add_reg32_reg32(temp, rt1);
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        adc_reg32_reg32(temp, rt2);
        mov_reg32_reg32(rd2, temp);
    }
#endif
}

void dynarec_emit_daddu()
{
#ifdef INTERPRET_DADDU
    dynarec_emit_interpreter_call((uint32_t)DADDU, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt1 != rd1 && rs1 != rd1)
    {
        mov_reg32_reg32(rd1, rs1);
        mov_reg32_reg32(rd2, rs2);
        add_reg32_reg32(rd1, rt1);
        adc_reg32_reg32(rd2, rt2);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        add_reg32_reg32(temp, rt1);
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        adc_reg32_reg32(temp, rt2);
        mov_reg32_reg32(rd2, temp);
    }
#endif
}

void dynarec_emit_dsub()
{
#ifdef INTERPRET_DSUB
    dynarec_emit_interpreter_call((uint32_t)DSUB, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt1 != rd1 && rs1 != rd1)
    {
        mov_reg32_reg32(rd1, rs1);
        mov_reg32_reg32(rd2, rs2);
        sub_reg32_reg32(rd1, rt1);
        sbb_reg32_reg32(rd2, rt2);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        sub_reg32_reg32(temp, rt1);
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        sbb_reg32_reg32(temp, rt2);
        mov_reg32_reg32(rd2, temp);
    }
#endif
}

void dynarec_emit_dsubu()
{
#ifdef INTERPRET_DSUBU
    dynarec_emit_interpreter_call((uint32_t)DSUBU, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt1 != rd1 && rs1 != rd1)
    {
        mov_reg32_reg32(rd1, rs1);
        mov_reg32_reg32(rd2, rs2);
        sub_reg32_reg32(rd1, rt1);
        sbb_reg32_reg32(rd2, rt2);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        sub_reg32_reg32(temp, rt1);
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        sbb_reg32_reg32(temp, rt2);
        mov_reg32_reg32(rd2, temp);
    }
#endif
}

void dynarec_emit_teq()
{
    dynarec_emit_interpreter_call((uint32_t)TEQ, 0);
}

void dynarec_emit_dsll()
{
#ifdef INTERPRET_DSLL
    dynarec_emit_interpreter_call((uint32_t)DSLL, 0);
#else
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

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
    dynarec_emit_interpreter_call((uint32_t)DSRL, 0);
#else
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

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
    dynarec_emit_interpreter_call((uint32_t)DSRA, 0);
#else
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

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
    dynarec_emit_interpreter_call((uint32_t)DSLL32, 0);
#else
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd2, rt1);
    shl_reg32_imm8(rd2, g_recomp.dst->f.r.sa);
    xor_reg32_reg32(rd1, rd1);
#endif
}

void dynarec_emit_dsrl32()
{
#ifdef INTERPRET_DSRL32
    dynarec_emit_interpreter_call((uint32_t)DSRL32, 0);
#else
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd1, rt2);
    shr_reg32_imm8(rd1, g_recomp.dst->f.r.sa);
    xor_reg32_reg32(rd2, rd2);
#endif
}

void dynarec_emit_dsra32()
{
#ifdef INTERPRET_DSRA32
    dynarec_emit_interpreter_call((uint32_t)DSRA32, 0);
#else
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt2);
    sar_reg32_imm8(rd, g_recomp.dst->f.r.sa);
#endif
}
