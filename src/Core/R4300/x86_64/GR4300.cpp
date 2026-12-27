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
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <Alloc.hpp>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

namespace
{
struct JumpDispatcher
{
    const unsigned char *immediate;
    const unsigned char *after_interrupt;
    const unsigned char *link_out;
    const unsigned char *fallback;
};

struct JumpLinkRequest
{
    uint32_t target_addr{};
    unsigned char *patch_end{};
    unsigned char *far_trampoline{};
    const unsigned char *resolved_target{};
};

struct PatchedJumpLink
{
    unsigned char *patch_addr;
    std::array<unsigned char, 5> original_bytes;
};

struct alignas(16) JumpCacheEntry
{
    uint32_t guest_addr;
    uint32_t epoch;
    const unsigned char *target;
};
static_assert(sizeof(JumpCacheEntry) == 16);
static_assert(offsetof(JumpCacheEntry, epoch) == 4);
static_assert(offsetof(JumpCacheEntry, target) == 8);

constexpr uint32_t jump_cache_size = 4096;
constexpr uint32_t jump_cache_offset_mask = (jump_cache_size - 1) << 4;

struct JumpCache
{
    uint32_t epoch{1};
    JumpCacheEntry entries[jump_cache_size]{};
};

JumpCache g_jump_cache;

enum class MemorySize
{
    Byte,
    Half,
    Word,
    Doubleword,
};

using MemoryHandler = void (*)();

struct MemoryHandlers
{
    MemoryHandler *table;
    MemoryHandler rdram;
    const unsigned char *entry{};
};

struct MemoryHelpers
{
    std::array<MemoryHandlers, 4> reads{{
        {g_r4300.readmemb, read_rdramb},
        {g_r4300.readmemh, read_rdramh},
        {g_r4300.readmem, read_rdram},
        {g_r4300.readmemd, read_rdramd},
    }};
    std::array<MemoryHandlers, 4> writes{{
        {g_r4300.writememb, write_rdramb},
        {g_r4300.writememh, write_rdramh},
        {g_r4300.writemem, write_rdram},
        {g_r4300.writememd, write_rdramd},
    }};
    const unsigned char *invalidate{};
    const unsigned char *call_r9{};
    const unsigned char *cop1_unusable{};
};

struct CodegenInternal
{
    precomp_instr fake_instr{};
    uint64_t eax{};
    uint64_t ebx{};
    uint64_t ecx{};
    uint64_t edx{};
    uint64_t esp{};
    uint64_t ebp{};
    uint64_t esi{};
    uint64_t edi{};
    std::optional<JumpDispatcher> dispatcher;
    JumpLinkRequest link_request{};
    std::vector<PatchedJumpLink> patched_links;
};

CodegenInternal g_codegeni;
} // namespace

// x64 self-modifying-code invalidation check, called from generated store code.
// Replaces the old inline sequence that read 64-bit pointers (blocks[page],
// ->block, [i].ops) as 32-bit and indexed blocks[] with the wrong (x4) scale,
// truncating pointers to garbage/0 and crashing. `g_r4300.address` holds
// the store target, published by the emitter (dynarec_emit_check_invalidate) before the call.
static void dynarec_mem_invalidate()
{
    uint32_t page = g_r4300.address >> 12;
    if (!g_r4300.invalid_code[page] && g_r4300.blocks[page] && g_r4300.blocks[page]->block &&
        g_r4300.blocks[page]->block[(g_r4300.address & 0xFFF) / 4].ops != NOTCOMPILED)
        g_r4300.invalid_code[page] = 1;
}

static void dynarec_emit_memory_handler_lookup(MemoryHandler *table)
{
    mov_reg32_reg32(R9, R8);
    shr_reg32_imm8(R9, 16);
    mov_reg32_preg32x4pimm64(R9, R9, reinterpret_cast<uintptr_t>(table));
}

static MemoryHelpers build_memory_helpers()
{
    MemoryHelpers helpers;
    constexpr int32_t capacity = 512;
    auto *code = static_cast<unsigned char *>(malloc_exec(capacity));
    if (!code) return helpers;

    const auto saved_assembler = g_dynarec.assembler;
    g_dynarec.assembler = {.max_code_length = capacity, .inst_pointer = &code};

    for (auto *group : {&helpers.reads, &helpers.writes})
    {
        for (auto &handlers : *group)
        {
            handlers.entry = code + g_dynarec.assembler.code_length;
            mov_m64_reg64(&g_dynarec.runtime.return_address, ESP);
            dynarec_emit_memory_handler_lookup(handlers.table);
            jmp_reg64(R9);
        }
    }

    helpers.invalidate = code + g_dynarec.assembler.code_length;
    mov_reg64_imm64(R9, reinterpret_cast<uintptr_t>(dynarec_mem_invalidate));
    helpers.call_r9 = code + g_dynarec.assembler.code_length;
    mov_m64_reg64(&g_dynarec.runtime.return_address, ESP);
    jmp_reg64(R9);

    helpers.cop1_unusable = code + g_dynarec.assembler.code_length;
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(raise_cop1_unusable));
    call_reg64(EAX);
    ud2();

    assert(g_dynarec.assembler.code_length <= capacity);
    g_dynarec.assembler = saved_assembler;
    return helpers;
}

static const MemoryHelpers &memory_helpers()
{
    static const auto helpers = build_memory_helpers();
    return helpers;
}

void dynarec_invalidate_jump_cache()
{
    for (const auto &link : g_codegeni.patched_links)
        std::memcpy(link.patch_addr, link.original_bytes.data(), link.original_bytes.size());
    g_codegeni.patched_links.clear();
    if (++g_jump_cache.epoch == 0)
    {
        std::memset(g_jump_cache.entries, 0, sizeof(g_jump_cache.entries));
        g_jump_cache.epoch = 1;
    }
}

static void dynarec_resolve_and_link_out()
{
    g_codegeni.link_request.resolved_target = nullptr;
    if (g_r4300.skip_jump) return;

    const uint32_t target = g_codegeni.link_request.target_addr;
    const uint32_t page = target >> 12;
    const uint32_t alias_page = (target ^ 0x20000000u) >> 12;
    if (g_r4300.invalid_code[page] || g_r4300.invalid_code[alias_page]) return;

    const precomp_block *block = g_r4300.blocks[page];
    if (!block || !block->block || !block->code) return;

    const precomp_instr &instr = block->block[(target & 0xFFF) >> 2];
    if (instr.ops == NOTCOMPILED || instr.ops == NOTCOMPILED2) return;

    const unsigned char *resolved =
        instr.reg_cache_infos.need_map ? instr.reg_cache_infos.jump_wrapper : block->code + instr.local_addr;

    unsigned char *patch_end = g_codegeni.link_request.patch_end;
    unsigned char *patch_addr = patch_end - 5;
    assert(patch_addr[0] == 0xE8);

    const auto next_rip = reinterpret_cast<intptr_t>(patch_end);
    int64_t disp = reinterpret_cast<intptr_t>(resolved) - next_rip;
    if (disp < INT32_MIN || disp > INT32_MAX)
    {
        unsigned char *trampoline = g_codegeni.link_request.far_trampoline;
        std::memcpy(trampoline + 6, &resolved, sizeof(resolved));
        disp = reinterpret_cast<intptr_t>(trampoline) - next_rip;
        assert(disp >= INT32_MIN && disp <= INT32_MAX);
    }

    PatchedJumpLink link{patch_addr, {}};
    std::memcpy(link.original_bytes.data(), patch_addr, link.original_bytes.size());
    g_codegeni.patched_links.push_back(link);

    const auto rel32 = static_cast<int32_t>(disp);
    unsigned char patched[5];
    patched[0] = 0xE9;
    std::memcpy(patched + 1, &rel32, sizeof(rel32));
    std::memcpy(patch_addr, patched, sizeof(patched));

    g_codegeni.link_request.resolved_target = resolved;
}

static void dynarec_emit_check_invalidate(int32_t address_reg = EAX)
{
    // The helper has no work when this page is already invalid; defer publishing
    // g_r4300.address so fast-path stores don't dirty that hot cache line.
    const int32_t page_reg = address_reg == R9 ? R10 : R9;
    mov_reg32_reg32(page_reg, address_reg);
    shr_reg32_imm8(page_reg, 12);
    cmp_preg32pimm32_imm8_r11(page_reg, (uintptr_t)g_r4300.invalid_code, 0);
    je_near_rj(0);
    const int32_t slow = g_dynarec.assembler.code_length - 4;
    const int32_t continuation = g_dynarec.assembler.code_length;
    mov_m32_reg32(&g_r4300.address, address_reg);
    write_back_registers_for_call();
    const auto &entry = memory_helpers().invalidate;
    if (entry)
    {
        call_shared_helper(&entry);
    }
    else
    {
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(dynarec_mem_invalidate));
        call_reg64(EAX);
    }
    reload_registers_after_call();
    defer_slow_path(slow, continuation);
}

int32_t dynarec_emit_not_compiled_stubs(precomp_instr *first, int32_t count)
{
    if (count == 0) return 0;

    constexpr int32_t stub_size = 5;
    const auto first_return = g_dynarec.assembler.code_length + stub_size;
    reserve_code(g_dynarec.assembler.code_length + static_cast<size_t>(count) * stub_size);
    for (int32_t i = 0; i < count; ++i)
    {
        put8(0xE8);
        put32((count - i - 1) * stub_size);
    }

    pop_reg32(EAX);
    lea_reg64_rip_relative(ECX, first_return - (g_dynarec.assembler.code_length + 7));
    sub_reg32_reg32(EAX, ECX);
    imul_reg32_imm32(EAX, 0xCCCCCCCDu * static_cast<uint32_t>(sizeof(precomp_instr)));
    mov_reg64_imm64(ECX, reinterpret_cast<uintptr_t>(first));
    add_reg64_reg64(EAX, ECX);
    mov_m64_reg64(&g_r4300.PC, EAX);
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(NOTCOMPILED));
    call_reg64(EAX);
    ud2();
    return stub_size;
}

void dynarec_emit_link_subblock()
{
    free_all_registers();
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_debug()
{
    // free_all_registers();
    mov_m64_reg64((void *)&g_codegeni.eax, EAX);
    mov_m64_reg64((void *)&g_codegeni.ebx, EBX);
    mov_m64_reg64((void *)&g_codegeni.ecx, ECX);
    mov_m64_reg64((void *)&g_codegeni.edx, EDX);
    mov_m64_reg64((void *)&g_codegeni.esp, ESP);
    mov_m64_reg64((void *)&g_codegeni.ebp, EBP);
    mov_m64_reg64((void *)&g_codegeni.esi, ESI);
    mov_m64_reg64((void *)&g_codegeni.edi, EDI);

    mov_m64_imm64((void *)(&g_r4300.PC), (uintptr_t)(g_recomp.dst));
    mov_m32_imm32((void *)(&g_r4300.vr_op), (uintptr_t)(g_recomp.src));
    mov_reg64_imm64(EAX, (uintptr_t)debug);
    call_reg64(EAX);

    mov_reg64_m64(EAX, (void *)&g_codegeni.eax);
    mov_reg64_m64(EBX, (void *)&g_codegeni.ebx);
    mov_reg64_m64(ECX, (void *)&g_codegeni.ecx);
    mov_reg64_m64(EDX, (void *)&g_codegeni.edx);
    mov_reg64_m64(ESP, (void *)&g_codegeni.esp);
    mov_reg64_m64(EBP, (void *)&g_codegeni.ebp);
    mov_reg64_m64(ESI, (void *)&g_codegeni.esi);
    mov_reg64_m64(EDI, (void *)&g_codegeni.edi);
}

void dynarec_emit_interpreter_call(uintptr_t addr, int32_t jump)
{
    free_all_registers();
    simplify_access();
    if (jump) mov_m8_imm8(&g_r4300.dynarec_interp, 1);
    if (g_recomp.dst_block) mov_m64_imm64(&g_r4300.actual, reinterpret_cast<uintptr_t>(g_recomp.dst_block));
    mov_m64_imm64((void *)(&g_r4300.PC), (uintptr_t)(g_recomp.dst));
    mov_reg64_imm64(EAX, addr);
    call_reg64(EAX);
    if (jump)
    {
        mov_m8_imm8(&g_r4300.dynarec_interp, 0);
        mov_reg64_imm64(EAX, (uintptr_t)dynarec_jump);
        call_reg64(EAX);
    }
}

void dynarec_emit_update_count(uint32_t addr)
{
    mov_reg32_imm32(EAX, addr);
    sub_reg32_m32(EAX, (void *)(&g_r4300.last_addr));
    shr_reg32_imm8(EAX, 1);
    add_reg32_m32(EAX, (void *)(&core_Count));
    mov_m32_reg32((void *)(&core_Count), EAX);
}

void dynarec_emit_delay_slot()
{
    const bool nop = dynarec_delay_slot_is_nop();
    if (!nop) mov_m8_imm8(&g_r4300.delay_slot, 1);
    dynarec_compile_delay_slot();

    free_all_registers();
    dynarec_emit_update_count(g_recomp.dst->addr + 4);

    if (!nop) mov_m8_imm8(&g_r4300.delay_slot, 0);
}

void dynarec_emit_ni()
{
}

void dynarec_emit_reserved()
{
}

void dynarec_emit_check_interrupt(uintptr_t instr_structure)
{
    mov_eax_memoffs32((void *)(&g_r4300.next_interrupt));
    cmp_reg32_m32(EAX, (void *)&core_Count);
    ja_rj(0);
    int32_t skip = g_dynarec.assembler.code_length - 1;
    mov_m64_imm64((void *)(&g_r4300.PC), instr_structure);
    mov_reg64_imm64(EAX, (uintptr_t)gen_interrupt);
    call_reg64(EAX);
    rj_patch(skip);
}

static void dynarec_emit_check_interrupt_out(uint32_t addr)
{
    // Callers run dynarec_emit_update_count right before this, leaving core_Count in EAX.
    mov_m32_imm32(&g_r4300.last_addr, addr);
    cmp_reg32_m32(EAX, &g_r4300.next_interrupt);
    jb_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 1;
    call_interrupt_delivery();
    rj_patch(skip);
}

void dynarec_emit_interrupt_delivery()
{
    // Use R13 (callee-saved, free after register flush) so branch_result_reg (R12) survives.
    pop_reg32(R13);
    mov_eax_memoffs32(&g_r4300.last_addr);
    mov_memoffs32_eax(&g_codegeni.fake_instr.addr);
    mov_m64_imm64(&g_r4300.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(gen_interrupt));
    call_reg64(EAX);
    jmp_reg64(R13);
}

// RCX points to the instruction and RDX points to the block.
static void dynarec_emit_jump_to_slot()
{
    constexpr auto cache_offset = offsetof(precomp_instr, reg_cache_infos);
    cmp_preg32pimm32_imm8(ECX, cache_offset + offsetof(reg_cache_struct, need_map), 0);
    je_rj(0);
    const int32_t unmapped_entry = g_dynarec.assembler.code_length - 1;
    lea_reg64_reg64_imm32(EAX, ECX, cache_offset + offsetof(reg_cache_struct, jump_wrapper));
    jmp_reg64(EAX);

    rj_patch(unmapped_entry);
    mov_reg64_preg64pimm32(EAX, EDX, offsetof(precomp_block, code));
    mov_reg32_preg32pimm32(EDX, ECX, offsetof(precomp_instr, local_addr));
    add_reg64_reg64(EAX, EDX);
    jmp_reg64(EAX);
}

static void dynarec_emit_dispatch_interrupt_check()
{
    mov_m32_reg32(&g_r4300.last_addr, EBX);
    mov_reg32_m32(R10, &g_r4300.next_interrupt);
    cmp_reg32_m32(R10, &core_Count);
    ja_rj(0);
    const int32_t no_interrupt = g_dynarec.assembler.code_length - 1;
    mov_m32_reg32(&g_codegeni.fake_instr.addr, EBX);
    mov_m64_imm64(&g_r4300.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(gen_interrupt));
    call_reg64(EAX);
    rj_patch(no_interrupt);
}

static void dynarec_emit_jump_cache_offset(int32_t dst_reg, int32_t scratch_reg)
{
    // Map aligned guest PC in EBX to byte offset ((EBX << 2) ^ (EBX >> 10)) & 0xFFF0.
    mov_reg32_reg32(dst_reg, EBX);
    shl_reg32_imm8(dst_reg, 2);
    mov_reg32_reg32(scratch_reg, EBX);
    shr_reg32_imm8(scratch_reg, 10);
    xor_reg32_reg32(dst_reg, scratch_reg);
    and_reg32_imm32(dst_reg, jump_cache_offset_mask);
}

static JumpDispatcher build_jump_dispatcher()
{
    constexpr int32_t initial_size = 1024;
    auto *code = static_cast<unsigned char *>(malloc_exec(initial_size));
    if (!code) return {};

    const auto saved_buffer = std::exchange(g_dynarec.assembler.inst_pointer, &code);
    const auto saved_length = std::exchange(g_dynarec.assembler.code_length, 0);
    const auto saved_capacity = std::exchange(g_dynarec.assembler.max_code_length, initial_size);

    dynarec_emit_dispatch_interrupt_check();
    const auto after_interrupt = g_dynarec.assembler.code_length;

    constexpr uint32_t alias_bit = 0x20000000;
    const auto entries_base = reinterpret_cast<uintptr_t>(g_jump_cache.entries);
    const auto invalid_code_base = reinterpret_cast<uintptr_t>(g_r4300.invalid_code);

    cmp_m32_imm8(&g_r4300.skip_jump, 0);
    jne_near_rj(0);
    const int32_t pending_exception = g_dynarec.assembler.code_length - 4;

    // Fast path: probe the L2-resident direct-mapped jump cache.
    // Only aligned, compiled RDRAM entries are cached, so a guest_addr + epoch match
    // only needs to verify that neither the page nor its KSEG0/KSEG1 alias was invalidated.
    dynarec_emit_jump_cache_offset(EAX, ECX);
    cmp_m32_reg32_indexed(EAX, entries_base + offsetof(JumpCacheEntry, guest_addr), EBX);
    jne_rj(0);
    const int32_t miss_addr = g_dynarec.assembler.code_length - 1;
    mov_reg32_m32(EDX, &g_jump_cache.epoch);
    cmp_m32_reg32_indexed(EAX, entries_base + offsetof(JumpCacheEntry, epoch), EDX);
    jne_rj(0);
    const int32_t miss_epoch = g_dynarec.assembler.code_length - 1;

    mov_reg32_reg32(ECX, EBX);
    shr_reg32_imm8(ECX, 12);
    mov_reg8_m8_indexed(EDX, ECX, invalid_code_base);
    xor_reg32_imm32(ECX, alias_bit >> 12);
    or_reg8_m8_indexed(EDX, ECX, invalid_code_base);
    jne_rj(0);
    const int32_t miss_invalid = g_dynarec.assembler.code_length - 1;

    jmp_m64_indexed(EAX, entries_base + offsetof(JumpCacheEntry, target));

    // Cache miss path: full lookup + populate JumpCache for subsequent hits.
    rj_patch(miss_addr);
    rj_patch(miss_epoch);
    rj_patch(miss_invalid);

    mov_reg32_reg32(EAX, EBX);
    and_eax_imm32(~alias_bit);
    sub_eax_imm32(0x80000000);
    cmp_eax_imm32(sizeof(g_r4300.rdram));
    jae_near_rj(0);
    const int32_t outside_rdram = g_dynarec.assembler.code_length - 4;

    test_reg32_imm32(EBX, 3);
    jne_near_rj(0);
    const int32_t unaligned = g_dynarec.assembler.code_length - 4;

    mov_reg32_reg32(EAX, EBX);
    shr_reg32_imm8(EAX, 12);
    mov_reg8_m8_indexed(EDX, EAX, invalid_code_base);
    mov_reg32_reg32(ECX, EAX);
    xor_reg32_imm32(ECX, alias_bit >> 12);
    or_reg8_m8_indexed(EDX, ECX, invalid_code_base);
    jne_near_rj(0);
    const int32_t invalid_page = g_dynarec.assembler.code_length - 4;

    mov_reg32_preg32x4pimm64(EDX, EAX, reinterpret_cast<uintptr_t>(g_r4300.blocks));
    test_reg64(EDX);
    jz_near_rj(0);
    const int32_t missing_block = g_dynarec.assembler.code_length - 4;

    mov_reg64_preg64pimm32(EAX, EDX, offsetof(precomp_block, block));
    test_reg64(EAX);
    jz_near_rj(0);
    const int32_t missing_slots = g_dynarec.assembler.code_length - 4;

    mov_reg32_reg32(ECX, EBX);
    and_reg32_imm32(ECX, 0xFFF);
    shr_reg32_imm8(ECX, 2);
    imul_reg32_imm32(ECX, sizeof(precomp_instr));
    add_reg64_reg64(ECX, EAX);
    mov_reg64_preg64pimm32(EAX, ECX, offsetof(precomp_instr, ops));
    cmp_rax_imm64(reinterpret_cast<uintptr_t>(NOTCOMPILED));
    je_near_rj(0);
    const int32_t uncompiled = g_dynarec.assembler.code_length - 4;
    cmp_rax_imm64(reinterpret_cast<uintptr_t>(NOTCOMPILED2));
    je_near_rj(0);
    const int32_t uncompiled_alias = g_dynarec.assembler.code_length - 4;

    constexpr auto cache_offset = offsetof(precomp_instr, reg_cache_infos);
    cmp_preg32pimm32_imm8(ECX, cache_offset + offsetof(reg_cache_struct, need_map), 0);
    je_rj(0);
    const int32_t unmapped_entry = g_dynarec.assembler.code_length - 1;
    lea_reg64_reg64_imm32(R10, ECX, cache_offset + offsetof(reg_cache_struct, jump_wrapper));
    jmp_imm_short(0);
    const int32_t target_ready = g_dynarec.assembler.code_length - 1;

    rj_patch(unmapped_entry);
    mov_reg64_preg64pimm32(R10, EDX, offsetof(precomp_block, code));
    mov_reg32_preg32pimm32(EAX, ECX, offsetof(precomp_instr, local_addr));
    add_reg64_reg64(R10, EAX);

    rj_patch(target_ready);
    dynarec_emit_jump_cache_offset(EAX, ECX);
    mov_preg32pimm32_reg32_r11(EAX, entries_base + offsetof(JumpCacheEntry, guest_addr), EBX);
    mov_reg32_m32(EDX, &g_jump_cache.epoch);
    mov_preg32pimm32_reg32_r11(EAX, entries_base + offsetof(JumpCacheEntry, epoch), EDX);
    mov_m64_reg64_indexed(EAX, entries_base + offsetof(JumpCacheEntry, target), R10);
    jmp_reg64(R10);

    const auto link_out = g_dynarec.assembler.code_length;
    mov_m32_reg32(&g_codegeni.link_request.target_addr, EBX);
    mov_m64_reg64(&g_codegeni.link_request.patch_end, R13);
    mov_m64_reg64(&g_codegeni.link_request.far_trampoline, R9);
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(dynarec_resolve_and_link_out));
    call_reg64(EAX);
    mov_reg64_m64(EAX, &g_codegeni.link_request.resolved_target);
    test_reg64(EAX);
    je_rj(0);
    const int32_t link_fallback = g_dynarec.assembler.code_length - 1;
    jmp_reg64(EAX);

    rj_patch(link_fallback);
    for (const auto guard : {pending_exception, outside_rdram, unaligned, invalid_page, missing_block, missing_slots,
             uncompiled, uncompiled_alias})
        rj_patch_near(guard);

    const auto fallback = g_dynarec.assembler.code_length;
    mov_m32_reg32(&g_r4300.jump_to_address, EBX);
    mov_m64_reg64(&g_r4300.PC, R14);
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(jump_to_func));
    call_reg64(EAX);
    mov_reg32_m32(EAX, &core_Count);
    jmp_reg64(R13);

    assert(g_dynarec.assembler.code_length <= initial_size);
    g_dynarec.assembler.inst_pointer = saved_buffer;
    g_dynarec.assembler.code_length = saved_length;
    g_dynarec.assembler.max_code_length = saved_capacity;
    return {code, code + after_interrupt, code + link_out, code + fallback};
}

static void dynarec_emit_dispatch_jump(bool check_interrupt)
{
    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();
    const auto *entry = check_interrupt ? dispatcher->immediate : dispatcher->after_interrupt;
    if (entry)
    {
        mov_reg64_imm64(R14, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
        lea_reg64_rip_relative(R13, 0);
        const int32_t continuation = g_dynarec.assembler.code_length - 4;
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(entry));
        jmp_reg64(EAX);
        rj_patch_near(continuation);
        return;
    }

    if (check_interrupt) dynarec_emit_dispatch_interrupt_check();
    mov_m32_reg32(&g_r4300.jump_to_address, EBX);
    mov_m64_imm64(&g_r4300.PC, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(jump_to_func));
    call_reg64(EAX);
}

void dynarec_emit_register_jump()
{
    mov_reg32_m32(EBX, reinterpret_cast<uint32_t *>(&g_r4300.local_rs));
    mov_m32_reg32(&g_r4300.last_addr, EBX);
    mov_reg32_m32(R10, &g_r4300.next_interrupt);
    cmp_reg32_m32(R10, &core_Count);
    ja_rj(0);
    const int32_t no_interrupt = g_dynarec.assembler.code_length - 1;
    mov_m32_reg32(&g_codegeni.fake_instr.addr, EBX);
    mov_m64_imm64(&g_r4300.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(gen_interrupt));
    call_reg64(EAX);
    rj_patch(no_interrupt);

    mov_reg32_reg32(EAX, EBX);
    shr_reg32_imm8(EAX, 12);
    cmp_eax_imm32(g_recomp.dst_block->start >> 12);
    jne_rj(0);
    const int32_t cross_page = g_dynarec.assembler.code_length - 1;

    // Same-page jumps can index the originating block directly.
    mov_reg32_reg32(ECX, EBX);
    and_reg32_imm32(ECX, 0xFFF);
    shr_reg32_imm8(ECX, 2);
    imul_reg32_imm32(ECX, sizeof(precomp_instr));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(g_recomp.dst_block->block));
    add_reg64_reg64(ECX, EAX);
    mov_reg64_imm64(EDX, reinterpret_cast<uintptr_t>(g_recomp.dst_block));
    dynarec_emit_jump_to_slot();

    rj_patch(cross_page);
    dynarec_emit_dispatch_jump(false);
}

static void dynarec_emit_jump_out_to(uint32_t target)
{
    constexpr uint32_t alias_bit = 0x20000000;
    const uint32_t rdram_offset = (target & ~alias_bit) - 0x80000000u;
    const bool fast_rdram_target = (target & 3) == 0 && rdram_offset < sizeof(g_r4300.rdram);

    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();

    if (!fast_rdram_target || !dispatcher->link_out || !dispatcher->fallback)
    {
        mov_reg32_imm32(EBX, target);
        dynarec_emit_dispatch_jump(true);
        return;
    }

    dynarec_emit_check_interrupt_out(target);

    const uint32_t page = target >> 12;
    const uint32_t alias_page = (target ^ alias_bit) >> 12;
    mov_al_memoffs8(reinterpret_cast<unsigned char *>(&g_r4300.invalid_code[page]));
    or_al_memoffs8(reinterpret_cast<const unsigned char *>(&g_r4300.invalid_code[alias_page]));
    jne_near_rj(0);
    const int32_t invalid_branch = g_dynarec.assembler.code_length - 4;
    call_near_rj(0);
    const int32_t link_branch = g_dynarec.assembler.code_length - 4;
    const int32_t continuation = g_dynarec.assembler.code_length;

    // Slow entry 1 (invalid page or KSEG0/KSEG1 alias): dispatch without linking.
    mov_reg32_imm32(EBX, target);
    mov_reg64_imm64(R14, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
    lea_reg64_rip_relative(R13, 0);
    const int32_t invalid_return = g_dynarec.assembler.code_length - 4;
    jmp_m64(&dispatcher->fallback);

    // Slow entry 2 (unlinked site): resolve and patch the 5-byte call to a direct jmp.
    const int32_t link_entry_offset = g_dynarec.assembler.code_length - continuation;
    pop_reg32(R13);
    mov_reg32_imm32(EBX, target);
    mov_reg64_imm64(R14, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
    lea_reg64_rip_relative(R9, 0);
    const int32_t trampoline_ref = g_dynarec.assembler.code_length - 4;
    jmp_m64(&dispatcher->link_out);

    // Far-target trampoline used when the resolved target is beyond +/-2 GiB of the site.
    rj_patch_near(trampoline_ref);
    jmp_rip_rel_indirect();
    put32(0);
    put32(0);

    rj_patch_near(invalid_return);
    defer_slow_path_with_entry(invalid_branch, link_branch, link_entry_offset, continuation);
}

void dynarec_emit_check_interrupt_reg() // addr is in EAX
{
    mov_reg32_m32(EBX, (void *)&g_r4300.next_interrupt);
    cmp_reg32_m32(EBX, (void *)&core_Count);
    ja_rj(0);
    int32_t skip = g_dynarec.assembler.code_length - 1;
    mov_memoffs32_eax((void *)(&g_codegeni.fake_instr.addr));
    mov_m64_imm64((void *)(&g_r4300.PC), (uintptr_t)(&g_codegeni.fake_instr));
    mov_reg64_imm64(EAX, (uintptr_t)gen_interrupt);
    call_reg64(EAX);
    rj_patch(skip);
}

void dynarec_emit_nop()
{
}

void dynarec_emit_j()
{
#ifdef INTERPRET_J
    dynarec_emit_interpreter_call((uintptr_t)J, 1);
#else
    uint32_t naddr;

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uintptr_t)J, 1);
        return;
    }

    dynarec_emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    dynarec_emit_check_interrupt_out(naddr);
    jmp(naddr);
#endif
}

void dynarec_emit_j_out()
{
#ifdef INTERPRET_J_OUT
    dynarec_emit_interpreter_call((uintptr_t)J_OUT, 1);
#else
    uint32_t naddr;

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uintptr_t)J_OUT, 1);
        return;
    }

    dynarec_emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    dynarec_emit_jump_out_to(naddr);
#endif
}

static void dynarec_emit_idle_count_advance()
{
    // Use scratch R10 so any dirty guest GPR cached in EAX survives until register flush.
    mov_reg32_m32(R10, &g_r4300.next_interrupt);
    sub_reg32_m32(R10, &core_Count);
    cmp_reg32_imm8(R10, 3);
    jbe_rj(0);
    const int32_t j = g_dynarec.assembler.code_length - 1;

    and_reg32_imm32(R10, 0xFFFFFFFC);
    add_m32_reg32(&core_Count, R10);
    rj_patch(j);
}

void dynarec_emit_j_idle()
{
#ifdef INTERPRET_J_IDLE
    dynarec_emit_interpreter_call((uintptr_t)J_IDLE, 1);
#else
    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uintptr_t)J_IDLE, 1);
        return;
    }

    dynarec_emit_idle_count_advance();
    dynarec_emit_j();
#endif
}

void dynarec_emit_jal()
{
#ifdef INTERPRET_JAL
    dynarec_emit_interpreter_call((uintptr_t)JAL, 1);
#else
    uint32_t naddr;

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uintptr_t)JAL, 1);
        return;
    }

    dynarec_emit_delay_slot();

    mov_m64_imm64(&g_r4300.reg[31], static_cast<int32_t>(g_recomp.dst->addr + 4));

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    dynarec_emit_check_interrupt_out(naddr);
    jmp(naddr);
#endif
}

void dynarec_emit_jal_out()
{
#ifdef INTERPRET_JAL_OUT
    dynarec_emit_interpreter_call((uintptr_t)JAL_OUT, 1);
#else
    uint32_t naddr;

    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uintptr_t)JAL_OUT, 1);
        return;
    }

    dynarec_emit_delay_slot();

    mov_m64_imm64(&g_r4300.reg[31], static_cast<int32_t>(g_recomp.dst->addr + 4));

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    dynarec_emit_jump_out_to(naddr);
#endif
}

void dynarec_emit_jal_idle()
{
#ifdef INTERPRET_JAL_IDLE
    dynarec_emit_interpreter_call((uintptr_t)JAL_IDLE, 1);
#else
    if (!dynarec_can_compile_jump())
    {
        dynarec_emit_interpreter_call((uintptr_t)JAL_IDLE, 1);
        return;
    }

    dynarec_emit_idle_count_advance();
    dynarec_emit_jal();
#endif
}

static bool dynarec_emit_equality_with_zero(X64Condition condition)
{
    const auto *rs = g_recomp.dst->f.i.rs;
    const auto *rt = g_recomp.dst->f.i.rt;
    if (rs != g_r4300.reg && rt != g_r4300.reg) return false;
    if (rs == rt)
    {
        mov_reg8_imm8(branch_result_reg, condition == X64Condition::Equal);
        return true;
    }

    const auto source = reinterpret_cast<uintptr_t>(rs == g_r4300.reg ? rt : rs);
    const auto width = is64(source);
    if (width == 0)
    {
        test_reg32(allocate_register(source));
    }
    else if (width == -1)
    {
        mov_reg64_m64(R10, reinterpret_cast<void *>(source));
        test_reg64(R10);
    }
    else
    {
        const auto low = allocate_64_register1(source);
        const auto high = allocate_64_register2(source);
        mov_reg32_reg32(R10, low);
        or_reg32_reg32(R10, high);
    }
    set_reg8_cc(branch_result_reg, condition);
    return true;
}

static void dynarec_emit_load_reg64_scratch(int32_t dst64, int32_t scratch64, uintptr_t addr, int32_t width)
{
    if (width == -1)
        mov_reg64_m64(dst64, reinterpret_cast<void *>(addr));
    else if (width == 0)
        movsxd_reg64_reg32(dst64, allocate_register(addr));
    else
        combine_reg32_pair_to(dst64, scratch64, allocate_64_register1(addr), allocate_64_register2(addr));
}

static void dynarec_emit_equality_test(X64Condition condition)
{
    const auto *rs = g_recomp.dst->f.i.rs;
    const auto *rt = g_recomp.dst->f.i.rt;
    if (rs == rt)
    {
        mov_reg8_imm8(branch_result_reg, condition == X64Condition::Equal);
        return;
    }
    if (dynarec_emit_equality_with_zero(condition)) return;

    const auto rs_addr = reinterpret_cast<uintptr_t>(rs);
    const auto rt_addr = reinterpret_cast<uintptr_t>(rt);
    const int32_t rs_width = is64(rs_addr);
    const int32_t rt_width = is64(rt_addr);

    if (rs_width == 0 && rt_width == 0)
    {
        cmp_reg32_reg32(allocate_register(rs_addr), allocate_register(rt_addr));
        set_reg8_cc(branch_result_reg, condition);
        return;
    }

    dynarec_emit_load_reg64_scratch(R8, R10, rs_addr, rs_width);
    if (rt_width == -1)
    {
        cmp_reg64_m64(R8, const_cast<int64_t *>(rt));
    }
    else
    {
        dynarec_emit_load_reg64_scratch(R9, R10, rt_addr, rt_width);
        cmp_reg64_reg64(R8, R9);
    }
    set_reg8_cc(branch_result_reg, condition);
}

void dynarec_emit_beq_test()
{
    dynarec_emit_equality_test(X64Condition::Equal);
}

void dynarec_emit_branch_test()
{
    const uint32_t taken_addr = g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4;
    const uint32_t fallthrough_addr = g_recomp.dst->addr + 4;
    mov_reg32_imm32(ECX, fallthrough_addr);
    mov_reg32_imm32(EDX, taken_addr);
    test_reg8(branch_result_reg);
    cmovne_reg32_reg32(ECX, EDX);
    mov_m32_reg32(&g_r4300.last_addr, ECX);
    cmp_reg32_m32(EAX, &g_r4300.next_interrupt);
    jb_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 1;
    call_interrupt_delivery();
    rj_patch(skip);
    test_reg8(branch_result_reg);
    jne_near(taken_addr);
    jmp(fallthrough_addr);
}

void dynarec_emit_branch_test_out()
{
    test_reg8(branch_result_reg);
    je_near_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 4;
    dynarec_emit_jump_out_to(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    dynarec_patch_local_je(skip);
    dynarec_emit_check_interrupt_out(g_recomp.dst->addr + 4);
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_branch_test_idle()
{
    test_reg8(branch_result_reg);
    je_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 1;

    dynarec_emit_idle_count_advance();

    rj_patch(skip);
}

void dynarec_emit_bne_test()
{
    dynarec_emit_equality_test(X64Condition::NotEqual);
}

static void dynarec_emit_compare_zero(X64Condition condition)
{
    const auto source = reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rs);
    const auto width = is64(source);
    if (width == 0)
    {
        test_reg32(allocate_register(source));
    }
    else if (width == -1)
    {
        mov_reg64_m64(R10, g_recomp.dst->f.i.rs);
        test_reg64(R10);
    }
    else
    {
        const auto low = allocate_64_register1(source);
        const auto high = allocate_64_register2(source);
        combine_reg32_pair(low, high);
    }
    set_reg8_cc(branch_result_reg, condition);
}

void dynarec_emit_blez_test()
{
    dynarec_emit_compare_zero(X64Condition::LessEqual);
}

void dynarec_emit_bgtz_test()
{
    dynarec_emit_compare_zero(X64Condition::Greater);
}

static void dynarec_emit_add_imm32()
{
    const auto imm = g_recomp.dst->f.i.immediate;
    const auto result = reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rt);
    if (g_recomp.dst->f.i.rs == g_r4300.reg)
    {
        const auto rt = allocate_register_w(result);
        if (imm)
            mov_reg32_imm32(rt, imm);
        else
            xor_reg32_reg32(rt, rt);
        return;
    }

    const auto rs = allocate_register(reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rs));
    const auto rt = allocate_register_w(result);
    if (!imm)
        mov_reg32_reg32(rt, rs);
    else if (rt == rs)
        add_reg32_imm32(rt, imm);
    else
        lea_reg32_reg32_imm32(rt, rs, imm);
}

void dynarec_emit_addi()
{
#ifdef INTERPRET_ADDI
    dynarec_emit_interpreter_call((uintptr_t)ADDI, 0);
#else
    dynarec_emit_add_imm32();
#endif
}

void dynarec_emit_addiu()
{
#ifdef INTERPRET_ADDIU
    dynarec_emit_interpreter_call((uintptr_t)ADDIU, 0);
#else
    dynarec_emit_add_imm32();
#endif
}

static void dynarec_emit_slt_imm(X64Condition condition)
{
    const auto *rs = g_recomp.dst->f.i.rs;
    const auto result = reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rt);
    const int32_t imm = g_recomp.dst->f.i.immediate;
    if (rs == g_r4300.reg)
    {
        const bool less = condition == X64Condition::Less ? (0 < imm) : (0u < static_cast<uint32_t>(imm));
        const auto rt = allocate_register_w(result);
        if (less)
            mov_reg32_imm32(rt, 1);
        else
            xor_reg32_reg32(rt, rt);
        return;
    }

    const auto source = reinterpret_cast<uintptr_t>(rs);
    const int32_t width = is64(source);
    if (width == 0)
    {
        const auto rs_reg = allocate_register(source);
        const auto rt_reg = allocate_register_w(result);
        cmp_reg32_imm32(rs_reg, static_cast<uint32_t>(imm));
        set_reg32_cc(rt_reg, condition);
        return;
    }

    dynarec_emit_load_reg64_scratch(R8, R10, source, width);
    const auto rt_reg = allocate_register_w(result);
    cmp_reg64_imm32(R8, imm);
    set_reg32_cc(rt_reg, condition);
}

void dynarec_emit_slti()
{
#ifdef INTERPRET_SLTI
    dynarec_emit_interpreter_call((uintptr_t)SLTI, 0);
#else
    dynarec_emit_slt_imm(X64Condition::Less);
#endif
}

void dynarec_emit_sltiu()
{
#ifdef INTERPRET_SLTIU
    dynarec_emit_interpreter_call((uintptr_t)SLTIU, 0);
#else
    dynarec_emit_slt_imm(X64Condition::Below);
#endif
}

void dynarec_emit_andi()
{
#ifdef INTERPRET_ANDI
    dynarec_emit_interpreter_call((uintptr_t)ANDI, 0);
#else
    const auto result = reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rt);
    const auto imm = static_cast<uint16_t>(g_recomp.dst->f.i.immediate);
    if (g_recomp.dst->f.i.rs == g_r4300.reg || !imm)
    {
        const auto rt = allocate_register_w(result);
        xor_reg32_reg32(rt, rt);
        return;
    }

    const auto rs = allocate_register(reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rs));
    const auto rt = allocate_register_w(result);
    mov_reg32_reg32(rt, rs);
    and_reg32_imm32(rt, imm);
#endif
}

static void dynarec_emit_alu_imm64(int32_t imm, auto emit, bool add = false)
{
    const auto result = reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rt);
    int32_t low, high;
    if (g_recomp.dst->f.i.rs == g_r4300.reg)
    {
        allocate_64_register_overwrite(result, low, high);
        if (imm)
            mov_reg32_imm32(low, imm);
        else
            xor_reg32_reg32(low, low);

        if (imm < 0)
            mov_reg32_imm32(high, UINT32_MAX);
        else
            xor_reg32_reg32(high, high);
        return;
    }

    const auto source = reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rs);
    const auto source_low = allocate_64_register1(source);
    const auto source_high = allocate_64_register2(source);
    allocate_64_register_overwrite(result, low, high);
    mov_reg32_reg32(low, source_low);
    mov_reg32_reg32(high, source_high);
    if (imm)
    {
        emit(low, imm);
        if (add) adc_reg32_imm32(high, imm < 0 ? UINT32_MAX : 0);
    }
}

static void dynarec_emit_bitwise_imm(uint16_t imm, void (*emit)(int32_t, uint32_t))
{
    const auto *rs = g_recomp.dst->f.i.rs;
    const auto result = reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rt);
    if (rs == g_r4300.reg)
    {
        const auto rt = allocate_register_w(result);
        if (imm)
            mov_reg32_imm32(rt, imm);
        else
            xor_reg32_reg32(rt, rt);
        return;
    }

    const auto source = reinterpret_cast<uintptr_t>(rs);
    // A 16-bit zero-extended immediate never alters bits 16..63, so sign-extended 32-bit
    // inputs stay sign-extended 32-bit without promoting to a 64-bit register pair.
    if (is64(source) == 0)
    {
        const auto src = allocate_register(source);
        const auto rt = allocate_register_w(result);
        mov_reg32_reg32(rt, src);
        if (imm) emit(rt, imm);
        return;
    }

    dynarec_emit_alu_imm64(imm, emit);
}

void dynarec_emit_ori()
{
#ifdef INTERPRET_ORI
    dynarec_emit_interpreter_call((uintptr_t)ORI, 0);
#else
    dynarec_emit_bitwise_imm(static_cast<uint16_t>(g_recomp.dst->f.i.immediate), or_reg32_imm32);
#endif
}

void dynarec_emit_xori()
{
#ifdef INTERPRET_XORI
    dynarec_emit_interpreter_call((uintptr_t)XORI, 0);
#else
    dynarec_emit_bitwise_imm(static_cast<uint16_t>(g_recomp.dst->f.i.immediate), xor_reg32_imm32);
#endif
}

void dynarec_emit_lui()
{
#ifdef INTERPRET_LUI
    dynarec_emit_interpreter_call((uintptr_t)LUI, 0);
#else
    const auto rt = allocate_register_w(reinterpret_cast<uintptr_t>(g_recomp.dst->f.i.rt));
    if (const auto imm = static_cast<uint32_t>(g_recomp.dst->f.i.immediate) << 16)
        mov_reg32_imm32(rt, imm);
    else
        xor_reg32_reg32(rt, rt);
#endif
}

void dynarec_emit_likely_branch_test()
{
    test_reg8(branch_result_reg);
    je_near_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 4;
    dynarec_emit_delay_slot();
    dynarec_emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    dynarec_patch_local_je(skip, g_recomp.dst);
    dynarec_emit_update_count(g_recomp.dst->addr - 4);
    dynarec_emit_check_interrupt_out(g_recomp.dst->addr + 4);
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_likely_branch_test_out()
{
    test_reg8(branch_result_reg);
    je_near_rj(0);
    const int32_t skip = g_dynarec.assembler.code_length - 4;
    dynarec_emit_delay_slot();
    dynarec_emit_jump_out_to(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    dynarec_patch_local_je(skip, g_recomp.dst);
    dynarec_emit_update_count(g_recomp.dst->addr - 4);
    dynarec_emit_check_interrupt_out(g_recomp.dst->addr + 4);
    jmp(g_recomp.dst->addr + 4);
}

void dynarec_emit_daddi()
{
#ifdef INTERPRET_DADDI
    dynarec_emit_interpreter_call((uintptr_t)DADDI, 0);
#else
    dynarec_emit_alu_imm64(g_recomp.dst->f.i.immediate, add_reg32_imm32, true);
#endif
}

void dynarec_emit_daddiu()
{
#ifdef INTERPRET_DADDIU
    dynarec_emit_interpreter_call((uintptr_t)DADDIU, 0);
#else
    dynarec_emit_alu_imm64(g_recomp.dst->f.i.immediate, add_reg32_imm32, true);
#endif
}

// R8 holds the guest address. R9 holds the handler pointer on the table path.
static void dynarec_emit_rdram_test(const MemoryHandlers &handlers)
{
    if (g_r4300.fast_memory)
    {
        lea_reg32_reg32_imm32(R9, R8, INT32_MIN);
        test_reg32_imm32(R9, 0xDF800000);
    }
    else
    {
        dynarec_emit_memory_handler_lookup(handlers.table);
        mov_reg64_imm64(R10, reinterpret_cast<uintptr_t>(handlers.rdram));
        cmp_reg64_reg64(R9, R10);
    }
}

static void dynarec_emit_rdram_offset()
{
    if (g_r4300.fast_memory)
    {
        btr_reg32_imm8(R9, 29);
    }
    else
    {
        mov_reg32_reg32(R9, R8);
        and_reg32_imm32(R9, 0x7FFFFF);
    }
}

static void dynarec_emit_memory_handler_call(const MemoryHandlers &handlers)
{
    const auto &entry = g_r4300.fast_memory ? handlers.entry : memory_helpers().call_r9;
    if (entry)
    {
        call_shared_helper(&entry);
        return;
    }

    if (g_r4300.fast_memory) dynarec_emit_memory_handler_lookup(handlers.table);
    call_reg64(R9);
}

// Use R8/R9 as scratch so normal register allocation continues across the RDRAM path.
static void dynarec_emit_integer_load(MemorySize size, bool sign_extend)
{
    const auto &handlers = memory_helpers().reads[std::to_underlying(size)];
    const auto target = (uintptr_t)g_recomp.dst->f.i.rt;
    const auto base = allocate_register((uintptr_t)g_recomp.dst->f.i.rs);
    lea_reg32_reg32_imm32(R8, base, g_recomp.dst->f.i.immediate);
    dynarec_emit_rdram_test(handlers);
    jne_near_rj(0);
    const int32_t slow = g_dynarec.assembler.code_length - 4;

    dynarec_emit_rdram_offset();
    switch (size)
    {
    case MemorySize::Byte:
        xor_reg32_imm32(R9, 3);
        if (sign_extend)
            movsx_reg32_8preg32pimm32_r11(R8, R9, (uintptr_t)g_r4300.rdram);
        else
            movzx_reg32_8preg32pimm32_r11(R8, R9, (uintptr_t)g_r4300.rdram);
        break;
    case MemorySize::Half:
        xor_reg32_imm32(R9, 2);
        if (sign_extend)
            movsx_reg32_16preg32pimm32_r11(R8, R9, (uintptr_t)g_r4300.rdram);
        else
            movzx_reg32_16preg32pimm32_r11(R8, R9, (uintptr_t)g_r4300.rdram);
        break;
    case MemorySize::Doubleword:
        mov_reg32_preg32pimm32_r11(R8, R9, (uintptr_t)g_r4300.rdram + 4);
        mov_reg32_preg32pimm32_r11(R9, R9, (uintptr_t)g_r4300.rdram);
        break;
    case MemorySize::Word:
        mov_reg32_preg32pimm32_r11(R8, R9, (uintptr_t)g_r4300.rdram);
        break;
    }

    const int32_t continuation = g_dynarec.assembler.code_length;
    write_back_registers_for_call();
    mov_m64_imm64(&g_r4300.PC, (uintptr_t)(g_recomp.dst + 1));
    mov_m32_reg32(&g_r4300.address, R8);
    mov_m64_imm64(&g_r4300.rdword, target);
    dynarec_emit_memory_handler_call(handlers);
    reload_registers_after_call(target);

    switch (size)
    {
    case MemorySize::Byte:
        if (sign_extend)
            movsx_reg32_m8(R8, (unsigned char *)target);
        else
        {
            movzx_reg32_m8(R8, reinterpret_cast<void *>(target));
        }
        break;
    case MemorySize::Half:
        if (sign_extend)
            movsx_reg32_m16(R8, (uint16_t *)target);
        else
        {
            movzx_reg32_m16(R8, reinterpret_cast<void *>(target));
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

static void dynarec_emit_integer_store(MemorySize size)
{
    const auto &handlers = memory_helpers().writes[std::to_underlying(size)];
    const auto base = allocate_register((uintptr_t)g_recomp.dst->f.i.rs);
    lea_reg32_reg32_imm32(R8, base, g_recomp.dst->f.i.immediate);
    const auto target = (uintptr_t)g_recomp.dst->f.i.rt;
    const auto low = size == MemorySize::Doubleword ? allocate_64_register1(target) : allocate_register(target);
    const auto high = size == MemorySize::Doubleword ? allocate_64_register2(target) : -1;
    dynarec_emit_rdram_test(handlers);
    jne_near_rj(0);
    const int32_t slow = g_dynarec.assembler.code_length - 4;

    dynarec_emit_rdram_offset();
    switch (size)
    {
    case MemorySize::Byte:
        xor_reg32_imm32(R9, 3);
        mov_preg32pimm32_reg8_r11(R9, (uintptr_t)g_r4300.rdram, low);
        break;
    case MemorySize::Half:
        xor_reg32_imm32(R9, 2);
        mov_preg32pimm32_reg16_r11(R9, (uintptr_t)g_r4300.rdram, low);
        break;
    case MemorySize::Doubleword:
        mov_preg32pimm32_reg32_r11(R9, (uintptr_t)g_r4300.rdram + 4, low);
        mov_preg32pimm32_reg32_r11(R9, (uintptr_t)g_r4300.rdram, high);
        break;
    case MemorySize::Word:
        mov_preg32pimm32_reg32_r11(R9, (uintptr_t)g_r4300.rdram, low);
        break;
    }

    const int32_t continuation = g_dynarec.assembler.code_length;
    write_back_registers_for_call();
    mov_m32_reg32(&g_r4300.address, R8);
    switch (size)
    {
    case MemorySize::Byte:
        mov_m8_reg8(&g_r4300.byte, low);
        break;
    case MemorySize::Half:
        mov_m16_reg16(&g_r4300.hword, low);
        break;
    case MemorySize::Word:
        mov_m32_reg32(&g_r4300.word, low);
        break;
    case MemorySize::Doubleword:
        mov_m32_reg32(&g_r4300.dword, low);
        mov_m32_reg32((uint32_t *)&g_r4300.dword + 1, high);
        break;
    }
    mov_m64_imm64(&g_r4300.PC, (uintptr_t)(g_recomp.dst + 1));
    dynarec_emit_memory_handler_call(handlers);
    reload_registers_after_call();
    mov_reg32_m32(R8, &g_r4300.address);
    defer_slow_path(slow, continuation);

    dynarec_emit_check_invalidate(R8);
}

void dynarec_emit_lb()
{
#ifdef INTERPRET_LB
    dynarec_emit_interpreter_call((uintptr_t)LB, 0);
#else
    dynarec_emit_integer_load(MemorySize::Byte, true);
#endif
}

void dynarec_emit_lh()
{
#ifdef INTERPRET_LH
    dynarec_emit_interpreter_call((uintptr_t)LH, 0);
#else
    dynarec_emit_integer_load(MemorySize::Half, true);
#endif
}

void dynarec_emit_lw()
{
#ifdef INTERPRET_LW
    dynarec_emit_interpreter_call((uintptr_t)LW, 0);
#else
    dynarec_emit_integer_load(MemorySize::Word, true);
#endif
}

void dynarec_emit_lbu()
{
#ifdef INTERPRET_LBU
    dynarec_emit_interpreter_call((uintptr_t)LBU, 0);
#else
    dynarec_emit_integer_load(MemorySize::Byte, false);
#endif
}

void dynarec_emit_lhu()
{
#ifdef INTERPRET_LHU
    dynarec_emit_interpreter_call((uintptr_t)LHU, 0);
#else
    dynarec_emit_integer_load(MemorySize::Half, false);
#endif
}

void dynarec_emit_lwu()
{
#ifdef INTERPRET_LWU
    dynarec_emit_interpreter_call((uintptr_t)LWU, 0);
#else
    dynarec_emit_integer_load(MemorySize::Word, false);
#endif
}

void dynarec_emit_sb()
{
#ifdef INTERPRET_SB
    dynarec_emit_interpreter_call((uintptr_t)SB, 0);
#else
    dynarec_emit_integer_store(MemorySize::Byte);
#endif
}

void dynarec_emit_sh()
{
#ifdef INTERPRET_SH
    dynarec_emit_interpreter_call((uintptr_t)SH, 0);
#else
    dynarec_emit_integer_store(MemorySize::Half);
#endif
}

void dynarec_emit_sw()
{
#ifdef INTERPRET_SW
    dynarec_emit_interpreter_call((uintptr_t)SW, 0);
#else
    dynarec_emit_integer_store(MemorySize::Word);
#endif
}

void dynarec_emit_jump_cop1_unusable()
{
    const auto &entry = memory_helpers().cop1_unusable;
    if (entry)
    {
        jmp_m64(&entry);
        return;
    }
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(raise_cop1_unusable));
    call_reg64(EAX);
    ud2();
}

void dynarec_emit_check_cop1_unusable()
{
    if (try_skip_cop1_check()) return;

    // CU1 lives in the high byte of the little-endian Status register.
    // Keep cached GPRs alive on the fast path; flush only if raising the exception.
    test_m8_imm8(reinterpret_cast<const unsigned char *>(&core_Status) + 3, cop1_usable_mask >> 24);
    je_near_rj(0);
    const int32_t slow = g_dynarec.assembler.code_length - 4;
    const int32_t continuation = g_dynarec.assembler.code_length;

    write_back_registers_for_call();
    mov_m64_imm64(&g_r4300.PC, reinterpret_cast<uintptr_t>(g_recomp.dst));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(raise_cop1_unusable));
    call_reg64(EAX);
    reload_registers_after_call();
    defer_slow_path(slow, continuation);
}

static void dynarec_emit_fp_load(bool is_double)
{
    dynarec_emit_check_cop1_unusable();

    const uint8_t ft = g_recomp.dst->f.lf.ft;
    const FprWidth width = is_double ? FprWidth::Double : FprWidth::Single;
    flush_aliasing_fprs(ft, width);

    const auto &handlers =
        memory_helpers().reads[std::to_underlying(is_double ? MemorySize::Doubleword : MemorySize::Word)];
    const auto base = allocate_register(reinterpret_cast<uintptr_t>(&g_r4300.reg[g_recomp.dst->f.lf.base]));
    lea_reg32_reg32_imm32(R8, base, g_recomp.dst->f.lf.offset);
    dynarec_emit_rdram_test(handlers);
    jne_near_rj(0);
    const int32_t slow = g_dynarec.assembler.code_length - 4;

    void *fpr_slot = is_double ? static_cast<void *>(&g_r4300.reg_cop1_double[ft])
                               : static_cast<void *>(&g_r4300.reg_cop1_simple[ft]);
    dynarec_emit_rdram_offset();
    if (is_double)
    {
        mov_reg64_m64_indexed(R8, R9, reinterpret_cast<uintptr_t>(g_r4300.rdram));
        ror_reg64_imm8(R8, 32);
        movq_xmm_reg64(0, R8);
    }
    else
    {
        movss_xmm_m32_indexed(0, R9, reinterpret_cast<uintptr_t>(g_r4300.rdram));
    }

    const int32_t continuation = g_dynarec.assembler.code_length;
    write_back_registers_for_call();
    mov_m64_imm64(&g_r4300.PC, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
    mov_m32_reg32(&g_r4300.address, R8);
    mov_reg64_m64(R10, fpr_slot);
    mov_m64_reg64(&g_r4300.rdword, R10);
    dynarec_emit_memory_handler_call(handlers);
    reload_registers_after_call();
    mov_reg64_m64(R10, fpr_slot);
    if (is_double)
        movsd_xmm_preg64(0, R10);
    else
        movss_xmm_preg64(0, R10);
    defer_slow_path(slow, continuation);

    const int32_t dst_xmm = allocate_fpr_w(ft, width);
    movaps_xmm_xmm(dst_xmm, 0);
}

static void dynarec_emit_fp_store(bool is_double)
{
    dynarec_emit_check_cop1_unusable();

    const uint8_t ft = g_recomp.dst->f.lf.ft;
    const FprWidth width = is_double ? FprWidth::Double : FprWidth::Single;
    const auto &handlers =
        memory_helpers().writes[std::to_underlying(is_double ? MemorySize::Doubleword : MemorySize::Word)];
    const auto base = allocate_register(reinterpret_cast<uintptr_t>(&g_r4300.reg[g_recomp.dst->f.lf.base]));
    lea_reg32_reg32_imm32(R8, base, g_recomp.dst->f.lf.offset);
    const int32_t src_xmm = allocate_fpr(ft, width);
    dynarec_emit_rdram_test(handlers);
    jne_near_rj(0);
    const int32_t slow = g_dynarec.assembler.code_length - 4;

    void *fpr_slot = is_double ? static_cast<void *>(&g_r4300.reg_cop1_double[ft])
                               : static_cast<void *>(&g_r4300.reg_cop1_simple[ft]);
    dynarec_emit_rdram_offset();
    if (is_double)
    {
        movq_reg64_xmm(R10, src_xmm);
        ror_reg64_imm8(R10, 32);
        mov_m64_reg64_indexed(R9, reinterpret_cast<uintptr_t>(g_r4300.rdram), R10);
    }
    else
    {
        movss_m32_indexed_xmm(R9, reinterpret_cast<uintptr_t>(g_r4300.rdram), src_xmm);
    }

    const int32_t continuation = g_dynarec.assembler.code_length;
    write_back_registers_for_call();
    mov_m64_imm64(&g_r4300.PC, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
    mov_m32_reg32(&g_r4300.address, R8);
    mov_reg64_m64(R10, fpr_slot);
    if (is_double)
    {
        mov_reg64_preg64(R10, R10);
        mov_m64_reg64(&g_r4300.dword, R10);
    }
    else
    {
        mov_reg32_preg64(R10, R10);
        mov_m32_reg32(&g_r4300.word, R10);
    }
    dynarec_emit_memory_handler_call(handlers);
    reload_registers_after_call();
    mov_reg32_m32(R8, &g_r4300.address);
    defer_slow_path(slow, continuation);

    dynarec_emit_check_invalidate(R8);
}

void dynarec_emit_lwc1()
{
#ifdef INTERPRET_LWC1
    dynarec_emit_interpreter_call((uintptr_t)LWC1, 0);
#else
    dynarec_emit_fp_load(false);
#endif
}

void dynarec_emit_ldc1()
{
#ifdef INTERPRET_LDC1
    dynarec_emit_interpreter_call((uintptr_t)LDC1, 0);
#else
    dynarec_emit_fp_load(true);
#endif
}

void dynarec_emit_cache()
{
}

void dynarec_emit_ld()
{
#ifdef INTERPRET_LD
    dynarec_emit_interpreter_call((uintptr_t)LD, 0);
#else
    dynarec_emit_integer_load(MemorySize::Doubleword, false);
#endif
}

void dynarec_emit_swc1()
{
#ifdef INTERPRET_SWC1
    dynarec_emit_interpreter_call((uintptr_t)SWC1, 0);
#else
    dynarec_emit_fp_store(false);
#endif
}

void dynarec_emit_sdc1()
{
#ifdef INTERPRET_SDC1
    dynarec_emit_interpreter_call((uintptr_t)SDC1, 0);
#else
    dynarec_emit_fp_store(true);
#endif
}

void dynarec_emit_sd()
{
#ifdef INTERPRET_SD
    dynarec_emit_interpreter_call((uintptr_t)SD, 0);
#else
    dynarec_emit_integer_store(MemorySize::Doubleword);
#endif
}
