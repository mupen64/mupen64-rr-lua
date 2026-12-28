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

namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using dynarec::emit;
using dynarec::state_mem;
using x86::gpd;

void dynarec_emit_sll()
{
#ifdef INTERPRET_SLL
    dynarec_emit_interpreter_call((uint32_t)SLL, 0);
#else
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    emit(Inst::kIdShl, gpd(rd), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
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
    emit(Inst::kIdShr, gpd(rd), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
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
    emit(Inst::kIdSar, gpd(rd), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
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
        emit(Inst::kIdShl, gpd(rd), x86::cl);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rt);
        emit(Inst::kIdShl, gpd(temp), x86::cl);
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
        emit(Inst::kIdShr, gpd(rd), x86::cl);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rt);
        emit(Inst::kIdShr, gpd(temp), x86::cl);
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
        emit(Inst::kIdSar, gpd(rd), x86::cl);
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rt);
        emit(Inst::kIdSar, gpd(temp), x86::cl);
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

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uint32_t)JR, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdMov, state_mem(&g_r4300.local_rs, 4), x86::eax);

    dynarec_emit_delay_slot();

    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.local_rs, 4));
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), x86::eax);

    dynarec_emit_check_interrupt_reg();

    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.local_rs, 4));
    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFFF000));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(g_recomp.dst_block->start & 0xFFFFF000));
    const auto in_block = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, in_block);

    emit(Inst::kIdMov, state_mem(&g_r4300.jump_to_address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)jump_to_func);
    emit(Inst::kIdCall, x86::eax);

    dynarec::bind(in_block);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdSub, x86::eax, static_cast<int32_t>(g_recomp.dst_block->start));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMul, state_mem(&precomp_instr_size, 4));

    emit(Inst::kIdCmp, x86::ptr(x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff_need), 1),
        1);
    const auto direct_jump = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, direct_jump);

    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff_wrap));
    emit(Inst::kIdJmp, x86::eax);
    dynarec::bind(direct_jump);

    emit(Inst::kIdMov, x86::eax,
        x86::ptr(x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff), 4));
    emit(Inst::kIdAdd, x86::eax, state_mem(&g_recomp.dst_block->code, 4));

    emit(Inst::kIdJmp, x86::eax);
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

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uint32_t)JALR, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rs, 4));
    emit(Inst::kIdMov, state_mem(&g_r4300.local_rs, 4), x86::eax);

    dynarec_emit_delay_slot();

    emit(Inst::kIdMov, state_mem((uint32_t *)(g_recomp.dst - 1)->f.r.rd, 4), g_recomp.dst->addr + 4);
    if ((g_recomp.dst->addr + 4) & 0x80000000)
        emit(Inst::kIdMov, state_mem(((uint32_t *)(g_recomp.dst - 1)->f.r.rd) + 1, 4), 0xFFFFFFFF);
    else
        emit(Inst::kIdMov, state_mem(((uint32_t *)(g_recomp.dst - 1)->f.r.rd) + 1, 4), 0);

    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.local_rs, 4));
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), x86::eax);

    dynarec_emit_check_interrupt_reg();

    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.local_rs, 4));
    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFFF000));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(g_recomp.dst_block->start & 0xFFFFF000));
    const auto in_block = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, in_block);

    emit(Inst::kIdMov, state_mem(&g_r4300.jump_to_address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)jump_to_func);
    emit(Inst::kIdCall, x86::eax);

    dynarec::bind(in_block);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdSub, x86::eax, static_cast<int32_t>(g_recomp.dst_block->start));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMul, state_mem(&precomp_instr_size, 4));

    emit(Inst::kIdCmp, x86::ptr(x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff_need), 1),
        1);
    const auto direct_jump = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, direct_jump);

    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff_wrap));
    emit(Inst::kIdJmp, x86::eax);
    dynarec::bind(direct_jump);

    emit(Inst::kIdMov, x86::eax,
        x86::ptr(x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff), 4));
    emit(Inst::kIdAdd, x86::eax, state_mem(&g_recomp.dst_block->code, 4));

    emit(Inst::kIdJmp, x86::eax);
#endif
}

void dynarec_emit_syscall()
{
#ifdef INTERPRET_SYSCALL
    dynarec_emit_interpreter_call((uint32_t)SYSCALL, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, state_mem(&core_Cause, 4), 8 << 2);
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
        emit(Inst::kIdShld, gpd(rd2), gpd(rd1), x86::cl);
        emit(Inst::kIdShl, gpd(rd1), x86::cl);
        emit(Inst::kIdTest, x86::ecx, 0x20);
        const auto skip_upper_word = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(rd2, rd1);
        emit(Inst::kIdXor, gpd(rd1), gpd(rd1));
        dynarec::bind(skip_upper_word);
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
        emit(Inst::kIdShld, gpd(temp2), gpd(temp1), x86::cl);
        emit(Inst::kIdShl, gpd(temp1), x86::cl);
        emit(Inst::kIdTest, x86::ecx, 0x20);
        const auto skip_upper_word = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(temp2, temp1);
        emit(Inst::kIdXor, gpd(temp1), gpd(temp1));
        dynarec::bind(skip_upper_word);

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
        emit(Inst::kIdShrd, gpd(rd1), gpd(rd2), x86::cl);
        emit(Inst::kIdShr, gpd(rd2), x86::cl);
        emit(Inst::kIdTest, x86::ecx, 0x20);
        const auto skip_upper_word = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(rd1, rd2);
        emit(Inst::kIdXor, gpd(rd2), gpd(rd2));
        dynarec::bind(skip_upper_word);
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
        emit(Inst::kIdShrd, gpd(temp1), gpd(temp2), x86::cl);
        emit(Inst::kIdShr, gpd(temp2), x86::cl);
        emit(Inst::kIdTest, x86::ecx, 0x20);
        const auto skip_upper_word = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(temp1, temp2);
        emit(Inst::kIdXor, gpd(temp2), gpd(temp2));
        dynarec::bind(skip_upper_word);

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
        emit(Inst::kIdShrd, gpd(rd1), gpd(rd2), x86::cl);
        emit(Inst::kIdSar, gpd(rd2), x86::cl);
        emit(Inst::kIdTest, x86::ecx, 0x20);
        const auto skip_upper_word = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(rd1, rd2);
        emit(Inst::kIdSar, gpd(rd2), 31);
        dynarec::bind(skip_upper_word);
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
        emit(Inst::kIdShrd, gpd(temp1), gpd(temp2), x86::cl);
        emit(Inst::kIdSar, gpd(temp2), x86::cl);
        emit(Inst::kIdTest, x86::ecx, 0x20);
        const auto skip_upper_word = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(temp1, temp2);
        emit(Inst::kIdSar, gpd(temp2), 31);
        dynarec::bind(skip_upper_word);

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
    emit(Inst::kIdImul, gpd(rt));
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
    emit(Inst::kIdMul, gpd(rt));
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
    emit(Inst::kIdCmp, gpd(rt), 0);
    je_rj((rs == EAX ? 0 : 2) + 1 + 2);
    mov_reg32_reg32(EAX, rs); // 0 or 2
    emit(Inst::kIdCdq);
    emit(Inst::kIdIdiv, gpd(rt));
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
    emit(Inst::kIdCmp, gpd(rt), 0);
    je_rj((rs == EAX ? 0 : 2) + 2 + 2);
    mov_reg32_reg32(EAX, rs); // 0 or 2
    emit(Inst::kIdXor, x86::edx, x86::edx);
    emit(Inst::kIdDiv, gpd(rt));
#endif
}

void dynarec_emit_dmultu()
{
#ifdef INTERPRET_DMULTU
    dynarec_emit_interpreter_call((uint32_t)DMULTU, 0);
#else
    free_all_registers();
    simplify_access();

    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rs, 4));
    emit(Inst::kIdMul, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4)); // EDX:EAX = temp1
    emit(Inst::kIdMov, state_mem(&g_r4300.lo, 4), x86::eax);

    mov_reg32_reg32(EBX, EDX); // EBX = temp1>>32
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rs, 4));
    emit(Inst::kIdMul, state_mem((uint32_t *)(g_recomp.dst->f.r.rt) + 1, 4));
    emit(Inst::kIdAdd, x86::ebx, x86::eax);
    emit(Inst::kIdAdc, x86::edx, 0);
    mov_reg32_reg32(ECX, EDX); // ECX:EBX = temp2

    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.r.rs) + 1, 4));
    emit(Inst::kIdMul, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4)); // EDX:EAX = temp3

    emit(Inst::kIdAdd, x86::ebx, x86::eax);
    emit(Inst::kIdAdc, x86::ecx, 0); // ECX:EBX = result2
    emit(Inst::kIdMov, state_mem((uint32_t *)(&g_r4300.lo) + 1, 4), x86::ebx);

    mov_reg32_reg32(ESI, EDX); // ESI = temp3>>32
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.r.rs) + 1, 4));
    emit(Inst::kIdMul, state_mem((uint32_t *)(g_recomp.dst->f.r.rt) + 1, 4));
    emit(Inst::kIdAdd, x86::eax, x86::esi);
    emit(Inst::kIdAdc, x86::edx, 0); // EDX:EAX = temp4

    emit(Inst::kIdAdd, x86::eax, x86::ecx);
    emit(Inst::kIdAdc, x86::edx, 0); // EDX:EAX = result3
    emit(Inst::kIdMov, state_mem(&g_r4300.hi, 4), x86::eax);
    emit(Inst::kIdMov, state_mem((uint32_t *)(&g_r4300.hi) + 1, 4), x86::edx);
#endif
}

void dynarec_emit_add()
{
#ifdef INTERPRET_ADD
    dynarec_emit_interpreter_call((uint32_t)ADD, 0);
#else
    if (g_recomp.dst->f.r.rd == g_r4300.reg) return;
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt != rd && rs != rd)
    {
        mov_reg32_reg32(rd, rs);
        emit(Inst::kIdAdd, gpd(rd), gpd(rt));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs);
        emit(Inst::kIdAdd, gpd(temp), gpd(rt));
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
        emit(Inst::kIdAdd, gpd(rd), gpd(rt));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs);
        emit(Inst::kIdAdd, gpd(temp), gpd(rt));
        mov_reg32_reg32(rd, temp);
    }
#endif
}

void dynarec_emit_sub()
{
#ifdef INTERPRET_SUB
    dynarec_emit_interpreter_call((uint32_t)SUB, 0);
#else
    if (g_recomp.dst->f.r.rd == g_r4300.reg) return;
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    if (rt != rd && rs != rd)
    {
        mov_reg32_reg32(rd, rs);
        emit(Inst::kIdSub, gpd(rd), gpd(rt));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs);
        emit(Inst::kIdSub, gpd(temp), gpd(rt));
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
        emit(Inst::kIdSub, gpd(rd), gpd(rt));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs);
        emit(Inst::kIdSub, gpd(temp), gpd(rt));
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
        emit(Inst::kIdAnd, gpd(rd1), gpd(rt1));
        emit(Inst::kIdAnd, gpd(rd2), gpd(rt2));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        emit(Inst::kIdAnd, gpd(temp), gpd(rt1));
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        emit(Inst::kIdAnd, gpd(temp), gpd(rt2));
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
        emit(Inst::kIdOr, gpd(rd1), gpd(rt1));
        emit(Inst::kIdOr, gpd(rd2), gpd(rt2));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        emit(Inst::kIdOr, gpd(temp), gpd(rt1));
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        emit(Inst::kIdOr, gpd(temp), gpd(rt2));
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
        emit(Inst::kIdXor, gpd(rd1), gpd(rt1));
        emit(Inst::kIdXor, gpd(rd2), gpd(rt2));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        emit(Inst::kIdXor, gpd(temp), gpd(rt1));
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        emit(Inst::kIdXor, gpd(temp), gpd(rt2));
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
        emit(Inst::kIdOr, gpd(rd1), gpd(rt1));
        emit(Inst::kIdOr, gpd(rd2), gpd(rt2));
        emit(Inst::kIdNot, gpd(rd1));
        emit(Inst::kIdNot, gpd(rd2));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        emit(Inst::kIdOr, gpd(temp), gpd(rt1));
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        emit(Inst::kIdOr, gpd(temp), gpd(rt2));
        mov_reg32_reg32(rd2, temp);
        emit(Inst::kIdNot, gpd(rd1));
        emit(Inst::kIdNot, gpd(rd2));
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

    emit(Inst::kIdCmp, gpd(rs2), gpd(rt2));
    const auto less = dynarec::code_label();
    const auto greater = dynarec::code_label();
    const auto low_word_less = dynarec::code_label();
    const auto done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJl, less);
    dynarec::emit_short(Inst::kIdJne, greater);
    emit(Inst::kIdCmp, gpd(rs1), gpd(rt1));
    dynarec::emit_short(Inst::kIdJl, low_word_less);
    dynarec::bind(greater);
    emit(Inst::kIdXor, gpd(rd), gpd(rd));
    dynarec::emit_short(Inst::kIdJmp, done);
    dynarec::bind(less);
    dynarec::bind(low_word_less);
    emit(Inst::kIdMov, gpd(rd), 1);
    dynarec::bind(done);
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

    emit(Inst::kIdCmp, gpd(rs2), gpd(rt2));
    const auto less = dynarec::code_label();
    const auto greater = dynarec::code_label();
    const auto low_word_less = dynarec::code_label();
    const auto done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJb, less);
    dynarec::emit_short(Inst::kIdJne, greater);
    emit(Inst::kIdCmp, gpd(rs1), gpd(rt1));
    dynarec::emit_short(Inst::kIdJb, low_word_less);
    dynarec::bind(greater);
    emit(Inst::kIdXor, gpd(rd), gpd(rd));
    dynarec::emit_short(Inst::kIdJmp, done);
    dynarec::bind(less);
    dynarec::bind(low_word_less);
    emit(Inst::kIdMov, gpd(rd), 1);
    dynarec::bind(done);
#endif
}

void dynarec_emit_dadd()
{
#ifdef INTERPRET_DADD
    dynarec_emit_interpreter_call((uint32_t)DADD, 0);
#else
    if (g_recomp.dst->f.r.rd == g_r4300.reg) return;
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
        emit(Inst::kIdAdd, gpd(rd1), gpd(rt1));
        emit(Inst::kIdAdc, gpd(rd2), gpd(rt2));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        emit(Inst::kIdAdd, gpd(temp), gpd(rt1));
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        emit(Inst::kIdAdc, gpd(temp), gpd(rt2));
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
        emit(Inst::kIdAdd, gpd(rd1), gpd(rt1));
        emit(Inst::kIdAdc, gpd(rd2), gpd(rt2));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        emit(Inst::kIdAdd, gpd(temp), gpd(rt1));
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        emit(Inst::kIdAdc, gpd(temp), gpd(rt2));
        mov_reg32_reg32(rd2, temp);
    }
#endif
}

void dynarec_emit_dsub()
{
#ifdef INTERPRET_DSUB
    dynarec_emit_interpreter_call((uint32_t)DSUB, 0);
#else
    if (g_recomp.dst->f.r.rd == g_r4300.reg) return;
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
        emit(Inst::kIdSub, gpd(rd1), gpd(rt1));
        emit(Inst::kIdSbb, gpd(rd2), gpd(rt2));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        emit(Inst::kIdSub, gpd(temp), gpd(rt1));
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        emit(Inst::kIdSbb, gpd(temp), gpd(rt2));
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
        emit(Inst::kIdSub, gpd(rd1), gpd(rt1));
        emit(Inst::kIdSbb, gpd(rd2), gpd(rt2));
    }
    else
    {
        int32_t temp = lru_register();
        free_register(temp);
        mov_reg32_reg32(temp, rs1);
        emit(Inst::kIdSub, gpd(temp), gpd(rt1));
        mov_reg32_reg32(rd1, temp);
        mov_reg32_reg32(temp, rs2);
        emit(Inst::kIdSbb, gpd(temp), gpd(rt2));
        mov_reg32_reg32(rd2, temp);
    }
#endif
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
    emit(Inst::kIdShld, gpd(rd2), gpd(rd1), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    emit(Inst::kIdShl, gpd(rd1), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    if (g_recomp.dst->f.r.sa & 0x20)
    {
        mov_reg32_reg32(rd2, rd1);
        emit(Inst::kIdXor, gpd(rd1), gpd(rd1));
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
    emit(Inst::kIdShrd, gpd(rd1), gpd(rd2), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    emit(Inst::kIdShr, gpd(rd2), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    if (g_recomp.dst->f.r.sa & 0x20)
    {
        mov_reg32_reg32(rd1, rd2);
        emit(Inst::kIdXor, gpd(rd2), gpd(rd2));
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
    emit(Inst::kIdShrd, gpd(rd1), gpd(rd2), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    emit(Inst::kIdSar, gpd(rd2), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    if (g_recomp.dst->f.r.sa & 0x20)
    {
        mov_reg32_reg32(rd1, rd2);
        emit(Inst::kIdSar, gpd(rd2), 31);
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
    emit(Inst::kIdShl, gpd(rd2), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    emit(Inst::kIdXor, gpd(rd1), gpd(rd1));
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
    emit(Inst::kIdShr, gpd(rd1), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    emit(Inst::kIdXor, gpd(rd2), gpd(rd2));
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
    emit(Inst::kIdSar, gpd(rd), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
#endif
}
