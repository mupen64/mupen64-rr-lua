/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86/Assemble.hpp>
#include <R4300/x86/RegCache.hpp>

namespace
{
struct CodegenInternal
{
    precomp_instr fake_instr{};
    uint32_t eax{};
    uint32_t ebx{};
    uint32_t ecx{};
    uint32_t edx{};
    uint32_t esp{};
    uint32_t ebp{};
    uint32_t esi{};
    uint32_t edi{};
};

CodegenInternal g_codegeni;
} // namespace

void dynarec_emit_not_compiled()
{
    free_all_registers();
    simplify_access();

    if (g_recomp.dst->addr == 0xa4000040)
    {
        mov_m32_reg32((uint32_t *)(&g_dynarec.runtime.return_address), ESP);
        sub_m32_imm32((uint32_t *)(&g_dynarec.runtime.return_address), 4);
    }
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst));
    mov_reg32_imm32(EAX, (uint32_t)NOTCOMPILED);
    call_reg32(EAX);
}

void dynarec_emit_link_subblock()
{
    free_all_registers();
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_debug()
{
    // free_all_registers();
    mov_m32_reg32((uint32_t *)&g_codegeni.eax, EAX);
    mov_m32_reg32((uint32_t *)&g_codegeni.ebx, EBX);
    mov_m32_reg32((uint32_t *)&g_codegeni.ecx, ECX);
    mov_m32_reg32((uint32_t *)&g_codegeni.edx, EDX);
    mov_m32_reg32((uint32_t *)&g_codegeni.esp, ESP);
    mov_m32_reg32((uint32_t *)&g_codegeni.ebp, EBP);
    mov_m32_reg32((uint32_t *)&g_codegeni.esi, ESI);
    mov_m32_reg32((uint32_t *)&g_codegeni.edi, EDI);

    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst));
    mov_m32_imm32((uint32_t *)(&g_r4300.vr_op), (uint32_t)(g_recomp.src));
    mov_reg32_imm32(EAX, (uint32_t)debug);
    call_reg32(EAX);

    mov_reg32_m32(EAX, (uint32_t *)&g_codegeni.eax);
    mov_reg32_m32(EBX, (uint32_t *)&g_codegeni.ebx);
    mov_reg32_m32(ECX, (uint32_t *)&g_codegeni.ecx);
    mov_reg32_m32(EDX, (uint32_t *)&g_codegeni.edx);
    mov_reg32_m32(ESP, (uint32_t *)&g_codegeni.esp);
    mov_reg32_m32(EBP, (uint32_t *)&g_codegeni.ebp);
    mov_reg32_m32(ESI, (uint32_t *)&g_codegeni.esi);
    mov_reg32_m32(EDI, (uint32_t *)&g_codegeni.edi);
}

void dynarec_emit_interpreter_call(uint32_t addr, int32_t jump)
{
    free_all_registers();
    simplify_access();
    if (jump) mov_m8_imm8(reinterpret_cast<unsigned char *>(&g_r4300.dynarec_interp), 1);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst));
    mov_reg32_imm32(EAX, addr);
    call_reg32(EAX);
    if (jump)
    {
        mov_m8_imm8(reinterpret_cast<unsigned char *>(&g_r4300.dynarec_interp), 0);
        mov_reg32_imm32(EAX, (uint32_t)dynarec_jump);
        call_reg32(EAX);
    }
}

void dynarec_emit_update_count(uint32_t addr)
{
    mov_reg32_imm32(EAX, addr);
    sub_reg32_m32(EAX, (uint32_t *)(&g_r4300.last_addr));
    shr_reg32_imm8(EAX, 1);
    add_m32_reg32((uint32_t *)(&core_Count), EAX);
}

void dynarec_emit_delay_slot()
{
    mov_m8_imm8(reinterpret_cast<unsigned char *>(&g_r4300.delay_slot), 1);
    dynarec_compile_delay_slot();

    free_all_registers();
    dynarec_emit_update_count(g_recomp.dst->addr + 4);

    mov_m8_imm8(reinterpret_cast<unsigned char *>(&g_r4300.delay_slot), 0);
}

void dynarec_emit_ni()
{
}

void dynarec_emit_reserved()
{
}

void dynarec_emit_fin_block()
{
    dynarec_emit_interpreter_call((uint32_t)FIN_BLOCK, 0);
}

void dynarec_emit_check_interrupt(uint32_t instr_structure)
{
    mov_eax_memoffs32((void *)(&g_r4300.next_interrupt));
    cmp_reg32_m32(EAX, (void *)&core_Count);
    ja_rj(17);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), instr_structure); // 10
    mov_reg32_imm32(EAX, (uint32_t)gen_interrupt);             // 5
    call_reg32(EAX);                                           // 2
}

void dynarec_emit_check_interrupt_out(uint32_t addr)
{
    mov_eax_memoffs32((void *)(&g_r4300.next_interrupt));
    cmp_reg32_m32(EAX, (void *)&core_Count);
    ja_rj(27);
    mov_m32_imm32((uint32_t *)(&g_codegeni.fake_instr.addr), addr);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(&g_codegeni.fake_instr));
    mov_reg32_imm32(EAX, (uint32_t)gen_interrupt);
    call_reg32(EAX);
}

void dynarec_emit_check_interrupt_reg() // addr is in EAX
{
    mov_reg32_m32(EBX, (void *)&g_r4300.next_interrupt);
    cmp_reg32_m32(EBX, (void *)&core_Count);
    ja_rj(22);
    mov_memoffs32_eax((uint32_t *)(&g_codegeni.fake_instr.addr));                 // 5
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(&g_codegeni.fake_instr)); // 10
    mov_reg32_imm32(EAX, (uint32_t)gen_interrupt);                     // 5
    call_reg32(EAX);                                                   // 2
}

void dynarec_emit_nop()
{
}

void dynarec_emit_j()
{
#ifdef INTERPRET_J
    dynarec_emit_interpreter_call((uint32_t)J, 1);
#else
    uint32_t naddr;

    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)J, 1);
        return;
    }

    dynarec_emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    mov_m32_imm32((void *)(&g_r4300.last_addr), naddr);
    dynarec_emit_check_interrupt((uint32_t)&g_r4300.actual->block[(naddr - g_r4300.actual->start) / 4]);
    jmp(naddr);
#endif
}

void dynarec_emit_j_out()
{
#ifdef INTERPRET_J_OUT
    dynarec_emit_interpreter_call((uint32_t)J_OUT, 1);
#else
    uint32_t naddr;

    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)J_OUT, 1);
        return;
    }

    dynarec_emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    mov_m32_imm32((void *)(&g_r4300.last_addr), naddr);
    dynarec_emit_check_interrupt_out(naddr);
    mov_m32_imm32(&g_r4300.jump_to_address, naddr);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));
    mov_reg32_imm32(EAX, (uint32_t)jump_to_func);
    call_reg32(EAX);
#endif
}

void dynarec_emit_j_idle()
{
#ifdef INTERPRET_J_IDLE
    dynarec_emit_interpreter_call((uint32_t)J_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)J_IDLE, 1);
        return;
    }

    mov_eax_memoffs32((uint32_t *)(&g_r4300.next_interrupt));
    sub_reg32_m32(EAX, (uint32_t *)(&core_Count));
    cmp_reg32_imm8(EAX, 3);
    jbe_rj(11);

    and_eax_imm32(0xFFFFFFFC);
    add_m32_reg32((uint32_t *)(&core_Count), EAX);

    dynarec_emit_j();
#endif
}

void dynarec_emit_jal()
{
#ifdef INTERPRET_JAL
    dynarec_emit_interpreter_call((uint32_t)JAL, 1);
#else
    uint32_t naddr;

    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)JAL, 1);
        return;
    }

    dynarec_emit_delay_slot();

    mov_m32_imm32((uint32_t *)(g_r4300.reg + 31), g_recomp.dst->addr + 4);
    if (((g_recomp.dst->addr + 4) & 0x80000000))
        mov_m32_imm32((uint32_t *)(&g_r4300.reg[31]) + 1, 0xFFFFFFFF);
    else
        mov_m32_imm32((uint32_t *)(&g_r4300.reg[31]) + 1, 0);

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    mov_m32_imm32((void *)(&g_r4300.last_addr), naddr);
    dynarec_emit_check_interrupt((uint32_t)&g_r4300.actual->block[(naddr - g_r4300.actual->start) / 4]);
    jmp(naddr);
#endif
}

void dynarec_emit_jal_out()
{
#ifdef INTERPRET_JAL_OUT
    dynarec_emit_interpreter_call((uint32_t)JAL_OUT, 1);
#else
    uint32_t naddr;

    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)JAL_OUT, 1);
        return;
    }

    dynarec_emit_delay_slot();

    mov_m32_imm32((uint32_t *)(g_r4300.reg + 31), g_recomp.dst->addr + 4);
    if (((g_recomp.dst->addr + 4) & 0x80000000))
        mov_m32_imm32((uint32_t *)(&g_r4300.reg[31]) + 1, 0xFFFFFFFF);
    else
        mov_m32_imm32((uint32_t *)(&g_r4300.reg[31]) + 1, 0);

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    mov_m32_imm32((void *)(&g_r4300.last_addr), naddr);
    dynarec_emit_check_interrupt_out(naddr);
    mov_m32_imm32(&g_r4300.jump_to_address, naddr);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));
    mov_reg32_imm32(EAX, (uint32_t)jump_to_func);
    call_reg32(EAX);
#endif
}

void dynarec_emit_jal_idle()
{
#ifdef INTERPRET_JAL_IDLE
    dynarec_emit_interpreter_call((uint32_t)JAL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)JAL_IDLE, 1);
        return;
    }

    mov_eax_memoffs32((uint32_t *)(&g_r4300.next_interrupt));
    sub_reg32_m32(EAX, (uint32_t *)(&core_Count));
    cmp_reg32_imm8(EAX, 3);
    jbe_rj(11);

    and_eax_imm32(0xFFFFFFFC);
    add_m32_reg32((uint32_t *)(&core_Count), EAX);

    dynarec_emit_jal();
#endif
}

void dynarec_emit_beq_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt_64bit = is64((uint32_t *)g_recomp.dst->f.i.rt);

    if (!rs_64bit && !rt_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.i.rt);

        cmp_reg32_reg32(rs, rt);
        jne_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else if (rs_64bit == -1)
    {
        int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
        int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);

        cmp_reg32_m32(rt1, (uint32_t *)g_recomp.dst->f.i.rs);
        jne_rj(20);
        cmp_reg32_m32(rt2, ((uint32_t *)g_recomp.dst->f.i.rs) + 1); // 6
        jne_rj(12);                                        // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                                 // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else if (rt_64bit == -1)
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_m32(rs1, (uint32_t *)g_recomp.dst->f.i.rt);
        jne_rj(20);
        cmp_reg32_m32(rs2, ((uint32_t *)g_recomp.dst->f.i.rt) + 1); // 6
        jne_rj(12);                                        // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                                 // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else
    {
        int32_t rs1, rs2, rt1, rt2;
        if (!rs_64bit)
        {
            rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
            rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);
            rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
            rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
        }
        else
        {
            rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
            rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
            rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
            rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);
        }
        cmp_reg32_reg32(rs1, rt1);
        jne_rj(16);
        cmp_reg32_reg32(rs2, rt2);                     // 2
        jne_rj(12);                                    // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
}

void dynarec_emit_branch_test()
{
    cmp_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0);
    je_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 1;
    mov_m32_imm32((void *)(&g_r4300.last_addr), g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + (g_recomp.dst - 1)->f.i.immediate));
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    rj_patch(skip);
    mov_m32_imm32((void *)(&g_r4300.last_addr), g_recomp.dst->addr + 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_beq()
{
#ifdef INTERPRET_BEQ
    dynarec_emit_interpreter_call((uint32_t)BEQ, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BEQ, 1);
        return;
    }

    dynarec_emit_beq_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_branch_test_out()
{
    cmp_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0);
    je_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 1;
    mov_m32_imm32((void *)(&g_r4300.last_addr), g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    dynarec_emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    mov_m32_imm32(&g_r4300.jump_to_address, g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));
    mov_reg32_imm32(EAX, (uint32_t)jump_to_func);
    call_reg32(EAX);

    rj_patch(skip);
    mov_m32_imm32((void *)(&g_r4300.last_addr), g_recomp.dst->addr + 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_beq_out()
{
#ifdef INTERPRET_BEQ_OUT
    dynarec_emit_interpreter_call((uint32_t)BEQ_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BEQ_OUT, 1);
        return;
    }

    dynarec_emit_beq_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_branch_test_idle()
{
    int32_t reg;

    reg = lru_register();
    free_register(reg);

    cmp_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0);
    je_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 1;

    mov_reg32_m32(reg, (uint32_t *)(&g_r4300.next_interrupt));
    sub_reg32_m32(reg, (uint32_t *)(&core_Count));
    cmp_reg32_imm8(reg, 3);
    jbe_rj(12);

    and_reg32_imm32(reg, 0xFFFFFFFC);              // 6
    add_m32_reg32((uint32_t *)(&core_Count), reg); // 6

    rj_patch(skip);
}

void dynarec_emit_beq_idle()
{
#ifdef INTERPRET_BEQ_IDLE
    dynarec_emit_interpreter_call((uint32_t)BEQ_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BEQ_IDLE, 1);
        return;
    }

    dynarec_emit_beq_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_beq();
#endif
}

void dynarec_emit_bne_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt_64bit = is64((uint32_t *)g_recomp.dst->f.i.rt);

    if (!rs_64bit && !rt_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.i.rt);

        cmp_reg32_reg32(rs, rt);
        je_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else if (rs_64bit == -1)
    {
        int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
        int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);

        cmp_reg32_m32(rt1, (uint32_t *)g_recomp.dst->f.i.rs);
        jne_rj(20);
        cmp_reg32_m32(rt2, ((uint32_t *)g_recomp.dst->f.i.rs) + 1); // 6
        jne_rj(12);                                        // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
        jmp_imm_short(10);                                 // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    }
    else if (rt_64bit == -1)
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_m32(rs1, (uint32_t *)g_recomp.dst->f.i.rt);
        jne_rj(20);
        cmp_reg32_m32(rs2, ((uint32_t *)g_recomp.dst->f.i.rt) + 1); // 6
        jne_rj(12);                                        // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
        jmp_imm_short(10);                                 // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    }
    else
    {
        int32_t rs1, rs2, rt1, rt2;
        if (!rs_64bit)
        {
            rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
            rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);
            rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
            rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
        }
        else
        {
            rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
            rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
            rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
            rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);
        }
        cmp_reg32_reg32(rs1, rt1);
        jne_rj(16);
        cmp_reg32_reg32(rs2, rt2);                     // 2
        jne_rj(12);                                    // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    }
}

void dynarec_emit_bne()
{
#ifdef INTERPRET_BNE
    dynarec_emit_interpreter_call((uint32_t)BNE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BNE, 1);
        return;
    }

    dynarec_emit_bne_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_bne_out()
{
#ifdef INTERPRET_BNE_OUT
    dynarec_emit_interpreter_call((uint32_t)BNE_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BNE_OUT, 1);
        return;
    }

    dynarec_emit_bne_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_bne_idle()
{
#ifdef INTERPRET_BNE_IDLE
    dynarec_emit_interpreter_call((uint32_t)BNE_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BNE_IDLE, 1);
        return;
    }

    dynarec_emit_bne_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bne();
#endif
}

void dynarec_emit_blez_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs, 0);
        jg_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else if (rs_64bit == -1)
    {
        cmp_m32_imm32(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 0);
        jg_rj(14);
        jne_rj(24);                                    // 2
        cmp_m32_imm32((uint32_t *)g_recomp.dst->f.i.rs, 0); // 10
        je_rj(12);                                     // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    }
    else
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs2, 0);
        jg_rj(10);
        jne_rj(20);                                    // 2
        cmp_reg32_imm32(rs1, 0);                       // 6
        je_rj(12);                                     // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    }
}

void dynarec_emit_blez()
{
#ifdef INTERPRET_BLEZ
    dynarec_emit_interpreter_call((uint32_t)BLEZ, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLEZ, 1);
        return;
    }

    dynarec_emit_blez_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_blez_out()
{
#ifdef INTERPRET_BLEZ_OUT
    dynarec_emit_interpreter_call((uint32_t)BLEZ_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLEZ_OUT, 1);
        return;
    }

    dynarec_emit_blez_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_blez_idle()
{
#ifdef INTERPRET_BLEZ_IDLE
    dynarec_emit_interpreter_call((uint32_t)BLEZ_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLEZ_IDLE, 1);
        return;
    }

    dynarec_emit_blez_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_blez();
#endif
}

void dynarec_emit_bgtz_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs, 0);
        jle_rj(12);
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
    }
    else if (rs_64bit == -1)
    {
        cmp_m32_imm32(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 0);
        jl_rj(14);
        jne_rj(24);                                    // 2
        cmp_m32_imm32((uint32_t *)g_recomp.dst->f.i.rs, 0); // 10
        jne_rj(12);                                    // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    }
    else
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        cmp_reg32_imm32(rs2, 0);
        jl_rj(10);
        jne_rj(20);                                    // 2
        cmp_reg32_imm32(rs1, 0);                       // 6
        jne_rj(12);                                    // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
        jmp_imm_short(10);                             // 2
        mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    }
}

void dynarec_emit_bgtz()
{
#ifdef INTERPRET_BGTZ
    dynarec_emit_interpreter_call((uint32_t)BGTZ, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGTZ, 1);
        return;
    }

    dynarec_emit_bgtz_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test();
#endif
}

void dynarec_emit_bgtz_out()
{
#ifdef INTERPRET_BGTZ_OUT
    dynarec_emit_interpreter_call((uint32_t)BGTZ_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGTZ_OUT, 1);
        return;
    }

    dynarec_emit_bgtz_test();
    dynarec_emit_delay_slot();
    dynarec_emit_branch_test_out();
#endif
}

void dynarec_emit_bgtz_idle()
{
#ifdef INTERPRET_BGTZ_IDLE
    dynarec_emit_interpreter_call((uint32_t)BGTZ_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGTZ_IDLE, 1);
        return;
    }

    dynarec_emit_bgtz_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bgtz();
#endif
}

void dynarec_emit_addi()
{
#ifdef INTERPRET_ADDI
    dynarec_emit_interpreter_call((uint32_t)ADDI, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    add_reg32_imm32(rt, (int32_t)g_recomp.dst->f.i.immediate);
#endif
}

void dynarec_emit_addiu()
{
#ifdef INTERPRET_ADDIU
    dynarec_emit_interpreter_call((uint32_t)ADDIU, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    add_reg32_imm32(rt, (int32_t)g_recomp.dst->f.i.immediate);
#endif
}

void dynarec_emit_slti()
{
#ifdef INTERPRET_SLTI
    dynarec_emit_interpreter_call((uint32_t)SLTI, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);
    int64_t imm = (int64_t)g_recomp.dst->f.i.immediate;

    cmp_reg32_imm32(rs2, (uint32_t)(imm >> 32));
    jl_rj(14);
    jne_rj(8);                           // 2
    cmp_reg32_imm32(rs1, (uint32_t)imm); // 6
    jl_rj(4);                            // 2
    xor_reg32_reg32(rt, rt);             // 2
    jmp_imm_short(5);                    // 2
    mov_reg32_imm32(rt, 1);              // 5
#endif
}

void dynarec_emit_sltiu()
{
#ifdef INTERPRET_SLTIU
    dynarec_emit_interpreter_call((uint32_t)SLTIU, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);
    int64_t imm = (int64_t)g_recomp.dst->f.i.immediate;

    cmp_reg32_imm32(rs2, (uint32_t)(imm >> 32));
    jb_rj(14);
    jne_rj(8);                           // 2
    cmp_reg32_imm32(rs1, (uint32_t)imm); // 6
    jb_rj(4);                            // 2
    xor_reg32_reg32(rt, rt);             // 2
    jmp_imm_short(5);                    // 2
    mov_reg32_imm32(rt, 1);              // 5
#endif
}

void dynarec_emit_andi()
{
#ifdef INTERPRET_ANDI
    dynarec_emit_interpreter_call((uint32_t)ANDI, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    and_reg32_imm32(rt, (uint16_t)g_recomp.dst->f.i.immediate);
#endif
}

void dynarec_emit_ori()
{
#ifdef INTERPRET_ORI
    dynarec_emit_interpreter_call((uint32_t)ORI, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    or_reg32_imm32(rt1, (uint16_t)g_recomp.dst->f.i.immediate);
#endif
}

void dynarec_emit_xori()
{
#ifdef INTERPRET_XORI
    dynarec_emit_interpreter_call((uint32_t)XORI, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    xor_reg32_imm32(rt1, (uint16_t)g_recomp.dst->f.i.immediate);
#endif
}

void dynarec_emit_lui()
{
#ifdef INTERPRET_LUI
    dynarec_emit_interpreter_call((uint32_t)LUI, 0);
#else
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_imm32(rt, (uint32_t)g_recomp.dst->f.i.immediate << 16);
#endif
}

void dynarec_emit_likely_branch_test()
{
    cmp_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0);
    je_near_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 4;
    dynarec_emit_delay_slot();
    mov_m32_imm32((void *)(&g_r4300.last_addr), g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + (g_recomp.dst - 1)->f.i.immediate));
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    dynarec_patch_local_je(skip, g_recomp.dst);
    dynarec_emit_update_count(g_recomp.dst->addr - 4);
    mov_m32_imm32((void *)(&g_r4300.last_addr), g_recomp.dst->addr + 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_beql()
{
#ifdef INTERPRET_BEQL
    dynarec_emit_interpreter_call((uint32_t)BEQL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BEQL, 1);
        return;
    }

    dynarec_emit_beq_test();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_likely_branch_test_out()
{
    cmp_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0);
    je_near_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 4;
    dynarec_emit_delay_slot();
    mov_m32_imm32((void *)(&g_r4300.last_addr), g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    dynarec_emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    mov_m32_imm32(&g_r4300.jump_to_address, g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));
    mov_reg32_imm32(EAX, (uint32_t)jump_to_func);
    call_reg32(EAX);

    dynarec_patch_local_je(skip, g_recomp.dst);
    dynarec_emit_update_count(g_recomp.dst->addr - 4);
    mov_m32_imm32((void *)(&g_r4300.last_addr), g_recomp.dst->addr + 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_beql_out()
{
#ifdef INTERPRET_BEQL_OUT
    dynarec_emit_interpreter_call((uint32_t)BEQL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BEQL_OUT, 1);
        return;
    }

    dynarec_emit_beq_test();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_beql_idle()
{
#ifdef INTERPRET_BEQL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BEQL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BEQL_IDLE, 1);
        return;
    }

    dynarec_emit_beq_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_beql();
#endif
}

void dynarec_emit_bnel()
{
#ifdef INTERPRET_BNEL
    dynarec_emit_interpreter_call((uint32_t)BNEL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BNEL, 1);
        return;
    }

    dynarec_emit_bne_test();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_bnel_out()
{
#ifdef INTERPRET_BNEL_OUT
    dynarec_emit_interpreter_call((uint32_t)BNEL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BNEL_OUT, 1);
        return;
    }

    dynarec_emit_bne_test();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_bnel_idle()
{
#ifdef INTERPRET_BNEL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BNEL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BNEL_IDLE, 1);
        return;
    }

    dynarec_emit_bne_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bnel();
#endif
}

void dynarec_emit_blezl()
{
#ifdef INTERPRET_BLEZL
    dynarec_emit_interpreter_call((uint32_t)BLEZL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLEZL, 1);
        return;
    }

    dynarec_emit_blez_test();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_blezl_out()
{
#ifdef INTERPRET_BLEZL_OUT
    dynarec_emit_interpreter_call((uint32_t)BLEZL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLEZL_OUT, 1);
        return;
    }

    dynarec_emit_blez_test();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_blezl_idle()
{
#ifdef INTERPRET_BLEZL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BLEZL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BLEZL_IDLE, 1);
        return;
    }

    dynarec_emit_blez_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_blezl();
#endif
}

void dynarec_emit_bgtzl()
{
#ifdef INTERPRET_BGTZL
    dynarec_emit_interpreter_call((uint32_t)BGTZL, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGTZL, 1);
        return;
    }

    dynarec_emit_bgtz_test();
    free_all_registers();
    dynarec_emit_likely_branch_test();
#endif
}

void dynarec_emit_bgtzl_out()
{
#ifdef INTERPRET_BGTZL_OUT
    dynarec_emit_interpreter_call((uint32_t)BGTZL_OUT, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGTZL_OUT, 1);
        return;
    }

    dynarec_emit_bgtz_test();
    free_all_registers();
    dynarec_emit_likely_branch_test_out();
#endif
}

void dynarec_emit_bgtzl_idle()
{
#ifdef INTERPRET_BGTZL_IDLE
    dynarec_emit_interpreter_call((uint32_t)BGTZL_IDLE, 1);
#else
    if (((g_recomp.dst->addr & 0xFFF) == 0xFFC &&
            (g_recomp.dst->addr < 0x80000000 || g_recomp.dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        dynarec_emit_interpreter_call((uint32_t)BGTZL_IDLE, 1);
        return;
    }

    dynarec_emit_bgtz_test();
    dynarec_emit_branch_test_idle();
    dynarec_emit_bgtzl();
#endif
}

void dynarec_emit_daddi()
{
#ifdef INTERPRET_DADDI
    dynarec_emit_interpreter_call((uint32_t)DADDI, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    add_reg32_imm32(rt1, g_recomp.dst->f.i.immediate);
    adc_reg32_imm32(rt2, (int32_t)g_recomp.dst->f.i.immediate >> 31);
#endif
}

void dynarec_emit_daddiu()
{
#ifdef INTERPRET_DADDIU
    dynarec_emit_interpreter_call((uint32_t)DADDIU, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    add_reg32_imm32(rt1, g_recomp.dst->f.i.immediate);
    adc_reg32_imm32(rt2, (int32_t)g_recomp.dst->f.i.immediate >> 31);
#endif
}

void dynarec_emit_ldl()
{
    dynarec_emit_interpreter_call((uint32_t)LDL, 0);
}

void dynarec_emit_ldr()
{
    dynarec_emit_interpreter_call((uint32_t)LDR, 0);
}

void dynarec_emit_lb()
{
#ifdef INTERPRET_LB
    dynarec_emit_interpreter_call((uint32_t)LB, 0);
#else
    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmemb);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdramb);
    }
    je_rj(47);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));  // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                  // 6
    mov_m32_imm32((uint32_t *)(&g_r4300.rdword), (uint32_t)g_recomp.dst->f.i.rt); // 10
    shr_reg32_imm8(EBX, 16);                                             // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmemb);      // 7
    call_reg32(EBX);                                                     // 2
    movsx_reg32_m8(EAX, (unsigned char *)g_recomp.dst->f.i.rt);          // 7
    jmp_imm_short(16);                                                   // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                               // 6
    xor_reg8_imm8(BL, 3);                                         // 3
    movsx_reg32_8preg32pimm32(EAX, EBX, (uint32_t)g_r4300.rdram); // 7

    set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_lh()
{
#ifdef INTERPRET_LH
    dynarec_emit_interpreter_call((uint32_t)LH, 0);
#else
    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmemh);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdramh);
    }
    je_rj(47);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));  // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                  // 6
    mov_m32_imm32((uint32_t *)(&g_r4300.rdword), (uint32_t)g_recomp.dst->f.i.rt); // 10
    shr_reg32_imm8(EBX, 16);                                             // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmemh);      // 7
    call_reg32(EBX);                                                     // 2
    movsx_reg32_m16(EAX, (uint16_t *)g_recomp.dst->f.i.rt);              // 7
    jmp_imm_short(16);                                                   // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                                // 6
    xor_reg8_imm8(BL, 2);                                          // 3
    movsx_reg32_16preg32pimm32(EAX, EBX, (uint32_t)g_r4300.rdram); // 7

    set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_lwl()
{
    dynarec_emit_interpreter_call((uint32_t)LWL, 0);
}

void dynarec_emit_lw()
{
#ifdef INTERPRET_LW
    dynarec_emit_interpreter_call((uint32_t)LW, 0);
#else
    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmem);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdram);
    }
    je_rj(45);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));  // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                  // 6
    mov_m32_imm32((uint32_t *)(&g_r4300.rdword), (uint32_t)g_recomp.dst->f.i.rt); // 10
    shr_reg32_imm8(EBX, 16);                                             // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmem);       // 7
    call_reg32(EBX);                                                     // 2
    mov_eax_memoffs32((uint32_t *)(g_recomp.dst->f.i.rt));               // 5
    jmp_imm_short(12);                                                   // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                            // 6
    mov_reg32_preg32pimm32(EAX, EBX, (uint32_t)g_r4300.rdram); // 6

    set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_lbu()
{
#ifdef INTERPRET_LBU
    dynarec_emit_interpreter_call((uint32_t)LBU, 0);
#else
    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmemb);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdramb);
    }
    je_rj(46);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));  // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                  // 6
    mov_m32_imm32((uint32_t *)(&g_r4300.rdword), (uint32_t)g_recomp.dst->f.i.rt); // 10
    shr_reg32_imm8(EBX, 16);                                             // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmemb);      // 7
    call_reg32(EBX);                                                     // 2
    mov_reg32_m32(EAX, (uint32_t *)g_recomp.dst->f.i.rt);                // 6
    jmp_imm_short(15);                                                   // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                            // 6
    xor_reg8_imm8(BL, 3);                                      // 3
    mov_reg32_preg32pimm32(EAX, EBX, (uint32_t)g_r4300.rdram); // 6

    and_eax_imm32(0xFF);

    set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_lhu()
{
#ifdef INTERPRET_LHU
    dynarec_emit_interpreter_call((uint32_t)LHU, 0);
#else
    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmemh);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdramh);
    }
    je_rj(46);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));  // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                  // 6
    mov_m32_imm32((uint32_t *)(&g_r4300.rdword), (uint32_t)g_recomp.dst->f.i.rt); // 10
    shr_reg32_imm8(EBX, 16);                                             // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmemh);      // 7
    call_reg32(EBX);                                                     // 2
    mov_reg32_m32(EAX, (uint32_t *)g_recomp.dst->f.i.rt);                // 6
    jmp_imm_short(15);                                                   // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                            // 6
    xor_reg8_imm8(BL, 2);                                      // 3
    mov_reg32_preg32pimm32(EAX, EBX, (uint32_t)g_r4300.rdram); // 6

    and_eax_imm32(0xFFFF);

    set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_lwr()
{
    dynarec_emit_interpreter_call((uint32_t)LWR, 0);
}

void dynarec_emit_lwu()
{
#ifdef INTERPRET_LWU
    dynarec_emit_interpreter_call((uint32_t)LWU, 0);
#else
    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmem);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdram);
    }
    je_rj(45);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));  // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                  // 6
    mov_m32_imm32((uint32_t *)(&g_r4300.rdword), (uint32_t)g_recomp.dst->f.i.rt); // 10
    shr_reg32_imm8(EBX, 16);                                             // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmem);       // 7
    call_reg32(EBX);                                                     // 2
    mov_eax_memoffs32((uint32_t *)(g_recomp.dst->f.i.rt));               // 5
    jmp_imm_short(12);                                                   // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                            // 6
    mov_reg32_preg32pimm32(EAX, EBX, (uint32_t)g_r4300.rdram); // 6

    xor_reg32_reg32(EBX, EBX);

    set_64_register_state(EAX, EBX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_sb()
{
#ifdef INTERPRET_SB
    dynarec_emit_interpreter_call((uint32_t)SB, 0);
#else
    free_all_registers();
    simplify_access();
    mov_reg8_m8(CL, (unsigned char *)g_recomp.dst->f.i.rt);
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.writememb);
        cmp_reg32_imm32(EAX, (uint32_t)write_rdramb);
    }
    je_rj(41);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1)); // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);              // 6
    mov_m8_reg8((unsigned char *)(&g_r4300.byte), CL);               // 6
    shr_reg32_imm8(EBX, 16);                                         // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.writememb); // 7
    call_reg32(EBX);                                                 // 2
    mov_eax_memoffs32((uint32_t *)(&g_r4300.address));               // 5
    jmp_imm_short(17);                                               // 2

    mov_reg32_reg32(EAX, EBX);                               // 2
    and_reg32_imm32(EBX, 0x7FFFFF);                          // 6
    xor_reg8_imm8(BL, 3);                                    // 3
    mov_preg32pimm32_reg8(EBX, (uint32_t)g_r4300.rdram, CL); // 6

    mov_reg32_reg32(EBX, EAX);
    shr_reg32_imm8(EBX, 12);
    cmp_preg32pimm32_imm8(EBX, (uint32_t)g_r4300.invalid_code, 0);
    jne_rj(54);
    mov_reg32_reg32(ECX, EBX);                                                                   // 2
    shl_reg32_imm8(EBX, 2);                                                                      // 3
    mov_reg32_preg32pimm32(EBX, EBX, (uint32_t)g_r4300.blocks);                                  // 6
    mov_reg32_preg32pimm32(EBX, EBX, (int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual); // 6
    and_eax_imm32(0xFFF);                                                                        // 5
    shr_reg32_imm8(EAX, 2);                                                                      // 3
    mov_reg32_imm32(EDX, sizeof(precomp_instr));                                                 // 5
    mul_reg32(EDX);                                                                              // 2
    mov_reg32_preg32preg32pimm32(EAX, EAX, EBX, (int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst); // 7
    cmp_reg32_imm32(EAX, (uint32_t)NOTCOMPILED);                                                 // 6
    je_rj(7);                                                                                    // 2
    mov_preg32pimm32_imm8(ECX, (uint32_t)g_r4300.invalid_code, 1);                               // 7
#endif
}

void dynarec_emit_sh()
{
#ifdef INTERPRET_SH
    dynarec_emit_interpreter_call((uint32_t)SH, 0);
#else
    free_all_registers();
    simplify_access();
    mov_reg16_m16(CX, (uint16_t *)g_recomp.dst->f.i.rt);
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.writememh);
        cmp_reg32_imm32(EAX, (uint32_t)write_rdramh);
    }
    je_rj(42);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1)); // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);              // 6
    mov_m16_reg16((uint16_t *)(&g_r4300.hword), CX);                 // 7
    shr_reg32_imm8(EBX, 16);                                         // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.writememh); // 7
    call_reg32(EBX);                                                 // 2
    mov_eax_memoffs32((uint32_t *)(&g_r4300.address));               // 5
    jmp_imm_short(18);                                               // 2

    mov_reg32_reg32(EAX, EBX);                                // 2
    and_reg32_imm32(EBX, 0x7FFFFF);                           // 6
    xor_reg8_imm8(BL, 2);                                     // 3
    mov_preg32pimm32_reg16(EBX, (uint32_t)g_r4300.rdram, CX); // 7

    mov_reg32_reg32(EBX, EAX);
    shr_reg32_imm8(EBX, 12);
    cmp_preg32pimm32_imm8(EBX, (uint32_t)g_r4300.invalid_code, 0);
    jne_rj(54);
    mov_reg32_reg32(ECX, EBX);                                                                   // 2
    shl_reg32_imm8(EBX, 2);                                                                      // 3
    mov_reg32_preg32pimm32(EBX, EBX, (uint32_t)g_r4300.blocks);                                  // 6
    mov_reg32_preg32pimm32(EBX, EBX, (int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual); // 6
    and_eax_imm32(0xFFF);                                                                        // 5
    shr_reg32_imm8(EAX, 2);                                                                      // 3
    mov_reg32_imm32(EDX, sizeof(precomp_instr));                                                 // 5
    mul_reg32(EDX);                                                                              // 2
    mov_reg32_preg32preg32pimm32(EAX, EAX, EBX, (int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst); // 7
    cmp_reg32_imm32(EAX, (uint32_t)NOTCOMPILED);                                                 // 6
    je_rj(7);                                                                                    // 2
    mov_preg32pimm32_imm8(ECX, (uint32_t)g_r4300.invalid_code, 1);                               // 7
#endif
}

void dynarec_emit_swl()
{
    dynarec_emit_interpreter_call((uint32_t)SWL, 0);
}

void dynarec_emit_sw()
{
#ifdef INTERPRET_SW
    dynarec_emit_interpreter_call((uint32_t)SW, 0);
#else
    free_all_registers();
    simplify_access();
    mov_reg32_m32(ECX, (uint32_t *)g_recomp.dst->f.i.rt);
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.writemem);
        cmp_reg32_imm32(EAX, (uint32_t)write_rdram);
    }
    je_rj(41);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1)); // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);             // 6
    mov_m32_reg32((uint32_t *)(&g_r4300.word), ECX);                // 6
    shr_reg32_imm8(EBX, 16);                                        // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.writemem); // 7
    call_reg32(EBX);                                                // 2
    mov_eax_memoffs32((uint32_t *)(&g_r4300.address));              // 5
    jmp_imm_short(14);                                              // 2

    mov_reg32_reg32(EAX, EBX);                                 // 2
    and_reg32_imm32(EBX, 0x7FFFFF);                            // 6
    mov_preg32pimm32_reg32(EBX, (uint32_t)g_r4300.rdram, ECX); // 6

    mov_reg32_reg32(EBX, EAX);
    shr_reg32_imm8(EBX, 12);
    cmp_preg32pimm32_imm8(EBX, (uint32_t)g_r4300.invalid_code, 0);
    jne_rj(54);
    mov_reg32_reg32(ECX, EBX);                                                                   // 2
    shl_reg32_imm8(EBX, 2);                                                                      // 3
    mov_reg32_preg32pimm32(EBX, EBX, (uint32_t)g_r4300.blocks);                                  // 6
    mov_reg32_preg32pimm32(EBX, EBX, (int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual); // 6
    and_eax_imm32(0xFFF);                                                                        // 5
    shr_reg32_imm8(EAX, 2);                                                                      // 3
    mov_reg32_imm32(EDX, sizeof(precomp_instr));                                                 // 5
    mul_reg32(EDX);                                                                              // 2
    mov_reg32_preg32preg32pimm32(EAX, EAX, EBX, (int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst); // 7
    cmp_reg32_imm32(EAX, (uint32_t)NOTCOMPILED);                                                 // 6
    je_rj(7);                                                                                    // 2
    mov_preg32pimm32_imm8(ECX, (uint32_t)g_r4300.invalid_code, 1);                               // 7
#endif
}

void dynarec_emit_sdl()
{
    dynarec_emit_interpreter_call((uint32_t)SDL, 0);
}

void dynarec_emit_sdr()
{
    dynarec_emit_interpreter_call((uint32_t)SDR, 0);
}

void dynarec_emit_swr()
{
    dynarec_emit_interpreter_call((uint32_t)SWR, 0);
}

#include <malloc.h>

inline void put8gr(unsigned char octet)
{
    (*g_dynarec.assembler.inst_pointer)[g_dynarec.assembler.code_length] = octet;
    g_dynarec.assembler.code_length++;
    if (g_dynarec.assembler.code_length == g_dynarec.assembler.max_code_length)
    {
        g_dynarec.assembler.max_code_length += JUMP_TABLE_SIZE;
        *g_dynarec.assembler.inst_pointer =
            (unsigned char *)realloc(*g_dynarec.assembler.inst_pointer, g_dynarec.assembler.max_code_length);
    }
}

void dynarec_emit_check_cop1_unusable()
{
    uint32_t temp, temp2;
    free_all_registers();
    simplify_access();
    test_m32_imm32((uint32_t *)&core_Status, 0x20000000);
    jne_rj(0);
    temp = g_dynarec.assembler.code_length;

    dynarec_emit_interpreter_call((uint32_t)check_cop1_unusable, 0);

    temp2 = g_dynarec.assembler.code_length;
    g_dynarec.assembler.code_length = temp - 1;
    put8gr(temp2 - temp);
    g_dynarec.assembler.code_length = temp2;
}

void dynarec_emit_lwc1()
{
#ifdef INTERPRET_LWC1
    dynarec_emit_interpreter_call((uint32_t)LWC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg[g_recomp.dst->f.lf.base]));
    add_eax_imm32((int32_t)g_recomp.dst->f.lf.offset);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmem);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdram);
    }
    je_rj(42);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));       // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                       // 6
    mov_reg32_m32(EDX, (uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.lf.ft])); // 6
    mov_m32_reg32((uint32_t *)(&g_r4300.rdword), EDX);                        // 6
    shr_reg32_imm8(EBX, 16);                                                  // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmem);            // 7
    call_reg32(EBX);                                                          // 2
    jmp_imm_short(20);                                                        // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                                           // 6
    mov_reg32_preg32pimm32(EAX, EBX, (uint32_t)g_r4300.rdram);                // 6
    mov_reg32_m32(EBX, (uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.lf.ft])); // 6
    mov_preg32_reg32(EBX, EAX);                                               // 2
#endif
}

void dynarec_emit_ldc1()
{
#ifdef INTERPRET_LDC1
    dynarec_emit_interpreter_call((uint32_t)LDC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg[g_recomp.dst->f.lf.base]));
    add_eax_imm32((int32_t)g_recomp.dst->f.lf.offset);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmemd);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdramd);
    }
    je_rj(42);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));       // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                       // 6
    mov_reg32_m32(EDX, (uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.lf.ft])); // 6
    mov_m32_reg32((uint32_t *)(&g_r4300.rdword), EDX);                        // 6
    shr_reg32_imm8(EBX, 16);                                                  // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmemd);           // 7
    call_reg32(EBX);                                                          // 2
    jmp_imm_short(32);                                                        // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                                           // 6
    mov_reg32_preg32pimm32(EAX, EBX, ((uint32_t)g_r4300.rdram) + 4);          // 6
    mov_reg32_preg32pimm32(ECX, EBX, ((uint32_t)g_r4300.rdram));              // 6
    mov_reg32_m32(EBX, (uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.lf.ft])); // 6
    mov_preg32_reg32(EBX, EAX);                                               // 2
    mov_preg32pimm32_reg32(EBX, 4, ECX);                                      // 6
#endif
}

void dynarec_emit_cache()
{
}

void dynarec_emit_ld()
{
#ifdef INTERPRET_LD
    dynarec_emit_interpreter_call((uint32_t)LD, 0);
#else
    free_all_registers();
    simplify_access();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.readmemd);
        cmp_reg32_imm32(EAX, (uint32_t)read_rdramd);
    }
    je_rj(51);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1));  // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);                  // 6
    mov_m32_imm32((uint32_t *)(&g_r4300.rdword), (uint32_t)g_recomp.dst->f.i.rt); // 10
    shr_reg32_imm8(EBX, 16);                                             // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.readmemd);      // 7
    call_reg32(EBX);                                                     // 2
    mov_eax_memoffs32((uint32_t *)(g_recomp.dst->f.i.rt));               // 5
    mov_reg32_m32(ECX, (uint32_t *)(g_recomp.dst->f.i.rt) + 1);          // 6
    jmp_imm_short(18);                                                   // 2

    and_reg32_imm32(EBX, 0x7FFFFF);                                  // 6
    mov_reg32_preg32pimm32(EAX, EBX, ((uint32_t)g_r4300.rdram) + 4); // 6
    mov_reg32_preg32pimm32(ECX, EBX, ((uint32_t)g_r4300.rdram));     // 6

    set_64_register_state(EAX, ECX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_swc1()
{
#ifdef INTERPRET_SWC1
    dynarec_emit_interpreter_call((uint32_t)SWC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    mov_reg32_m32(EDX, (uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.lf.ft]));
    mov_reg32_preg32(ECX, EDX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg[g_recomp.dst->f.lf.base]));
    add_eax_imm32((int32_t)g_recomp.dst->f.lf.offset);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.writemem);
        cmp_reg32_imm32(EAX, (uint32_t)write_rdram);
    }
    je_rj(41);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1)); // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);             // 6
    mov_m32_reg32((uint32_t *)(&g_r4300.word), ECX);                // 6
    shr_reg32_imm8(EBX, 16);                                        // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.writemem); // 7
    call_reg32(EBX);                                                // 2
    mov_eax_memoffs32((uint32_t *)(&g_r4300.address));              // 5
    jmp_imm_short(14);                                              // 2

    mov_reg32_reg32(EAX, EBX);                                 // 2
    and_reg32_imm32(EBX, 0x7FFFFF);                            // 6
    mov_preg32pimm32_reg32(EBX, (uint32_t)g_r4300.rdram, ECX); // 6

    mov_reg32_reg32(EBX, EAX);
    shr_reg32_imm8(EBX, 12);
    cmp_preg32pimm32_imm8(EBX, (uint32_t)g_r4300.invalid_code, 0);
    jne_rj(54);
    mov_reg32_reg32(ECX, EBX);                                                                   // 2
    shl_reg32_imm8(EBX, 2);                                                                      // 3
    mov_reg32_preg32pimm32(EBX, EBX, (uint32_t)g_r4300.blocks);                                  // 6
    mov_reg32_preg32pimm32(EBX, EBX, (int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual); // 6
    and_eax_imm32(0xFFF);                                                                        // 5
    shr_reg32_imm8(EAX, 2);                                                                      // 3
    mov_reg32_imm32(EDX, sizeof(precomp_instr));                                                 // 5
    mul_reg32(EDX);                                                                              // 2
    mov_reg32_preg32preg32pimm32(EAX, EAX, EBX, (int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst); // 7
    cmp_reg32_imm32(EAX, (uint32_t)NOTCOMPILED);                                                 // 6
    je_rj(7);                                                                                    // 2
    mov_preg32pimm32_imm8(ECX, (uint32_t)g_r4300.invalid_code, 1);                               // 7
#endif
}

void dynarec_emit_sdc1()
{
#ifdef INTERPRET_SDC1
    dynarec_emit_interpreter_call((uint32_t)SDC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    mov_reg32_m32(ESI, (uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.lf.ft]));
    mov_reg32_preg32(ECX, ESI);
    mov_reg32_preg32pimm32(EDX, ESI, 4);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg[g_recomp.dst->f.lf.base]));
    add_eax_imm32((int32_t)g_recomp.dst->f.lf.offset);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.writememd);
        cmp_reg32_imm32(EAX, (uint32_t)write_rdramd);
    }
    je_rj(47);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1)); // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);              // 6
    mov_m32_reg32((uint32_t *)(&g_r4300.dword), ECX);                // 6
    mov_m32_reg32((uint32_t *)(&g_r4300.dword) + 1, EDX);            // 6
    shr_reg32_imm8(EBX, 16);                                         // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.writememd); // 7
    call_reg32(EBX);                                                 // 2
    mov_eax_memoffs32((uint32_t *)(&g_r4300.address));               // 5
    jmp_imm_short(20);                                               // 2

    mov_reg32_reg32(EAX, EBX);                                       // 2
    and_reg32_imm32(EBX, 0x7FFFFF);                                  // 6
    mov_preg32pimm32_reg32(EBX, ((uint32_t)g_r4300.rdram) + 4, ECX); // 6
    mov_preg32pimm32_reg32(EBX, ((uint32_t)g_r4300.rdram) + 0, EDX); // 6

    mov_reg32_reg32(EBX, EAX);
    shr_reg32_imm8(EBX, 12);
    cmp_preg32pimm32_imm8(EBX, (uint32_t)g_r4300.invalid_code, 0);
    jne_rj(54);
    mov_reg32_reg32(ECX, EBX);                                                                   // 2
    shl_reg32_imm8(EBX, 2);                                                                      // 3
    mov_reg32_preg32pimm32(EBX, EBX, (uint32_t)g_r4300.blocks);                                  // 6
    mov_reg32_preg32pimm32(EBX, EBX, (int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual); // 6
    and_eax_imm32(0xFFF);                                                                        // 5
    shr_reg32_imm8(EAX, 2);                                                                      // 3
    mov_reg32_imm32(EDX, sizeof(precomp_instr));                                                 // 5
    mul_reg32(EDX);                                                                              // 2
    mov_reg32_preg32preg32pimm32(EAX, EAX, EBX, (int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst); // 7
    cmp_reg32_imm32(EAX, (uint32_t)NOTCOMPILED);                                                 // 6
    je_rj(7);                                                                                    // 2
    mov_preg32pimm32_imm8(ECX, (uint32_t)g_r4300.invalid_code, 1);                               // 7
#endif
}

void dynarec_emit_sd()
{
#ifdef INTERPRET_SD
    dynarec_emit_interpreter_call((uint32_t)SD, 0);
#else
    free_all_registers();
    simplify_access();

    mov_reg32_m32(ECX, (uint32_t *)g_recomp.dst->f.i.rt);
    mov_reg32_m32(EDX, ((uint32_t *)g_recomp.dst->f.i.rt) + 1);
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.i.rs);
    add_eax_imm32((int32_t)g_recomp.dst->f.i.immediate);
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm32(EAX, EAX, (uint32_t)g_r4300.writememd);
        cmp_reg32_imm32(EAX, (uint32_t)write_rdramd);
    }
    je_rj(47);

    mov_m32_imm32((void *)(&g_r4300.PC), (uint32_t)(g_recomp.dst + 1)); // 10
    mov_m32_reg32((uint32_t *)(&g_r4300.address), EBX);              // 6
    mov_m32_reg32((uint32_t *)(&g_r4300.dword), ECX);                // 6
    mov_m32_reg32((uint32_t *)(&g_r4300.dword) + 1, EDX);            // 6
    shr_reg32_imm8(EBX, 16);                                         // 3
    mov_reg32_preg32x4pimm32(EBX, EBX, (uint32_t)g_r4300.writememd); // 7
    call_reg32(EBX);                                                 // 2
    mov_eax_memoffs32((uint32_t *)(&g_r4300.address));               // 5
    jmp_imm_short(20);                                               // 2

    mov_reg32_reg32(EAX, EBX);                                       // 2
    and_reg32_imm32(EBX, 0x7FFFFF);                                  // 6
    mov_preg32pimm32_reg32(EBX, ((uint32_t)g_r4300.rdram) + 4, ECX); // 6
    mov_preg32pimm32_reg32(EBX, ((uint32_t)g_r4300.rdram) + 0, EDX); // 6

    mov_reg32_reg32(EBX, EAX);
    shr_reg32_imm8(EBX, 12);
    cmp_preg32pimm32_imm8(EBX, (uint32_t)g_r4300.invalid_code, 0);
    jne_rj(54);
    mov_reg32_reg32(ECX, EBX);                                                                   // 2
    shl_reg32_imm8(EBX, 2);                                                                      // 3
    mov_reg32_preg32pimm32(EBX, EBX, (uint32_t)g_r4300.blocks);                                  // 6
    mov_reg32_preg32pimm32(EBX, EBX, (int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual); // 6
    and_eax_imm32(0xFFF);                                                                        // 5
    shr_reg32_imm8(EAX, 2);                                                                      // 3
    mov_reg32_imm32(EDX, sizeof(precomp_instr));                                                 // 5
    mul_reg32(EDX);                                                                              // 2
    mov_reg32_preg32preg32pimm32(EAX, EAX, EBX, (int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst); // 7
    cmp_reg32_imm32(EAX, (uint32_t)NOTCOMPILED);                                                 // 6
    je_rj(7);                                                                                    // 2
    mov_preg32pimm32_imm8(ECX, (uint32_t)g_r4300.invalid_code, 1);                               // 7
#endif
}

void dynarec_emit_ll()
{
    dynarec_emit_interpreter_call((uint32_t)LL, 0);
}

void dynarec_emit_sc()
{
    dynarec_emit_interpreter_call((uint32_t)SC, 0);
}
