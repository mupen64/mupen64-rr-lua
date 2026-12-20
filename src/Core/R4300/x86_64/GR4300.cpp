/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "R4300/Recomp.hpp"
#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Recomph.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <Alloc.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <utility>

extern uint32_t src; // recomp.c

precomp_instr fake_instr;
static int32_t eax, ebx, ecx, edx, esp, ebp, esi, edi;

static void gen_check_invalidate(int32_t address_reg = EAX)
{
    mov_m32_reg32(&address, address_reg);
    // The helper has no work when this page is already invalid.
    shr_reg32_imm8(address_reg, 12);
    cmp_preg32pimm32_imm8_r11(address_reg, (uintptr_t)invalid_code, 0);
    je_near_rj(0);
    const int32_t slow = code_length - 4;
    const int32_t continuation = code_length;
    write_back_registers_for_call();
    mov_reg64_imm64(EAX, (uintptr_t)dyna_mem_invalidate);
    call_reg64(EAX);
    reload_registers_after_call();
    defer_slow_path(slow, continuation);
}

int32_t gen_not_compiled_stubs(precomp_instr *first, int32_t count)
{
    if (count == 0) return 0;

    const auto start = code_length;
    const auto pc_offset = mov_m64_imm64(&PC, reinterpret_cast<uintptr_t>(first)) - start;
    mov_reg64_imm64(EAX, (uintptr_t)NOTCOMPILED);
    call_reg64(EAX);

    const auto size = code_length - start;
    const auto end = start + static_cast<size_t>(count) * size;
    reserve_code(end);
    const auto *stub = *inst_pointer + start;
    auto *out = *inst_pointer + code_length;
    for (int32_t i = 1; i < count; ++i, out += size)
    {
        std::memcpy(out, stub, size);
        const auto pc = reinterpret_cast<uintptr_t>(first + i);
        std::memcpy(out + pc_offset, &pc, sizeof(pc));
    }
    code_length = static_cast<int32_t>(end);
    return size;
}

void genlink_subblock()
{
    free_all_registers();
    jmp(dst->addr + 4);
}

void gendebug()
{
    // free_all_registers();
    mov_m64_reg64((void *)&eax, EAX);
    mov_m64_reg64((void *)&ebx, EBX);
    mov_m64_reg64((void *)&ecx, ECX);
    mov_m64_reg64((void *)&edx, EDX);
    mov_m64_reg64((void *)&esp, ESP);
    mov_m64_reg64((void *)&ebp, EBP);
    mov_m64_reg64((void *)&esi, ESI);
    mov_m64_reg64((void *)&edi, EDI);

    mov_m64_imm64((void *)(&PC), (uintptr_t)(dst));
    mov_m32_imm32((void *)(&vr_op), (uintptr_t)(src));
    mov_reg64_imm64(EAX, (uintptr_t)debug);
    call_reg64(EAX);

    mov_reg64_m64(EAX, (void *)&eax);
    mov_reg64_m64(EBX, (void *)&ebx);
    mov_reg64_m64(ECX, (void *)&ecx);
    mov_reg64_m64(EDX, (void *)&edx);
    mov_reg64_m64(ESP, (void *)&esp);
    mov_reg64_m64(EBP, (void *)&ebp);
    mov_reg64_m64(ESI, (void *)&esi);
    mov_reg64_m64(EDI, (void *)&edi);
}

void gencallinterp(uintptr_t addr, int32_t jump)
{
    free_all_registers();
    simplify_access();
    if (jump) mov_m32_imm32((void *)(&dyna_interp), 1);
    mov_m64_imm64((void *)(&PC), (uintptr_t)(dst));
    mov_reg64_imm64(EAX, addr);
    call_reg64(EAX);
    if (jump)
    {
        mov_m32_imm32((void *)(&dyna_interp), 0);
        mov_reg64_imm64(EAX, (uintptr_t)dyna_jump);
        call_reg64(EAX);
    }
}

void genupdate_count(uint32_t addr)
{
    mov_reg32_imm32(EAX, addr);
    sub_reg32_m32(EAX, (void *)(&last_addr));
    shr_reg32_imm8(EAX, 1);
    add_m32_reg32((void *)(&core_Count), EAX);
}

void gendelayslot()
{
    const bool nop = delay_slot_is_nop();
    if (!nop) mov_m32_imm32(&delay_slot, 1);
    recompile_opcode();

    free_all_registers();
    genupdate_count(dst->addr + 4);

    if (!nop) mov_m32_imm32(&delay_slot, 0);
}

void genni()
{
}

void genreserved()
{
}

void genfin_block()
{
    gencallinterp((uintptr_t)FIN_BLOCK, 0);
}

void gencheck_interrupt(uintptr_t instr_structure)
{
    mov_eax_memoffs32((void *)(&next_interrupt));
    cmp_reg32_m32(EAX, (void *)&core_Count);
    ja_rj(0);
    int32_t skip = code_length - 1;
    mov_m64_imm64((void *)(&PC), instr_structure);
    mov_reg64_imm64(EAX, (uintptr_t)gen_interrupt);
    call_reg64(EAX);
    rj_patch(skip);
}

void gencheck_interrupt_out(uint32_t addr)
{
    mov_eax_memoffs32((void *)(&next_interrupt));
    cmp_reg32_m32(EAX, (void *)&core_Count);
    ja_rj(0);
    int32_t skip = code_length - 1;
    mov_m32_imm32((void *)(&fake_instr.addr), addr);
    mov_m64_imm64((void *)(&PC), (uintptr_t)(&fake_instr));
    mov_reg64_imm64(EAX, (uintptr_t)gen_interrupt);
    call_reg64(EAX);
    rj_patch(skip);
}

static void gen_jump_to_compiled_slot(std::initializer_list<int32_t> guards)
{
    mov_reg64_preg64pimm32(EAX, ECX, offsetof(precomp_instr, ops));
    cmp_rax_imm64((uintptr_t)NOTCOMPILED);
    je_near_rj(0);
    const int32_t uncompiled = code_length - 4;
    cmp_rax_imm64((uintptr_t)NOTCOMPILED2);
    je_near_rj(0);
    const int32_t uncompiled_alias = code_length - 4;

    mov_m64_reg64(&actual, EDX);
    mov_m64_reg64(&PC, ECX);
    constexpr auto cache_offset = offsetof(precomp_instr, reg_cache_infos);
    mov_reg32_preg32pimm32(EAX, ECX, cache_offset + offsetof(reg_cache_struct, need_map));
    cmp_reg32_imm8(EAX, 0);
    je_rj(0);
    const int32_t unmapped_entry = code_length - 1;
    mov_reg32_imm32(EAX, cache_offset + offsetof(reg_cache_struct, jump_wrapper));
    add_reg64_reg64(EAX, ECX);
    jmp_reg64(EAX);

    rj_patch(unmapped_entry);
    mov_reg64_preg64pimm32(EAX, EDX, offsetof(precomp_block, code));
    mov_reg64_preg64pimm32(EDX, ECX, offsetof(precomp_instr, local_addr));
    add_reg64_reg64(EAX, EDX);
    jmp_reg64(EAX);

    rj_patch_near(uncompiled);
    rj_patch_near(uncompiled_alias);
    for (const auto guard : guards) rj_patch_near(guard);
}

static void gen_jump_to_compiled_page(uint32_t target)
{
    const uint32_t page = target >> 12;
    const uint32_t alias = page ^ (0x20000000 >> 12);
    const uint32_t slot_offset = ((target & 0xFFF) / 4) * sizeof(precomp_instr);

    mov_reg32_m32(EAX, &skip_jump);
    cmp_reg32_imm8(EAX, 0);
    jne_near_rj(0);
    const int32_t pending_exception = code_length - 4;

    // jump_to_func propagates invalidation between the two direct-mapped aliases.
    cmp_m8_imm8(&invalid_code[page], 0);
    jne_near_rj(0);
    const int32_t invalid_page = code_length - 4;
    cmp_m8_imm8(&invalid_code[alias], 0);
    jne_near_rj(0);
    const int32_t invalid_alias = code_length - 4;

    // Read the live block, slot and code offset on every transfer. Recompilation can move the host code.
    mov_reg64_m64(EDX, &blocks[page]);
    xor_reg32_reg32(ECX, ECX);
    cmp_reg64_reg64(EDX, ECX);
    je_near_rj(0);
    const int32_t missing_block = code_length - 4;

    mov_reg64_preg64pimm32(EAX, EDX, offsetof(precomp_block, block));
    cmp_reg64_reg64(EAX, ECX);
    je_near_rj(0);
    const int32_t missing_slots = code_length - 4;
    mov_reg32_imm32(ECX, slot_offset);
    add_reg64_reg64(ECX, EAX);

    gen_jump_to_compiled_slot({pending_exception, invalid_page, invalid_alias, missing_block, missing_slots});
}

static unsigned char *build_register_jump_dispatcher()
{
    constexpr int32_t initial_size = 256;
    auto *code = static_cast<unsigned char *>(malloc_exec(initial_size));
    if (!code) return nullptr;

    const auto saved_buffer = std::exchange(inst_pointer, &code);
    const auto saved_length = std::exchange(code_length, 0);
    const auto saved_capacity = std::exchange(max_code_length, initial_size);

    constexpr uint32_t alias_bit = 0x20000000;
    mov_reg32_reg32(EAX, EBX);
    and_eax_imm32(~alias_bit);
    sub_eax_imm32(0x80000000);
    cmp_eax_imm32(sizeof(rdram));
    jb_rj(0);
    const int32_t rdram_target = code_length - 1;
    jmp_reg64(R8);
    rj_patch(rdram_target);

    test_reg32_imm32(EBX, 3);
    jne_near_rj(0);
    const int32_t unaligned = code_length - 4;

    mov_reg32_m32(EAX, &skip_jump);
    cmp_reg32_imm8(EAX, 0);
    jne_near_rj(0);
    const int32_t pending_exception = code_length - 4;

    mov_reg32_reg32(EAX, EBX);
    shr_reg32_imm8(EAX, 12);
    cmp_preg32pimm32_imm8_r11(EAX, (uintptr_t)invalid_code, 0);
    jne_near_rj(0);
    const int32_t invalid_page = code_length - 4;
    xor_reg32_imm32(EAX, alias_bit >> 12);
    cmp_preg32pimm32_imm8_r11(EAX, (uintptr_t)invalid_code, 0);
    jne_near_rj(0);
    const int32_t invalid_alias = code_length - 4;
    xor_reg32_imm32(EAX, alias_bit >> 12);

    shl_reg32_imm8(EAX, 3);
    mov_reg64_imm64(EDX, (uintptr_t)blocks);
    add_reg64_reg64(EDX, EAX);
    mov_reg64_preg64(EDX, EDX);
    xor_reg32_reg32(ECX, ECX);
    cmp_reg64_reg64(EDX, ECX);
    je_near_rj(0);
    const int32_t missing_block = code_length - 4;

    mov_reg64_preg64pimm32(EAX, EDX, offsetof(precomp_block, block));
    cmp_reg64_reg64(EAX, ECX);
    je_near_rj(0);
    const int32_t missing_slots = code_length - 4;

    mov_reg32_reg32(ECX, EBX);
    and_reg32_imm32(ECX, 0xFFF);
    shr_reg32_imm8(ECX, 2);
    imul_reg32_imm32(ECX, sizeof(precomp_instr));
    add_reg64_reg64(ECX, EAX);
    gen_jump_to_compiled_slot(
        {unaligned, pending_exception, invalid_page, invalid_alias, missing_block, missing_slots});
    jmp_reg64(R8);

    inst_pointer = saved_buffer;
    code_length = saved_length;
    max_code_length = saved_capacity;
    return code;
}

// target in EBX
void gen_register_jump_out()
{
    static const auto *dispatcher = build_register_jump_dispatcher();
    if (dispatcher)
    {
        lea_reg64_rip_relative(R8, 0);
        const int32_t fallback = code_length - 4;
        mov_reg64_imm64(EAX, (uintptr_t)dispatcher);
        jmp_reg64(EAX);
        rj_patch_near(fallback);
    }

    mov_m32_reg32(&jump_to_address, EBX);
    mov_m64_imm64(&PC, (uintptr_t)(dst + 1));
    mov_reg64_imm64(EAX, (uintptr_t)jump_to_func);
    call_reg64(EAX);
}

static void gen_jump_out_to(uint32_t target)
{
    mov_m32_imm32(&last_addr, target);
    gencheck_interrupt_out(target);
    mov_m32_imm32(&jump_to_address, target);
    if (target >= 0x80000000 && target < 0xC0000000 && (target & 0x1FFFFFFF) < sizeof(rdram))
        gen_jump_to_compiled_page(target);

    mov_m64_imm64(&PC, (uintptr_t)(dst + 1));
    mov_reg64_imm64(EAX, (uintptr_t)jump_to_func);
    call_reg64(EAX);
}

void gencheck_interrupt_reg() // addr is in EAX
{
    mov_reg32_m32(EBX, (void *)&next_interrupt);
    cmp_reg32_m32(EBX, (void *)&core_Count);
    ja_rj(0);
    int32_t skip = code_length - 1;
    mov_memoffs32_eax((void *)(&fake_instr.addr));
    mov_m64_imm64((void *)(&PC), (uintptr_t)(&fake_instr));
    mov_reg64_imm64(EAX, (uintptr_t)gen_interrupt);
    call_reg64(EAX);
    rj_patch(skip);
}

void gennop()
{
}

void genj()
{
#ifdef INTERPRET_J
    gencallinterp((uintptr_t)J, 1);
#else
    uint32_t naddr;

    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)J, 1);
        return;
    }

    gendelayslot();
    naddr = ((dst - 1)->f.j.inst_index << 2) | (dst->addr & 0xF0000000);

    mov_m32_imm32((void *)(&last_addr), naddr);
    gencheck_interrupt_out(naddr);
    jmp(naddr);
#endif
}

void genj_out()
{
#ifdef INTERPRET_J_OUT
    gencallinterp((uintptr_t)J_OUT, 1);
#else
    uint32_t naddr;

    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)J_OUT, 1);
        return;
    }

    gendelayslot();
    naddr = ((dst - 1)->f.j.inst_index << 2) | (dst->addr & 0xF0000000);

    gen_jump_out_to(naddr);
#endif
}

void genj_idle()
{
#ifdef INTERPRET_J_IDLE
    gencallinterp((uintptr_t)J_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)J_IDLE, 1);
        return;
    }

    mov_eax_memoffs32((void *)(&next_interrupt));
    sub_reg32_m32(EAX, (void *)(&core_Count));
    cmp_reg32_imm8(EAX, 3);
    jbe_rj(0);
    int32_t j = code_length - 1;

    and_eax_imm32(0xFFFFFFFC);
    add_m32_reg32((void *)(&core_Count), EAX);
    rj_patch(j);

    genj();
#endif
}

void genjal()
{
#ifdef INTERPRET_JAL
    gencallinterp((uintptr_t)JAL, 1);
#else
    uint32_t naddr;

    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)JAL, 1);
        return;
    }

    gendelayslot();

    mov_m32_imm32((uint32_t *)(reg + 31), dst->addr + 4);
    if (((dst->addr + 4) & 0x80000000))
        mov_m32_imm32((uint32_t *)(&reg[31]) + 1, 0xFFFFFFFF);
    else
        mov_m32_imm32((uint32_t *)(&reg[31]) + 1, 0);

    naddr = ((dst - 1)->f.j.inst_index << 2) | (dst->addr & 0xF0000000);

    mov_m32_imm32((void *)(&last_addr), naddr);
    gencheck_interrupt_out(naddr);
    jmp(naddr);
#endif
}

void genjal_out()
{
#ifdef INTERPRET_JAL_OUT
    gencallinterp((uintptr_t)JAL_OUT, 1);
#else
    uint32_t naddr;

    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)JAL_OUT, 1);
        return;
    }

    gendelayslot();

    mov_m32_imm32((uint32_t *)(reg + 31), dst->addr + 4);
    if (((dst->addr + 4) & 0x80000000))
        mov_m32_imm32((uint32_t *)(&reg[31]) + 1, 0xFFFFFFFF);
    else
        mov_m32_imm32((uint32_t *)(&reg[31]) + 1, 0);

    naddr = ((dst - 1)->f.j.inst_index << 2) | (dst->addr & 0xF0000000);

    gen_jump_out_to(naddr);
#endif
}

void genjal_idle()
{
#ifdef INTERPRET_JAL_IDLE
    gencallinterp((uintptr_t)JAL_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)JAL_IDLE, 1);
        return;
    }

    mov_eax_memoffs32((void *)(&next_interrupt));
    sub_reg32_m32(EAX, (void *)(&core_Count));
    cmp_reg32_imm8(EAX, 3);
    jbe_rj(0);
    int32_t j = code_length - 1;

    and_eax_imm32(0xFFFFFFFC);
    add_m32_reg32((void *)(&core_Count), EAX);
    rj_patch(j);

    genjal();
#endif
}

void genbeq_test()
{
    int32_t rs_64bit = is64((uintptr_t)dst->f.i.rs);
    int32_t rt_64bit = is64((uintptr_t)dst->f.i.rt);

    if (!rs_64bit && !rt_64bit)
    {
        int32_t rs = allocate_register((uintptr_t)dst->f.i.rs);
        int32_t rt = allocate_register((uintptr_t)dst->f.i.rt);

        cmp_reg32_reg32(rs, rt);
        set_reg8_cc(branch_result_reg, X64Condition::Equal);
    }
    else if (rs_64bit == -1)
    {
        int32_t rt1 = allocate_64_register1((uintptr_t)dst->f.i.rt);
        int32_t rt2 = allocate_64_register2((uintptr_t)dst->f.i.rt);

        cmp_reg32_m32(rt1, (uint32_t *)dst->f.i.rs);
        jne_rj(0);
        int32_t j1 = code_length - 1;
        cmp_reg32_m32(rt2, ((uint32_t *)dst->f.i.rs) + 1);
        jne_rj(0);
        int32_t j2 = code_length - 1;
        mov_reg8_imm8(branch_result_reg, 1);
        jmp_imm_short(0);
        int32_t je = code_length - 1;
        rj_patch(j1);
        rj_patch(j2);
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        rj_patch(je);
    }
    else if (rt_64bit == -1)
    {
        int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);

        cmp_reg32_m32(rs1, (uint32_t *)dst->f.i.rt);
        jne_rj(0);
        int32_t j1 = code_length - 1;
        cmp_reg32_m32(rs2, ((uint32_t *)dst->f.i.rt) + 1);
        jne_rj(0);
        int32_t j2 = code_length - 1;
        mov_reg8_imm8(branch_result_reg, 1);
        jmp_imm_short(0);
        int32_t je = code_length - 1;
        rj_patch(j1);
        rj_patch(j2);
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        rj_patch(je);
    }
    else
    {
        int32_t rs1, rs2, rt1, rt2;
        if (!rs_64bit)
        {
            rt1 = allocate_64_register1((uintptr_t)dst->f.i.rt);
            rt2 = allocate_64_register2((uintptr_t)dst->f.i.rt);
            rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
            rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
        }
        else
        {
            rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
            rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
            rt1 = allocate_64_register1((uintptr_t)dst->f.i.rt);
            rt2 = allocate_64_register2((uintptr_t)dst->f.i.rt);
        }
        cmp_reg32_reg32(rs1, rt1);
        jne_rj(0);
        int32_t j1 = code_length - 1;
        cmp_reg32_reg32(rs2, rt2);
        jne_rj(0);
        int32_t j2 = code_length - 1;
        mov_reg8_imm8(branch_result_reg, 1);
        jmp_imm_short(0);
        int32_t je = code_length - 1;
        rj_patch(j1);
        rj_patch(j2);
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        rj_patch(je);
    }
}

void gentest()
{
    uint32_t temp, temp2;

    test_reg8(branch_result_reg);
    je_near_rj(0);
    temp = code_length;
    mov_m32_imm32((void *)(&last_addr), dst->addr + (dst - 1)->f.i.immediate * 4);
    // Explicit target addr via fake_instr, not &block[slot]: an x64 block slot can be
    // uninitialised (addr 0) -> PC->addr=0 -> Count/EPC corruption on interrupt delivery.
    gencheck_interrupt_out(dst->addr + (dst - 1)->f.i.immediate * 4);
    jmp(dst->addr + (dst - 1)->f.i.immediate * 4);

    temp2 = code_length;
    code_length = temp - 4;
    put32(temp2 - temp);
    code_length = temp2;
    mov_m32_imm32((void *)(&last_addr), dst->addr + 4);
    gencheck_interrupt_out(dst->addr + 4);
    jmp(dst->addr + 4);
}

void genbeq()
{
#ifdef INTERPRET_BEQ
    gencallinterp((uintptr_t)BEQ, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BEQ, 1);
        return;
    }

    genbeq_test();
    gendelayslot();
    gentest();
#endif
}

void gentest_out()
{
    uint32_t temp, temp2;

    test_reg8(branch_result_reg);
    je_near_rj(0);
    temp = code_length;
    gen_jump_out_to(dst->addr + (dst - 1)->f.i.immediate * 4);

    temp2 = code_length;
    code_length = temp - 4;
    put32(temp2 - temp);
    code_length = temp2;
    mov_m32_imm32((void *)(&last_addr), dst->addr + 4);
    gencheck_interrupt_out(dst->addr + 4);
    jmp(dst->addr + 4);
}

void genbeq_out()
{
#ifdef INTERPRET_BEQ_OUT
    gencallinterp((uintptr_t)BEQ_OUT, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BEQ_OUT, 1);
        return;
    }

    genbeq_test();
    gendelayslot();
    gentest_out();
#endif
}

void gentest_idle()
{
    uint32_t temp, temp2;
    int32_t reg;

    reg = lru_register();
    free_register(reg);

    test_reg8(branch_result_reg);
    je_near_rj(0);
    temp = code_length;

    mov_reg32_m32(reg, (void *)(&next_interrupt));
    sub_reg32_m32(reg, (void *)(&core_Count));
    cmp_reg32_imm8(reg, 3);
    jbe_rj(0);
    int32_t j = code_length - 1;

    and_reg32_imm32(reg, 0xFFFFFFFC);
    add_m32_reg32((void *)(&core_Count), reg);
    rj_patch(j);

    temp2 = code_length;
    code_length = temp - 4;
    put32(temp2 - temp);
    code_length = temp2;
}

void genbeq_idle()
{
#ifdef INTERPRET_BEQ_IDLE
    gencallinterp((uintptr_t)BEQ_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BEQ_IDLE, 1);
        return;
    }

    genbeq_test();
    gentest_idle();
    genbeq();
#endif
}

void genbne_test()
{
    int32_t rs_64bit = is64((uintptr_t)dst->f.i.rs);
    int32_t rt_64bit = is64((uintptr_t)dst->f.i.rt);

    if (!rs_64bit && !rt_64bit)
    {
        int32_t rs = allocate_register((uintptr_t)dst->f.i.rs);
        int32_t rt = allocate_register((uintptr_t)dst->f.i.rt);

        cmp_reg32_reg32(rs, rt);
        set_reg8_cc(branch_result_reg, X64Condition::NotEqual);
    }
    else if (rs_64bit == -1)
    {
        int32_t rt1 = allocate_64_register1((uintptr_t)dst->f.i.rt);
        int32_t rt2 = allocate_64_register2((uintptr_t)dst->f.i.rt);

        cmp_reg32_m32(rt1, (uint32_t *)dst->f.i.rs);
        jne_rj(0);
        int32_t j1 = code_length - 1;
        cmp_reg32_m32(rt2, ((uint32_t *)dst->f.i.rs) + 1);
        jne_rj(0);
        int32_t j2 = code_length - 1;
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        jmp_imm_short(0);
        int32_t je = code_length - 1;
        rj_patch(j1);
        rj_patch(j2);
        mov_reg8_imm8(branch_result_reg, 1);
        rj_patch(je);
    }
    else if (rt_64bit == -1)
    {
        int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);

        cmp_reg32_m32(rs1, (uint32_t *)dst->f.i.rt);
        jne_rj(0);
        int32_t j1 = code_length - 1;
        cmp_reg32_m32(rs2, ((uint32_t *)dst->f.i.rt) + 1);
        jne_rj(0);
        int32_t j2 = code_length - 1;
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        jmp_imm_short(0);
        int32_t je = code_length - 1;
        rj_patch(j1);
        rj_patch(j2);
        mov_reg8_imm8(branch_result_reg, 1);
        rj_patch(je);
    }
    else
    {
        int32_t rs1, rs2, rt1, rt2;
        if (!rs_64bit)
        {
            rt1 = allocate_64_register1((uintptr_t)dst->f.i.rt);
            rt2 = allocate_64_register2((uintptr_t)dst->f.i.rt);
            rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
            rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
        }
        else
        {
            rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
            rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
            rt1 = allocate_64_register1((uintptr_t)dst->f.i.rt);
            rt2 = allocate_64_register2((uintptr_t)dst->f.i.rt);
        }
        cmp_reg32_reg32(rs1, rt1);
        jne_rj(0);
        int32_t j1 = code_length - 1;
        cmp_reg32_reg32(rs2, rt2);
        jne_rj(0);
        int32_t j2 = code_length - 1;
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        jmp_imm_short(0);
        int32_t je = code_length - 1;
        rj_patch(j1);
        rj_patch(j2);
        mov_reg8_imm8(branch_result_reg, 1);
        rj_patch(je);
    }
}

void genbne()
{
#ifdef INTERPRET_BNE
    gencallinterp((uintptr_t)BNE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BNE, 1);
        return;
    }

    genbne_test();
    gendelayslot();
    gentest();
#endif
}

void genbne_out()
{
#ifdef INTERPRET_BNE_OUT
    gencallinterp((uintptr_t)BNE_OUT, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BNE_OUT, 1);
        return;
    }

    genbne_test();
    gendelayslot();
    gentest_out();
#endif
}

void genbne_idle()
{
#ifdef INTERPRET_BNE_IDLE
    gencallinterp((uintptr_t)BNE_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BNE_IDLE, 1);
        return;
    }

    genbne_test();
    gentest_idle();
    genbne();
#endif
}

void genblez_test()
{
    int32_t rs_64bit = is64((uintptr_t)dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uintptr_t)dst->f.i.rs);

        cmp_reg32_imm32(rs, 0);
        set_reg8_cc(branch_result_reg, X64Condition::LessEqual);
    }
    else if (rs_64bit == -1)
    {
        cmp_m32_imm32(((uint32_t *)dst->f.i.rs) + 1, 0);
        jg_rj(0);
        int32_t jg = code_length - 1;
        jne_rj(0);
        int32_t jn = code_length - 1;
        cmp_m32_imm32((uint32_t *)dst->f.i.rs, 0);
        je_rj(0);
        int32_t je_ = code_length - 1;
        rj_patch(jg);
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        jmp_imm_short(0);
        int32_t jend = code_length - 1;
        rj_patch(jn);
        rj_patch(je_);
        mov_reg8_imm8(branch_result_reg, 1);
        rj_patch(jend);
    }
    else
    {
        int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);

        cmp_reg32_imm32(rs2, 0);
        jg_rj(0);
        int32_t jg = code_length - 1;
        jne_rj(0);
        int32_t jn = code_length - 1;
        cmp_reg32_imm32(rs1, 0);
        je_rj(0);
        int32_t je_ = code_length - 1;
        rj_patch(jg);
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        jmp_imm_short(0);
        int32_t jend = code_length - 1;
        rj_patch(jn);
        rj_patch(je_);
        mov_reg8_imm8(branch_result_reg, 1);
        rj_patch(jend);
    }
}

void genblez()
{
#ifdef INTERPRET_BLEZ
    gencallinterp((uintptr_t)BLEZ, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BLEZ, 1);
        return;
    }

    genblez_test();
    gendelayslot();
    gentest();
#endif
}

void genblez_out()
{
#ifdef INTERPRET_BLEZ_OUT
    gencallinterp((uintptr_t)BLEZ_OUT, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BLEZ_OUT, 1);
        return;
    }

    genblez_test();
    gendelayslot();
    gentest_out();
#endif
}

void genblez_idle()
{
#ifdef INTERPRET_BLEZ_IDLE
    gencallinterp((uintptr_t)BLEZ_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BLEZ_IDLE, 1);
        return;
    }

    genblez_test();
    gentest_idle();
    genblez();
#endif
}

void genbgtz_test()
{
    int32_t rs_64bit = is64((uintptr_t)dst->f.i.rs);

    if (!rs_64bit)
    {
        int32_t rs = allocate_register((uintptr_t)dst->f.i.rs);

        cmp_reg32_imm32(rs, 0);
        set_reg8_cc(branch_result_reg, X64Condition::Greater);
    }
    else if (rs_64bit == -1)
    {
        cmp_m32_imm32(((uint32_t *)dst->f.i.rs) + 1, 0);
        jl_rj(0);
        int32_t jl = code_length - 1;
        jne_rj(0);
        int32_t jn1 = code_length - 1;
        cmp_m32_imm32((uint32_t *)dst->f.i.rs, 0);
        jne_rj(0);
        int32_t jn2 = code_length - 1;
        rj_patch(jl);
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        jmp_imm_short(0);
        int32_t jend = code_length - 1;
        rj_patch(jn1);
        rj_patch(jn2);
        mov_reg8_imm8(branch_result_reg, 1);
        rj_patch(jend);
    }
    else
    {
        int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
        int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);

        cmp_reg32_imm32(rs2, 0);
        jl_rj(0);
        int32_t jl = code_length - 1;
        jne_rj(0);
        int32_t jn1 = code_length - 1;
        cmp_reg32_imm32(rs1, 0);
        jne_rj(0);
        int32_t jn2 = code_length - 1;
        rj_patch(jl);
        xor_reg32_reg32(branch_result_reg, branch_result_reg);
        jmp_imm_short(0);
        int32_t jend = code_length - 1;
        rj_patch(jn1);
        rj_patch(jn2);
        mov_reg8_imm8(branch_result_reg, 1);
        rj_patch(jend);
    }
}

void genbgtz()
{
#ifdef INTERPRET_BGTZ
    gencallinterp((uintptr_t)BGTZ, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BGTZ, 1);
        return;
    }

    genbgtz_test();
    gendelayslot();
    gentest();
#endif
}

void genbgtz_out()
{
#ifdef INTERPRET_BGTZ_OUT
    gencallinterp((uintptr_t)BGTZ_OUT, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BGTZ_OUT, 1);
        return;
    }

    genbgtz_test();
    gendelayslot();
    gentest_out();
#endif
}

void genbgtz_idle()
{
#ifdef INTERPRET_BGTZ_IDLE
    gencallinterp((uintptr_t)BGTZ_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BGTZ_IDLE, 1);
        return;
    }

    genbgtz_test();
    gentest_idle();
    genbgtz();
#endif
}

void genaddi()
{
#ifdef INTERPRET_ADDI
    gencallinterp((uintptr_t)ADDI, 0);
#else
    int32_t rs = allocate_register((uintptr_t)dst->f.i.rs);
    int32_t rt = allocate_register_w((uintptr_t)dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    add_reg32_imm32(rt, (int32_t)dst->f.i.immediate);
#endif
}

void genaddiu()
{
#ifdef INTERPRET_ADDIU
    gencallinterp((uintptr_t)ADDIU, 0);
#else
    int32_t rs = allocate_register((uintptr_t)dst->f.i.rs);
    int32_t rt = allocate_register_w((uintptr_t)dst->f.i.rt);

    const int32_t imm = dst->f.i.immediate;
    if (rt != rs)
        lea_reg32_reg32_imm32(rt, rs, imm);
    else if (imm >= INT8_MIN && imm <= INT8_MAX)
        add_reg32_imm8(rt, static_cast<uint8_t>(imm));
    else
        add_reg32_imm32(rt, imm);
#endif
}

void genslti()
{
#ifdef INTERPRET_SLTI
    gencallinterp((uintptr_t)SLTI, 0);
#else
    int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
    int32_t rt = allocate_register_w((uintptr_t)dst->f.i.rt);
    int64_t imm = (int64_t)dst->f.i.immediate;

    cmp_reg32_imm32(rs2, (uint32_t)(imm >> 32));
    jne_rj(0);
    const int32_t high_differs = code_length - 1;
    cmp_reg32_imm32(rs1, (uint32_t)imm);
    rj_patch(high_differs);
    set_reg32_cc(rt, X64Condition::Less);
#endif
}

void gensltiu()
{
#ifdef INTERPRET_SLTIU
    gencallinterp((uintptr_t)SLTIU, 0);
#else
    int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
    int32_t rt = allocate_register_w((uintptr_t)dst->f.i.rt);
    int64_t imm = (int64_t)dst->f.i.immediate;

    cmp_reg32_imm32(rs2, (uint32_t)(imm >> 32));
    jne_rj(0);
    const int32_t high_differs = code_length - 1;
    cmp_reg32_imm32(rs1, (uint32_t)imm);
    rj_patch(high_differs);
    set_reg32_cc(rt, X64Condition::Below);
#endif
}

void genandi()
{
#ifdef INTERPRET_ANDI
    gencallinterp((uintptr_t)ANDI, 0);
#else
    int32_t rs = allocate_register((uintptr_t)dst->f.i.rs);
    int32_t rt = allocate_register_w((uintptr_t)dst->f.i.rt);

    mov_reg32_reg32(rt, rs);
    and_reg32_imm32(rt, (uint16_t)dst->f.i.immediate);
#endif
}

void genori()
{
#ifdef INTERPRET_ORI
    gencallinterp((uintptr_t)ORI, 0);
#else
    int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uintptr_t)dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uintptr_t)dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    or_reg32_imm32(rt1, (uint16_t)dst->f.i.immediate);
#endif
}

void genxori()
{
#ifdef INTERPRET_XORI
    gencallinterp((uintptr_t)XORI, 0);
#else
    int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uintptr_t)dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uintptr_t)dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    xor_reg32_imm32(rt1, (uint16_t)dst->f.i.immediate);
#endif
}

void genlui()
{
#ifdef INTERPRET_LUI
    gencallinterp((uintptr_t)LUI, 0);
#else
    int32_t rt = allocate_register_w((uintptr_t)dst->f.i.rt);

    mov_reg32_imm32(rt, (uint32_t)dst->f.i.immediate << 16);
#endif
}

void gentestl()
{
    uint32_t temp, temp2;

    test_reg8(branch_result_reg);
    je_near_rj(0);
    temp = code_length;
    gendelayslot();
    mov_m32_imm32((void *)(&last_addr), dst->addr + (dst - 1)->f.i.immediate * 4);
    // Explicit target addr via fake_instr, not &block[slot]: an x64 block slot can be
    // uninitialised (addr 0) -> PC->addr=0 -> Count/EPC corruption on interrupt delivery.
    gencheck_interrupt_out(dst->addr + (dst - 1)->f.i.immediate * 4);
    jmp(dst->addr + (dst - 1)->f.i.immediate * 4);

    temp2 = code_length;
    code_length = temp - 4;
    put32(temp2 - temp);
    code_length = temp2;
    genupdate_count(dst->addr - 4);
    mov_m32_imm32((void *)(&last_addr), dst->addr + 4);
    gencheck_interrupt_out(dst->addr + 4);
    jmp(dst->addr + 4);
}

void genbeql()
{
#ifdef INTERPRET_BEQL
    gencallinterp((uintptr_t)BEQL, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BEQL, 1);
        return;
    }

    genbeq_test();
    free_all_registers();
    gentestl();
#endif
}

void gentestl_out()
{
    uint32_t temp, temp2;

    test_reg8(branch_result_reg);
    je_near_rj(0);
    temp = code_length;
    gendelayslot();
    gen_jump_out_to(dst->addr + (dst - 1)->f.i.immediate * 4);

    temp2 = code_length;
    code_length = temp - 4;
    put32(temp2 - temp);
    code_length = temp2;
    genupdate_count(dst->addr - 4);
    mov_m32_imm32((void *)(&last_addr), dst->addr + 4);
    gencheck_interrupt_out(dst->addr + 4);
    jmp(dst->addr + 4);
}

void genbeql_out()
{
#ifdef INTERPRET_BEQL_OUT
    gencallinterp((uintptr_t)BEQL_OUT, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BEQL_OUT, 1);
        return;
    }

    genbeq_test();
    free_all_registers();
    gentestl_out();
#endif
}

void genbeql_idle()
{
#ifdef INTERPRET_BEQL_IDLE
    gencallinterp((uintptr_t)BEQL_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BEQL_IDLE, 1);
        return;
    }

    genbeq_test();
    gentest_idle();
    genbeql();
#endif
}

void genbnel()
{
#ifdef INTERPRET_BNEL
    gencallinterp((uintptr_t)BNEL, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BNEL, 1);
        return;
    }

    genbne_test();
    free_all_registers();
    gentestl();
#endif
}

void genbnel_out()
{
#ifdef INTERPRET_BNEL_OUT
    gencallinterp((uintptr_t)BNEL_OUT, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BNEL_OUT, 1);
        return;
    }

    genbne_test();
    free_all_registers();
    gentestl_out();
#endif
}

void genbnel_idle()
{
#ifdef INTERPRET_BNEL_IDLE
    gencallinterp((uintptr_t)BNEL_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BNEL_IDLE, 1);
        return;
    }

    genbne_test();
    gentest_idle();
    genbnel();
#endif
}

void genblezl()
{
#ifdef INTERPRET_BLEZL
    gencallinterp((uintptr_t)BLEZL, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BLEZL, 1);
        return;
    }

    genblez_test();
    free_all_registers();
    gentestl();
#endif
}

void genblezl_out()
{
#ifdef INTERPRET_BLEZL_OUT
    gencallinterp((uintptr_t)BLEZL_OUT, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BLEZL_OUT, 1);
        return;
    }

    genblez_test();
    free_all_registers();
    gentestl_out();
#endif
}

void genblezl_idle()
{
#ifdef INTERPRET_BLEZL_IDLE
    gencallinterp((uintptr_t)BLEZL_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BLEZL_IDLE, 1);
        return;
    }

    genblez_test();
    gentest_idle();
    genblezl();
#endif
}

void genbgtzl()
{
#ifdef INTERPRET_BGTZL
    gencallinterp((uintptr_t)BGTZL, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BGTZL, 1);
        return;
    }

    genbgtz_test();
    free_all_registers();
    gentestl();
#endif
}

void genbgtzl_out()
{
#ifdef INTERPRET_BGTZL_OUT
    gencallinterp((uintptr_t)BGTZL_OUT, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BGTZL_OUT, 1);
        return;
    }

    genbgtz_test();
    free_all_registers();
    gentestl_out();
#endif
}

void genbgtzl_idle()
{
#ifdef INTERPRET_BGTZL_IDLE
    gencallinterp((uintptr_t)BGTZL_IDLE, 1);
#else
    if (((dst->addr & 0xFFF) == 0xFFC && (dst->addr < 0x80000000 || dst->addr >= 0xC0000000)) ||
        !g_core->cfg->is_compiled_jump_enabled)
    {
        gencallinterp((uintptr_t)BGTZL_IDLE, 1);
        return;
    }

    genbgtz_test();
    gentest_idle();
    genbgtzl();
#endif
}

void gendaddi()
{
#ifdef INTERPRET_DADDI
    gencallinterp((uintptr_t)DADDI, 0);
#else
    int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uintptr_t)dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uintptr_t)dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    add_reg32_imm32(rt1, dst->f.i.immediate);
    adc_reg32_imm32(rt2, (int32_t)dst->f.i.immediate >> 31);
#endif
}

void gendaddiu()
{
#ifdef INTERPRET_DADDIU
    gencallinterp((uintptr_t)DADDIU, 0);
#else
    int32_t rs1 = allocate_64_register1((uintptr_t)dst->f.i.rs);
    int32_t rs2 = allocate_64_register2((uintptr_t)dst->f.i.rs);
    int32_t rt1 = allocate_64_register1_w((uintptr_t)dst->f.i.rt);
    int32_t rt2 = allocate_64_register2_w((uintptr_t)dst->f.i.rt);

    mov_reg32_reg32(rt1, rs1);
    mov_reg32_reg32(rt2, rs2);
    add_reg32_imm32(rt1, dst->f.i.immediate);
    adc_reg32_imm32(rt2, (int32_t)dst->f.i.immediate >> 31);
#endif
}

void genldl()
{
    gencallinterp((uintptr_t)LDL, 0);
}

void genldr()
{
    gencallinterp((uintptr_t)LDR, 0);
}

enum class MemorySize
{
    Byte,
    Half,
    Word,
    Doubleword,
};

using MemoryHandler = void (*)();

// R8 holds the guest address. R9 holds the handler pointer on the table path.
static void gen_rdram_test(MemoryHandler *handlers, MemoryHandler rdram_handler)
{
    mov_reg32_reg32(R9, R8);
    if (fast_memory)
    {
        and_reg32_imm32(R9, 0xDF800000);
        cmp_reg32_imm32(R9, 0x80000000);
    }
    else
    {
        shr_reg32_imm8(R9, 16);
        mov_reg32_preg32x4pimm64(R9, R9, (uintptr_t)handlers);
        mov_reg64_imm64(R10, (uintptr_t)rdram_handler);
        cmp_reg64_reg64(R9, R10);
    }
}

static void gen_memory_handler_call(MemoryHandler *handlers)
{
    if (fast_memory)
    {
        mov_reg32_reg32(R9, R8);
        shr_reg32_imm8(R9, 16);
        mov_reg32_preg32x4pimm64(R9, R9, (uintptr_t)handlers);
    }
    call_reg64(R9);
}

// Use R8/R9 as scratch so normal register allocation continues across the RDRAM path.
static void gen_integer_load(MemorySize size, bool sign_extend, MemoryHandler *handlers, MemoryHandler rdram_handler)
{
    const auto target = (uintptr_t)dst->f.i.rt;
    const auto base = allocate_register((uintptr_t)dst->f.i.rs);
    lea_reg32_reg32_imm32(R8, base, dst->f.i.immediate);
    gen_rdram_test(handlers, rdram_handler);
    jne_near_rj(0);
    const int32_t slow = code_length - 4;

    and_reg32_imm32(R8, 0x7FFFFF);
    switch (size)
    {
    case MemorySize::Byte:
        xor_reg8_imm8(R8, 3);
        if (sign_extend)
            movsx_reg32_8preg32pimm32_r11(R8, R8, (uintptr_t)rdram);
        else
            movzx_reg32_8preg32pimm32_r11(R8, R8, (uintptr_t)rdram);
        break;
    case MemorySize::Half:
        xor_reg8_imm8(R8, 2);
        if (sign_extend)
            movsx_reg32_16preg32pimm32_r11(R8, R8, (uintptr_t)rdram);
        else
            movzx_reg32_16preg32pimm32_r11(R8, R8, (uintptr_t)rdram);
        break;
    case MemorySize::Doubleword:
        mov_reg32_preg32pimm32_r11(R9, R8, (uintptr_t)rdram);
        mov_reg32_preg32pimm32_r11(R8, R8, (uintptr_t)rdram + 4);
        break;
    case MemorySize::Word:
        mov_reg32_preg32pimm32_r11(R8, R8, (uintptr_t)rdram);
        break;
    }

    const int32_t continuation = code_length;
    write_back_registers_for_call();
    mov_m64_imm64(&PC, (uintptr_t)(dst + 1));
    mov_m32_reg32(&address, R8);
    mov_m64_imm64(&rdword, target);
    gen_memory_handler_call(handlers);
    reload_registers_after_call(target);

    switch (size)
    {
    case MemorySize::Byte:
        if (sign_extend)
            movsx_reg32_m8(R8, (unsigned char *)target);
        else
        {
            mov_reg32_m32(R8, (void *)target);
            and_reg32_imm32(R8, 0xFF);
        }
        break;
    case MemorySize::Half:
        if (sign_extend)
            movsx_reg32_m16(R8, (uint16_t *)target);
        else
        {
            mov_reg32_m32(R8, (void *)target);
            and_reg32_imm32(R8, 0xFFFF);
        }
        break;
    case MemorySize::Doubleword:
        mov_reg32_m32(R9, (void *)(target + 4));
        [[fallthrough]];
    case MemorySize::Word:
        mov_reg32_m32(R8, (void *)target);
        break;
    }
    defer_slow_path(slow, continuation);

    discard_clean_32bit_mappings();
    if (size == MemorySize::Doubleword || (size == MemorySize::Word && !sign_extend))
    {
        int32_t low, high;
        allocate_64_register_overwrite(target, low, high);
        mov_reg32_reg32(low, R8);
        if (size == MemorySize::Doubleword)
            mov_reg32_reg32(high, R9);
        else
            xor_reg32_reg32(high, high);
    }
    else
    {
        mov_reg32_reg32(allocate_register_w(target), R8);
    }
}

static void gen_integer_store(MemorySize size, MemoryHandler *handlers, MemoryHandler rdram_handler)
{
    const auto base = allocate_register((uintptr_t)dst->f.i.rs);
    lea_reg32_reg32_imm32(R8, base, dst->f.i.immediate);
    const auto target = (uintptr_t)dst->f.i.rt;
    const auto low = size == MemorySize::Doubleword ? allocate_64_register1(target) : allocate_register(target);
    const auto high = size == MemorySize::Doubleword ? allocate_64_register2(target) : -1;
    gen_rdram_test(handlers, rdram_handler);
    jne_near_rj(0);
    const int32_t slow = code_length - 4;

    mov_reg32_reg32(R9, R8);
    and_reg32_imm32(R9, 0x7FFFFF);
    switch (size)
    {
    case MemorySize::Byte:
        xor_reg8_imm8(R9, 3);
        mov_preg32pimm32_reg8_r11(R9, (uintptr_t)rdram, low);
        break;
    case MemorySize::Half:
        xor_reg8_imm8(R9, 2);
        mov_preg32pimm32_reg16_r11(R9, (uintptr_t)rdram, low);
        break;
    case MemorySize::Doubleword:
        mov_preg32pimm32_reg32_r11(R9, (uintptr_t)rdram + 4, low);
        mov_preg32pimm32_reg32_r11(R9, (uintptr_t)rdram, high);
        break;
    case MemorySize::Word:
        mov_preg32pimm32_reg32_r11(R9, (uintptr_t)rdram, low);
        break;
    }

    const int32_t continuation = code_length;
    write_back_registers_for_call();
    mov_m32_reg32(&address, R8);
    switch (size)
    {
    case MemorySize::Byte:
        mov_m8_reg8(&g_byte, low);
        break;
    case MemorySize::Half:
        mov_m16_reg16(&hword, low);
        break;
    case MemorySize::Word:
        mov_m32_reg32(&word, low);
        break;
    case MemorySize::Doubleword:
        mov_m32_reg32(&dword, low);
        mov_m32_reg32((uint32_t *)&dword + 1, high);
        break;
    }
    mov_m64_imm64(&PC, (uintptr_t)(dst + 1));
    gen_memory_handler_call(handlers);
    reload_registers_after_call();
    mov_reg32_m32(R8, &address);
    defer_slow_path(slow, continuation);

    discard_clean_32bit_mappings();
    gen_check_invalidate(R8);
}

void genlb()
{
#ifdef INTERPRET_LB
    gencallinterp((uintptr_t)LB, 0);
#else
    gen_integer_load(MemorySize::Byte, true, readmemb, read_rdramb);
#endif
}

void genlh()
{
#ifdef INTERPRET_LH
    gencallinterp((uintptr_t)LH, 0);
#else
    gen_integer_load(MemorySize::Half, true, readmemh, read_rdramh);
#endif
}

void genlwl()
{
    gencallinterp((uintptr_t)LWL, 0);
}

void genlw()
{
#ifdef INTERPRET_LW
    gencallinterp((uintptr_t)LW, 0);
#else
    gen_integer_load(MemorySize::Word, true, readmem, read_rdram);
#endif
}

void genlbu()
{
#ifdef INTERPRET_LBU
    gencallinterp((uintptr_t)LBU, 0);
#else
    gen_integer_load(MemorySize::Byte, false, readmemb, read_rdramb);
#endif
}

void genlhu()
{
#ifdef INTERPRET_LHU
    gencallinterp((uintptr_t)LHU, 0);
#else
    gen_integer_load(MemorySize::Half, false, readmemh, read_rdramh);
#endif
}

void genlwr()
{
    gencallinterp((uintptr_t)LWR, 0);
}

void genlwu()
{
#ifdef INTERPRET_LWU
    gencallinterp((uintptr_t)LWU, 0);
#else
    gen_integer_load(MemorySize::Word, false, readmem, read_rdram);
#endif
}

void gensb()
{
#ifdef INTERPRET_SB
    gencallinterp((uintptr_t)SB, 0);
#else
    gen_integer_store(MemorySize::Byte, writememb, write_rdramb);
#endif
}

void gensh()
{
#ifdef INTERPRET_SH
    gencallinterp((uintptr_t)SH, 0);
#else
    gen_integer_store(MemorySize::Half, writememh, write_rdramh);
#endif
}

void genswl()
{
    gencallinterp((uintptr_t)SWL, 0);
}

void gensw()
{
#ifdef INTERPRET_SW
    gencallinterp((uintptr_t)SW, 0);
#else
    gen_integer_store(MemorySize::Word, writemem, write_rdram);
#endif
}

void gensdl()
{
    gencallinterp((uintptr_t)SDL, 0);
}

void gensdr()
{
    gencallinterp((uintptr_t)SDR, 0);
}

void genswr()
{
    gencallinterp((uintptr_t)SWR, 0);
}

void gencheck_cop1_unusable()
{
    free_all_registers();
    simplify_access();
    test_m32_imm32((uint32_t *)&core_Status, 0x20000000);
    jne_rj(0);
    const int32_t skip = code_length - 1;

    gencallinterp((uintptr_t)check_cop1_unusable, 0);

    rj_patch(skip);
}

void genlwc1()
{
#ifdef INTERPRET_LWC1
    gencallinterp((uintptr_t)LWC1, 0);
#else
    gencheck_cop1_unusable();

    mov_eax_memoffs32((uint32_t *)(&reg[dst->f.lf.base]));
    add_eax_imm32((int32_t)dst->f.lf.offset);
    mov_reg32_reg32(EBX, EAX);
    if (fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm64(EAX, EAX, (uintptr_t)readmem);
        cmp_reg32_imm32(EAX, (uintptr_t)read_rdram);
    }
    jne_near_rj(0);
    const int32_t slow = code_length - 4;

    and_reg32_imm32(EBX, 0x7FFFFF);
    mov_reg32_preg32pimm32_r11(EAX, EBX, (uintptr_t)rdram);
    mov_reg64_m64(EBX, (void *)(&reg_cop1_simple[dst->f.lf.ft])); // 64-bit: this is a float* pointer
    mov_preg32_reg32(EBX, EAX);

    const int32_t continuation = code_length;
    mov_m64_imm64((void *)(&PC), (uintptr_t)(dst + 1));
    mov_m32_reg32((void *)(&address), EBX);
    mov_reg64_m64(EDX, (void *)(&reg_cop1_simple[dst->f.lf.ft])); // 64-bit: this is a float* pointer
    mov_m64_reg64((void *)(&rdword), EDX);
    shr_reg32_imm8(EBX, 16);
    mov_reg32_preg32x4pimm64(EBX, EBX, (uintptr_t)readmem);
    call_reg64(EBX);
    defer_slow_path(slow, continuation);
#endif
}

void genldc1()
{
#ifdef INTERPRET_LDC1
    gencallinterp((uintptr_t)LDC1, 0);
#else
    gencheck_cop1_unusable();

    mov_eax_memoffs32((uint32_t *)(&reg[dst->f.lf.base]));
    add_eax_imm32((int32_t)dst->f.lf.offset);
    mov_reg32_reg32(EBX, EAX);
    if (fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm64(EAX, EAX, (uintptr_t)readmemd);
        cmp_reg32_imm32(EAX, (uintptr_t)read_rdramd);
    }
    jne_near_rj(0);
    const int32_t slow = code_length - 4;

    and_reg32_imm32(EBX, 0x7FFFFF);
    mov_reg32_preg32pimm32_r11(EAX, EBX, (uintptr_t)rdram + 4);
    mov_reg32_preg32pimm32_r11(ECX, EBX, (uintptr_t)rdram);
    mov_reg64_m64(EBX, (void *)(&reg_cop1_double[dst->f.lf.ft])); // 64-bit: this is a double* pointer
    mov_preg32_reg32(EBX, EAX);
    mov_preg32pimm32_reg32(EBX, 4, ECX);

    const int32_t continuation = code_length;
    mov_m64_imm64((void *)(&PC), (uintptr_t)(dst + 1));
    mov_m32_reg32((void *)(&address), EBX);
    mov_reg64_m64(EDX, (void *)(&reg_cop1_double[dst->f.lf.ft])); // 64-bit: this is a double* pointer
    mov_m64_reg64((void *)(&rdword), EDX);
    shr_reg32_imm8(EBX, 16);
    mov_reg32_preg32x4pimm64(EBX, EBX, (uintptr_t)readmemd);
    call_reg64(EBX);
    defer_slow_path(slow, continuation);
#endif
}

void gencache()
{
}

void genld()
{
#ifdef INTERPRET_LD
    gencallinterp((uintptr_t)LD, 0);
#else
    gen_integer_load(MemorySize::Doubleword, false, readmemd, read_rdramd);
#endif
}

void genswc1()
{
#ifdef INTERPRET_SWC1
    gencallinterp((uintptr_t)SWC1, 0);
#else
    gencheck_cop1_unusable();

    mov_reg64_m64(EDX, (void *)(&reg_cop1_simple[dst->f.lf.ft])); // 64-bit: this is a float* pointer
    mov_reg32_preg32(ECX, EDX);
    mov_eax_memoffs32((uint32_t *)(&reg[dst->f.lf.base]));
    add_eax_imm32((int32_t)dst->f.lf.offset);
    mov_reg32_reg32(EBX, EAX);
    if (fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm64(EAX, EAX, (uintptr_t)writemem);
        cmp_reg32_imm32(EAX, (uintptr_t)write_rdram);
    }
    jne_near_rj(0);
    const int32_t slow = code_length - 4;

    mov_reg32_reg32(EAX, EBX);
    and_reg32_imm32(EBX, 0x7FFFFF);
    mov_preg32pimm32_reg32_r11(EBX, (uintptr_t)rdram, ECX);

    const int32_t continuation = code_length;
    mov_m64_imm64((void *)(&PC), (uintptr_t)(dst + 1));
    mov_m32_reg32((void *)(&address), EBX);
    mov_m32_reg32((void *)(&word), ECX);
    shr_reg32_imm8(EBX, 16);
    mov_reg32_preg32x4pimm64(EBX, EBX, (uintptr_t)writemem);
    call_reg64(EBX);
    mov_eax_memoffs32((uint32_t *)(&address));
    defer_slow_path(slow, continuation);
    // EAX holds the store's target address here. Do the self-modifying-code
    // invalidation check in C (no 64-bit pointer truncation).
    gen_check_invalidate();
#endif
}

void gensdc1()
{
#ifdef INTERPRET_SDC1
    gencallinterp((uintptr_t)SDC1, 0);
#else
    gencheck_cop1_unusable();

    mov_reg64_m64(ESI, (void *)(&reg_cop1_double[dst->f.lf.ft])); // 64-bit: this is a double* pointer
    mov_reg32_preg32(ECX, ESI);
    mov_reg32_preg32pimm32(EDX, ESI, 4);
    mov_eax_memoffs32((uint32_t *)(&reg[dst->f.lf.base]));
    add_eax_imm32((int32_t)dst->f.lf.offset);
    mov_reg32_reg32(EBX, EAX);
    if (fast_memory)
    {
        and_eax_imm32(0xDF800000);
        cmp_eax_imm32(0x80000000);
    }
    else
    {
        shr_reg32_imm8(EAX, 16);
        mov_reg32_preg32x4pimm64(EAX, EAX, (uintptr_t)writememd);
        cmp_reg32_imm32(EAX, (uintptr_t)write_rdramd);
    }
    jne_near_rj(0);
    const int32_t slow = code_length - 4;

    mov_reg32_reg32(EAX, EBX);
    and_reg32_imm32(EBX, 0x7FFFFF);
    mov_preg32pimm32_reg32_r11(EBX, (uintptr_t)rdram + 4, ECX);
    mov_preg32pimm32_reg32_r11(EBX, (uintptr_t)rdram, EDX);

    const int32_t continuation = code_length;
    mov_m64_imm64((void *)(&PC), (uintptr_t)(dst + 1));
    mov_m32_reg32((void *)(&address), EBX);
    mov_m32_reg32((void *)(&dword), ECX);
    mov_m32_reg32((uint32_t *)(&dword) + 1, EDX);
    shr_reg32_imm8(EBX, 16);
    mov_reg32_preg32x4pimm64(EBX, EBX, (uint64_t)writememd);
    call_reg64(EBX);
    mov_eax_memoffs32((uint32_t *)(&address));
    defer_slow_path(slow, continuation);
    // EAX holds the store's target address here. Do the self-modifying-code
    // invalidation check in C (no 64-bit pointer truncation).
    gen_check_invalidate();
#endif
}

void gensd()
{
#ifdef INTERPRET_SD
    gencallinterp((uintptr_t)SD, 0);
#else
    gen_integer_store(MemorySize::Doubleword, writememd, write_rdramd);
#endif
}

void genll()
{
    gencallinterp((uintptr_t)LL, 0);
}

void gensc()
{
    gencallinterp((uintptr_t)SC, 0);
}
