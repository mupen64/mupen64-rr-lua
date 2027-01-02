/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// What the files of the x86_64 emitters share with each other.

#pragma once

#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <R4300/R4300.hpp>
#include <Memory/Memory.hpp>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;

struct JumpDispatcher
{
    const unsigned char *immediate;
    const unsigned char *after_interrupt;
    const unsigned char *link_out;
    const unsigned char *fallback;
    const unsigned char *same_page;
};

// What the dispatcher passes to the helpers that look up its target.
struct JumpRequest
{
    uint32_t target_addr{};
    // The page that the jump is in, for jumps that stay in it.
    R4300::precomp_block *page{};
    InlineJumpCache *site{};
    unsigned char *patch_end{};
    const unsigned char *resolved_target{};
};

struct PatchedJumpLink
{
    unsigned char *patch_addr;
    std::array<unsigned char, 5> original_bytes;
};

struct ShadowReturn
{
    uint32_t guest_pc;
    const unsigned char *stub;
};
static_assert(sizeof(ShadowReturn) == 16);
constexpr uint32_t shadow_return_capacity = 32;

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
        {R4300::g_state.readmemb, Memory::read_rdramb},
        {R4300::g_state.readmemh, Memory::read_rdramh},
        {R4300::g_state.readmem, Memory::read_rdram},
        {R4300::g_state.readmemd, Memory::read_rdramd},
    }};
    std::array<MemoryHandlers, 4> writes{{
        {R4300::g_state.writememb, Memory::write_rdramb},
        {R4300::g_state.writememh, Memory::write_rdramh},
        {R4300::g_state.writemem, Memory::write_rdram},
        {R4300::g_state.writememd, Memory::write_rdramd},
    }};
    const unsigned char *call_r9{};
    const unsigned char *cop1_unusable{};
    // Get the RDRAM offset of an address like the TLB's lookup tables do.
    const unsigned char *find_mapped_read{};
    const unsigned char *find_mapped_write{};
};

struct CoalescedCountRun
{
    uint32_t start_addr{};
    uint32_t end_addr{};
    uint32_t last_branch_delay_addr{};
};

struct CodegenInternal
{
    uint64_t eax{};
    uint64_t ebx{};
    uint64_t ecx{};
    uint64_t edx{};
    uint64_t esp{};
    uint64_t ebp{};
    uint64_t esi{};
    uint64_t edi{};
    std::optional<JumpDispatcher> dispatcher;
    JumpRequest request{};
    std::vector<PatchedJumpLink> patched_links;
    std::array<ShadowReturn, shadow_return_capacity> shadow_returns{};
    uint32_t shadow_return_top{}; // Byte offset immediately above the newest entry.
    std::vector<CoalescedCountRun> coalesced_runs;
    const CoalescedCountRun *active_run{};
    struct FusedMemRun
    {
        uint32_t start_addr{};
        uint32_t end_addr{};
        int32_t min_disp{};
        int32_t span{};
        // Size of the widest access, which the base has to be aligned to.
        int32_t alignment{};
        bool has_stores{};
    };
    std::vector<FusedMemRun> fused_mem_runs;
    // Address that the last emitted branch continues at, unless the next instruction already is at that address.
    std::optional<uint32_t> pending_fallthrough;
    uint32_t loop_countdown_addr{};
    // Whether slow paths have to set the delay_slot flag, because the fast path leaves it unset.
    bool delay_slot_flag_pending{};
};

struct LoopExit
{
    LocalBranchKind kind;
    uint32_t taken;
    uint32_t fallthrough;
    // Indices of the first instruction in the loop, and the branch at its end.
    int32_t first;
    int32_t branch;
    // Whether the delay slot only runs if the branch is taken.
    bool annul;
};

extern CodegenInternal g_codegeni;

// Calls.cpp
void emit_update_count(uint32_t addr);
void emit_prepare_interpreter_call(const R4300::precomp_instr &instr, uintptr_t handler);
void emit_call_sync_before();
void emit_call_sync_after();
void emit_check_cop1_unusable(const R4300::precomp_instr &instr);
void emit_count_from(const x86::Gp &count);
void emit_interpreter_call(const R4300::precomp_instr &instr, uintptr_t handler, int32_t jump);
void emit_slow_path_call(const R4300::precomp_instr &instr, uintptr_t function);

// LoadStore.cpp
void emit_find_mapped_call(const x86::Gp &base, int32_t disp, uint32_t align_mask, bool is_store);
std::optional<uint32_t> known_rdram_offset(int32_t disp, uint32_t size, uint32_t align_mask);
const MemoryHelpers &memory_helpers();

// Coalescing.cpp
const CodegenInternal::FusedMemRun *find_fused_mem_run(uint32_t addr);
void emit_fused_mem_check(
    const R4300::precomp_instr &instr, const CodegenInternal::FusedMemRun &run, const x86::Gp &base);
x86::Mem fused_mem_operand(const CodegenInternal::FusedMemRun &run, int32_t disp, int32_t size);

// Branches.cpp
void emit_compare_destination(uint32_t taken, uint32_t fallthrough);
x86::CondCode emit_local_branch_flags(const R4300::precomp_instr &instr, LocalBranchKind kind);

// Loops.cpp
bool is_loop_fast_safe_opcode(R4300::InstructionOpcode op);
bool can_emit_fast_countdown_loop(int32_t taken_idx, int32_t branch_idx);
void emit_loop_exit(const LoopExit &loop);
void emit_loop_exit_with_countdown(const LoopExit &loop);

// JumpDispatch.cpp
void emit_fallthrough(uint32_t addr);
JumpDispatcher build_jump_dispatcher();
void emit_dispatch_jump(const R4300::precomp_instr &instr, bool check_interrupt);
std::optional<asmjit::Label> emit_shadow_push(uint32_t return_pc);
} // namespace Core::Dynarec
