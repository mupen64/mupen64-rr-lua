/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/Ops.hpp>
#include <R4300/Dynarec/Codegen.hpp>

void dynarec_emit_tlbwi()
{
    dynarec_emit_interpreter_call((uint32_t)TLBWI, 0);
    /*g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    mov_m32_imm32((void *)(&PC), (uint32_t)(g_recomp.dst));
    mov_reg32_imm32(EAX, (uint32_t)(TLBWI));
    call_reg32(EAX);
    dynarec_emit_update_system(0);*/
}

void dynarec_emit_tlbp()
{
    dynarec_emit_interpreter_call((uint32_t)TLBP, 0);
    /*g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    mov_m32_imm32((void *)(&PC), (uint32_t)(g_recomp.dst));
    mov_reg32_imm32(EAX, (uint32_t)(TLBP));
    call_reg32(EAX);
    dynarec_emit_update_system(0);*/
}

void dynarec_emit_tlbr()
{
    dynarec_emit_interpreter_call((uint32_t)TLBR, 0);
    /*g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    mov_m32_imm32((void *)(&PC), (uint32_t)(g_recomp.dst));
    mov_reg32_imm32(EAX, (uint32_t)(TLBR));
    call_reg32(EAX);
    dynarec_emit_update_system(0);*/
}

void dynarec_emit_eret()
{
    dynarec_emit_interpreter_call((uint32_t)ERET, 1);
    /*g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    mov_m32_imm32((void *)(&PC), (uint32_t)(g_recomp.dst));
    dynarec_emit_update_system(0);
    mov_reg32_imm32(EAX, (uint32_t)(ERET));
    call_reg32(EAX);
    mov_reg32_imm32(EAX, (uint32_t)(jump_code));
    jmp_reg32(EAX);*/
}

void dynarec_emit_tlbwr()
{
    dynarec_emit_interpreter_call((uint32_t)TLBWR, 0);
}
