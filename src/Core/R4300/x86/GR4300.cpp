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

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using x86::gpd;

namespace
{
struct CodegenInternal
{
    R4300::precomp_instr fake_instr{};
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

void emit_not_compiled()
{
    free_all_registers();
    simplify_access();

    if (g_recomp.dst->addr == 0xa4000040)
    {
        emit(Inst::kIdMov, state_mem(&g_state.runtime.return_address, 4), x86::esp);
        emit(Inst::kIdSub, state_mem(&g_state.runtime.return_address, 4), 4);
    }
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst));
    emit(Inst::kIdMov, x86::eax, (uint32_t)R4300::NOTCOMPILED);
    emit(Inst::kIdCall, x86::eax);
}

void emit_link_subblock()
{
    free_all_registers();
    jmp(g_recomp.dst->addr + 4);
}

void emit_debug()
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

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.vr_op, 4), (uint32_t)(g_recomp.src));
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

void emit_interpreter_call(uintptr_t addr, int32_t jump)
{
    free_all_registers();
    simplify_access();
    if (jump) emit(Inst::kIdMov, state_mem(reinterpret_cast<unsigned char *>(&R4300::g_state.dynarec_interp), 1), 1);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst));
    emit(Inst::kIdMov, x86::eax, addr);
    emit(Inst::kIdCall, x86::eax);
    if (jump)
    {
        emit(Inst::kIdMov, state_mem(reinterpret_cast<unsigned char *>(&R4300::g_state.dynarec_interp), 1), 0);
        emit(Inst::kIdMov, x86::eax, (uint32_t)jump);
        emit(Inst::kIdCall, x86::eax);
    }
}

void emit_update_count(uint32_t addr)
{
    emit(Inst::kIdMov, x86::eax, addr);
    emit(Inst::kIdSub, x86::eax, state_mem(&R4300::g_state.last_addr, 4));
    emit(Inst::kIdShr, x86::eax, 1);
    emit(Inst::kIdAdd, state_mem(&R4300::Count(), 4), x86::eax);
}

void emit_delay_slot()
{
    emit(Inst::kIdMov, state_mem(reinterpret_cast<unsigned char *>(&R4300::g_state.delay_slot), 1), 1);
    compile_delay_slot();

    free_all_registers();
    emit_update_count(g_recomp.dst->addr + 4);

    emit(Inst::kIdMov, state_mem(reinterpret_cast<unsigned char *>(&R4300::g_state.delay_slot), 1), 0);
}

void emit_ni()
{
}

void emit_reserved()
{
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::RESERVED), 0);
}

void emit_check_interrupt(uint32_t instr_structure)
{
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::eax, state_mem(&R4300::Count(), 4));
    const auto skip_interrupt = code_label();
    emit_short(Inst::kIdJa, skip_interrupt);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), instr_structure);
    emit(Inst::kIdMov, x86::eax, (uint32_t)Interrupt::gen_interrupt);
    emit(Inst::kIdCall, x86::eax);
    bind(skip_interrupt);
}

void emit_check_interrupt_out(uint32_t addr)
{
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::eax, state_mem(&R4300::Count(), 4));
    const auto skip_interrupt = code_label();
    emit_short(Inst::kIdJa, skip_interrupt);
    emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), addr);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(&g_codegeni.fake_instr));
    emit(Inst::kIdMov, x86::eax, (uint32_t)Interrupt::gen_interrupt);
    emit(Inst::kIdCall, x86::eax);
    bind(skip_interrupt);
}

void emit_check_interrupt_reg() // addr is in EAX
{
    emit(Inst::kIdMov, x86::ebx, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::ebx, state_mem(&R4300::Count(), 4));
    const auto skip_interrupt = code_label();
    emit_short(Inst::kIdJa, skip_interrupt);
    emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), x86::eax);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(&g_codegeni.fake_instr));
    emit(Inst::kIdMov, x86::eax, (uint32_t)Interrupt::gen_interrupt);
    emit(Inst::kIdCall, x86::eax);
    bind(skip_interrupt);
}

void emit_nop()
{
}

void emit_j()
{
#ifdef INTERPRET_J
    emit_interpreter_call((uint32_t)R4300::J, 1);
#else
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uint32_t)R4300::J, 1);
        return;
    }

    emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), naddr);
    emit_check_interrupt((uint32_t)&R4300::g_state.actual->block[(naddr - R4300::g_state.actual->start) / 4]);
    jmp(naddr);
#endif
}

void emit_j_out()
{
#ifdef INTERPRET_J_OUT
    emit_interpreter_call((uint32_t)R4300::J_OUT, 1);
#else
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uint32_t)R4300::J_OUT, 1);
        return;
    }

    emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), naddr);
    emit_check_interrupt_out(naddr);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.jump_to_address, 4), naddr);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)R4300::jump_to_func);
    emit(Inst::kIdCall, x86::eax);
#endif
}

void emit_j_idle()
{
#ifdef INTERPRET_J_IDLE
    emit_interpreter_call((uint32_t)R4300::J_IDLE, 1);
#else
    if (!can_compile_jump())
    {
        emit_interpreter_call((uint32_t)R4300::J_IDLE, 1);
        return;
    }

    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdSub, x86::eax, state_mem(&R4300::Count(), 4));
    emit(Inst::kIdCmp, x86::eax, 3);
    const auto skip_count_update = code_label();
    emit_short(Inst::kIdJbe, skip_count_update);

    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFFFFFC));
    emit(Inst::kIdAdd, state_mem(&R4300::Count(), 4), x86::eax);
    bind(skip_count_update);

    emit_j();
#endif
}

void emit_jal()
{
#ifdef INTERPRET_JAL
    emit_interpreter_call((uint32_t)R4300::JAL, 1);
#else
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uint32_t)R4300::JAL, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, state_mem((uint32_t *)(R4300::g_state.reg + 31), 4), g_recomp.dst->addr + 8);
    if (((g_recomp.dst->addr + 8) & 0x80000000))
        emit(Inst::kIdMov, state_mem((uint32_t *)(&R4300::g_state.reg[31]) + 1, 4), 0xFFFFFFFF);
    else
        emit(Inst::kIdMov, state_mem((uint32_t *)(&R4300::g_state.reg[31]) + 1, 4), 0);

    emit_delay_slot();

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), naddr);
    emit_check_interrupt((uint32_t)&R4300::g_state.actual->block[(naddr - R4300::g_state.actual->start) / 4]);
    jmp(naddr);
#endif
}

void emit_jal_out()
{
#ifdef INTERPRET_JAL_OUT
    emit_interpreter_call((uint32_t)R4300::JAL_OUT, 1);
#else
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uint32_t)R4300::JAL_OUT, 1);
        return;
    }

    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, state_mem((uint32_t *)(R4300::g_state.reg + 31), 4), g_recomp.dst->addr + 8);
    if (((g_recomp.dst->addr + 8) & 0x80000000))
        emit(Inst::kIdMov, state_mem((uint32_t *)(&R4300::g_state.reg[31]) + 1, 4), 0xFFFFFFFF);
    else
        emit(Inst::kIdMov, state_mem((uint32_t *)(&R4300::g_state.reg[31]) + 1, 4), 0);

    emit_delay_slot();

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), naddr);
    emit_check_interrupt_out(naddr);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.jump_to_address, 4), naddr);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)R4300::jump_to_func);
    emit(Inst::kIdCall, x86::eax);
#endif
}

void emit_jal_idle()
{
#ifdef INTERPRET_JAL_IDLE
    emit_interpreter_call((uint32_t)R4300::JAL_IDLE, 1);
#else
    if (!can_compile_jump())
    {
        emit_interpreter_call((uint32_t)R4300::JAL_IDLE, 1);
        return;
    }

    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdSub, x86::eax, state_mem(&R4300::Count(), 4));
    emit(Inst::kIdCmp, x86::eax, 3);
    const auto skip_count_update = code_label();
    emit_short(Inst::kIdJbe, skip_count_update);

    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFFFFFC));
    emit(Inst::kIdAdd, state_mem(&R4300::Count(), 4), x86::eax);
    bind(skip_count_update);

    emit_jal();
#endif
}

void emit_beq_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt_64bit = is64((uint32_t *)g_recomp.dst->f.i.rt);

    if (!rs_64bit && !rt_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.i.rt);

        emit(Inst::kIdCmp, gpd(rs), gpd(rt));
        const auto not_taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJne, not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else if (rs_64bit == -1)
    {
        int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
        int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);

        emit(Inst::kIdCmp, gpd(rt1), state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
        const auto high_words_differ = code_label();
        const auto not_taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rt2), state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4));
        emit_short(Inst::kIdJne, not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        emit_short(Inst::kIdJmp, done);
        bind(high_words_differ);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else if (rt_64bit == -1)
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs1), state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
        const auto high_words_differ = code_label();
        const auto not_taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rs2), state_mem(((uint32_t *)g_recomp.dst->f.i.rt) + 1, 4));
        emit_short(Inst::kIdJne, not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        emit_short(Inst::kIdJmp, done);
        bind(high_words_differ);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        bind(done);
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
        const auto high_words_differ = code_label();
        const auto not_taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rs2), gpd(rt2));
        emit_short(Inst::kIdJne, not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        emit_short(Inst::kIdJmp, done);
        bind(high_words_differ);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        bind(done);
    }
}

void emit_branch_test()
{
    emit(Inst::kIdCmp, state_mem(&g_state.runtime.branch_taken, 4), 0);
    const auto skip = code_label();
    emit_short(Inst::kIdJe, skip);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4),
        g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit_check_interrupt((uint32_t)(g_recomp.dst + (g_recomp.dst - 1)->f.i.immediate));
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    bind(skip);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), g_recomp.dst->addr + 4);
    emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void emit_branch_test_out()
{
    emit(Inst::kIdCmp, state_mem(&g_state.runtime.branch_taken, 4), 0);
    const auto skip = code_label();
    emit_short(Inst::kIdJe, skip);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4),
        g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.jump_to_address, 4),
        g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)R4300::jump_to_func);
    emit(Inst::kIdCall, x86::eax);

    bind(skip);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), g_recomp.dst->addr + 4);
    emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void emit_branch_test_idle()
{
    int32_t reg;

    reg = lru_register();
    free_register(reg);

    emit(Inst::kIdCmp, state_mem(&g_state.runtime.branch_taken, 4), 0);
    const auto skip = code_label();
    emit_short(Inst::kIdJe, skip);

    emit(Inst::kIdMov, gpd(reg), state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdSub, gpd(reg), state_mem(&R4300::Count(), 4));
    emit(Inst::kIdCmp, gpd(reg), 3);
    const auto skip_count_update = code_label();
    emit_short(Inst::kIdJbe, skip_count_update);

    emit(Inst::kIdAnd, gpd(reg), static_cast<int32_t>(0xFFFFFFFC));
    emit(Inst::kIdAdd, state_mem(&R4300::Count(), 4), gpd(reg));
    bind(skip_count_update);

    bind(skip);
}

void emit_bne_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt_64bit = is64((uint32_t *)g_recomp.dst->f.i.rt);

    if (!rs_64bit && !rt_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rt = allocate_register((uint32_t *)g_recomp.dst->f.i.rt);

        emit(Inst::kIdCmp, gpd(rs), gpd(rt));
        const auto not_taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJe, not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else if (rs_64bit == -1)
    {
        int32_t rt1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rt);
        int32_t rt2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rt);

        emit(Inst::kIdCmp, gpd(rt1), state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
        const auto high_words_differ = code_label();
        const auto taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rt2), state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4));
        emit_short(Inst::kIdJne, taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        emit_short(Inst::kIdJmp, done);
        bind(high_words_differ);
        bind(taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        bind(done);
    }
    else if (rt_64bit == -1)
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs1), state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
        const auto high_words_differ = code_label();
        const auto taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rs2), state_mem(((uint32_t *)g_recomp.dst->f.i.rt) + 1, 4));
        emit_short(Inst::kIdJne, taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        emit_short(Inst::kIdJmp, done);
        bind(high_words_differ);
        bind(taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        bind(done);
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
        const auto high_words_differ = code_label();
        const auto taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJne, high_words_differ);
        emit(Inst::kIdCmp, gpd(rs2), gpd(rt2));
        emit_short(Inst::kIdJne, taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        emit_short(Inst::kIdJmp, done);
        bind(high_words_differ);
        bind(taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        bind(done);
    }
}

void emit_blez_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs), 0);
        const auto not_taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJg, not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else if (rs_64bit == -1)
    {
        emit(Inst::kIdCmp, state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4), 0);
        const auto not_taken = code_label();
        const auto high_word_nonzero = code_label();
        const auto taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJg, not_taken);
        emit_short(Inst::kIdJne, high_word_nonzero);
        emit(Inst::kIdCmp, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4), 0);
        emit_short(Inst::kIdJe, taken);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        emit_short(Inst::kIdJmp, done);
        bind(high_word_nonzero);
        bind(taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        bind(done);
    }
    else
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs2), 0);
        const auto not_taken = code_label();
        const auto high_word_nonzero = code_label();
        const auto taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJg, not_taken);
        emit_short(Inst::kIdJne, high_word_nonzero);
        emit(Inst::kIdCmp, gpd(rs1), 0);
        emit_short(Inst::kIdJe, taken);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        emit_short(Inst::kIdJmp, done);
        bind(high_word_nonzero);
        bind(taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        bind(done);
    }
}

void emit_bgtz_test()
{
    int32_t rs_64bit = is64((uint32_t *)g_recomp.dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs), 0);
        const auto not_taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJle, not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        emit_short(Inst::kIdJmp, done);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        bind(done);
    }
    else if (rs_64bit == -1)
    {
        emit(Inst::kIdCmp, state_mem(((uint32_t *)g_recomp.dst->f.i.rs) + 1, 4), 0);
        const auto not_taken = code_label();
        const auto high_word_nonzero = code_label();
        const auto taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJl, not_taken);
        emit_short(Inst::kIdJne, high_word_nonzero);
        emit(Inst::kIdCmp, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4), 0);
        emit_short(Inst::kIdJne, taken);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        emit_short(Inst::kIdJmp, done);
        bind(high_word_nonzero);
        bind(taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        bind(done);
    }
    else
    {
        int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);

        emit(Inst::kIdCmp, gpd(rs2), 0);
        const auto not_taken = code_label();
        const auto high_word_nonzero = code_label();
        const auto taken = code_label();
        const auto done = code_label();
        emit_short(Inst::kIdJl, not_taken);
        emit_short(Inst::kIdJne, high_word_nonzero);
        emit(Inst::kIdCmp, gpd(rs1), 0);
        emit_short(Inst::kIdJne, taken);
        bind(not_taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
        emit_short(Inst::kIdJmp, done);
        bind(high_word_nonzero);
        bind(taken);
        emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
        bind(done);
    }
}

void emit_addi()
{
#ifdef INTERPRET_ADDI
    emit_interpreter_call((uint32_t)R4300::ADDI, 0);
#else
    if (g_recomp.dst->f.i.rt == R4300::g_state.reg) return;
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    emit(Inst::kIdAdd, gpd(rt), static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
#endif
}

void emit_addiu()
{
#ifdef INTERPRET_ADDIU
    emit_interpreter_call((uint32_t)R4300::ADDIU, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    emit(Inst::kIdAdd, gpd(rt), static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
#endif
}

void emit_slti()
{
#ifdef INTERPRET_SLTI
    emit_interpreter_call((uint32_t)R4300::SLTI, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);
    int64_t imm = (int64_t)g_recomp.dst->f.i.immediate;

    emit(Inst::kIdCmp, gpd(rs2), static_cast<int32_t>((uint32_t)(imm >> 32)));
    const auto less = code_label();
    const auto greater = code_label();
    const auto low_word_less = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJl, less);
    emit_short(Inst::kIdJne, greater);
    emit(Inst::kIdCmp, gpd(rs1), static_cast<int32_t>((uint32_t)imm));
    emit_short(Inst::kIdJl, low_word_less);
    bind(greater);
    emit(Inst::kIdXor, gpd(rt), gpd(rt));
    emit_short(Inst::kIdJmp, done);
    bind(less);
    bind(low_word_less);
    emit(Inst::kIdMov, gpd(rt), 1);
    bind(done);
#endif
}

void emit_sltiu()
{
#ifdef INTERPRET_SLTIU
    emit_interpreter_call((uint32_t)R4300::SLTIU, 0);
#else
    int32_t rs1 = allocate_64_register1((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);
    int64_t imm = (int64_t)g_recomp.dst->f.i.immediate;

    emit(Inst::kIdCmp, gpd(rs2), static_cast<int32_t>((uint32_t)(imm >> 32)));
    const auto less = code_label();
    const auto greater = code_label();
    const auto low_word_less = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJb, less);
    emit_short(Inst::kIdJne, greater);
    emit(Inst::kIdCmp, gpd(rs1), static_cast<int32_t>((uint32_t)imm));
    emit_short(Inst::kIdJb, low_word_less);
    bind(greater);
    emit(Inst::kIdXor, gpd(rt), gpd(rt));
    emit_short(Inst::kIdJmp, done);
    bind(less);
    bind(low_word_less);
    emit(Inst::kIdMov, gpd(rt), 1);
    bind(done);
#endif
}

void emit_andi()
{
#ifdef INTERPRET_ANDI
    emit_interpreter_call((uint32_t)R4300::ANDI, 0);
#else
    int32_t rs = allocate_register((uint32_t *)g_recomp.dst->f.i.rs);
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    emit(Inst::kIdAnd, gpd(rt), static_cast<int32_t>((uint16_t)g_recomp.dst->f.i.immediate));
#endif
}

void emit_ori()
{
#ifdef INTERPRET_ORI
    emit_interpreter_call((uint32_t)R4300::ORI, 0);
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

void emit_xori()
{
#ifdef INTERPRET_XORI
    emit_interpreter_call((uint32_t)R4300::XORI, 0);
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

void emit_lui()
{
#ifdef INTERPRET_LUI
    emit_interpreter_call((uint32_t)R4300::LUI, 0);
#else
    int32_t rt = allocate_register_w((uint32_t *)g_recomp.dst->f.i.rt);

    emit(Inst::kIdMov, gpd(rt), (uint32_t)g_recomp.dst->f.i.immediate << 16);
#endif
}

void emit_likely_branch_test()
{
    emit(Inst::kIdCmp, state_mem(&g_state.runtime.branch_taken, 4), 0);
    const auto skip = code_label();
    emit(Inst::kIdJe, skip);
    emit_delay_slot();
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4),
        g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit_check_interrupt((uint32_t)(g_recomp.dst + (g_recomp.dst - 1)->f.i.immediate));
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    bind(skip);
    emit_update_count(g_recomp.dst->addr - 4);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), g_recomp.dst->addr + 4);
    emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void emit_likely_branch_test_out()
{
    emit(Inst::kIdCmp, state_mem(&g_state.runtime.branch_taken, 4), 0);
    const auto skip = code_label();
    emit(Inst::kIdJe, skip);
    emit_delay_slot();
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4),
        g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.jump_to_address, 4),
        g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, x86::eax, (uint32_t)R4300::jump_to_func);
    emit(Inst::kIdCall, x86::eax);

    bind(skip);
    emit_update_count(g_recomp.dst->addr - 4);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), g_recomp.dst->addr + 4);
    emit_check_interrupt((uint32_t)(g_recomp.dst + 1));
    jmp(g_recomp.dst->addr + 4);
}

void emit_daddi()
{
#ifdef INTERPRET_DADDI
    emit_interpreter_call((uint32_t)R4300::DADDI, 0);
#else
    if (g_recomp.dst->f.i.rt == R4300::g_state.reg) return;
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

void emit_daddiu()
{
#ifdef INTERPRET_DADDIU
    emit_interpreter_call((uint32_t)R4300::DADDIU, 0);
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

void emit_lb()
{
#ifdef INTERPRET_LB
    emit_interpreter_call((uint32_t)R4300::LB, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != R4300::g_state.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&R4300::g_state.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemb, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdramb));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemb, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMovsx, x86::eax, state_mem((unsigned char *)g_recomp.dst->f.i.rt, 1));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdXor, x86::bl, 3);
        emit(Inst::kIdMovsx, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 1));
    }
    bind(memory_done);

    if (write_rt) set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void emit_lh()
{
#ifdef INTERPRET_LH
    emit_interpreter_call((uint32_t)R4300::LH, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != R4300::g_state.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&R4300::g_state.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemh, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdramh));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemh, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMovsx, x86::eax, state_mem((uint16_t *)g_recomp.dst->f.i.rt, 2));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdXor, x86::bl, 2);
        emit(Inst::kIdMovsx, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 2));
    }
    bind(memory_done);

    if (write_rt) set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void emit_lw()
{
#ifdef INTERPRET_LW
    emit_interpreter_call((uint32_t)R4300::LW, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != R4300::g_state.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&R4300::g_state.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdram));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.i.rt), 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 4));
    }
    bind(memory_done);

    if (write_rt) set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void emit_lbu()
{
#ifdef INTERPRET_LBU
    emit_interpreter_call((uint32_t)R4300::LBU, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != R4300::g_state.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&R4300::g_state.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemb, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdramb));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemb, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdXor, x86::bl, 3);
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 4));
    }
    bind(memory_done);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFF));
        set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
    }
#endif
}

void emit_lhu()
{
#ifdef INTERPRET_LHU
    emit_interpreter_call((uint32_t)R4300::LHU, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != R4300::g_state.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&R4300::g_state.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemh, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdramh));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemh, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdXor, x86::bl, 2);
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 4));
    }
    bind(memory_done);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFFF));
        set_register_state(EAX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
    }
#endif
}

void emit_lwu()
{
#ifdef INTERPRET_LWU
    emit_interpreter_call((uint32_t)R4300::LWU, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != R4300::g_state.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&R4300::g_state.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdram));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt) emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.i.rt), 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 4));
    }
    bind(memory_done);

    if (write_rt)
    {
        emit(Inst::kIdXor, x86::ebx, x86::ebx);
        set_64_register_state(EAX, EBX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
    }
#endif
}

void emit_sb()
{
#ifdef INTERPRET_SB
    emit_interpreter_call((uint32_t)R4300::SB, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::ecx, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.writememb, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::write_rdramb));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.byte, 1), x86::cl);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.word, 4), x86::ecx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.writememb, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.address, 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdXor, x86::bl, 3);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 1), x86::cl);
    bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 0);
    const auto page_invalid = code_label();
    emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx,
            static_cast<int32_t>((int32_t)&R4300::g_state.actual->block - (int32_t)R4300::g_state.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(R4300::precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)R4300::NOTCOMPILED));
    const auto already_uncompiled = code_label();
    emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 1);
    bind(page_invalid);
    bind(already_uncompiled);
#endif
}

void emit_sh()
{
#ifdef INTERPRET_SH
    emit_interpreter_call((uint32_t)R4300::SH, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::ecx, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.writememh, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::write_rdramh));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.hword, 2), x86::cx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.word, 4), x86::ecx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.writememh, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.address, 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdXor, x86::bl, 2);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 2), x86::cx);
    bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 0);
    const auto page_invalid = code_label();
    emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx,
            static_cast<int32_t>((int32_t)&R4300::g_state.actual->block - (int32_t)R4300::g_state.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(R4300::precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)R4300::NOTCOMPILED));
    const auto already_uncompiled = code_label();
    emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 1);
    bind(page_invalid);
    bind(already_uncompiled);
#endif
}

void emit_sw()
{
#ifdef INTERPRET_SW
    emit_interpreter_call((uint32_t)R4300::SW, 0);
#else
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::ecx, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.writemem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::write_rdram));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.word, 4), x86::ecx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.writemem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.address, 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 4), x86::ecx);
    bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 0);
    const auto page_invalid = code_label();
    emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx,
            static_cast<int32_t>((int32_t)&R4300::g_state.actual->block - (int32_t)R4300::g_state.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(R4300::precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)R4300::NOTCOMPILED));
    const auto already_uncompiled = code_label();
    emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 1);
    bind(page_invalid);
    bind(already_uncompiled);
#endif
}

void emit_check_cop1_unusable()
{
    free_all_registers();
    simplify_access();
    emit(Inst::kIdTest, state_mem(&R4300::Status(), 4), 0x20000000);
    const auto cop1_usable = code_label();
    emit_short(Inst::kIdJne, cop1_usable);

    emit_interpreter_call((uint32_t)R4300::check_cop1_unusable, 0);

    bind(cop1_usable);
}

void emit_lwc1()
{
#ifdef INTERPRET_LWC1
    emit_interpreter_call((uint32_t)R4300::LWC1, 0);
#else
    emit_check_cop1_unusable();

    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg[g_recomp.dst->f.lf.base], 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.lf.offset));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdram));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), (uint32_t)&R4300::g_state.read_temp);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdCmp, state_mem(&R4300::g_state.address, 4), 0);
    emit_short(Inst::kIdJe, memory_done);
    emit(Inst::kIdMov, x86::eax, state_mem(reinterpret_cast<uint32_t *>(&R4300::g_state.read_temp), 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::ebx), x86::eax);
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::ebx), x86::eax);
    bind(memory_done);
#endif
}

void emit_ldc1()
{
#ifdef INTERPRET_LDC1
    emit_interpreter_call((uint32_t)R4300::LDC1, 0);
#else
    emit_check_cop1_unusable();

    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg[g_recomp.dst->f.lf.base], 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.lf.offset));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemd, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdramd));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, x86::edx, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), x86::edx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemd, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)R4300::g_state.rdram) + 4), 4));
    emit(Inst::kIdMov, x86::ecx, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)R4300::g_state.rdram)), 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::ebx), x86::eax);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, 4, 4), x86::ecx);
    bind(memory_done);
#endif
}

void emit_cache()
{
}

void emit_ld()
{
#ifdef INTERPRET_LD
    emit_interpreter_call((uint32_t)R4300::LD, 0);
#else
    const bool write_rt = g_recomp.dst->f.i.rt != R4300::g_state.reg;
    void *const load_dst =
        write_rt ? static_cast<void *>(g_recomp.dst->f.i.rt) : static_cast<void *>(&R4300::g_state.read_temp);
    free_all_registers();
    simplify_access();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemd, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::read_rdramd));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 4), (uint32_t)load_dst);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.readmemd, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    if (write_rt)
    {
        emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)(g_recomp.dst->f.i.rt), 4));
        emit(Inst::kIdMov, x86::ecx, state_mem((uint32_t *)(g_recomp.dst->f.i.rt) + 1, 4));
    }
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    if (write_rt)
    {
        emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
        emit(Inst::kIdMov, x86::eax, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)R4300::g_state.rdram) + 4), 4));
        emit(Inst::kIdMov, x86::ecx, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)R4300::g_state.rdram)), 4));
    }
    bind(memory_done);

    if (write_rt) set_64_register_state(EAX, ECX, (uint32_t *)g_recomp.dst->f.i.rt, 1);
#endif
}

void emit_swc1()
{
#ifdef INTERPRET_SWC1
    emit_interpreter_call((uint32_t)R4300::SWC1, 0);
#else
    emit_check_cop1_unusable();

    emit(Inst::kIdMov, x86::edx, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::ecx, x86::dword_ptr(x86::edx));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg[g_recomp.dst->f.lf.base], 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.lf.offset));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.writemem, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::write_rdram));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.word, 4), x86::ecx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.writemem, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.address, 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.rdram), 4), x86::ecx);
    bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 0);
    const auto page_invalid = code_label();
    emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx,
            static_cast<int32_t>((int32_t)&R4300::g_state.actual->block - (int32_t)R4300::g_state.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(R4300::precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)R4300::NOTCOMPILED));
    const auto already_uncompiled = code_label();
    emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 1);
    bind(page_invalid);
    bind(already_uncompiled);
#endif
}

void emit_sdc1()
{
#ifdef INTERPRET_SDC1
    emit_interpreter_call((uint32_t)R4300::SDC1, 0);
#else
    emit_check_cop1_unusable();

    emit(Inst::kIdMov, x86::esi, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.lf.ft], 4));
    emit(Inst::kIdMov, x86::ecx, x86::dword_ptr(x86::esi));
    emit(Inst::kIdMov, x86::edx, x86::ptr(x86::esi, 4, 4));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg[g_recomp.dst->f.lf.base], 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.lf.offset));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.writememd, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::write_rdramd));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.dword, 4), x86::ecx);
    emit(Inst::kIdMov, state_mem((uint32_t *)(&R4300::g_state.dword) + 1, 4), x86::edx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.writememd, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.address, 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)R4300::g_state.rdram) + 4), 4), x86::ecx);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)R4300::g_state.rdram) + 0), 4), x86::edx);
    bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 0);
    const auto page_invalid = code_label();
    emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx,
            static_cast<int32_t>((int32_t)&R4300::g_state.actual->block - (int32_t)R4300::g_state.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(R4300::precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)R4300::NOTCOMPILED));
    const auto already_uncompiled = code_label();
    emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 1);
    bind(page_invalid);
    bind(already_uncompiled);
#endif
}

void emit_sd()
{
#ifdef INTERPRET_SD
    emit_interpreter_call((uint32_t)R4300::SD, 0);
#else
    free_all_registers();
    simplify_access();

    emit(Inst::kIdMov, x86::ecx, state_mem((uint32_t *)g_recomp.dst->f.i.rt, 4));
    emit(Inst::kIdMov, x86::edx, state_mem(((uint32_t *)g_recomp.dst->f.i.rt) + 1, 4));
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.i.rs, 4));
    emit(Inst::kIdAdd, x86::eax, static_cast<int32_t>((int32_t)g_recomp.dst->f.i.immediate));
    mov_reg32_reg32(EBX, EAX);
    if (R4300::g_state.fast_memory)
    {
        emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xDF800000));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>(0x80000000));
    }
    else
    {
        emit(Inst::kIdShr, x86::eax, 16);
        emit(Inst::kIdMov, x86::eax, x86::dword_ptr_abs((uint32_t)R4300::g_state.writememd, x86::eax, 2));
        emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)Memory::write_rdramd));
    }
    const auto fast_memory = code_label();
    const auto memory_done = code_label();
    emit_short(Inst::kIdJe, fast_memory);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst + 1));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.dword, 4), x86::ecx);
    emit(Inst::kIdMov, state_mem((uint32_t *)(&R4300::g_state.dword) + 1, 4), x86::edx);
    emit(Inst::kIdShr, x86::ebx, 16);
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr_abs((uint32_t)R4300::g_state.writememd, x86::ebx, 2));
    emit(Inst::kIdCall, x86::ebx);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.address, 4));
    emit_short(Inst::kIdJmp, memory_done);
    bind(fast_memory);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::ebx, static_cast<int32_t>(0x7FFFFF));
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)R4300::g_state.rdram) + 4), 4), x86::ecx);
    emit(Inst::kIdMov, x86::ptr(x86::ebx, static_cast<int32_t>(((uint32_t)R4300::g_state.rdram) + 0), 4), x86::edx);
    bind(memory_done);

    mov_reg32_reg32(EBX, EAX);
    emit(Inst::kIdShr, x86::ebx, 12);
    emit(Inst::kIdCmp, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 0);
    const auto page_invalid = code_label();
    emit_short(Inst::kIdJne, page_invalid);
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdShl, x86::ebx, 2);
    emit(Inst::kIdMov, x86::ebx, x86::ptr(x86::ebx, static_cast<int32_t>((uint32_t)R4300::g_state.blocks), 4));
    emit(Inst::kIdMov, x86::ebx,
        x86::ptr(x86::ebx,
            static_cast<int32_t>((int32_t)&R4300::g_state.actual->block - (int32_t)R4300::g_state.actual), 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::eax, 2);
    emit(Inst::kIdMov, x86::edx, sizeof(R4300::precomp_instr));
    emit(Inst::kIdMul, x86::edx);
    emit(Inst::kIdMov, x86::eax,
        x86::dword_ptr(
            x86::eax, x86::ebx, 0, static_cast<int32_t>((int32_t)&g_recomp.dst->ops - (int32_t)g_recomp.dst)));
    emit(Inst::kIdCmp, x86::eax, static_cast<int32_t>((uint32_t)R4300::NOTCOMPILED));
    const auto already_uncompiled = code_label();
    emit_short(Inst::kIdJe, already_uncompiled);
    emit(Inst::kIdMov, x86::ptr(x86::ecx, static_cast<int32_t>((uint32_t)R4300::g_state.invalid_code), 1), 1);
    bind(page_invalid);
    bind(already_uncompiled);
#endif
}
} // namespace Core::Dynarec
