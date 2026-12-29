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

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using x86::gpd;

void emit_sll()
{
#ifdef INTERPRET_SLL
    emit_interpreter_call((uint32_t)R4300::SLL, 0);
#else
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    emit(Inst::kIdShl, gpd(rd), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
#endif
}

void emit_srl()
{
#ifdef INTERPRET_SRL
    emit_interpreter_call((uint32_t)R4300::SRL, 0);
#else
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    emit(Inst::kIdShr, gpd(rd), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
#endif
}

void emit_sra()
{
#ifdef INTERPRET_SRA
    emit_interpreter_call((uint32_t)R4300::SRA, 0);
#else
    int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt);
    emit(Inst::kIdSar, gpd(rd), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
#endif
}

void emit_sllv()
{
#ifdef INTERPRET_SLLV
    emit_interpreter_call((uint32_t)R4300::SLLV, 0);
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

void emit_srlv()
{
#ifdef INTERPRET_SRLV
    emit_interpreter_call((uint32_t)R4300::SRLV, 0);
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

void emit_srav()
{
#ifdef INTERPRET_SRAV
    emit_interpreter_call((uint32_t)R4300::SRAV, 0);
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

void emit_jr()
{
#ifdef INTERPRET_JR
    emit_interpreter_call((uint32_t)R4300::JR, 1);
#else
    static constexpr uint32_t precomp_instr_size = sizeof(R4300::precomp_instr);
    uint32_t diff = (uint32_t)(&g_recomp.dst->local_addr) - (uint32_t)(g_recomp.dst);
    uint32_t diff_need = (uint32_t)(&g_recomp.dst->reg_cache_infos.need_map) - (uint32_t)(g_recomp.dst);
    uint32_t diff_wrap = (uint32_t)(&g_recomp.dst->reg_cache_infos.jump_wrapper) - (uint32_t)(g_recomp.dst);

    if (!can_compile_jump())
    {
        emit_interpreter_call((uint32_t)R4300::JR, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.local_rs, 4), x86::eax);

    emit_delay_slot();

    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.local_rs, 4));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), x86::eax);

    emit_check_interrupt_reg();

    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.local_rs, 4));
    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFFF000));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(g_recomp.dst_block->start & 0xFFFFF000));
    const auto in_block = code_label();
    emit_short(Inst::kIdJe, in_block);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.jump_to_address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)R4300::jump_to_func);
    emit(Inst::kIdCall, x86::eax);

    bind(in_block);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdSub, x86::eax, static_cast<int32_t>(g_recomp.dst_block->start));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMul, state_mem(&precomp_instr_size, 4));

    emit(Inst::kIdCmp, x86::ptr(x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff_need), 1),
        1);
    const auto direct_jump = code_label();
    emit_short(Inst::kIdJne, direct_jump);

    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff_wrap));
    emit(Inst::kIdJmp, x86::eax);
    bind(direct_jump);

    emit(Inst::kIdMov, x86::eax,
        x86::ptr(x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff), 4));
    emit(Inst::kIdAdd, x86::eax, state_mem(&g_recomp.dst_block->code, 4));

    emit(Inst::kIdJmp, x86::eax);
#endif
}

void emit_jalr()
{
#ifdef INTERPRET_JALR
    emit_interpreter_call((uint32_t)R4300::JALR, 0);
#else
    static constexpr uint32_t precomp_instr_size = sizeof(R4300::precomp_instr);
    uint32_t diff = (uint32_t)(&g_recomp.dst->local_addr) - (uint32_t)(g_recomp.dst);
    uint32_t diff_need = (uint32_t)(&g_recomp.dst->reg_cache_infos.need_map) - (uint32_t)(g_recomp.dst);
    uint32_t diff_wrap = (uint32_t)(&g_recomp.dst->reg_cache_infos.jump_wrapper) - (uint32_t)(g_recomp.dst);

    if (!can_compile_jump())
    {
        emit_interpreter_call((uint32_t)R4300::JALR, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rs, 4));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.local_rs, 4), x86::eax);

    emit_delay_slot();

    emit(Inst::kIdMov, state_mem((uint32_t *)(g_recomp.dst - 1)->f.r.rd, 4), g_recomp.dst->addr + 4);
    if ((g_recomp.dst->addr + 4) & 0x80000000)
        emit(Inst::kIdMov, state_mem(((uint32_t *)(g_recomp.dst - 1)->f.r.rd) + 1, 4), 0xFFFFFFFF);
    else
        emit(Inst::kIdMov, state_mem(((uint32_t *)(g_recomp.dst - 1)->f.r.rd) + 1, 4), 0);

    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.local_rs, 4));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), x86::eax);

    emit_check_interrupt_reg();

    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.local_rs, 4));
    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFFF000));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(g_recomp.dst_block->start & 0xFFFFF000));
    const auto in_block = code_label();
    emit_short(Inst::kIdJe, in_block);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.jump_to_address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)R4300::jump_to_func);
    emit(Inst::kIdCall, x86::eax);

    bind(in_block);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdSub, x86::eax, static_cast<int32_t>(g_recomp.dst_block->start));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMul, state_mem(&precomp_instr_size, 4));

    emit(Inst::kIdCmp, x86::ptr(x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff_need), 1),
        1);
    const auto direct_jump = code_label();
    emit_short(Inst::kIdJne, direct_jump);

    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff_wrap));
    emit(Inst::kIdJmp, x86::eax);
    bind(direct_jump);

    emit(Inst::kIdMov, x86::eax,
        x86::ptr(x86::eax, static_cast<int32_t>((uint32_t)(g_recomp.dst_block->block) + diff), 4));
    emit(Inst::kIdAdd, x86::eax, state_mem(&g_recomp.dst_block->code, 4));

    emit(Inst::kIdJmp, x86::eax);
#endif
}

void emit_syscall()
{
#ifdef INTERPRET_SYSCALL
    emit_interpreter_call((uint32_t)R4300::SYSCALL, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, state_mem(&R4300::Cause(), 4), 8 << 2);
    emit_interpreter_call((uint32_t)Exception::exception_general, 0);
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
    emit_interpreter_call((uint32_t)R4300::MFHI, 0);
#else
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t hi1 = allocate_64_register1((uint32_t *)&R4300::g_state.hi);
    int32_t hi2 = allocate_64_register2((uint32_t *)&R4300::g_state.hi);

    mov_reg32_reg32(rd1, hi1);
    mov_reg32_reg32(rd2, hi2);
#endif
}

void emit_mthi()
{
#ifdef INTERPRET_MTHI
    emit_interpreter_call((uint32_t)R4300::MTHI, 0);
#else
    int32_t hi1 = allocate_64_register1_w((uint32_t *)&R4300::g_state.hi);
    int32_t hi2 = allocate_64_register2_w((uint32_t *)&R4300::g_state.hi);
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);

    mov_reg32_reg32(hi1, rs1);
    mov_reg32_reg32(hi2, rs2);
#endif
}

void emit_mflo()
{
#ifdef INTERPRET_MFLO
    emit_interpreter_call((uint32_t)R4300::MFLO, 0);
#else
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t lo1 = allocate_64_register1((uint32_t *)&R4300::g_state.lo);
    int32_t lo2 = allocate_64_register2((uint32_t *)&R4300::g_state.lo);

    mov_reg32_reg32(rd1, lo1);
    mov_reg32_reg32(rd2, lo2);
#endif
}

void emit_mtlo()
{
#ifdef INTERPRET_MTLO
    emit_interpreter_call((uint32_t)R4300::MTLO, 0);
#else
    int32_t lo1 = allocate_64_register1_w((uint32_t *)&R4300::g_state.lo);
    int32_t lo2 = allocate_64_register2_w((uint32_t *)&R4300::g_state.lo);
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);

    mov_reg32_reg32(lo1, rs1);
    mov_reg32_reg32(lo2, rs2);
#endif
}

void emit_dsllv()
{
#ifdef INTERPRET_DSLLV
    emit_interpreter_call((uint32_t)R4300::DSLLV, 0);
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
        const auto skip_upper_word = code_label();
        emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(rd2, rd1);
        emit(Inst::kIdXor, gpd(rd1), gpd(rd1));
        bind(skip_upper_word);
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
        const auto skip_upper_word = code_label();
        emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(temp2, temp1);
        emit(Inst::kIdXor, gpd(temp1), gpd(temp1));
        bind(skip_upper_word);

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void emit_dsrlv()
{
#ifdef INTERPRET_DSRLV
    emit_interpreter_call((uint32_t)R4300::DSRLV, 0);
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
        const auto skip_upper_word = code_label();
        emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(rd1, rd2);
        emit(Inst::kIdXor, gpd(rd2), gpd(rd2));
        bind(skip_upper_word);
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
        const auto skip_upper_word = code_label();
        emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(temp1, temp2);
        emit(Inst::kIdXor, gpd(temp2), gpd(temp2));
        bind(skip_upper_word);

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void emit_dsrav()
{
#ifdef INTERPRET_DSRAV
    emit_interpreter_call((uint32_t)R4300::DSRAV, 0);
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
        const auto skip_upper_word = code_label();
        emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(rd1, rd2);
        emit(Inst::kIdSar, gpd(rd2), 31);
        bind(skip_upper_word);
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
        const auto skip_upper_word = code_label();
        emit_short(Inst::kIdJe, skip_upper_word);
        mov_reg32_reg32(temp1, temp2);
        emit(Inst::kIdSar, gpd(temp2), 31);
        bind(skip_upper_word);

        mov_reg32_reg32(rd1, temp1);
        mov_reg32_reg32(rd2, temp2);
    }
#endif
}

void emit_mult()
{
#ifdef INTERPRET_MULT
    emit_interpreter_call((uint32_t)R4300::MULT, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uint32_t *)&R4300::g_state.lo, 0);
    allocate_register_manually_w(EDX, (uint32_t *)&R4300::g_state.hi, 0);
    rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    mov_reg32_reg32(EAX, rs);
    emit(Inst::kIdImul, gpd(rt));
#endif
}

void emit_multu()
{
#ifdef INTERPRET_MULTU
    emit_interpreter_call((uint32_t)R4300::MULTU, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uint32_t *)&R4300::g_state.lo, 0);
    allocate_register_manually_w(EDX, (uint32_t *)&R4300::g_state.hi, 0);
    rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    mov_reg32_reg32(EAX, rs);
    emit(Inst::kIdMul, gpd(rt));
#endif
}

void emit_div()
{
#ifdef INTERPRET_DIV
    emit_interpreter_call((uint32_t)R4300::DIV, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uint32_t *)&R4300::g_state.lo, 0);
    allocate_register_manually_w(EDX, (uint32_t *)&R4300::g_state.hi, 0);
    rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    emit(Inst::kIdCmp, gpd(rt), 0);
    je_rj((rs == EAX ? 0 : 2) + 1 + 2);
    mov_reg32_reg32(EAX, rs); // 0 or 2
    emit(Inst::kIdCdq);
    emit(Inst::kIdIdiv, gpd(rt));
#endif
}

void emit_divu()
{
#ifdef INTERPRET_DIVU
    emit_interpreter_call((uint32_t)R4300::DIVU, 0);
#else
    int32_t rs, rt;
    allocate_register_manually_w(EAX, (uint32_t *)&R4300::g_state.lo, 0);
    allocate_register_manually_w(EDX, (uint32_t *)&R4300::g_state.hi, 0);
    rs = allocate_register((uint32_t *)g_recomp.dst->f.r.rs);
    rt = allocate_register((uint32_t *)g_recomp.dst->f.r.rt);
    emit(Inst::kIdCmp, gpd(rt), 0);
    je_rj((rs == EAX ? 0 : 2) + 2 + 2);
    mov_reg32_reg32(EAX, rs); // 0 or 2
    emit(Inst::kIdXor, x86::edx, x86::edx);
    emit(Inst::kIdDiv, gpd(rt));
#endif
}

void emit_dmultu()
{
#ifdef INTERPRET_DMULTU
    emit_interpreter_call((uint32_t)R4300::DMULTU, 0);
#else
    free_all_registers();
    simplify_access();

    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rs, 4));
    emit(Inst::kIdMul, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4)); // EDX:EAX = temp1
    emit(Inst::kIdMov, state_mem(&R4300::g_state.lo, 4), x86::eax);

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
    emit(Inst::kIdMov, state_mem((uint32_t *)(&R4300::g_state.lo) + 1, 4), x86::ebx);

    mov_reg32_reg32(ESI, EDX); // ESI = temp3>>32
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.r.rs) + 1, 4));
    emit(Inst::kIdMul, state_mem((uint32_t *)(g_recomp.dst->f.r.rt) + 1, 4));
    emit(Inst::kIdAdd, x86::eax, x86::esi);
    emit(Inst::kIdAdc, x86::edx, 0); // EDX:EAX = temp4

    emit(Inst::kIdAdd, x86::eax, x86::ecx);
    emit(Inst::kIdAdc, x86::edx, 0); // EDX:EAX = result3
    emit(Inst::kIdMov, state_mem(&R4300::g_state.hi, 4), x86::eax);
    emit(Inst::kIdMov, state_mem((uint32_t *)(&R4300::g_state.hi) + 1, 4), x86::edx);
#endif
}

void emit_add()
{
#ifdef INTERPRET_ADD
    emit_interpreter_call((uint32_t)R4300::ADD, 0);
#else
    if (g_recomp.dst->f.r.rd == R4300::g_state.reg) return;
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

void emit_addu()
{
#ifdef INTERPRET_ADDU
    emit_interpreter_call((uint32_t)R4300::ADDU, 0);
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

void emit_sub()
{
#ifdef INTERPRET_SUB
    emit_interpreter_call((uint32_t)R4300::SUB, 0);
#else
    if (g_recomp.dst->f.r.rd == R4300::g_state.reg) return;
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

void emit_subu()
{
#ifdef INTERPRET_SUBU
    emit_interpreter_call((uint32_t)R4300::SUBU, 0);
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

void emit_and()
{
#ifdef INTERPRET_AND
    emit_interpreter_call((uint32_t)R4300::AND, 0);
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

void emit_or()
{
#ifdef INTERPRET_OR
    emit_interpreter_call((uint32_t)R4300::OR, 0);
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

void emit_xor()
{
#ifdef INTERPRET_XOR
    emit_interpreter_call((uint32_t)R4300::XOR, 0);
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

void emit_nor()
{
#ifdef INTERPRET_NOR
    emit_interpreter_call((uint32_t)R4300::NOR, 0);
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

void emit_slt()
{
#ifdef INTERPRET_SLT
    emit_interpreter_call((uint32_t)R4300::SLT, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    emit(Inst::kIdCmp, gpd(rs2), gpd(rt2));
    const auto less = code_label();
    const auto greater = code_label();
    const auto low_word_less = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJl, less);
    emit_short(Inst::kIdJne, greater);
    emit(Inst::kIdCmp, gpd(rs1), gpd(rt1));
    emit_short(Inst::kIdJl, low_word_less);
    bind(greater);
    emit(Inst::kIdXor, gpd(rd), gpd(rd));
    emit_short(Inst::kIdJmp, done);
    bind(less);
    bind(low_word_less);
    emit(Inst::kIdMov, gpd(rd), 1);
    bind(done);
#endif
}

void emit_sltu()
{
#ifdef INTERPRET_SLTU
    emit_interpreter_call((uint32_t)R4300::SLTU, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rs);
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    emit(Inst::kIdCmp, gpd(rs2), gpd(rt2));
    const auto less = code_label();
    const auto greater = code_label();
    const auto low_word_less = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJb, less);
    emit_short(Inst::kIdJne, greater);
    emit(Inst::kIdCmp, gpd(rs1), gpd(rt1));
    emit_short(Inst::kIdJb, low_word_less);
    bind(greater);
    emit(Inst::kIdXor, gpd(rd), gpd(rd));
    emit_short(Inst::kIdJmp, done);
    bind(less);
    bind(low_word_less);
    emit(Inst::kIdMov, gpd(rd), 1);
    bind(done);
#endif
}

void emit_dadd()
{
#ifdef INTERPRET_DADD
    emit_interpreter_call((uint32_t)R4300::DADD, 0);
#else
    if (g_recomp.dst->f.r.rd == R4300::g_state.reg) return;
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

void emit_daddu()
{
#ifdef INTERPRET_DADDU
    emit_interpreter_call((uint32_t)R4300::DADDU, 0);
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

void emit_dsub()
{
#ifdef INTERPRET_DSUB
    emit_interpreter_call((uint32_t)R4300::DSUB, 0);
#else
    if (g_recomp.dst->f.r.rd == R4300::g_state.reg) return;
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

void emit_dsubu()
{
#ifdef INTERPRET_DSUBU
    emit_interpreter_call((uint32_t)R4300::DSUBU, 0);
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

void emit_dsll()
{
#ifdef INTERPRET_DSLL
    emit_interpreter_call((uint32_t)R4300::DSLL, 0);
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

void emit_dsrl()
{
#ifdef INTERPRET_DSRL
    emit_interpreter_call((uint32_t)R4300::DSRL, 0);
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

void emit_dsra()
{
#ifdef INTERPRET_DSRA
    emit_interpreter_call((uint32_t)R4300::DSRA, 0);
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

void emit_dsll32()
{
#ifdef INTERPRET_DSLL32
    emit_interpreter_call((uint32_t)R4300::DSLL32, 0);
#else
    int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd2, rt1);
    emit(Inst::kIdShl, gpd(rd2), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    emit(Inst::kIdXor, gpd(rd1), gpd(rd1));
#endif
}

void emit_dsrl32()
{
#ifdef INTERPRET_DSRL32
    emit_interpreter_call((uint32_t)R4300::DSRL32, 0);
#else
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.r.rd);
    int32_t rd2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd1, rt2);
    emit(Inst::kIdShr, gpd(rd1), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
    emit(Inst::kIdXor, gpd(rd2), gpd(rd2));
#endif
}

void emit_dsra32()
{
#ifdef INTERPRET_DSRA32
    emit_interpreter_call((uint32_t)R4300::DSRA32, 0);
#else
    int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.r.rt);
    int32_t rd = allocate_register_w((uint32_t *)g_recomp.dst->f.r.rd);

    mov_reg32_reg32(rd, rt2);
    emit(Inst::kIdSar, gpd(rd), static_cast<unsigned char>(g_recomp.dst->f.r.sa));
#endif
}
} // namespace Core::Dynarec
