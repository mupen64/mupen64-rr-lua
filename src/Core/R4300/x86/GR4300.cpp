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

namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using dynarec::emit;
using dynarec::state_mem;
using x86::gpd;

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
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.return_address, 4), x86::esp);
        emit(Inst::kIdSub, state_mem(&g_dynarec.runtime.return_address, 4), 4);
    }
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst));
    emit(Inst::kIdMov, x86::eax, (uint32_t)NOTCOMPILED);
    emit(Inst::kIdCall, x86::eax);
}

void dynarec_emit_link_subblock()
{
    free_all_registers();
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_debug()
{
    // free_all_registers();
    emit(Inst::kIdMov, state_mem(&g_codegeni.eax, 4), x86::eax);
    emit(Inst::kIdMov, state_mem(&g_codegeni.ebx, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_codegeni.ecx, 4), x86::ecx);
    emit(Inst::kIdMov, state_mem(&g_codegeni.edx, 4), x86::edx);
    emit(Inst::kIdMov, state_mem(&g_codegeni.esp, 4), x86::esp);
    emit(Inst::kIdMov, state_mem(&g_codegeni.ebp, 4), x86::ebp);
    emit(Inst::kIdMov, state_mem(&g_codegeni.esi, 4), x86::esi);
    emit(Inst::kIdMov, state_mem(&g_codegeni.edi, 4), x86::edi);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst));
    emit(Inst::kIdMov, state_mem(&g_r4300.vr_op, 4), (uint32_t)(g_recomp.src));
    emit(Inst::kIdMov, x86::eax, (uint32_t)debug);
    emit(Inst::kIdCall, x86::eax);

    emit(Inst::kIdMov, x86::eax, state_mem(&g_codegeni.eax, 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&g_codegeni.ebx, 4));
    emit(Inst::kIdMov, x86::ecx, state_mem(&g_codegeni.ecx, 4));
    emit(Inst::kIdMov, x86::edx, state_mem(&g_codegeni.edx, 4));
    emit(Inst::kIdMov, x86::esp, state_mem(&g_codegeni.esp, 4));
    emit(Inst::kIdMov, x86::ebp, state_mem(&g_codegeni.ebp, 4));
    emit(Inst::kIdMov, x86::esi, state_mem(&g_codegeni.esi, 4));
    emit(Inst::kIdMov, x86::edi, state_mem(&g_codegeni.edi, 4));
}

void dynarec_emit_interpreter_call(uintptr_t addr, int32_t jump)
{
    free_all_registers();
    simplify_access();
    if (jump) emit(Inst::kIdMov, state_mem(reinterpret_cast<unsigned char *>(&g_r4300.dynarec_interp), 1), 1);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst));
    emit(Inst::kIdMov, x86::eax, addr);
    emit(Inst::kIdCall, x86::eax);
    if (jump)
    {
        emit(Inst::kIdMov, state_mem(reinterpret_cast<unsigned char *>(&g_r4300.dynarec_interp), 1), 0);
        emit(Inst::kIdMov, x86::eax, (uint32_t)dynarec_jump);
        emit(Inst::kIdCall, x86::eax);
    }
}

void dynarec_emit_update_count(uint32_t addr)
{
    emit(Inst::kIdMov, x86::eax, addr);
    emit(Inst::kIdSub, x86::eax, state_mem(&g_r4300.last_addr, 4));
    emit(Inst::kIdShr, x86::eax, 1);
    emit(Inst::kIdAdd, state_mem(&core_Count, 4), x86::eax);
}

void dynarec_emit_delay_slot()
{
    emit(Inst::kIdMov, state_mem(reinterpret_cast<unsigned char *>(&g_r4300.delay_slot), 1), 1);
    dynarec_compile_delay_slot();

    free_all_registers();
    dynarec_emit_update_count(g_recomp.dst->addr + 4);

    emit(Inst::kIdMov, state_mem(reinterpret_cast<unsigned char *>(&g_r4300.delay_slot), 1), 0);
}

void dynarec_emit_ni()
{
}

void dynarec_emit_reserved()
{
    dynarec_emit_interpreter_call(reinterpret_cast<uintptr_t>(RESERVED), 0);
}

void dynarec_emit_check_interrupt(uint32_t instr_structure)
{
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::eax, state_mem(&core_Count, 4));
    const auto skip_interrupt = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJa, skip_interrupt);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), instr_structure);
    emit(Inst::kIdMov, x86::eax, (uint32_t)gen_interrupt);
    emit(Inst::kIdCall, x86::eax);
    dynarec::bind(skip_interrupt);
}

void dynarec_emit_check_interrupt_out(uint32_t addr)
{
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::eax, state_mem(&core_Count, 4));
    const auto skip_interrupt = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJa, skip_interrupt);
    emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), addr);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(&g_codegeni.fake_instr));
    emit(Inst::kIdMov, x86::eax, (uint32_t)gen_interrupt);
    emit(Inst::kIdCall, x86::eax);
    dynarec::bind(skip_interrupt);
}

void dynarec_emit_check_interrupt_reg() // addr is in EAX
{
    emit(Inst::kIdMov, x86::ebx, state_mem(&g_r4300.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::ebx, state_mem(&core_Count, 4));
    const auto skip_interrupt = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJa, skip_interrupt);
    emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), x86::eax);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(&g_codegeni.fake_instr));
    emit(Inst::kIdMov, x86::eax, (uint32_t)gen_interrupt);
    emit(Inst::kIdCall, x86::eax);
    dynarec::bind(skip_interrupt);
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

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uint32_t)J, 1);
        return;
    }

    dynarec_emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), naddr);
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

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uint32_t)J_OUT, 1);
        return;
    }

    dynarec_emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), naddr);
    dynarec_emit_check_interrupt_out(naddr);
    emit(Inst::kIdMov, state_mem(&g_r4300.jump_to_address, 4), naddr);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)jump_to_func);
    emit(Inst::kIdCall, x86::eax);
#endif
}

void dynarec_emit_j_idle()
{
#ifdef INTERPRET_J_IDLE
    dynarec_emit_interpreter_call((uint32_t)J_IDLE, 1);
#else
    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uint32_t)J_IDLE, 1);
        return;
    }

    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.next_interrupt, 4));
    emit(Inst::kIdSub, x86::eax, state_mem(&core_Count, 4));
    emit(Inst::kIdCmp, x86::eax, 3);
    const auto skip_count_update = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJbe, skip_count_update);

    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFFFFFC));
    emit(Inst::kIdAdd, state_mem(&core_Count, 4), x86::eax);
    dynarec::bind(skip_count_update);

    dynarec_emit_j();
#endif
}

void dynarec_emit_jal()
{
#ifdef INTERPRET_JAL
    dynarec_emit_interpreter_call((uint32_t)JAL, 1);
#else
    uint32_t naddr;

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uint32_t)JAL, 1);
        return;
    }

    dynarec_emit_delay_slot();

    emit(Inst::kIdMov, state_mem((uint32_t *)(g_r4300.reg + 31), 4), g_recomp.dst->addr + 4);
    if (((g_recomp.dst->addr + 4) & 0x80000000))
        emit(Inst::kIdMov, state_mem((uint32_t *)(&g_r4300.reg[31]) + 1, 4), 0xFFFFFFFF);
    else
        emit(Inst::kIdMov, state_mem((uint32_t *)(&g_r4300.reg[31]) + 1, 4), 0);

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), naddr);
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

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uint32_t)JAL_OUT, 1);
        return;
    }

    dynarec_emit_delay_slot();

    emit(Inst::kIdMov, state_mem((uint32_t *)(g_r4300.reg + 31), 4), g_recomp.dst->addr + 4);
    if (((g_recomp.dst->addr + 4) & 0x80000000))
        emit(Inst::kIdMov, state_mem((uint32_t *)(&g_r4300.reg[31]) + 1, 4), 0xFFFFFFFF);
    else
        emit(Inst::kIdMov, state_mem((uint32_t *)(&g_r4300.reg[31]) + 1, 4), 0);

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), naddr);
    dynarec_emit_check_interrupt_out(naddr);
    emit(Inst::kIdMov, state_mem(&g_r4300.jump_to_address, 4), naddr);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)jump_to_func);
    emit(Inst::kIdCall, x86::eax);
#endif
}

void dynarec_emit_jal_idle()
{
#ifdef INTERPRET_JAL_IDLE
    dynarec_emit_interpreter_call((uint32_t)JAL_IDLE, 1);
#else
    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uint32_t)JAL_IDLE, 1);
        return;
    }

    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.next_interrupt, 4));
    emit(Inst::kIdSub, x86::eax, state_mem(&core_Count, 4));
    emit(Inst::kIdCmp, x86::eax, 3);
    const auto skip_count_update = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJbe, skip_count_update);

    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFFFFFC));
    emit(Inst::kIdAdd, state_mem(&core_Count, 4), x86::eax);
    dynarec::bind(skip_count_update);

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

        emit(Inst::kIdCmp, gpd(rs), gpd(rt));
        const auto not_taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJne, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::bind(done);
    }
    else if (rs_64bit == -1)
    {
        int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
        int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);

        emit(Inst::kIdCmp, gpd(rt1), state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
        const auto high_words_differ = dynarec::code_label();
        const auto not_taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rt2), state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4));
        dynarec::emit_short(Inst::kIdJne, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_words_differ);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::bind(done);
    }
    else if (rt_64bit == -1)
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs1), state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
        const auto high_words_differ = dynarec::code_label();
        const auto not_taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rs2), state_mem(((uint32_t *)g_recomp.dst->f.i.rt) + 1, 4));
        dynarec::emit_short(Inst::kIdJne, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_words_differ);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::bind(done);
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
        emit(Inst::kIdCmp, gpd(rs1), gpd(rt1));
        const auto high_words_differ = dynarec::code_label();
        const auto not_taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rs2), gpd(rt2));
        dynarec::emit_short(Inst::kIdJne, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_words_differ);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::bind(done);
    }
}

void dynarec_emit_branch_test()
{
    emit(Inst::kIdCmp, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
    const auto skip = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, skip);
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + (g_recomp.dst - 1)->f.i.immediate));
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    dynarec::bind(skip);
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), g_recomp.dst->addr + 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_branch_test_out()
{
    emit(Inst::kIdCmp, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
    const auto skip = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, skip);
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    dynarec_emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit(Inst::kIdMov, state_mem(&g_r4300.jump_to_address, 4),
        g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)jump_to_func);
    emit(Inst::kIdCall, x86::eax);

    dynarec::bind(skip);
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), g_recomp.dst->addr + 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_branch_test_idle()
{
    int32_t reg;

    reg = lru_register();
    free_register(reg);

    emit(Inst::kIdCmp, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
    const auto skip = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, skip);

    emit(Inst::kIdMov, gpd(reg), state_mem(&g_r4300.next_interrupt, 4));
    emit(Inst::kIdSub, gpd(reg), state_mem(&core_Count, 4));
    emit(Inst::kIdCmp, gpd(reg), 3);
    const auto skip_count_update = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJbe, skip_count_update);

    emit(Inst::kIdAnd, gpd(reg), static_cast<int32_t>(0xFFFFFFFC));
    emit(Inst::kIdAdd, state_mem(&core_Count, 4), gpd(reg));
    dynarec::bind(skip_count_update);

    dynarec::bind(skip);
}

void dynarec_emit_bne_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt_64bit = is64((uint32_t *)g_recomp.dst->f.i.rt);

    if (!rs_64bit && !rt_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.i.rt);

        emit(Inst::kIdCmp, gpd(rs), gpd(rt));
        const auto not_taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJe, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::bind(done);
    }
    else if (rs_64bit == -1)
    {
        int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
        int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);

        emit(Inst::kIdCmp, gpd(rt1), state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
        const auto high_words_differ = dynarec::code_label();
        const auto taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rt2), state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4));
        dynarec::emit_short(Inst::kIdJne, taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_words_differ);
        dynarec::bind(taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::bind(done);
    }
    else if (rt_64bit == -1)
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs1), state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
        const auto high_words_differ = dynarec::code_label();
        const auto taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rs2), state_mem(((uint32_t *)g_recomp.dst->f.i.rt) + 1, 4));
        dynarec::emit_short(Inst::kIdJne, taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_words_differ);
        dynarec::bind(taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::bind(done);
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
        emit(Inst::kIdCmp, gpd(rs1), gpd(rt1));
        const auto high_words_differ = dynarec::code_label();
        const auto taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rs2), gpd(rt2));
        dynarec::emit_short(Inst::kIdJne, taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_words_differ);
        dynarec::bind(taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::bind(done);
    }
}

void dynarec_emit_blez_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs), 0);
        const auto not_taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJg, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::bind(done);
    }
    else if (rs_64bit == -1)
    {
        emit(Inst::kIdCmp, state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4), 0);
        const auto not_taken = dynarec::code_label();
        const auto high_word_nonzero = dynarec::code_label();
        const auto taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJg, not_taken);
        dynarec::emit_short(Inst::kIdJne, high_word_nonzero);
        emit(Inst::kIdCmp, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4), 0);
        dynarec::emit_short(Inst::kIdJe, taken);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_word_nonzero);
        dynarec::bind(taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::bind(done);
    }
    else
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs2), 0);
        const auto not_taken = dynarec::code_label();
        const auto high_word_nonzero = dynarec::code_label();
        const auto taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJg, not_taken);
        dynarec::emit_short(Inst::kIdJne, high_word_nonzero);
        emit(Inst::kIdCmp, gpd(rs1), 0);
        dynarec::emit_short(Inst::kIdJe, taken);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_word_nonzero);
        dynarec::bind(taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::bind(done);
    }
}

void dynarec_emit_bgtz_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs), 0);
        const auto not_taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJle, not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::bind(done);
    }
    else if (rs_64bit == -1)
    {
        emit(Inst::kIdCmp, state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4), 0);
        const auto not_taken = dynarec::code_label();
        const auto high_word_nonzero = dynarec::code_label();
        const auto taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJl, not_taken);
        dynarec::emit_short(Inst::kIdJne, high_word_nonzero);
        emit(Inst::kIdCmp, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4), 0);
        dynarec::emit_short(Inst::kIdJne, taken);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_word_nonzero);
        dynarec::bind(taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::bind(done);
    }
    else
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs2), 0);
        const auto not_taken = dynarec::code_label();
        const auto high_word_nonzero = dynarec::code_label();
        const auto taken = dynarec::code_label();
        const auto done = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJl, not_taken);
        dynarec::emit_short(Inst::kIdJne, high_word_nonzero);
        emit(Inst::kIdCmp, gpd(rs1), 0);
        dynarec::emit_short(Inst::kIdJne, taken);
        dynarec::bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
        dynarec::emit_short(Inst::kIdJmp, done);
        dynarec::bind(high_word_nonzero);
        dynarec::bind(taken);
        emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.branch_taken, 4), 1);
        dynarec::bind(done);
    }
}

void dynarec_emit_addi()
{
#ifdef INTERPRET_ADDI
    dynarec_emit_interpreter_call((uint32_t)ADDI, 0);
#else
    if (g_recomp.dst->f.i.rt == g_r4300.reg) return;
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    emit(Inst::kIdAdd, gpd(rt), static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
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
    emit(Inst::kIdAdd, gpd(rt), static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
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

    emit(Inst::kIdCmp, gpd(rs2), static_cast<int32_t>((uint32_t)(imm >> 32)));
    const auto less = dynarec::code_label();
    const auto greater = dynarec::code_label();
    const auto low_word_less = dynarec::code_label();
    const auto done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJl, less);
    dynarec::emit_short(Inst::kIdJne, greater);
    emit(Inst::kIdCmp, gpd(rs1), static_cast<int32_t>((uint32_t)imm));
    dynarec::emit_short(Inst::kIdJl, low_word_less);
    dynarec::bind(greater);
    emit(Inst::kIdXor, gpd(rt), gpd(rt));
    dynarec::emit_short(Inst::kIdJmp, done);
    dynarec::bind(less);
    dynarec::bind(low_word_less);
    emit(Inst::kIdMov, gpd(rt), 1);
    dynarec::bind(done);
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

    emit(Inst::kIdCmp, gpd(rs2), static_cast<int32_t>((uint32_t)(imm >> 32)));
    const auto less = dynarec::code_label();
    const auto greater = dynarec::code_label();
    const auto low_word_less = dynarec::code_label();
    const auto done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJb, less);
    dynarec::emit_short(Inst::kIdJne, greater);
    emit(Inst::kIdCmp, gpd(rs1), static_cast<int32_t>((uint32_t)imm));
    dynarec::emit_short(Inst::kIdJb, low_word_less);
    dynarec::bind(greater);
    emit(Inst::kIdXor, gpd(rt), gpd(rt));
    dynarec::emit_short(Inst::kIdJmp, done);
    dynarec::bind(less);
    dynarec::bind(low_word_less);
    emit(Inst::kIdMov, gpd(rt), 1);
    dynarec::bind(done);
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
    emit(Inst::kIdAnd, gpd(rt), static_cast<int32_t>((uint16_t)g_recomp.dst->f.i.immediate));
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
    emit(Inst::kIdOr, gpd(rt1), static_cast<int32_t>((uint16_t)g_recomp.dst->f.i.immediate));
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
    emit(Inst::kIdXor, gpd(rt1), static_cast<int32_t>((uint16_t)g_recomp.dst->f.i.immediate));
#endif
}

void dynarec_emit_lui()
{
#ifdef INTERPRET_LUI
    dynarec_emit_interpreter_call((uint32_t)LUI, 0);
#else
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    emit(Inst::kIdMov, gpd(rt), (uint32_t)g_recomp.dst->f.i.immediate << 16);
#endif
}

void dynarec_emit_likely_branch_test()
{
    emit(Inst::kIdCmp, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
    const auto skip = dynarec::code_label();
    emit(Inst::kIdJe, skip);
    dynarec_emit_delay_slot();
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + (g_recomp.dst - 1)->f.i.immediate));
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    dynarec::bind(skip);
    dynarec_emit_update_count(g_recomp.dst->addr - 4);
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), g_recomp.dst->addr + 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_likely_branch_test_out()
{
    emit(Inst::kIdCmp, state_mem(&g_dynarec.runtime.branch_taken, 4), 0);
    const auto skip = dynarec::code_label();
    emit(Inst::kIdJe, skip);
    dynarec_emit_delay_slot();
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    dynarec_emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit(Inst::kIdMov, state_mem(&g_r4300.jump_to_address, 4),
        g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)jump_to_func);
    emit(Inst::kIdCall, x86::eax);

    dynarec::bind(skip);
    dynarec_emit_update_count(g_recomp.dst->addr - 4);
    emit(Inst::kIdMov, state_mem(&g_r4300.last_addr, 4), g_recomp.dst->addr + 4);
    dynarec_emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_daddi()
{
#ifdef INTERPRET_DADDI
    dynarec_emit_interpreter_call((uint32_t)DADDI, 0);
#else
    if (g_recomp.dst->f.i.rt == g_r4300.reg) return;
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uint32_t *)g_recomp.dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    emit(Inst::kIdAdd, gpd(rt1), static_cast<int32_t>(g_recomp.dst->f.i.immediate));
    emit(Inst::kIdAdc, gpd(rt2), static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate >> 31));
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
    emit(Inst::kIdAdd, gpd(rt1), static_cast<int32_t>(g_recomp.dst->f.i.immediate));
    emit(Inst::kIdAdc, gpd(rt2), static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate >> 31));
#endif
}

void dynarec_emit_lb()
{
#ifdef INTERPRET_LB
    dynarec_emit_interpreter_call((uint32_t)LB, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != g_r4300.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&g_r4300.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmemb, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdramb));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmemb, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMovsx, x86::eax, state_mem((unsigned char *)g_recomp.dst->f.i.rt, 1));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdXor, x86::bl, 3);
        emit(Inst::kIdMovsx, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 1));
    }
    dynarec::bind(memory_done);

    if (write_rt) set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_lh()
{
#ifdef INTERPRET_LH
    dynarec_emit_interpreter_call((uint32_t)LH, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != g_r4300.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&g_r4300.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmemh, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdramh));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmemh, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMovsx, x86::eax, state_mem((uint16_t *)g_recomp.dst->f.i.rt, 2));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdXor, x86::bl, 2);
        emit(Inst::kIdMovsx, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 2));
    }
    dynarec::bind(memory_done);

    if (write_rt) set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_lw()
{
#ifdef INTERPRET_LW
    dynarec_emit_interpreter_call((uint32_t)LW, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != g_r4300.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&g_r4300.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdram));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.i.rt), 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 4));
    }
    dynarec::bind(memory_done);

    if (write_rt) set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_lbu()
{
#ifdef INTERPRET_LBU
    dynarec_emit_interpreter_call((uint32_t)LBU, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != g_r4300.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&g_r4300.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmemb, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdramb));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmemb, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdXor, x86::bl, 3);
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 4));
    }
    dynarec::bind(memory_done);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFF));
        set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
    }
#endif
}

void dynarec_emit_lhu()
{
#ifdef INTERPRET_LHU
    dynarec_emit_interpreter_call((uint32_t)LHU, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != g_r4300.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&g_r4300.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmemh, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdramh));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmemh, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdXor, x86::bl, 2);
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 4));
    }
    dynarec::bind(memory_done);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFF));
        set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
    }
#endif
}

void dynarec_emit_lwu()
{
#ifdef INTERPRET_LWU
    dynarec_emit_interpreter_call((uint32_t)LWU, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != g_r4300.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&g_r4300.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdram));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.i.rt), 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 4));
    }
    dynarec::bind(memory_done);

    if (write_rt)
    {
        emit(Inst::kIdXor, x86::ebx, x86::ebx);
        set_64_register_state(EAX, EBX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
    }
#endif
}

void dynarec_emit_sb()
{
#ifdef INTERPRET_SB
    dynarec_emit_interpreter_call((uint32_t)SB, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::cl, state_mem((unsigned char *)g_recomp.dst->f.i.rt, 1));
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.writememb, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)write_rdramb));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.byte, 1), x86::cl);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.writememb, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.address, 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdXor, x86::bl, 3);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 1), x86::cl);
    dynarec::bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 0);
    const auto page_invalid = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx, static_cast<int32_t>((int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)NOTCOMPILED));
    const auto already_uncompiled = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 1);
    dynarec::bind(page_invalid);
    dynarec::bind(already_uncompiled);
#endif
}

void dynarec_emit_sh()
{
#ifdef INTERPRET_SH
    dynarec_emit_interpreter_call((uint32_t)SH, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::cx, state_mem((uint16_t *)g_recomp.dst->f.i.rt, 2));
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.writememh, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)write_rdramh));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.hword, 2), x86::cx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.writememh, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.address, 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdXor, x86::bl, 2);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 2), x86::cx);
    dynarec::bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 0);
    const auto page_invalid = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx, static_cast<int32_t>((int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)NOTCOMPILED));
    const auto already_uncompiled = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 1);
    dynarec::bind(page_invalid);
    dynarec::bind(already_uncompiled);
#endif
}

void dynarec_emit_sw()
{
#ifdef INTERPRET_SW
    dynarec_emit_interpreter_call((uint32_t)SW, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::ecx, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.writemem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)write_rdram));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.word, 4), x86::ecx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.writemem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.address, 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 4), x86::ecx);
    dynarec::bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 0);
    const auto page_invalid = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx, static_cast<int32_t>((int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)NOTCOMPILED));
    const auto already_uncompiled = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 1);
    dynarec::bind(page_invalid);
    dynarec::bind(already_uncompiled);
#endif
}

void dynarec_emit_check_cop1_unusable()
{
    free_all_registers();
    simplify_access();
    emit(Inst::kIdTest, state_mem(&core_Status, 4), 0x20000000);
    const auto cop1_usable = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, cop1_usable);

    dynarec_emit_interpreter_call((uint32_t)check_cop1_unusable, 0);

    dynarec::bind(cop1_usable);
}

void dynarec_emit_lwc1()
{
#ifdef INTERPRET_LWC1
    dynarec_emit_interpreter_call((uint32_t)LWC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.reg[g_recomp.dst->f.lf.base], 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.lf.offset));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdram));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), (uint32_t)&g_r4300.read_temp);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdCmp, state_mem(&g_r4300.address, 4), 0);
    dynarec::emit_short(Inst::kIdJe, memory_done);
    emit(Inst::kIdMov, x86::eax, state_mem(reinterpret_cast<uint32_t *>(&g_r4300.read_temp), 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&g_r4300.reg_cop1_simple[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::ebx), x86::eax);
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&g_r4300.reg_cop1_simple[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::ebx), x86::eax);
    dynarec::bind(memory_done);
#endif
}

void dynarec_emit_ldc1()
{
#ifdef INTERPRET_LDC1
    dynarec_emit_interpreter_call((uint32_t)LDC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.reg[g_recomp.dst->f.lf.base], 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.lf.offset));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmemd, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdramd));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, x86::edx, state_mem(&g_r4300.reg_cop1_double[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), x86::edx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmemd, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)g_r4300.rdram) + 4), 4));
    emit(Inst::kIdMov, x86::ecx, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)g_r4300.rdram)), 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&g_r4300.reg_cop1_double[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::ebx), x86::eax);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, 4, 4), x86::ecx);
    dynarec::bind(memory_done);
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
    const bool write_rt = g_recomp.dst->f.i.rt != g_r4300.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&g_r4300.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.readmemd, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)read_rdramd));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.readmemd, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt)
    {
        emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.i.rt), 4));
        emit(Inst::kIdMov, x86::ecx, state_mem((uint32_t *)(g_recomp.dst->f.i.rt) + 1, 4));
    }
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)g_r4300.rdram) + 4), 4));
        emit(Inst::kIdMov, x86::ecx, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)g_r4300.rdram)), 4));
    }
    dynarec::bind(memory_done);

    if (write_rt) set_64_register_state(EAX, ECX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void dynarec_emit_swc1()
{
#ifdef INTERPRET_SWC1
    dynarec_emit_interpreter_call((uint32_t)SWC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    emit(Inst::kIdMov, x86::edx, state_mem(&g_r4300.reg_cop1_simple[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::ecx, x86::dword_ptr(x86::edx));
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.reg[g_recomp.dst->f.lf.base], 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.lf.offset));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.writemem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)write_rdram));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.word, 4), x86::ecx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.writemem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.address, 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.rdram), 4), x86::ecx);
    dynarec::bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 0);
    const auto page_invalid = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx, static_cast<int32_t>((int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)NOTCOMPILED));
    const auto already_uncompiled = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 1);
    dynarec::bind(page_invalid);
    dynarec::bind(already_uncompiled);
#endif
}

void dynarec_emit_sdc1()
{
#ifdef INTERPRET_SDC1
    dynarec_emit_interpreter_call((uint32_t)SDC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    emit(Inst::kIdMov, x86::esi, state_mem(&g_r4300.reg_cop1_double[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::ecx, x86::dword_ptr(x86::esi));
    emit(Inst::kIdMov, x86::edx, x86::ptr(x86::esi, 4, 4));
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.reg[g_recomp.dst->f.lf.base], 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.lf.offset));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.writememd, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)write_rdramd));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.dword, 4), x86::ecx);
    emit(Inst::kIdMov, state_mem((uint32_t *)(&g_r4300.dword) + 1, 4), x86::edx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.writememd, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.address, 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)g_r4300.rdram) + 4), 4), x86::ecx);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)g_r4300.rdram) + 0), 4), x86::edx);
    dynarec::bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 0);
    const auto page_invalid = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx, static_cast<int32_t>((int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)NOTCOMPILED));
    const auto already_uncompiled = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 1);
    dynarec::bind(page_invalid);
    dynarec::bind(already_uncompiled);
#endif
}

void dynarec_emit_sd()
{
#ifdef INTERPRET_SD
    dynarec_emit_interpreter_call((uint32_t)SD, 0);
#else
    free_all_registers();
    simplify_access();

    emit(Inst::kIdMov, x86::ecx, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    emit(Inst::kIdMov, x86::edx, state_mem(((uint32_t *)g_recomp.dst->f.i.rt) + 1, 4));
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (g_r4300.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)g_r4300.writememd, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)write_rdramd));
    }
    const auto fast_memory = dynarec::code_label();
    const auto memory_done = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&g_r4300.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&g_r4300.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_r4300.dword, 4), x86::ecx);
    emit(Inst::kIdMov, state_mem((uint32_t *)(&g_r4300.dword) + 1, 4), x86::edx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)g_r4300.writememd, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&g_r4300.address, 4));
    dynarec::emit_short(Inst::kIdJmp, memory_done);
    dynarec::bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)g_r4300.rdram) + 4), 4), x86::ecx);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)g_r4300.rdram) + 0), 4), x86::edx);
    dynarec::bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 0);
    const auto page_invalid = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)g_r4300.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx, static_cast<int32_t>((int32_t)&g_r4300.actual->block - (int32_t)g_r4300.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)NOTCOMPILED));
    const auto already_uncompiled = dynarec::code_label();
    dynarec::emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)g_r4300.invalid_code), 1), 1);
    dynarec::bind(page_invalid);
    dynarec::bind(already_uncompiled);
#endif
}
