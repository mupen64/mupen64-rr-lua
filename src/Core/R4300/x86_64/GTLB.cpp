/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/Ops.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <cstdint>

void dynarec_emit_tlbwi()
{
    dynarec_emit_interpreter_call((uintptr_t)TLBWI, 0);
    /*g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    mov_m64_imm64((void *)(&PC), (uintptr_t)(g_recomp.dst));
    mov_reg64_imm64(EAX, (uintptr_t)(TLBWI));
    call_reg64(EAX);
    dynarec_emit_update_system(0);*/
}

void dynarec_emit_tlbp()
{
    dynarec_emit_interpreter_call((uintptr_t)TLBP, 0);
    /*g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    mov_m64_imm64((void *)(&PC), (uintptr_t)(g_recomp.dst));
    mov_reg64_imm64(EAX, (uintptr_t)(TLBP));
    call_reg64(EAX);
    dynarec_emit_update_system(0);*/
}

void dynarec_emit_tlbr()
{
    dynarec_emit_interpreter_call((uintptr_t)TLBR, 0);
    /*g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    mov_m64_imm64((void *)(&PC), (uintptr_t)(g_recomp.dst));
    mov_reg64_imm64(EAX, (uintptr_t)(TLBR));
    call_reg64(EAX);
    dynarec_emit_update_system(0);*/
}

void dynarec_emit_eret()
{
    dynarec_emit_interpreter_call((uintptr_t)ERET, 1);
    /*g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    mov_m64_imm64((void *)(&PC), (uintptr_t)(g_recomp.dst));
    dynarec_emit_update_system(0);
    mov_reg64_imm64(EAX, (uintptr_t)(ERET));
    call_reg64(EAX);
    mov_reg64_imm64(EAX, (uintptr_t)(jump_code));
    jmp_reg32(EAX);*/
}

void dynarec_emit_tlbwr()
{
    dynarec_emit_interpreter_call((uintptr_t)TLBWR, 0);
}
