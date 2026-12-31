/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/CodeCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/Exception.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Emitters.hpp>
#include <R4300/x86_64/PerfMap.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <Alloc.hpp>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

namespace Core::Dynarec
{
namespace
{
struct alignas(16) JumpTableEntry
{
    uint32_t guest_addr;
    uint32_t epoch;
    const unsigned char *target;
};
static_assert(sizeof(JumpTableEntry) == 16);
static_assert(offsetof(JumpTableEntry, epoch) == 4);
static_assert(offsetof(JumpTableEntry, target) == 8);

// Has two entries for each hash, with the newer one first.
using JumpTableBin = std::array<JumpTableEntry, 2>;
static_assert(sizeof(JumpTableBin) == 32);
constexpr size_t jump_table_size = 65536;

// Finds compiled code by its address.
struct JumpTable
{
    // Entries from older epochs are outdated.
    uint32_t epoch{1};
    std::array<JumpTableBin, jump_table_size> bins{};
};

JumpTable g_jump_table;
} // namespace

void invalidate_jump_table()
{
    // Entries hold native pointers into compiled blocks.
    g_codegeni.shadow_return_top = 0;
    for (const auto &link : g_codegeni.patched_links)
        std::memcpy(link.patch_addr, link.original_bytes.data(), link.original_bytes.size());
    g_codegeni.patched_links.clear();
    if (++g_jump_table.epoch == 0)
    {
        g_jump_table.bins.fill({});
        clear_inline_caches();
        g_jump_table.epoch = 1;
    }
}

// Returns whether RDRAM contains the code that has been compiled for a target. Other targets get looked up every time.
static bool has_current_code(uint32_t target)
{
    constexpr uint32_t alias_bit = 0x20000000;
    if ((target & ~alias_bit) - 0x80000000u >= sizeof(R4300::g_state.rdram) || (target & 3)) return false;
    return !R4300::g_state.invalid_code[target >> 12] && !R4300::g_state.invalid_code[(target ^ alias_bit) >> 12];
}

static const unsigned char *find_current_code(uint32_t target)
{
    if (!has_current_code(target)) return nullptr;
    const auto *const block = R4300::g_state.blocks[target >> 12];
    return block ? find_code(*block, target) : nullptr;
}

static void resolve_and_link_out()
{
    auto &request = g_codegeni.request;
    request.resolved_target = R4300::g_state.skip_jump ? nullptr : find_current_code(request.target_addr);
    if (!request.resolved_target) return;

    unsigned char *const patch_addr = request.patch_end - 5;
    assert(patch_addr[0] == 0xE8);
    auto &link = g_codegeni.patched_links.emplace_back(patch_addr);
    std::memcpy(link.original_bytes.data(), patch_addr, link.original_bytes.size());

    // All code is in the code cache, so it's in range.
    const auto rel32 = static_cast<int32_t>(request.resolved_target - request.patch_end);
    patch_addr[0] = 0xE9;
    std::memcpy(patch_addr + 1, &rel32, sizeof(rel32));
}

static void add_to_jump_table(uint32_t target, const unsigned char *code)
{
    // Has to match emit_find_bin().
    auto &bin = g_jump_table.bins[((target >> 16) ^ target) & 0xFFFF];
    bin[1] = bin[0];
    bin[0] = {target, g_jump_table.epoch, code};
}

// Looks up a target that isn't in the jump table.
static void resolve_jump_miss()
{
    auto &request = g_codegeni.request;
    request.resolved_target = find_current_code(request.target_addr);
    if (request.resolved_target) add_to_jump_table(request.target_addr, request.resolved_target);
}

// Looks up a target in the page of the jump, which gets used even if the page is outdated.
static void resolve_same_page_jump()
{
    auto &page = *g_codegeni.request.page;
    const uint32_t target = g_codegeni.request.target_addr;
    const unsigned char *code = find_code(page, target);
    if (!code)
    {
        resume_at(page, (target & 0xFFF) / 4);
        return;
    }
    if (has_current_code(target)) add_to_jump_table(target, code);
    g_codegeni.request.resolved_target = code;
}

// Continues at an address after a branch. Has to be the last thing that the branch emits.
void emit_fallthrough(uint32_t addr)
{
    assert(!g_codegeni.pending_fallthrough);
    g_codegeni.pending_fallthrough = addr;
}

void resolve_fallthrough(uint32_t next_addr)
{
    const auto addr = std::exchange(g_codegeni.pending_fallthrough, std::nullopt);
    if (addr && *addr != next_addr) jmp_with_registers(*addr);
}

void emit_link_subblock(uint32_t next_addr)
{
    resolve_fallthrough(next_addr);
    flush_registers();
    jmp(next_addr);
}

static void emit_dispatch_interrupt_check()
{
    auto &a = assembler();
    a.mov(state_mem(&R4300::g_state.last_addr, 4), x86::ebx);
    a.mov(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.cmp(x86::r10d, state_mem(&R4300::Count(), 4));
    const auto slow = code_label();
    a.jbe(slow);
    const SlowPath path{slow};
    emit_set_pc(x86::ebx);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(x86::rax);
}

// Gets the bin of the jump table for the address in EBX.
static void emit_find_bin(const x86::Gp &dst_reg)
{
    auto &a = assembler();
    a.mov(dst_reg.r32(), x86::ebx);
    a.shr(dst_reg.r32(), 16);
    a.xor_(dst_reg.r32(), x86::ebx);
    a.movzx(dst_reg.r32(), dst_reg.r16());
    a.shl(dst_reg.r32(), std::countr_zero(sizeof(JumpTableBin)));
    mov_reg64_imm64(x86::rcx, reinterpret_cast<uintptr_t>(g_jump_table.bins.data()));
    a.add(dst_reg, x86::rcx);
}

JumpDispatcher build_jump_dispatcher()
{
    constexpr int32_t initial_size = 4096;
    auto *code = static_cast<unsigned char *>(Alloc::malloc_exec(initial_size));
    if (!code) return {};

    const DynarecAssemblerScope scope{true};
    g_state.assembler = {.max_code_length = initial_size, .inst_pointer = &code};

    AsmJitCode dispatcher_code;
    auto &a = assembler();
    const auto fallback_entry = code_label();
    const auto table_miss = code_label();
    const auto fill_site = code_label();

    emit_dispatch_interrupt_check();
    const auto after_interrupt = current_code_length();

    a.cmp(state_mem(&R4300::g_state.skip_jump, 4), 0);
    a.jne(fallback_entry);

    // Invalidating pages starts a new epoch (see invalidate_jump_table()), so entries with
    // the current one don't need any other checks.
    const auto emit_probe = [&](const asmjit::Label &miss) {
        const auto second = code_label();
        const auto found = code_label();
        emit_find_bin(x86::rax);
        a.mov(x86::edx, state_mem(&g_jump_table.epoch, 4));
        // The address and the epoch get compared at once.
        a.mov(x86::rcx, x86::rdx);
        a.shl(x86::rcx, 32);
        a.or_(x86::rcx, x86::rbx);
        a.cmp(x86::ptr(x86::rax, 0, 8), x86::rcx);
        a.short_().jne(second);
        a.mov(x86::r10, x86::ptr(x86::rax, offsetof(JumpTableEntry, target), 8));
        a.short_().jmp(found);
        bind(second);
        a.cmp(x86::ptr(x86::rax, sizeof(JumpTableEntry), 8), x86::rcx);
        a.short_().jne(miss);
        a.mov(x86::r10, x86::ptr(x86::rax, sizeof(JumpTableEntry) + offsetof(JumpTableEntry, target), 8));
        bind(found);
    };
    const auto emit_lookup = [&](void (*lookup)()) {
        a.mov(state_mem(&g_codegeni.request.target_addr, 4), x86::ebx);
        mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(lookup));
        call_reg64(x86::rax);
    };
    emit_probe(table_miss);
    a.jmp(fill_site);

    a.align(asmjit::AlignMode::kCode, 16);
    bind(table_miss);
    const auto table_miss_off = current_code_length();

    a.mov(state_mem(&g_codegeni.request.site, 8), x86::r8);
    emit_lookup(resolve_jump_miss);
    a.mov(x86::r8, state_mem(&g_codegeni.request.site, 8));
    a.mov(x86::r10, state_mem(&g_codegeni.request.resolved_target, 8));
    a.test(x86::r10, x86::r10);
    a.je(fallback_entry);
    a.mov(x86::edx, state_mem(&g_jump_table.epoch, 4));
    bind(fill_site);
    a.test(x86::r8, x86::r8);
    const auto skip_ic_fill = code_label();
    a.short_().je(skip_ic_fill);
    // Shift the previous key/target pair to way 1 on either kind of dispatcher hit.
    a.movdqu(x86::xmm0, x86::ptr(x86::r8));
    a.movdqu(x86::ptr(x86::r8, sizeof(InlineJumpCacheEntry)), x86::xmm0);
    a.mov(x86::ptr(x86::r8), x86::ebx);
    a.mov(x86::ptr(x86::r8, sizeof(uint32_t)), x86::edx);
    a.mov(x86::ptr(x86::r8, offsetof(InlineJumpCacheEntry, target)), x86::r10);
    bind(skip_ic_fill);
    a.jmp(x86::r10);

    // Register jumps that stay in their page don't care about skip_jump.
    a.align(asmjit::AlignMode::kCode, 16);
    const auto same_page = current_code_length();
    const auto same_page_miss = code_label();
    emit_probe(same_page_miss);
    a.jmp(x86::r10);
    bind(same_page_miss);
    emit_lookup(resolve_same_page_jump);
    a.jmp(state_mem(&g_codegeni.request.resolved_target, 8));

    a.align(asmjit::AlignMode::kCode, 16);
    const auto link_out = current_code_length();
    a.mov(state_mem(&g_codegeni.request.patch_end, 8), x86::r13);
    emit_lookup(resolve_and_link_out);
    a.mov(x86::rax, state_mem(&g_codegeni.request.resolved_target, 8));
    a.test(x86::rax, x86::rax);
    a.short_().je(fallback_entry);
    a.jmp(x86::rax);

    a.align(asmjit::AlignMode::kCode, 16);
    bind(fallback_entry);

    const auto fallback = current_code_length();
    a.mov(state_mem(&R4300::g_state.jump_to_address, 4), x86::ebx);
    emit_set_pc(x86::r14);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(R4300::jump_to_func));
    call_reg64(x86::rax);
    a.mov(x86::eax, state_mem(&R4300::Count(), 4));
    a.jmp(x86::r13);

    const auto dispatcher_text_end = current_code_length();
    dispatcher_code.finish();
    if (perf_map_enabled())
    {
        const auto dispatcher_end = g_state.assembler.code_length;
        perf_map_record(code, static_cast<size_t>(table_miss_off), "dynarec_jump_dispatcher");
        perf_map_record(code + table_miss_off, static_cast<size_t>(same_page - table_miss_off),
            "dynarec_jump_dispatcher_table_miss");
        perf_map_record(
            code + same_page, static_cast<size_t>(link_out - same_page), "dynarec_jump_dispatcher_same_page");
        perf_map_record(code + link_out, static_cast<size_t>(fallback - link_out), "dynarec_jump_dispatcher_link_out");
        perf_map_record(
            code + fallback, static_cast<size_t>(dispatcher_text_end - fallback), "dynarec_jump_dispatcher_fallback");
        if (dispatcher_end > dispatcher_text_end)
            perf_map_record(code + dispatcher_text_end, static_cast<size_t>(dispatcher_end - dispatcher_text_end),
                "dynarec_jump_dispatcher_slow");
        perf_map_flush();
    }
    return {code, code + after_interrupt, code + link_out, code + fallback, code + same_page};
}

void emit_dispatch_jump(const R4300::precomp_instr &instr, bool check_interrupt)
{
    auto &a = assembler();
    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();
    const auto *entry = check_interrupt ? dispatcher->immediate : dispatcher->after_interrupt;
    if (entry)
    {
        a.mov(x86::r14d, static_cast<uint32_t>(instr.addr) + 8);
        const auto continuation = code_label();
        a.lea(x86::r13, x86::ptr(continuation));
        mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(entry));
        a.jmp(x86::rax);
        bind(continuation);
        return;
    }

    if (check_interrupt) emit_dispatch_interrupt_check();
    a.mov(state_mem(&R4300::g_state.jump_to_address, 4), x86::ebx);
    emit_set_pc(static_cast<uint32_t>(instr.addr) + 8);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(R4300::jump_to_func));
    call_reg64(x86::rax);
}

static void raise_address_error_fetch()
{
    Exception::address_error_exception(R4300::g_state.address, 2);
}

static void emit_shadow_return()
{
    auto &a = assembler();
    const auto miss = code_label();
    a.mov(x86::eax, state_mem(&g_codegeni.shadow_return_top, 4));
    a.sub(x86::eax, sizeof(ShadowReturn));
    a.short_().jb(miss);
    a.cmp(indexed_mem(reinterpret_cast<uintptr_t>(g_codegeni.shadow_returns.data()) + offsetof(ShadowReturn, guest_pc),
              x86::rax, 4),
        x86::ebx);
    a.short_().jne(miss);
    a.cmp(state_mem(&R4300::g_state.skip_jump, 4), 0);
    a.short_().jne(miss);

    // Outdated code can still make calls, but those have to return to the current code.
    const auto is_invalid = [&] {
        return indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.invalid_code), x86::r10, 1);
    };
    const auto mapped = code_label();
    const auto check_memory = code_label();
    const auto hit = code_label();
    a.mov(x86::r10d, x86::ebx);
    a.shr(x86::r10d, 12);
    a.cmp(is_invalid(), 0);
    a.short_().jne(miss);
    a.lea(x86::r11d, x86::ptr(x86::rbx, INT32_MIN));
    a.cmp(x86::r11d, 0x40000000);
    a.jae(mapped);
    bind(check_memory);
    // The same memory can also have been changed through KSEG0 or KSEG1.
    a.cmp(is_invalid(), 0);
    a.short_().jne(miss);
    a.xor_(x86::r10d, 0x20000);
    a.cmp(is_invalid(), 0);
    a.short_().jne(miss);
    bind(hit);
    a.mov(state_mem(&g_codegeni.shadow_return_top, 4), x86::eax);
    a.jmp(indexed_mem(
        reinterpret_cast<uintptr_t>(g_codegeni.shadow_returns.data()) + offsetof(ShadowReturn, stub), x86::rax, 8));
    bind(miss);

    const SlowPath path{mapped};
    a.mov(x86::r10d, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.tlb_lut_r), x86::r10, 4, 2));
    a.shr(x86::r10d, 12);
    // Unmapping a page invalidates it, so this one is part of the fixed mapping to the ROM.
    a.je(hit);
    a.jmp(check_memory);
}

void emit_register_jump(const R4300::precomp_instr &instr, bool returns_via_ra)
{
    auto &a = assembler();
    a.test(x86::bl, static_cast<uint8_t>(3));
    const auto addr_err = code_label();
    a.jne(addr_err);
    {
        const SlowPath path{addr_err};
        a.mov(state_mem(&R4300::g_state.address, 4), x86::ebx);
        mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(raise_address_error_fetch));
        call_reg64(x86::rax);
    }
    a.mov(state_mem(&R4300::g_state.last_addr, 4), x86::ebx);
    a.mov(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.cmp(x86::r10d, state_mem(&R4300::Count(), 4));
    const auto interrupt_slow = code_label();
    a.jbe(interrupt_slow);
    {
        const SlowPath path{interrupt_slow};
        emit_set_pc(x86::ebx);
        mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
        call_reg64(x86::rax);
    }

    if (returns_via_ra) emit_shadow_return();

    // Code in DMEM can have been overwritten since the block was compiled, so always look it up again.
    const auto cross_page = code_label();
    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();
    // The same goes for code in other pages, which can outlive the page that the block starts in.
    if (g_fragment.block->start != 0xa4000000 && instr.addr + 4 < g_fragment.block->end && dispatcher->same_page)
    {
        mov_reg32_reg32(x86::rax, x86::rbx);
        a.shr(x86::eax, 12);
        a.cmp(x86::eax, g_fragment.block->start >> 12);
        a.short_().jne(cross_page);

        // Same-page jumps use the originating block, whether it's outdated or not.
        mov_m64_imm64(&g_codegeni.request.page, reinterpret_cast<uintptr_t>(g_fragment.block));
        mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(dispatcher->same_page));
        a.jmp(x86::rax);
    }

    bind(cross_page);
    // 2-way per-site inline cache: keep both return addresses hot at shared callees.
    auto &ic = g_fragment.inline_caches.emplace_back();
    const auto ic_miss = code_label();
    mov_reg64_imm64(x86::r8, reinterpret_cast<uintptr_t>(&ic));
    a.cmp(state_mem(&R4300::g_state.skip_jump, 4), 0);
    a.jne(ic_miss);
    a.mov(x86::eax, state_mem(&g_jump_table.epoch, 4));
    a.shl(x86::rax, 32);
    a.or_(x86::rax, x86::rbx);
    for (int32_t offset : {0, static_cast<int32_t>(sizeof(InlineJumpCacheEntry))})
    {
        const auto next = code_label();
        a.cmp(x86::ptr(x86::r8, offset), x86::rax);
        a.short_().jne(next);
        a.jmp(x86::qword_ptr(x86::r8, offset + offsetof(InlineJumpCacheEntry, target)));
        bind(next);
    }
    a.jmp(ic_miss);
    const SlowPath miss{ic_miss};
    emit_dispatch_jump(instr, false);
}

std::optional<asmjit::Label> emit_shadow_push(uint32_t return_pc)
{
    auto &a = assembler();
    // Only the caller's own block can link this continuation through its normal guest jump table.
    if (!R4300::is_local_address(*g_fragment.block, return_pc)) return {};

    const auto stub = code_label();
    const auto base = reinterpret_cast<uintptr_t>(g_codegeni.shadow_returns.data());
    a.mov(x86::r8d, state_mem(&g_codegeni.shadow_return_top, 4));
    // When full, overwrite the oldest entry and start tracking depth again from there.
    a.and_(x86::r8d, shadow_return_capacity * sizeof(ShadowReturn) - 1);
    a.lea(x86::r9, x86::ptr(stub));
    a.mov(indexed_mem(base + offsetof(ShadowReturn, guest_pc), x86::r8, 4), return_pc);
    a.mov(indexed_mem(base + offsetof(ShadowReturn, stub), x86::r8, 8), x86::r9);
    a.add(x86::r8d, sizeof(ShadowReturn));
    a.mov(state_mem(&g_codegeni.shadow_return_top, 4), x86::r8d);
    return stub;
}
} // namespace Core::Dynarec
