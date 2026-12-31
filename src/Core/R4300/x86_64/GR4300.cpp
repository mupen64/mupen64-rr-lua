/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/Exception.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/CodeCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/PerfMap.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <Alloc.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;

namespace
{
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

struct ShadowReturn
{
    uint32_t guest_pc;
    const unsigned char *stub;
};
static_assert(sizeof(ShadowReturn) == 16);
constexpr uint32_t shadow_return_capacity = 32;

// Finds compiled code by its address.
struct JumpTable
{
    // Entries from older epochs are outdated.
    uint32_t epoch{1};
    std::array<JumpTableBin, jump_table_size> bins{};
};

JumpTable g_jump_table;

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

CodegenInternal g_codegeni;

bool is_coalesce_safe_alu(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case NOP:
    case SYNC:
    case CACHE:
    case ADDU:
    case SUBU:
    case ADDIU:
    case DADDU:
    case DSUBU:
    case DADDIU:
    case AND:
    case OR:
    case XOR:
    case NOR:
    case ANDI:
    case ORI:
    case XORI:
    case LUI:
    case SLL:
    case SRL:
    case SRA:
    case SLLV:
    case SRLV:
    case SRAV:
    case DSLL:
    case DSRL:
    case DSRA:
    case DSLL32:
    case DSRL32:
    case DSRA32:
    case DSLLV:
    case DSRLV:
    case DSRAV:
    case SLT:
    case SLTU:
    case SLTI:
    case SLTIU:
        return true;
    default:
        return false;
    }
}

bool is_coalesce_safe_branch(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case BEQ:
    case BNE:
    case BLEZ:
    case BGTZ:
    case BLTZ:
    case BGEZ:
        return true;
    default:
        return false;
    }
}

const CoalescedCountRun *find_coalesced_run(uint32_t addr)
{
    for (const auto &run : g_codegeni.coalesced_runs)
    {
        if (addr >= run.start_addr && addr < run.end_addr) return &run;
    }
    return nullptr;
}
} // namespace

static void emit_memory_handler_lookup(MemoryHandler *table)
{
    auto &a = assembler();
    mov_reg32_reg32(x86::r9, x86::r8);
    a.shr(x86::r9d, 16);
    a.mov(x86::r9, indexed_mem(reinterpret_cast<uintptr_t>(table), x86::r9, 8, 3, x86::r10));
}

// Turns the 64-bit guest address in R8 into the 32-bit one in R8D. XKPHYS addresses never hit the RDRAM fast path once
// truncated, so they only need to be translated in slow paths. Clobbers R9.
static void emit_translate_address()
{
    constexpr uint64_t xkphys_mask = 0xC7FFFFFF00000000; // Ignores the cache attribute (bits 61:59).
    constexpr uint8_t status_kx = 0x80;
    auto &a = assembler();
    const auto done = code_label();
    mov_reg64_imm64(x86::r9, xkphys_mask);
    a.and_(x86::r9, x86::r8);
    a.btc(x86::r9, 63);
    a.test(x86::r9, x86::r9);
    a.jne(done);
    a.test(state_mem(&R4300::Status(), 1), status_kx);
    a.je(done);
    a.and_(x86::r8d, 0x1FFFFFFF);
    a.or_(x86::r8d, 0xA0000000u);
    bind(done);
    a.mov(x86::r8d, x86::r8d);
}

// Takes a 64-bit guest address in R8 and the bits that its alignment doesn't allow in R10. Returns the 32-bit address
// in R8, and sets the carry flag if it's mapped to RDRAM that compiled code can access directly, at the offset in R9.
// Clobbers R10 and R11.
static void emit_find_mapped(bool is_store)
{
    auto &a = assembler();
    const auto table = [](const auto *data) { return reinterpret_cast<uintptr_t>(data); };
    const auto fail = code_label();
    emit_translate_address();
    a.test(x86::r8d, x86::r10d);
    a.jne(fail);
    a.cmp(x86::r8d, state_mem(&g_state.runtime.fixed_mapping_start, 4));
    a.jae(fail);
    mov_reg32_reg32(x86::r11, x86::r8);
    a.shr(x86::r11d, 12);
    a.mov(x86::r9d, indexed_mem(table(R4300::g_state.tlb_lut_r), x86::r11, 4, 2, x86::r10));
    if (is_store)
    {
        // Read-only pages raise an exception, and stores to mapped code have to invalidate it.
        a.cmp(x86::r9d, indexed_mem(table(R4300::g_state.tlb_lut_w), x86::r11, 4, 2, x86::r10));
        a.jne(fail);
        a.cmp(indexed_mem(table(R4300::g_state.invalid_code), x86::r11, 1, 0, x86::r10), 0);
        a.je(fail);
    }
    a.sub(x86::r9d, INT32_MIN);
    a.cmp(x86::r9d, static_cast<int32_t>(sizeof(R4300::g_state.rdram)));
    a.jae(fail);
    // The tables contain the address of some byte in the page.
    a.mov(x86::r10d, x86::r8d);
    a.xor_(x86::r10d, x86::r9d);
    a.and_(x86::r10d, 0xFFF);
    a.xor_(x86::r9d, x86::r10d);
    a.stc();
    a.ret();
    bind(fail);
    a.clc();
    a.ret();
}

static MemoryHelpers build_memory_helpers()
{
    MemoryHelpers helpers;
    constexpr int32_t capacity = 1024;
    auto *code = static_cast<unsigned char *>(Alloc::malloc_exec(capacity));
    if (!code) return helpers;

    const auto saved_assembler = g_state.assembler;
    g_state.assembler = {.max_code_length = capacity, .inst_pointer = &code};
    AsmJitCode helper_code;
    auto &a = assembler();

    for (auto *group : {&helpers.reads, &helpers.writes})
    {
        for (auto &handlers : *group)
        {
            handlers.entry = code + current_code_length();
            a.mov(state_mem(&g_state.runtime.return_address, 8), x86::rsp);
            emit_memory_handler_lookup(handlers.table);
            a.jmp(x86::r9);
        }
    }

    helpers.call_r9 = code + current_code_length();
    a.mov(state_mem(&g_state.runtime.return_address, 8), x86::rsp);
    a.jmp(x86::r9);

    helpers.cop1_unusable = code + current_code_length();
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(R4300::raise_cop1_unusable));
    call_reg64(x86::rax);
    a.ud2();

    helpers.find_mapped_read = code + current_code_length();
    emit_find_mapped(false);
    helpers.find_mapped_write = code + current_code_length();
    emit_find_mapped(true);

    helper_code.finish();
    assert(g_state.assembler.code_length <= capacity);
    if (perf_map_enabled())
    {
        static constexpr const char *read_names[4] = {
            "dynarec_mem_read_b", "dynarec_mem_read_h", "dynarec_mem_read_w", "dynarec_mem_read_d"};
        static constexpr const char *write_names[4] = {
            "dynarec_mem_write_b", "dynarec_mem_write_h", "dynarec_mem_write_w", "dynarec_mem_write_d"};
        for (size_t i = 0; i < 3; ++i)
            perf_map_record(helpers.reads[i].entry,
                static_cast<size_t>(helpers.reads[i + 1].entry - helpers.reads[i].entry), read_names[i]);
        perf_map_record(helpers.reads[3].entry, static_cast<size_t>(helpers.writes[0].entry - helpers.reads[3].entry),
            read_names[3]);
        for (size_t i = 0; i < 3; ++i)
            perf_map_record(helpers.writes[i].entry,
                static_cast<size_t>(helpers.writes[i + 1].entry - helpers.writes[i].entry), write_names[i]);
        perf_map_record(
            helpers.writes[3].entry, static_cast<size_t>(helpers.call_r9 - helpers.writes[3].entry), write_names[3]);
        perf_map_record(
            helpers.call_r9, static_cast<size_t>(helpers.cop1_unusable - helpers.call_r9), "dynarec_mem_call_r9");
        perf_map_record(helpers.cop1_unusable, static_cast<size_t>(helpers.find_mapped_read - helpers.cop1_unusable),
            "dynarec_cop1_unusable");
        perf_map_record(helpers.find_mapped_read,
            static_cast<size_t>(helpers.find_mapped_write - helpers.find_mapped_read), "dynarec_find_mapped_read");
        perf_map_record(helpers.find_mapped_write,
            static_cast<size_t>((code + g_state.assembler.code_length) - helpers.find_mapped_write),
            "dynarec_find_mapped_write");
        perf_map_flush();
    }
    g_state.assembler = saved_assembler;
    return helpers;
}

static const MemoryHelpers &memory_helpers()
{
    static const auto helpers = build_memory_helpers();
    return helpers;
}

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

static void resolve_and_link_out()
{
    g_codegeni.request.resolved_target = nullptr;
    if (R4300::g_state.skip_jump) return;

    const uint32_t target = g_codegeni.request.target_addr;
    const uint32_t page = target >> 12;
    const uint32_t alias_page = (target ^ 0x20000000u) >> 12;
    if (R4300::g_state.invalid_code[page] || R4300::g_state.invalid_code[alias_page]) return;

    const R4300::precomp_block *block = R4300::g_state.blocks[page];
    if (!block) return;

    const unsigned char *resolved = find_code(*block, target);
    if (!resolved) return;

    unsigned char *patch_end = g_codegeni.request.patch_end;
    unsigned char *patch_addr = patch_end - 5;
    assert(patch_addr[0] == 0xE8);

    PatchedJumpLink link{patch_addr, {}};
    std::memcpy(link.original_bytes.data(), patch_addr, link.original_bytes.size());
    g_codegeni.patched_links.push_back(link);

    // All code is in the code cache, so it's in range.
    const auto rel32 = static_cast<int32_t>(resolved - patch_end);
    unsigned char patched[5];
    patched[0] = 0xE9;
    std::memcpy(patched + 1, &rel32, sizeof(rel32));
    std::memcpy(patch_addr, patched, sizeof(patched));

    g_codegeni.request.resolved_target = resolved;
}

static bool can_cache_jump(uint32_t target)
{
    constexpr uint32_t alias_bit = 0x20000000;
    if ((target & ~alias_bit) - 0x80000000u >= sizeof(R4300::g_state.rdram) || (target & 3)) return false;
    return !R4300::g_state.invalid_code[target >> 12] && !R4300::g_state.invalid_code[(target ^ alias_bit) >> 12];
}

static void cache_jump(uint32_t target, const unsigned char *code)
{
    // Has to match emit_find_bin().
    auto &bin = g_jump_table.bins[((target >> 16) ^ target) & 0xFFFF];
    bin[1] = bin[0];
    bin[0] = {target, g_jump_table.epoch, code};
}

// Looks up a target that isn't in the jump table.
static void resolve_jump_miss()
{
    g_codegeni.request.resolved_target = nullptr;
    const uint32_t target = g_codegeni.request.target_addr;
    if (!can_cache_jump(target)) return;

    const R4300::precomp_block *block = R4300::g_state.blocks[target >> 12];
    if (!block) return;

    const unsigned char *code = find_code(*block, target);
    if (!code) return;
    cache_jump(target, code);
    g_codegeni.request.resolved_target = code;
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
    if (can_cache_jump(target)) cache_jump(target, code);
    g_codegeni.request.resolved_target = code;
}

// Continues at an address after a branch. Has to be the last thing that the branch emits.
static void emit_fallthrough(uint32_t addr)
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

void emit_debug()
{
    auto &a = assembler();
    // flush_registers();
    a.mov(state_mem(&g_codegeni.eax, 8), x86::rax);
    a.mov(state_mem(&g_codegeni.ebx, 8), x86::rbx);
    a.mov(state_mem(&g_codegeni.ecx, 8), x86::rcx);
    a.mov(state_mem(&g_codegeni.edx, 8), x86::rdx);
    a.mov(state_mem(&g_codegeni.esp, 8), x86::rsp);
    a.mov(state_mem(&g_codegeni.ebp, 8), x86::rbp);
    a.mov(state_mem(&g_codegeni.esi, 8), x86::rsi);
    a.mov(state_mem(&g_codegeni.edi, 8), x86::rdi);

    emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr));
    a.mov(state_mem(&R4300::g_state.vr_op, 4), (uintptr_t)(g_recomp.src));
    mov_reg64_imm64(x86::rax, (uintptr_t)debug);
    call_reg64(x86::rax);

    a.mov(x86::rax, state_mem(&g_codegeni.eax, 8));
    a.mov(x86::rbx, state_mem(&g_codegeni.ebx, 8));
    a.mov(x86::rcx, state_mem(&g_codegeni.ecx, 8));
    a.mov(x86::rdx, state_mem(&g_codegeni.edx, 8));
    a.mov(x86::rsp, state_mem(&g_codegeni.esp, 8));
    a.mov(x86::rbp, state_mem(&g_codegeni.ebp, 8));
    a.mov(x86::rsi, state_mem(&g_codegeni.esi, 8));
    a.mov(x86::rdi, state_mem(&g_codegeni.edi, 8));
}

void emit_interpreter_call(uintptr_t handler, int32_t jump)
{
    auto &a = assembler();
    flush_registers();
    emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr));
    a.mov(state_mem(&g_state.runtime.interpreter_call.word, 4), g_recomp.src);
    mov_m64_imm64(&g_state.runtime.interpreter_call.handler, handler);
    if (jump) mov_m64_imm64(&g_state.runtime.block, reinterpret_cast<uintptr_t>(g_recomp.dst_block));
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(jump ? run_interpreted_branch : run_interpreter_call));
    call_reg64(x86::rax);
    if (jump) a.ud2();
}

static void emit_count_from(const x86::Gp &count)
{
    auto &a = assembler();
    a.sub(count, state_mem(&R4300::g_state.last_addr, 4));
    a.shr(count, 1);
    a.add(count, state_mem(&R4300::Count(), 4));
    a.mov(state_mem(&R4300::Count(), 4), count);
}

void emit_update_count(uint32_t addr)
{
    assembler().mov(x86::eax, addr);
    emit_count_from(x86::eax);
}

void clear_block_coalesced_counts()
{
    g_codegeni.coalesced_runs.clear();
    g_codegeni.fused_mem_runs.clear();
    g_codegeni.active_run = nullptr;
    g_codegeni.pending_fallthrough.reset();
    g_codegeni.loop_countdown_addr = 0;
    g_codegeni.delay_slot_flag_pending = false;
}

static int32_t fused_mem_op_size(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case LB:
    case LBU:
    case SB:
        return 1;
    case LH:
    case LHU:
    case SH:
        return 2;
    case LW:
    case SW:
    case LWC1:
    case SWC1:
        return 4;
    default:
        return 0;
    }
}

static bool is_fused_mem_opcode(R4300::InstructionOpcode op)
{
    return fused_mem_op_size(op) != 0;
}

static bool is_fused_mem_load_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    return op == LB || op == LBU || op == LH || op == LHU || op == LW;
}

static bool is_fused_mem_store_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    return op == SB || op == SH || op == SW || op == SWC1;
}

static bool is_fused_mem_fp_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    return op == LWC1 || op == SWC1;
}

static const CodegenInternal::FusedMemRun *find_fused_mem_run(uint32_t addr)
{
    if (g_codegeni.loop_countdown_addr || g_codegeni.active_run || !R4300::g_state.fast_memory || g_ctx.tl_active())
        return nullptr;
    for (const auto &run : g_codegeni.fused_mem_runs)
    {
        if (addr >= run.start_addr && addr < run.end_addr) return &run;
    }
    return nullptr;
}

void emit_interpret_run(const asmjit::Label &header, void (*function)())
{
    auto &a = assembler();
    a.lea(x86::rcx, x86::ptr(header));
    a.mov(state_mem(&g_state.runtime.run, 8), x86::rcx);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(function));
    call_reg64(x86::rax);
    a.ud2();
}

void emit_run_header(const asmjit::Label &label, uint32_t start_addr, uint32_t end_addr)
{
    auto &a = assembler();
    bind(label);
    const RunHeader header{g_fragment.block, start_addr, end_addr};
    a.embed(&header, sizeof(header));
    const auto *const words = g_fragment.source + (start_addr - static_cast<uint32_t>(g_fragment.block->start)) / 4;
    a.embed(words, end_addr - start_addr);
}

// Gets the 32-bit guest address in R8 for a slow path. The carry flag is set if it's mapped to RDRAM, with the offset
// in R9. Like the memory_map of mupen64plus-core's new_dynarec, this is only necessary for addresses outside of KSEG0.
static void emit_find_mapped_call(const x86::Gp &base, int16_t disp, uint32_t align_mask, bool is_store)
{
    auto &a = assembler();
    const auto &helpers = memory_helpers();
    extend_source_for_slow_path(base);
    a.lea(x86::r8, x86::ptr(base.r64(), disp));
    a.mov(x86::r10d, align_mask);
    call_shared_helper(is_store ? &helpers.find_mapped_write : &helpers.find_mapped_read);
}

static void emit_fused_mem_check(const CodegenInternal::FusedMemRun &run, const x86::Gp &base)
{
    auto &a = assembler();
    const int32_t adjusted_min = static_cast<int32_t>(static_cast<uint32_t>(run.min_disp) - 0x80000000u);
    a.lea(x86::r9d, x86::ptr(base, adjusted_min));
    a.cmp(x86::r9d, static_cast<int32_t>(sizeof(R4300::g_state.rdram)) - run.span);
    const auto slow = code_label();
    a.jae(slow);
    if (run.alignment > 1)
    {
        a.test(x86::r9b, static_cast<uint8_t>(run.alignment - 1));
        a.jne(slow);
    }
    {
        const SlowPath path{slow};
        const auto interpret = code_label();
        emit_find_mapped_call(
            base, static_cast<int16_t>(run.min_disp), static_cast<uint32_t>(run.alignment - 1), run.has_stores);
        a.jnc(interpret);
        // The next page can be mapped to something else.
        a.mov(x86::r10d, x86::r9d);
        a.and_(x86::r10d, 0xFFF);
        a.cmp(x86::r10d, 0x1000 - run.span);
        a.jbe(path.continuation());
        bind(interpret);
        write_back_registers_for_call();
        emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr));
        const auto header = code_label();
        emit_interpret_run(header, interpret_run);
        emit_run_header(header, run.start_addr, run.end_addr);
    }
}

// Gets the RDRAM operand of an access in a fused run, whose checked base is in R9. Clobbers R10.
static x86::Mem fused_mem_operand(const CodegenInternal::FusedMemRun &run, int32_t disp, int32_t size)
{
    const auto rdram = reinterpret_cast<uintptr_t>(R4300::g_state.rdram);
    const auto delta = static_cast<uint32_t>(disp - run.min_disp);
    // RDRAM is stored as host-endian words, so the offset of smaller accesses within their word is flipped.
    const auto flip = static_cast<uint32_t>(4 - size);
    if (!flip || run.alignment == 4) return indexed_mem(rdram + (delta ^ flip), x86::r9, size);

    // The offset within the word is only known at runtime.
    auto &a = assembler();
    lea_reg32_reg32_imm32(x86::r10, x86::r9, static_cast<int32_t>(delta));
    a.xor_(x86::r10d, flip);
    return indexed_mem(rdram, x86::r10, size);
}

void analyze_block_coalesced_counts(
    const int32_t *source, const R4300::precomp_block &block, int32_t start, int32_t end)
{
    clear_block_coalesced_counts();
    if (!g_params->cfg->is_compiled_jump_enabled || !source) return;

    // Mapped code and DMEM.
    if (block.start < 0x80000000 || block.start >= 0xc0000000 || block.start == 0xa4000000) return;

    int32_t i = start;
    // Start runs only after a safe branch's delay slot so last_addr == run.start_addr is guaranteed
    // (entering block.start via FIN_BLOCK fallthrough or start > 0 can leave last_addr stale).
    bool at_leader = false;
    while (i < end)
    {
        if (!at_leader)
        {
            const auto op = R4300::identify_opcode(static_cast<uint32_t>(source[i]));
            if (is_coalesce_safe_branch(op) && i + 1 < end)
            {
                i += 2;
                at_leader = true;
                continue;
            }
            ++i;
            continue;
        }

        const int32_t run_start_idx = i;
        int32_t branch_count = 0;
        int32_t last_branch_delay_idx = -1;
        std::vector<uint32_t> taken_targets;

        while (i < end)
        {
            const auto word = static_cast<uint32_t>(source[i]);
            const auto op = R4300::identify_opcode(word);
            if (is_coalesce_safe_alu(op))
            {
                ++i;
                continue;
            }
            if (is_coalesce_safe_branch(op) && i + 1 < end &&
                is_coalesce_safe_alu(R4300::identify_opcode(static_cast<uint32_t>(source[i + 1]))))
            {
                const int16_t imm = static_cast<int16_t>(word & 0xFFFFu);
                const uint32_t branch_addr = block.start + static_cast<uint32_t>(i * 4);
                const uint32_t taken_addr = branch_addr + 4 + static_cast<uint32_t>(static_cast<int32_t>(imm) * 4);
                // prepare_block converts these into *_OUT.
                if (!R4300::is_local_address(block, taken_addr) || !R4300::is_local_address(block, branch_addr + 4))
                    break;
                taken_targets.push_back(taken_addr);
                last_branch_delay_idx = i + 1;
                ++branch_count;
                i += 2;
                continue;
            }
            break;
        }

        if (branch_count >= 2 && last_branch_delay_idx >= 0)
        {
            const uint32_t run_start = block.start + static_cast<uint32_t>(run_start_idx * 4);
            const uint32_t run_end = block.start + static_cast<uint32_t>((last_branch_delay_idx + 1) * 4);
            bool self_targeted = false;
            for (const uint32_t target : taken_targets)
            {
                if (target >= run_start && target < run_end)
                {
                    self_targeted = true;
                    break;
                }
            }
            if (!self_targeted)
            {
                g_codegeni.coalesced_runs.push_back({
                    run_start,
                    run_end,
                    static_cast<uint32_t>(block.start + static_cast<uint32_t>(last_branch_delay_idx * 4)),
                });
            }
            i = last_branch_delay_idx + 1;
            at_leader = true;
            continue;
        }

        if (i == run_start_idx)
        {
            const auto op = R4300::identify_opcode(static_cast<uint32_t>(source[i]));
            if (is_coalesce_safe_branch(op) && i + 1 < end)
            {
                i += 2;
                at_leader = true;
                continue;
            }
            ++i;
        }
        at_leader = false;
    }

    if (!R4300::g_state.fast_memory || g_ctx.tl_active()) return;

    // Collect local branch targets and delay slots so fused memory runs never swallow a branch target
    // or a delay slot instruction.
    std::vector<bool> blocked(static_cast<size_t>(end), false);
    for (int32_t idx = start; idx < end; ++idx)
    {
        const auto word = static_cast<uint32_t>(source[idx]);
        const auto op = R4300::identify_opcode(word);
        if (is_jump(op) || op == R4300::InstructionOpcode::ERET)
        {
            if (idx + 1 < end) blocked[static_cast<size_t>(idx + 1)] = true;
            if (op != R4300::InstructionOpcode::J && op != R4300::InstructionOpcode::JAL &&
                op != R4300::InstructionOpcode::JR && op != R4300::InstructionOpcode::JALR &&
                op != R4300::InstructionOpcode::ERET)
            {
                const int16_t imm = static_cast<int16_t>(word & 0xFFFFu);
                const uint32_t branch_addr = block.start + static_cast<uint32_t>(idx * 4);
                const uint32_t taken_addr = branch_addr + 4 + static_cast<uint32_t>(static_cast<int32_t>(imm) * 4);
                if (R4300::is_local_address(block, taken_addr))
                {
                    const auto target_idx = static_cast<int32_t>((taken_addr - block.start) / 4);
                    if (target_idx < end) blocked[static_cast<size_t>(target_idx)] = true;
                }
            }
        }
    }

    auto in_coalesced = [&](uint32_t addr) {
        for (const auto &run : g_codegeni.coalesced_runs)
            if (addr >= run.start_addr && addr < run.end_addr) return true;
        return false;
    };

    for (int32_t run_i = start; run_i < end;)
    {
        const auto word0 = static_cast<uint32_t>(source[run_i]);
        const auto op0 = R4300::identify_opcode(word0);
        const int32_t sz0 = fused_mem_op_size(op0);
        const uint32_t addr0 = block.start + static_cast<uint32_t>(run_i * 4);
        const int32_t base_reg = static_cast<int32_t>((word0 >> 21) & 31u);
        const int32_t disp0 = static_cast<int16_t>(word0 & 0xFFFFu);
        if (!sz0 || base_reg == 0 || (disp0 & (sz0 - 1)) != 0 || blocked[static_cast<size_t>(run_i)] ||
            in_coalesced(addr0))
        {
            ++run_i;
            continue;
        }

        const bool first_is_fp = is_fused_mem_fp_opcode(op0);
        int32_t alignment = sz0;
        bool has_stores = is_fused_mem_store_opcode(op0);
        int32_t min_disp = disp0 & ~3;
        int32_t max_end = (disp0 + sz0 + 3) & ~3;
        int32_t j = run_i + 1;
        bool stop_after = (is_fused_mem_load_opcode(op0) && static_cast<int32_t>((word0 >> 16) & 31u) == base_reg);
        while (!stop_after && j < end)
        {
            const auto word = static_cast<uint32_t>(source[j]);
            const auto op = R4300::identify_opcode(word);
            const int32_t sz = fused_mem_op_size(op);
            const uint32_t addr = block.start + static_cast<uint32_t>(j * 4);
            const int32_t rs = static_cast<int32_t>((word >> 21) & 31u);
            const int32_t disp = static_cast<int16_t>(word & 0xFFFFu);
            if (!sz || rs != base_reg || (disp & (sz - 1)) != 0 || blocked[static_cast<size_t>(j)] ||
                in_coalesced(addr))
                break;
            // Ensure COP1 usable check ran at run_i before R9 is established.
            if (is_fused_mem_fp_opcode(op) && !first_is_fp) break;
            const int32_t new_min = std::min(min_disp, disp & ~3);
            const int32_t new_max_end = std::max(max_end, (disp + sz + 3) & ~3);
            if (new_max_end - new_min > 0x1000) break;
            min_disp = new_min;
            max_end = new_max_end;
            alignment = std::max(alignment, sz);
            has_stores |= is_fused_mem_store_opcode(op);
            ++j;
            if (is_fused_mem_load_opcode(op) && static_cast<int32_t>((word >> 16) & 31u) == base_reg) stop_after = true;
        }

        if (j - run_i >= 2)
        {
            g_codegeni.fused_mem_runs.push_back({
                .start_addr = addr0,
                .end_addr = static_cast<uint32_t>(block.start) + static_cast<uint32_t>(j * 4),
                .min_disp = min_disp,
                .span = max_end - min_disp,
                .alignment = alignment,
                .has_stores = has_stores,
            });
            run_i = j;
        }
        else
        {
            ++run_i;
        }
    }
}

void begin_coalesced_instruction(uint32_t addr)
{
    auto &a = assembler();
    g_codegeni.active_run = find_coalesced_run(addr);
    if (!g_codegeni.active_run || addr != g_codegeni.active_run->start_addr) return;

    const auto &run = *g_codegeni.active_run;
    const uint32_t total_delta = (run.end_addr - run.start_addr) >> 1;
    // Use R8/R9 (scratch registers never allocated to the GPR cache or state_mem).
    // Fast path is only safe when Count() < next_interrupt (unsigned) and
    // next_interrupt - Count() > total_delta (unsigned), avoiding uint32_t wraparound.
    a.mov(x86::r8d, state_mem(&R4300::Count(), 4));
    a.mov(x86::r9d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.cmp(x86::r9d, x86::r8d);
    const auto slow = code_label();
    a.jbe(slow);
    a.sub(x86::r9d, x86::r8d);
    a.cmp(x86::r9d, static_cast<int32_t>(total_delta));
    a.jbe(slow);
    {
        const SlowPath path{slow};
        write_back_registers_for_call();
        emit_set_pc(addr);
        const auto header = code_label();
        emit_interpret_run(header, interpret_run);
        emit_run_header(header, run.start_addr, run.end_addr);
    }
}

void emit_coalesced_run_entry(uint32_t addr)
{
    // Runs expect last_addr to be their first instruction, but it still is an earlier one when falling into them.
    const auto *run = find_coalesced_run(addr);
    if (!run || run->start_addr != addr) return;
    emit_update_count(addr);
    assembler().mov(state_mem(&R4300::g_state.last_addr, 4), addr);
}

bool is_in_coalesced_run(uint32_t addr)
{
    return find_coalesced_run(addr) != nullptr;
}

bool is_coalesced_interior_instruction(uint32_t addr)
{
    for (const auto &run : g_codegeni.coalesced_runs)
    {
        if (addr > run.start_addr && addr < run.end_addr) return true;
    }
    for (const auto &run : g_codegeni.fused_mem_runs)
    {
        if (addr > run.start_addr && addr < run.end_addr) return true;
    }
    return false;
}

void emit_coalesced_entry_stubs(const R4300::precomp_block &block, std::span<RegisterMap> entries)
{
    auto emit_range = [&](uint32_t start_addr, uint32_t end_addr) {
        const auto header = code_label();
        const auto start_idx = static_cast<int32_t>((start_addr - block.start) / 4);
        const auto end_idx = static_cast<int32_t>((end_addr - block.start) / 4);
        for (int32_t idx = start_idx + 1; idx < end_idx; ++idx)
        {
            // The slow path loads what it needs on its own.
            entries[static_cast<size_t>(idx - g_fragment.start)] = {};
            g_fragment.code_offset(idx) = static_cast<uint32_t>(current_code_length());
            emit_set_pc(static_cast<uint32_t>(g_fragment.instruction(idx).addr));
            emit_interpret_run(header, interpret_run);
        }
        emit_run_header(header, start_addr, end_addr);
    };
    for (const auto &run : g_codegeni.coalesced_runs) emit_range(run.start_addr, run.end_addr);
    for (const auto &run : g_codegeni.fused_mem_runs) emit_range(run.start_addr, run.end_addr);
}

static bool is_loop_fast_safe_opcode(R4300::InstructionOpcode op);

// The flag is only visible to helpers. Most instructions just call them in slow paths, which can set it themselves.
static void emit_flagged_delay_slot()
{
    auto &a = assembler();
    const bool pending = is_loop_fast_safe_opcode(delay_slot_opcode());
    if (!pending) a.mov(state_mem(&R4300::g_state.delay_slot, 1), 1);
    g_codegeni.delay_slot_flag_pending = pending;
    compile_delay_slot();
    g_codegeni.delay_slot_flag_pending = false;
    if (!pending) a.mov(state_mem(&R4300::g_state.delay_slot, 1), 0);
}

void emit_delay_slot()
{
    emit_flagged_delay_slot();
    flush_registers();
    if (!g_codegeni.active_run) emit_update_count(g_recomp.dst->addr + 4);
}

void emit_ni()
{
}

void emit_reserved()
{
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::RESERVED), 0);
}

void emit_check_interrupt(uint32_t addr)
{
    auto &a = assembler();
    a.mov(x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    a.cmp(x86::eax, state_mem(&R4300::Count(), 4));
    const auto slow = code_label();
    a.jbe(slow);
    const SlowPath path{slow};
    emit_set_pc(addr);
    mov_reg64_imm64(x86::rax, (uintptr_t)Interrupt::gen_interrupt);
    call_reg64(x86::rax);
}

static void emit_check_interrupt_out(uint32_t addr)
{
    auto &a = assembler();
    // Callers run dynarec_emit_update_count right before this, leaving Count() in EAX.
    a.mov(state_mem(&R4300::g_state.last_addr, 4), addr);
    a.cmp(x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto slow = code_label();
    a.jae(slow);
    const SlowPath path{slow};
    emit_set_pc(addr);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(x86::rax);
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

static JumpDispatcher build_jump_dispatcher()
{
    constexpr int32_t initial_size = 4096;
    auto *code = static_cast<unsigned char *>(Alloc::malloc_exec(initial_size));
    if (!code) return {};

    const DynarecAssemblerScope scope{true};
    g_state.assembler = {.max_code_length = initial_size, .inst_pointer = &code};

    AsmJitCode dispatcher_code;
    auto &a = assembler();
    const auto fallback_entry = code_label();
    const auto cache_miss = code_label();
    const auto fill_site = code_label();

    emit_dispatch_interrupt_check();
    const auto after_interrupt = current_code_length();

    a.cmp(state_mem(&R4300::g_state.skip_jump, 4), 0);
    a.jne(fallback_entry);

    // Invalidating pages starts a new epoch (see dynarec_mem_invalidate / check_memory / init_blocks), so entries with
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
    emit_probe(cache_miss);
    a.jmp(fill_site);

    // Cache miss path: full lookup + add it to the jump table for subsequent hits.
    a.align(asmjit::AlignMode::kCode, 16);
    bind(cache_miss);
    const auto cache_miss_off = current_code_length();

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
        perf_map_record(code, static_cast<size_t>(cache_miss_off), "dynarec_jump_dispatcher");
        perf_map_record(code + cache_miss_off, static_cast<size_t>(same_page - cache_miss_off),
            "dynarec_jump_dispatcher_cache_miss");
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

static void emit_dispatch_jump(bool check_interrupt)
{
    auto &a = assembler();
    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();
    const auto *entry = check_interrupt ? dispatcher->immediate : dispatcher->after_interrupt;
    if (entry)
    {
        a.mov(x86::r14d, static_cast<uint32_t>(g_recomp.dst->addr) + 4);
        const auto continuation = code_label();
        a.lea(x86::r13, x86::ptr(continuation));
        mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(entry));
        a.jmp(x86::rax);
        bind(continuation);
        return;
    }

    if (check_interrupt) emit_dispatch_interrupt_check();
    a.mov(state_mem(&R4300::g_state.jump_to_address, 4), x86::ebx);
    emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr) + 4);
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

void emit_register_jump(bool returns_via_ra)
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
    if (g_recomp.dst_block->start != 0xa4000000 && g_recomp.dst->addr < g_recomp.dst_block->end &&
        dispatcher->same_page)
    {
        mov_reg32_reg32(x86::rax, x86::rbx);
        a.shr(x86::eax, 12);
        a.cmp(x86::eax, g_recomp.dst_block->start >> 12);
        a.short_().jne(cross_page);

        // Same-page jumps use the originating block, whether it's outdated or not.
        mov_m64_imm64(&g_codegeni.request.page, reinterpret_cast<uintptr_t>(g_recomp.dst_block));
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
    emit_dispatch_jump(false);
}

static void emit_jump_out_to(uint32_t target)
{
    auto &a = assembler();
    constexpr uint32_t alias_bit = 0x20000000;
    const uint32_t rdram_offset = (target & ~alias_bit) - 0x80000000u;
    const bool fast_rdram_target = (target & 3) == 0 && rdram_offset < sizeof(R4300::g_state.rdram);

    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();

    if (!fast_rdram_target || !dispatcher->link_out || !dispatcher->fallback)
    {
        a.mov(x86::ebx, target);
        a.xor_(x86::r8d, x86::r8d);
        emit_dispatch_jump(true);
        return;
    }

    emit_check_interrupt_out(target);

    // Every invalidation of a fast-RDRAM page (write, DMA, block free/init, savestate load) calls
    // invalidate_jump_table(), which unpatches all direct links back to `call link`.
    const auto link = code_label();
    a.call(link);

    // Unlinked site: resolve and patch the 5-byte call to a direct jmp.
    const SlowPath path{link};
    a.pop(x86::r13);
    a.mov(x86::ebx, target);
    a.mov(x86::r14d, static_cast<uint32_t>(g_recomp.dst->addr) + 4);
    a.jmp(state_mem(&dispatcher->link_out, 8));
}

void emit_check_interrupt_reg() // addr is in EAX
{
    auto &a = assembler();
    a.mov(x86::ebx, state_mem(&R4300::g_state.next_interrupt, 4));
    a.cmp(x86::ebx, state_mem(&R4300::Count(), 4));
    const auto skip = code_label();
    a.short_().ja(skip);
    emit_set_pc(x86::eax);
    mov_reg64_imm64(x86::rax, (uintptr_t)Interrupt::gen_interrupt);
    call_reg64(x86::rax);
    bind(skip);
}

void emit_nop()
{
}

void emit_j()
{
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::J, 1);
        return;
    }

    emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit_check_interrupt_out(naddr);
    jmp(naddr);
}

void emit_j_out()
{
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::J_OUT, 1);
        return;
    }

    emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit_jump_out_to(naddr);
}

static void emit_idle_count_advance()
{
    auto &a = assembler();
    // Use scratch R10 so any dirty guest GPR cached in EAX survives until register flush.
    a.mov(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.sub(x86::r10d, state_mem(&R4300::Count(), 4));
    a.cmp(x86::r10d, 3);
    const auto j = code_label();
    a.short_().jbe(j);

    a.and_(x86::r10d, static_cast<int32_t>(0xFFFFFFFC));
    a.add(state_mem(&R4300::Count(), 4), x86::r10d);
    bind(j);
}

void emit_j_idle()
{
    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::J_IDLE, 1);
        return;
    }

    emit_idle_count_advance();
    emit_j();
}

static std::optional<asmjit::Label> emit_shadow_push(uint32_t return_pc)
{
    auto &a = assembler();
    // Only the caller's own block can link this continuation through its normal guest jump table.
    if (!R4300::is_local_address(*g_recomp.dst_block, return_pc)) return {};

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

void emit_jal()
{
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JAL, 1);
        return;
    }

    emit_branchlink();
    emit_delay_slot();

    const uint32_t return_pc = g_recomp.dst->addr + 4;

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit_check_interrupt_out(naddr);
    const auto stub = emit_shadow_push(return_pc);
    jmp(naddr);
    if (stub)
    {
        bind(*stub);
        emit_fallthrough(return_pc);
    }
}

void emit_jal_out()
{
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JAL_OUT, 1);
        return;
    }

    emit_branchlink();
    emit_delay_slot();

    const uint32_t return_pc = g_recomp.dst->addr + 4;

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    const auto stub = emit_shadow_push(return_pc);
    emit_jump_out_to(naddr);
    if (stub)
    {
        // The jump itself never continues here.
        bind(*stub);
        emit_fallthrough(return_pc);
    }
}

void emit_jal_idle()
{
    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JAL_IDLE, 1);
        return;
    }

    emit_idle_count_advance();
    emit_jal();
}

static void emit_equality_flags()
{
    auto &a = assembler();
    auto *rs = g_recomp.dst->f.i.rs;
    auto *rt = g_recomp.dst->f.i.rt;
    if (rs == rt)
    {
        a.cmp(x86::eax, x86::eax);
    }
    else if (rs == R4300::g_state.reg || rt == R4300::g_state.reg)
    {
        const auto host = source_register(rs == R4300::g_state.reg ? rt : rs);
        a.test(sized_operand(host), sized_operand(host));
    }
    else
    {
        const auto lhs = source_register(rs);
        const auto rhs = source_register(rt);
        a.cmp(sized_operand(lhs), sized_operand(rhs));
    }
}

static void emit_compare_destination(uint32_t taken, uint32_t fallthrough)
{
    auto &a = assembler();
    if (static_cast<uint8_t>(taken) != static_cast<uint8_t>(fallthrough))
        a.cmp(x86::r12b, static_cast<uint8_t>(taken));
    else
        a.cmp(x86::r12d, taken);
}

// Handles interrupts after a branch to a PC.
static void emit_branch_interrupt_check(const auto &pc, const x86::Gp &count)
{
    auto &a = assembler();
    a.mov(state_mem(&R4300::g_state.last_addr, 4), pc);
    a.cmp(count, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto slow = code_label();
    a.jae(slow);
    const SlowPath path{slow};
    write_back_registers_for_call();
    emit_set_pc(pc);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(x86::rax);
    reload_registers_after_call();
}

// Continues at the address in R12.
static void emit_selected_exit(uint32_t taken, uint32_t fallthrough, const x86::Gp &count, bool is_loop = false)
{
    emit_branch_interrupt_check(x86::r12d, count);
    if (taken != fallthrough)
    {
        emit_compare_destination(taken, fallthrough);
        je_with_registers(taken, is_loop);
    }
    emit_fallthrough(fallthrough);
}

static void emit_call_sync_before()
{
    auto &a = assembler();
    if (g_codegeni.loop_countdown_addr)
    {
        a.mov(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
        a.sub(x86::r10d, x86::r12d);
        a.mov(state_mem(&R4300::Count(), 4), x86::r10d);
        a.mov(state_mem(&R4300::g_state.last_addr, 4), g_codegeni.loop_countdown_addr);
    }
    if (g_codegeni.delay_slot_flag_pending) a.mov(state_mem(&R4300::g_state.delay_slot, 1), 1);
}

static void emit_call_sync_after()
{
    auto &a = assembler();
    if (g_codegeni.delay_slot_flag_pending) a.mov(state_mem(&R4300::g_state.delay_slot, 1), 0);
    if (!g_codegeni.loop_countdown_addr) return;
    // Clamp remaining cycles to 0 if the call scheduled an interrupt at or before Count().
    a.xor_(x86::r10d, x86::r10d);
    a.mov(x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.sub(x86::r12d, state_mem(&R4300::Count(), 4));
    a.cmovbe(x86::r12d, x86::r10d);
}

static bool is_loop_fast_safe_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case NOP:
    case SYNC:
    case CACHE:
    case ADD:
    case ADDU:
    case SUB:
    case SUBU:
    case ADDI:
    case ADDIU:
    case DADD:
    case DADDU:
    case DSUB:
    case DSUBU:
    case DADDI:
    case DADDIU:
    case AND:
    case OR:
    case XOR:
    case NOR:
    case ANDI:
    case ORI:
    case XORI:
    case LUI:
    case SLL:
    case SRL:
    case SRA:
    case SLLV:
    case SRLV:
    case SRAV:
    case DSLL:
    case DSRL:
    case DSRA:
    case DSLL32:
    case DSRL32:
    case DSRA32:
    case DSLLV:
    case DSRLV:
    case DSRAV:
    case SLT:
    case SLTU:
    case SLTI:
    case SLTIU:
    case MULT:
    case MULTU:
    case DIV:
    case DIVU:
    case DMULTU:
    case MFHI:
    case MFLO:
    case MTHI:
    case MTLO:
    case LB:
    case LH:
    case LW:
    case LBU:
    case LHU:
    case LWU:
    case LD:
    case SB:
    case SH:
    case SW:
    case SD:
        return true;
    case LWC1:
    case LDC1:
    case SWC1:
    case SDC1:
    case MFC1:
    case MTC1:
    case DMFC1:
    case DMTC1:
    case CFC1:
    case ADD_S:
    case SUB_S:
    case MUL_S:
    case DIV_S:
    case SQRT_S:
    case ABS_S:
    case MOV_S:
    case NEG_S:
    case CVT_D_S:
    case CVT_S_W:
    case CVT_D_W:
    case CVT_S_L:
    case CVT_D_L:
    case TRUNC_W_S:
    case CVT_W_S:
    case C_F_S:
    case C_UN_S:
    case C_EQ_S:
    case C_UEQ_S:
    case C_OLT_S:
    case C_ULT_S:
    case C_OLE_S:
    case C_ULE_S:
    case C_SF_S:
    case C_NGLE_S:
    case C_SEQ_S:
    case C_NGL_S:
    case C_LT_S:
    case C_NGE_S:
    case C_LE_S:
    case C_NGT_S:
    case ADD_D:
    case SUB_D:
    case MUL_D:
    case DIV_D:
    case SQRT_D:
    case ABS_D:
    case MOV_D:
    case NEG_D:
    case TRUNC_W_D:
    case CVT_W_D:
    case C_F_D:
    case C_UN_D:
    case C_EQ_D:
    case C_UEQ_D:
    case C_OLT_D:
    case C_ULT_D:
    case C_OLE_D:
    case C_ULE_D:
    case C_SF_D:
    case C_NGLE_D:
    case C_SEQ_D:
    case C_NGL_D:
    case C_LT_D:
    case C_NGE_D:
    case C_LE_D:
    case C_NGT_D:
        return !g_params->cfg->float_exception_emulation;
    case CVT_S_D:
        return !g_params->cfg->float_exception_emulation && !g_params->cfg->wii_vc_emulation;
    default:
        return false;
    }
}

static bool can_emit_fast_countdown_loop(int32_t taken_idx, int32_t branch_idx)
{
    if (g_ctx.tl_active && g_ctx.tl_active()) return false;
    if (branch_idx <= taken_idx || branch_idx - taken_idx > 20) return false;
    // Check body instructions [taken_idx, branch_idx) and the delay slot at branch_idx + 1.
    for (int32_t i = taken_idx; i < branch_idx; ++i)
    {
        if (!is_loop_fast_safe_opcode(R4300::identify_opcode(static_cast<uint32_t>(g_fragment.source[i]))))
            return false;
    }
    const auto ds_op = R4300::identify_opcode(static_cast<uint32_t>(g_fragment.source[branch_idx + 1]));
    return is_loop_fast_safe_opcode(ds_op);
}

// Sets the flags for a branch, and returns the condition for taking it.
static x86::CondCode emit_local_branch_flags(LocalBranchKind kind);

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

static void emit_gen_interrupt()
{
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(x86::rax);
}

// Updates Count behind a loop, leaving it in R8, and handles interrupts. Without the delay slot, the registers have
// already been written back, and no longer are the ones that the loop expects.
static void emit_loop_interrupt_check(const LoopExit &loop)
{
    auto &a = assembler();
    // Count in scratch R8 so even EAX can carry a guest value around the loop.
    emit_count_from(x86::r8d);
    a.mov(state_mem(&R4300::g_state.last_addr, 4), x86::r12d);
    a.cmp(x86::r8d, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto interrupt = code_label();
    a.jae(interrupt);
    const SlowPath path{interrupt};
    const auto deliver = code_label();
    if (loop.annul)
    {
        emit_compare_destination(loop.taken, loop.fallthrough);
        a.jne(deliver);
    }
    write_back_registers_for_call();
    if (loop.annul) bind(deliver);
    emit_set_pc(x86::r12d);
    emit_gen_interrupt();
    reload_registers_after_call();
    a.mov(x86::r8d, state_mem(&R4300::Count(), 4));
}

static void emit_loop_exit(const LoopExit &loop)
{
    emit_loop_interrupt_check(loop);
    emit_compare_destination(loop.taken, loop.fallthrough);
    je_loop_body(g_fragment.code_offset(loop.first));
    // Only fallthrough reaches here.
    if (loop.annul) set_current_registers({});
    clean_registers();
    emit_fallthrough(loop.fallthrough);
}

static void emit_countdown_delay_slot(int32_t index)
{
    g_codegeni.delay_slot_flag_pending = true;
    emit_planned_instruction(index);
    g_codegeni.delay_slot_flag_pending = false;
}

// Leaves Count in R10.
static void emit_count_from_countdown(uint32_t elapsed)
{
    auto &a = assembler();
    a.mov(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.sub(x86::r10d, x86::r12d);
    if (elapsed) a.add(x86::r10d, static_cast<int32_t>(elapsed));
    a.mov(state_mem(&R4300::Count(), 4), x86::r10d);
}

static void emit_loop_exit_with_countdown(const LoopExit &loop)
{
    auto &a = assembler();
    auto *const saved_dst = g_recomp.dst;
    const uint32_t saved_src = g_recomp.src;
    const auto &entry = g_fragment.plan(loop.first).entry;
    const auto &branch_plan = g_fragment.plan(loop.branch);
    const int32_t slot = loop.branch + 1;
    const uint32_t body_delta = (loop.fallthrough - loop.taken) >> 1;
    const uint32_t exit_delta = loop.annul ? body_delta - 4 : body_delta;

    // First iteration uses the normal Count/last_addr update and interrupt check.
    emit_loop_interrupt_check(loop);

    const auto exit = code_label();
    const auto fallthrough = code_label();
    const auto loop_slow = code_label();
    const auto loop_fast = code_label();

    emit_compare_destination(loop.taken, loop.fallthrough);
    a.jne(fallthrough);
    a.mov(x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.sub(x86::r12d, x86::r8d);
    a.ja(loop_fast);
    bind(loop_slow);
    jmp_loop_body(g_fragment.code_offset(loop.first));

    bind(fallthrough);
    if (loop.annul) set_current_registers({});
    clean_registers();
    a.jmp(exit);

    // Emit a copy of the loop with R12 holding remaining cycles until next_interrupt. It can use the same registers.
    a.align(asmjit::AlignMode::kCode, 16);
    bind(loop_fast);
    set_current_registers(entry);
    g_codegeni.loop_countdown_addr = loop.taken;
    for (int32_t i = loop.first; i < loop.branch; ++i) emit_planned_instruction(i);

    g_recomp.dst = &g_fragment.instruction(loop.branch);
    g_recomp.src = static_cast<uint32_t>(g_fragment.source[loop.branch]);
    enter_instruction(branch_plan);
    begin_operands(branch_plan);
    const auto taken_cond = emit_local_branch_flags(loop.kind);
    const auto exit_fast = code_label();
    a.j(negate(taken_cond), exit_fast);

    const auto before_slot = current_registers();
    emit_countdown_delay_slot(slot);
    clean_registers(entry);
    a.sub(x86::r12d, static_cast<int32_t>(body_delta));
    a.ja(loop_fast);
    const auto interrupt = code_label();
    a.jmp(interrupt);
    {
        const SlowPath path{interrupt};
        emit_count_from_countdown(0);
        a.mov(state_mem(&R4300::g_state.last_addr, 4), loop.taken);
        write_back_registers_for_call();
        emit_set_pc(loop.taken);
        emit_gen_interrupt();
        reload_registers_after_call();
        a.mov(x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
        a.sub(x86::r12d, state_mem(&R4300::Count(), 4));
        a.ja(loop_fast);
        a.jmp(loop_slow);
    }

    // Exit path stays in .text so any delay-slot memory instruction can emit its own SlowPath.
    bind(exit_fast);
    set_current_registers(before_slot);
    if (!loop.annul) emit_countdown_delay_slot(slot);
    clean_registers();
    emit_count_from_countdown(exit_delta);
    a.mov(state_mem(&R4300::g_state.last_addr, 4), loop.fallthrough);
    a.cmp(x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto exit_interrupt = code_label();
    a.jae(exit_interrupt);
    {
        const SlowPath path{exit_interrupt};
        emit_set_pc(loop.fallthrough);
        emit_gen_interrupt();
        reload_registers_after_call();
    }
    // Both ways out end with the same registers.
    bind(exit);
    if (loop.annul) set_current_registers({});
    emit_fallthrough(loop.fallthrough);

    g_codegeni.loop_countdown_addr = 0;
    g_recomp.dst = saved_dst;
    g_recomp.src = saved_src;
}

static void emit_coalesced_exit(uint32_t taken_addr, uint32_t fallthrough_addr, x86::CondCode skip_taken)
{
    auto &a = assembler();
    const auto &run = *g_codegeni.active_run;
    const uint32_t delta = (fallthrough_addr - run.start_addr) >> 1;
    const auto not_taken = code_label();
    a.short_().j(skip_taken, not_taken);
    a.add(state_mem(&R4300::Count(), 4), static_cast<int32_t>(delta));
    a.mov(state_mem(&R4300::g_state.last_addr, 4), taken_addr);
    jmp_with_registers(taken_addr);

    bind(not_taken);
    if (g_recomp.dst->addr == run.last_branch_delay_addr)
    {
        a.add(state_mem(&R4300::Count(), 4), static_cast<int32_t>(delta));
        a.mov(state_mem(&R4300::g_state.last_addr, 4), fallthrough_addr);
    }
    // NOTE: This can't jump to the address, since instructions inside of the run get entered through the interpreter.
    emit_fallthrough(fallthrough_addr);
}

static x86::CondCode emit_local_branch_flags(LocalBranchKind kind)
{
    auto &a = assembler();
    using enum LocalBranchKind;
    switch (kind)
    {
    case Eq:
        emit_equality_flags();
        return x86::CondCode::kEqual;
    case Ne:
        emit_equality_flags();
        return x86::CondCode::kNotEqual;
    case LtZero:
    case GeZero:
    case LeZero:
    case GtZero: {
        auto *rs = g_recomp.dst->f.i.rs;
        if (rs == R4300::g_state.reg)
        {
            a.cmp(x86::eax, x86::eax); // ZF=1, SF=0, OF=0
        }
        else
        {
            const auto host = sized_operand(source_register(rs));
            a.test(host, host);
        }
        if (kind == LtZero) return x86::CondCode::kSignedLT;
        if (kind == GeZero) return x86::CondCode::kSignedGE;
        if (kind == LeZero) return x86::CondCode::kSignedLE;
        return x86::CondCode::kSignedGT;
    }
    case Bc1f:
        emit_check_cop1_unusable();
        a.test(state_mem(&R4300::g_state.FCR31, 4), 0x800000);
        return x86::CondCode::kEqual;
    case Bc1t:
        emit_check_cop1_unusable();
        a.test(state_mem(&R4300::g_state.FCR31, 4), 0x800000);
        return x86::CondCode::kNotEqual;
    }
    std::unreachable();
}

void emit_branch_condition(LocalBranchKind kind)
{
    assembler().set(emit_local_branch_flags(kind), branch_result_reg.r8());
}

void emit_local_branch(LocalBranchKind kind, bool likely)
{
    auto &a = assembler();
    auto *branch = g_recomp.dst;
    const uint32_t taken = branch->addr + 4 + branch->f.i.immediate * 4;
    const uint32_t fallthrough = branch->addr + 8;
    const bool nop = delay_slot_opcode() == R4300::InstructionOpcode::NOP;
    const auto taken_cond = emit_local_branch_flags(kind);
    if (g_codegeni.active_run)
    {
        if (nop)
        {
            emit_flagged_delay_slot();
            emit_coalesced_exit(taken, fallthrough, negate(taken_cond));
        }
        else
        {
            a.set(taken_cond, branch_result_reg.r8());
            emit_flagged_delay_slot();
            emit_branch_test();
        }
        return;
    }

    const bool annul = likely && !nop;
    const auto branch_index = g_fragment.index_of(*branch);
    const auto &slot_plan = g_fragment.plan(branch_index + 1);
    if (annul && !slot_plan.loop_linked)
    {
        const auto annulled = code_label();
        a.j(negate(taken_cond), annulled);
        const auto before_slot = current_registers();
        emit_flagged_delay_slot();
        a.mov(x86::r8d, fallthrough);
        emit_count_from(x86::r8d);
        emit_branch_interrupt_check(taken, x86::r8d);
        jmp_with_registers(taken, slot_plan.loop >= 0);

        bind(annulled);
        set_current_registers(before_slot);
        a.mov(x86::r8d, branch->addr);
        emit_count_from(x86::r8d);
        emit_branch_interrupt_check(fallthrough, x86::r8d);
        emit_fallthrough(fallthrough);
        return;
    }

    const auto join = code_label();
    // Select the guest PC while the comparison flags are live. R12 survives
    // register allocation and helper calls made by the delay slot.
    a.mov(x86::r12d, fallthrough);
    if (annul)
    {
        const auto execute = code_label();
        a.j(taken_cond, execute);
        write_back_registers_for_call();
        a.mov(x86::r8d, branch->addr);
        a.jmp(join);
        bind(execute);
        a.mov(x86::r12d, taken);
    }
    else
    {
        const auto displacement = static_cast<int32_t>(taken - fallthrough);
        if (displacement >= -128 && displacement <= 127)
            lea_reg32_reg32_imm32(x86::r8, x86::r12, displacement);
        else
            a.mov(x86::r8d, taken);
        a.cmov(taken_cond, x86::r12d, x86::r8d);
        if (likely)
        {
            a.mov(x86::r8d, fallthrough);
            lea_reg32_reg32_imm32(x86::r9, x86::r8, -8);
            a.cmov(negate(taken_cond), x86::r8d, x86::r9d);
        }
    }

    emit_flagged_delay_slot();

    if (slot_plan.loop_linked)
    {
        const LoopExit loop{
            .kind = kind,
            .taken = taken,
            .fallthrough = fallthrough,
            .first = g_fragment.start + slot_plan.loop,
            .branch = branch_index,
            .annul = annul,
        };
        clean_registers(g_fragment.plan(loop.first).entry);
        if (!likely || annul) a.mov(x86::r8d, fallthrough);
        if (annul) bind(join);
        if (can_emit_fast_countdown_loop(loop.first, loop.branch))
            emit_loop_exit_with_countdown(loop);
        else
            emit_loop_exit(loop);
        return;
    }

    // Count in scratch R8, since EAX can carry a guest value.
    if (!likely) a.mov(x86::r8d, fallthrough);
    emit_count_from(x86::r8d);
    emit_selected_exit(taken, fallthrough, x86::r8d, slot_plan.loop >= 0);
}

void emit_branch_test()
{
    auto &a = assembler();
    const uint32_t taken_addr = g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4;
    const uint32_t fallthrough_addr = g_recomp.dst->addr + 4;
    if (g_codegeni.active_run)
    {
        a.test(branch_result_reg.r8(), branch_result_reg.r8());
        emit_coalesced_exit(taken_addr, fallthrough_addr, x86::CondCode::kEqual);
        return;
    }

    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    a.mov(x86::r12d, fallthrough_addr);
    a.mov(x86::edx, taken_addr);
    a.cmovne(x86::r12d, x86::edx);
    emit_selected_exit(taken_addr, fallthrough_addr, x86::eax);
}

void emit_branch_test_out()
{
    auto &a = assembler();
    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    const auto skip = code_label();
    a.je(skip);
    emit_jump_out_to(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    bind(skip);
    emit_check_interrupt_out(g_recomp.dst->addr + 4);
    emit_fallthrough(g_recomp.dst->addr + 4);
}

void emit_branch_test_idle()
{
    auto &a = assembler();
    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    const auto skip = code_label();
    a.short_().je(skip);

    emit_idle_count_advance();

    bind(skip);
}

static void emit_trapping_add_imm(bool is_64bit);

static void emit_add_imm32()
{
    auto &a = assembler();
    const auto imm = g_recomp.dst->f.i.immediate;
    const auto result = g_recomp.dst->f.i.rt;
    if (result == R4300::g_state.reg) return;
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(result_register(result), imm);
        return;
    }

    const auto rs = source_register(g_recomp.dst->f.i.rs);
    const auto rt = result_register(result);
    if (!imm)
    {
        emit_word_result(rt, rs);
        return;
    }
    if (rt == rs)
        a.add(rt.r32(), static_cast<int32_t>(imm));
    else
        lea_reg32_reg32_imm32(rt, rs, imm);
    emit_word_result(rt, rt);
}

void emit_addi()
{
    emit_trapping_add_imm(false);
}

void emit_addiu()
{
    emit_add_imm32();
}

static void emit_slt_imm(x86::CondCode condition)
{
    auto *rs = g_recomp.dst->f.i.rs;
    const auto result = g_recomp.dst->f.i.rt;
    const int32_t imm = g_recomp.dst->f.i.immediate;
    if (rs == R4300::g_state.reg)
    {
        const bool less = condition == x86::CondCode::kSignedLT ? (0 < imm) : (0u < static_cast<uint32_t>(imm));
        mov_reg64_imm32(result_register(result), less ? 1 : 0);
        return;
    }

    const auto rs_reg = source_register(rs);
    const auto rt_reg = result_register(result);
    cmp_reg_imm32(sized_operand(rs_reg), imm);
    set_reg32_cc(rt_reg, condition);
}

void emit_slti()
{
    emit_slt_imm(x86::CondCode::kSignedLT);
}

void emit_sltiu()
{
    emit_slt_imm(x86::CondCode::kUnsignedLT);
}

void emit_andi()
{
    auto &a = assembler();
    const auto result = g_recomp.dst->f.i.rt;
    const auto imm = static_cast<uint16_t>(g_recomp.dst->f.i.immediate);
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg || !imm)
    {
        const auto rt = result_register(result);
        a.xor_(rt.r32(), rt.r32());
        return;
    }

    const auto rs = source_register(g_recomp.dst->f.i.rs);
    const auto rt = result_register(result);
    mov_reg32_reg32(rt, rs);
    a.and_(rt.r32(), static_cast<int32_t>(imm));
}

static void emit_add_imm64()
{
    const auto imm = g_recomp.dst->f.i.immediate;
    const auto result = g_recomp.dst->f.i.rt;
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(result_register(result), imm);
        return;
    }

    const auto src = source_register(g_recomp.dst->f.i.rs);
    const auto rt = result_register(result);
    if (!imm)
        mov_reg64_reg64(rt, src);
    else if (rt == src)
        assembler().add(rt, static_cast<int32_t>(imm));
    else
        assembler().lea(rt, x86::ptr(src, imm, 0));
}

static void emit_bitwise_imm(uint16_t imm, asmjit::InstId instruction)
{
    auto *rs = g_recomp.dst->f.i.rs;
    const auto result = g_recomp.dst->f.i.rt;
    if (rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(result_register(result), imm);
        return;
    }

    const auto src = source_register(rs);
    const auto rt = result_register(result);
    mov_reg64_reg64(rt, src);
    if (imm) assembler().emit(instruction, sized_operand(rt), imm);
}

void emit_ori()
{
    emit_bitwise_imm(static_cast<uint16_t>(g_recomp.dst->f.i.immediate), x86::Inst::kIdOr);
}

void emit_xori()
{
    emit_bitwise_imm(static_cast<uint16_t>(g_recomp.dst->f.i.immediate), x86::Inst::kIdXor);
}

void emit_lui()
{
    const auto rt = result_register(g_recomp.dst->f.i.rt);
    mov_reg64_imm32(rt, static_cast<int32_t>(static_cast<uint32_t>(g_recomp.dst->f.i.immediate) << 16));
}

void emit_likely_branch_test()
{
    auto &a = assembler();
    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    const auto skip = code_label();
    a.je(skip);
    emit_delay_slot();
    emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    bind(skip);
    emit_update_count(g_recomp.dst->addr - 4);
    emit_check_interrupt_out(g_recomp.dst->addr + 4);
    emit_fallthrough(g_recomp.dst->addr + 4);
}

void emit_likely_branch_test_out()
{
    auto &a = assembler();
    a.test(branch_result_reg.r8(), branch_result_reg.r8());
    const auto skip = code_label();
    a.je(skip);
    emit_delay_slot();
    emit_jump_out_to(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    bind(skip);
    emit_update_count(g_recomp.dst->addr - 4);
    emit_check_interrupt_out(g_recomp.dst->addr + 4);
    emit_fallthrough(g_recomp.dst->addr + 4);
}

void emit_daddi()
{
    emit_trapping_add_imm(true);
}

void emit_daddiu()
{
    emit_add_imm64();
}

// R8 holds the guest address. R9 holds the handler pointer on the table path.
static void emit_rdram_test(const MemoryHandlers &handlers)
{
    if (R4300::g_state.fast_memory)
    {
        lea_reg32_reg32_imm32(x86::r9, x86::r8, INT32_MIN);
        assembler().test(x86::r9d, 0xDF800000);
    }
    else
    {
        emit_memory_handler_lookup(handlers.table);
        mov_reg64_imm64(x86::r10, reinterpret_cast<uintptr_t>(handlers.rdram));
        assembler().cmp(x86::r9, x86::r10);
    }
}

static void emit_rdram_offset()
{
    if (!R4300::g_state.fast_memory)
    {
        mov_reg32_reg32(x86::r9, x86::r8);
        assembler().and_(x86::r9d, static_cast<int32_t>(0x7FFFFF));
    }
}

static void emit_memory_handler_call(const MemoryHandlers &handlers)
{
    const auto &entry = R4300::g_state.fast_memory ? handlers.entry : memory_helpers().call_r9;
    if (entry)
    {
        call_shared_helper(&entry);
        return;
    }

    if (R4300::g_state.fast_memory) emit_memory_handler_lookup(handlers.table);
    call_reg64(x86::r9);
}

// Use R8/R9 as scratch so normal register allocation continues across the RDRAM path.
static void raise_address_error_load()
{
    Exception::address_error_exception(R4300::g_state.address, 0);
}

static void raise_address_error_store()
{
    Exception::address_error_exception(R4300::g_state.address, 1);
}

static uint8_t alignment_mask_for(MemorySize size)
{
    switch (size)
    {
    case MemorySize::Byte:
        return 0;
    case MemorySize::Half:
        return 1;
    case MemorySize::Word:
        return 3;
    case MemorySize::Doubleword:
        return 7;
    }
    return 0;
}

static void emit_address_error_slow_path(bool is_store)
{
    write_back_registers_for_call();
    emit_call_sync_before();
    emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr));
    assembler().mov(state_mem(&R4300::g_state.address, 4), x86::r8d);
    mov_reg64_imm64(
        x86::rax, reinterpret_cast<uintptr_t>(is_store ? raise_address_error_store : raise_address_error_load));
    call_reg64(x86::rax);
    reload_registers_after_call();
    emit_call_sync_after();
}

static void emit_alignment_check(uint8_t align_mask, bool is_store)
{
    auto &a = assembler();
    if (!align_mask) return;
    a.test(x86::r8b, align_mask);
    const auto addr_err = code_label();
    a.jne(addr_err);
    const SlowPath path{addr_err};
    emit_address_error_slow_path(is_store);
}

// Fast-memory path computes r9d = base + disp - 0x80000000 and tests range + alignment in one branch.
// On miss, the slow path recovers the guest address into r8d and splits alignment vs. non-RDRAM.
static void emit_memory_check(const MemoryHandlers &handlers, const x86::Gp &base, int16_t disp, MemorySize size,
    bool is_store, const asmjit::Label &slow)
{
    auto &a = assembler();
    const uint8_t align_mask = alignment_mask_for(size);
    if (R4300::g_state.fast_memory)
    {
        const int32_t adjusted_disp =
            static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(disp)) - 0x80000000u);
        a.lea(x86::r9d, x86::ptr(base, adjusted_disp));
        // Fast path accepts KSEG0 RDRAM only (0x80000000..0x807FFFFF), so bit 29 is already clear.
        a.test(x86::r9d, 0xFF800000u | align_mask);
        a.jne(slow);
    }
    else
    {
        lea_reg32_reg32_imm32(x86::r8, base, disp);
        emit_alignment_check(align_mask, is_store);
        emit_rdram_test(handlers);
        a.jne(slow);
    }
}

static void emit_slow_memory_prelude(const MemoryHandlers &handlers, const x86::Gp &base, int16_t disp, MemorySize size,
    bool is_store, const asmjit::Label &direct, asmjit::Label &addr_err, bool &has_addr_err)
{
    auto &a = assembler();
    has_addr_err = false;
    if (!R4300::g_state.fast_memory)
    {
        extend_source_for_slow_path(base);
        a.lea(x86::r8, x86::ptr(base.r64(), disp));
        emit_translate_address();
        emit_memory_handler_lookup(handlers.table);
        return;
    }
    const uint8_t align_mask = alignment_mask_for(size);
    emit_find_mapped_call(base, disp, align_mask, is_store);
    a.jc(direct);
    if (align_mask)
    {
        a.test(x86::r8b, align_mask);
        addr_err = code_label();
        a.jne(addr_err);
        has_addr_err = true;
    }
}

static void emit_integer_load(MemorySize size, bool sign_extend)
{
    auto &a = assembler();
    const auto &handlers = memory_helpers().reads[std::to_underlying(size)];
    const auto target = g_recomp.dst->f.i.rt;
    const bool write_target = target != R4300::g_state.reg;
    if (size != MemorySize::Doubleword)
    {
        if (const auto *run = find_fused_mem_run(g_recomp.dst->addr))
        {
            if (g_recomp.dst->addr == run->start_addr)
                emit_fused_mem_check(*run, source_register(g_recomp.dst->f.i.rs));
            if (write_target)
            {
                const x86::Gp dst = result_register(target);
                const auto source = fused_mem_operand(*run, g_recomp.dst->f.i.immediate, 1 << std::to_underlying(size));
                if (size == MemorySize::Word)
                {
                    if (sign_extend)
                        a.movsxd(dst, source);
                    else
                        a.mov(dst.r32(), source);
                }
                else if (sign_extend)
                    a.movsx(dst, source);
                else
                    a.movzx(dst.r32(), source);
            }
            return;
        }
    }
    void *const load_dst = write_target ? static_cast<void *>(target) : static_cast<void *>(&R4300::g_state.read_temp);
    const auto base = source_register(g_recomp.dst->f.i.rs);
    const x86::Gp dst = write_target ? result_register(target) : x86::Gp();
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.i.immediate, size, false, slow);
    const auto direct = code_label();
    bind(direct);

    emit_rdram_offset();
    if (write_target)
    {
        switch (size)
        {
        case MemorySize::Byte:
            a.xor_(x86::r9d, 3);
            if (sign_extend)
                a.movsx(dst, indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 1));
            else
                a.movzx(dst.r32(), indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 1));
            break;
        case MemorySize::Half:
            a.xor_(x86::r9d, 2);
            if (sign_extend)
                a.movsx(dst, indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 2));
            else
                a.movzx(dst.r32(), indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 2));
            break;
        case MemorySize::Doubleword:
            a.mov(dst, indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 8));
            a.ror(dst, 32);
            break;
        case MemorySize::Word:
            if (sign_extend)
                a.movsxd(dst, indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 4));
            else
                a.mov(dst.r32(), indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 4));
            break;
        }
    }

    {
        const SlowPath path{slow};
        asmjit::Label addr_err;
        bool has_addr_err = false;
        emit_slow_memory_prelude(
            handlers, base, g_recomp.dst->f.i.immediate, size, false, direct, addr_err, has_addr_err);
        write_back_registers_for_call();
        emit_call_sync_before();
        emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr) + 4);
        a.mov(state_mem(&R4300::g_state.address, 4), x86::r8d);
        mov_m64_imm64(&R4300::g_state.rdword, reinterpret_cast<uintptr_t>(load_dst));
        emit_memory_handler_call(handlers);
        reload_registers_after_call();
        emit_call_sync_after();

        if (write_target)
        {
            switch (size)
            {
            case MemorySize::Byte:
                if (sign_extend)
                    a.movsx(dst, state_mem(target, 1));
                else
                    a.movzx(dst.r32(), state_mem(target, 1));
                break;
            case MemorySize::Half:
                if (sign_extend)
                    a.movsx(dst, state_mem(target, 2));
                else
                    a.movzx(dst.r32(), state_mem(target, 2));
                break;
            case MemorySize::Doubleword:
                a.mov(dst, state_mem(target, 8));
                break;
            case MemorySize::Word:
                if (sign_extend)
                    a.movsxd(dst, state_mem(target, 4));
                else
                    a.mov(dst.r32(), state_mem(target, 4));
                break;
            }
        }
        if (has_addr_err)
        {
            a.jmp(path.continuation());
            bind(addr_err);
            emit_address_error_slow_path(false);
        }
    }
}

static void emit_integer_store(MemorySize size)
{
    auto &a = assembler();
    if (size != MemorySize::Doubleword)
    {
        if (const auto *run = find_fused_mem_run(g_recomp.dst->addr))
        {
            if (g_recomp.dst->addr == run->start_addr)
                emit_fused_mem_check(*run, source_register(g_recomp.dst->f.i.rs));
            const auto value = source_register(g_recomp.dst->f.i.rt);
            const auto destination =
                fused_mem_operand(*run, g_recomp.dst->f.i.immediate, 1 << std::to_underlying(size));
            if (size == MemorySize::Byte)
                a.mov(destination, value.r8());
            else if (size == MemorySize::Half)
                a.mov(destination, value.r16());
            else
                a.mov(destination, value.r32());
            return;
        }
    }
    const auto &handlers = memory_helpers().writes[std::to_underlying(size)];
    const auto base = source_register(g_recomp.dst->f.i.rs);
    const auto value = source_register(g_recomp.dst->f.i.rt);
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.i.immediate, size, true, slow);
    const auto direct = code_label();
    bind(direct);

    emit_rdram_offset();
    switch (size)
    {
    case MemorySize::Byte:
        a.xor_(x86::r9d, 3);
        a.mov(indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 1), value.r8());
        break;
    case MemorySize::Half:
        a.xor_(x86::r9d, 2);
        a.mov(indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 2), value.r16());
        break;
    case MemorySize::Doubleword:
        mov_reg64_reg64(x86::r10, value);
        a.ror(x86::r10, 32);
        a.mov(indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 8), x86::r10);
        break;
    case MemorySize::Word:
        a.mov(indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 4), value.r32());
        break;
    }

    {
        const SlowPath path{slow};
        asmjit::Label addr_err;
        bool has_addr_err = false;
        emit_slow_memory_prelude(
            handlers, base, g_recomp.dst->f.i.immediate, size, true, direct, addr_err, has_addr_err);
        write_back_registers_for_call();
        emit_call_sync_before();
        a.mov(state_mem(&R4300::g_state.address, 4), x86::r8d);
        switch (size)
        {
        case MemorySize::Byte:
            a.mov(state_mem(&R4300::g_state.byte, 1), value.r8());
            a.mov(state_mem(&R4300::g_state.word, 4), value.r32());
            break;
        case MemorySize::Half:
            a.mov(state_mem(&R4300::g_state.hword, 2), value.r16());
            a.mov(state_mem(&R4300::g_state.word, 4), value.r32());
            break;
        case MemorySize::Word:
            a.mov(state_mem(&R4300::g_state.word, 4), value.r32());
            break;
        case MemorySize::Doubleword:
            a.mov(state_mem(&R4300::g_state.dword, 8), value);
            break;
        }
        emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr) + 4);
        emit_memory_handler_call(handlers);
        reload_registers_after_call();
        emit_call_sync_after();
        if (has_addr_err)
        {
            a.jmp(path.continuation());
            bind(addr_err);
            emit_address_error_slow_path(true);
        }
    }
}

// Lets the interpreter access memory that isn't RDRAM.
static void emit_unaligned_slow_path(uintptr_t handler, const x86::Gp &base, bool is_store, const asmjit::Label &direct)
{
    auto &a = assembler();
    if (R4300::g_state.fast_memory)
    {
        emit_find_mapped_call(base, g_recomp.dst->f.i.immediate, 0, is_store);
        a.jc(direct);
    }
    write_back_registers_for_call();
    emit_call_sync_before();
    emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr));
    a.mov(state_mem(&g_state.runtime.interpreter_call.word, 4), g_recomp.src);
    mov_m64_imm64(&g_state.runtime.interpreter_call.handler, handler);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(run_interpreter_call));
    call_reg64(x86::rax);
    reload_registers_after_call();
    emit_call_sync_after();
}

// Splits the RDRAM offset in R9 into the one of the word, and the amount of bits to shift by in R10. LWL and SWL shift
// by the bytes in front of the address, and LWR and SWR by the ones behind it.
static void emit_unaligned_offset(bool is_left)
{
    auto &a = assembler();
    a.lea(x86::r10d, x86::ptr(x86::r9, x86::r9, 3));
    a.sub(x86::r10d, x86::r9d);
    if (!is_left) a.not_(x86::r10d);
    a.and_(x86::r10d, 24);
    a.and_(x86::r9d, ~3);
}

static void emit_unaligned_load(bool is_left, uintptr_t handler)
{
    auto &a = assembler();
    const auto target = g_recomp.dst->f.i.rt;
    const bool write_target = target != R4300::g_state.reg;
    const auto &handlers = memory_helpers().reads[std::to_underlying(MemorySize::Word)];
    const auto base = source_register(g_recomp.dst->f.i.rs);
    const auto slow = code_label();
    // Any alignment is fine.
    emit_memory_check(handlers, base, g_recomp.dst->f.i.immediate, MemorySize::Byte, false, slow);
    const auto direct = code_label();
    bind(direct);
    const x86::Gp dst = write_target ? result_register(target) : x86::Gp();
    if (write_target)
    {
        const auto shift = is_left ? x86::Inst::kIdShl : x86::Inst::kIdShr;
        emit_rdram_offset();
        emit_unaligned_offset(is_left);
        a.mov(x86::r8, source_register(target));
        a.mov(x86::r9d, indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 4, 0, x86::r11));
        a.mov(x86::r11d, -1);
        // RCX can hold another guest register.
        a.xchg(x86::rcx, x86::r10);
        a.emit(shift, x86::r9d, x86::cl);
        a.emit(shift, x86::r11d, x86::cl);
        a.mov(x86::rcx, x86::r10);
        a.mov(x86::r10, x86::r11);
        a.not_(x86::r10);
        a.and_(x86::r8, x86::r10);
        a.or_(x86::r8, x86::r9);
        if (is_left)
            a.movsxd(dst, x86::r8d);
        else
        {
            // Keeps the upper half unless the whole word gets replaced.
            a.movsxd(x86::r9, x86::r8d);
            a.cmp(x86::r11d, -1);
            a.cmove(x86::r8, x86::r9);
            a.mov(dst, x86::r8);
        }
    }

    const SlowPath path{slow};
    emit_unaligned_slow_path(handler, base, false, direct);
}

static void emit_unaligned_store(bool is_left, uintptr_t handler)
{
    auto &a = assembler();
    const auto &handlers = memory_helpers().writes[std::to_underlying(MemorySize::Word)];
    const auto base = source_register(g_recomp.dst->f.i.rs);
    const auto value = source_register(g_recomp.dst->f.i.rt);
    const auto shift = is_left ? x86::Inst::kIdShr : x86::Inst::kIdShl;
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.i.immediate, MemorySize::Byte, true, slow);
    const auto direct = code_label();
    bind(direct);

    emit_rdram_offset();
    emit_unaligned_offset(is_left);
    mov_reg32_reg32(x86::r8, value);
    a.mov(x86::r11d, -1);
    // RCX can hold another guest register.
    a.xchg(x86::rcx, x86::r10);
    a.emit(shift, x86::r8d, x86::cl);
    a.emit(shift, x86::r11d, x86::cl);
    a.mov(x86::rcx, x86::r10);
    a.not_(x86::r11d);
    a.lea(x86::r9, indexed_mem((uintptr_t)R4300::g_state.rdram, x86::r9, 4, 0, x86::r10));
    a.and_(x86::r11d, x86::dword_ptr(x86::r9));
    a.or_(x86::r8d, x86::r11d);
    a.mov(x86::dword_ptr(x86::r9), x86::r8d);

    const SlowPath path{slow};
    emit_unaligned_slow_path(handler, base, true, direct);
}

void emit_lwl()
{
    emit_unaligned_load(true, reinterpret_cast<uintptr_t>(R4300::LWL));
}

void emit_lwr()
{
    emit_unaligned_load(false, reinterpret_cast<uintptr_t>(R4300::LWR));
}

void emit_swl()
{
    emit_unaligned_store(true, reinterpret_cast<uintptr_t>(R4300::SWL));
}

void emit_swr()
{
    emit_unaligned_store(false, reinterpret_cast<uintptr_t>(R4300::SWR));
}

void emit_lb()
{
    emit_integer_load(MemorySize::Byte, true);
}

void emit_lh()
{
    emit_integer_load(MemorySize::Half, true);
}

void emit_lw()
{
    emit_integer_load(MemorySize::Word, true);
}

void emit_lbu()
{
    emit_integer_load(MemorySize::Byte, false);
}

void emit_lhu()
{
    emit_integer_load(MemorySize::Half, false);
}

void emit_lwu()
{
    emit_integer_load(MemorySize::Word, false);
}

void emit_sb()
{
    emit_integer_store(MemorySize::Byte);
}

void emit_sh()
{
    emit_integer_store(MemorySize::Half);
}

void emit_sw()
{
    emit_integer_store(MemorySize::Word);
}

void emit_jump_cop1_unusable()
{
    auto &a = assembler();
    const auto &entry = memory_helpers().cop1_unusable;
    if (entry)
    {
        a.jmp(state_mem(&entry, 8));
        return;
    }
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(R4300::raise_cop1_unusable));
    call_reg64(x86::rax);
    a.ud2();
}

void emit_slow_path_call(uintptr_t function)
{
    write_back_registers_for_call();
    emit_call_sync_before();
    emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr));
    mov_reg64_imm64(x86::rax, function);
    call_reg64(x86::rax);
    reload_registers_after_call();
    emit_call_sync_after();
}

void emit_check_cop1_unusable()
{
    auto &a = assembler();
    if (current_registers().cop1_checked) return;
    auto checked = current_registers();
    checked.cop1_checked = true;
    set_current_registers(checked);

    // CU1 lives in the high byte of the little-endian Status register.
    // Keep cached GPRs alive on the fast path; flush only if raising the exception.
    a.test(state_mem(reinterpret_cast<const unsigned char *>(&R4300::Status()) + 3, 1),
        static_cast<uint8_t>(R4300::cop1_usable_mask >> 24));
    const auto slow = code_label();
    a.je(slow);
    const SlowPath path{slow};

    emit_slow_path_call(reinterpret_cast<uintptr_t>(R4300::raise_cop1_unusable));
}

// Works in R10 so that the destination is still intact if the result overflows.
static void emit_trapping_alu(asmjit::InstId instruction, const asmjit::Operand &right, bool is_64bit, int64_t *result)
{
    auto &a = assembler();
    const auto left = source_register(g_recomp.dst->f.r.rs);
    const bool write_result = result != R4300::g_state.reg;
    const x86::Gp dst = write_result ? result_register(result) : x86::Gp();
    mov_reg64_reg64(x86::r10, left);
    a.emit(instruction, is_64bit ? x86::Gp(x86::r10) : x86::Gp(x86::r10d), right);
    const auto overflow = code_label();
    a.jo(overflow);
    {
        const SlowPath path{overflow};
        emit_slow_path_call(reinterpret_cast<uintptr_t>(Exception::integer_overflow_exception));
    }
    if (!write_result) return;
    if (is_64bit)
        mov_reg64_reg64(dst, x86::r10);
    else
        emit_word_result(dst, x86::r10);
}

void emit_trapping_alu_reg(asmjit::InstId instruction, bool is_64bit)
{
    const auto right = source_register(g_recomp.dst->f.r.rt);
    emit_trapping_alu(instruction, is_64bit ? right : right.r32(), is_64bit, g_recomp.dst->f.r.rd);
}

static void emit_trapping_add_imm(bool is_64bit)
{
    emit_trapping_alu(x86::Inst::kIdAdd, asmjit::imm(g_recomp.dst->f.i.immediate), is_64bit, g_recomp.dst->f.i.rt);
}

static void emit_fp_load(bool is_double)
{
    auto &a = assembler();
    emit_check_cop1_unusable();

    const uint8_t ft = g_recomp.dst->f.lf.ft;
    const FprWidth width = is_double ? FprWidth::Double : FprWidth::Single;

    const auto size = is_double ? MemorySize::Doubleword : MemorySize::Word;
    if (!is_double)
    {
        if (const auto *run = find_fused_mem_run(g_recomp.dst->addr))
        {
            if (g_recomp.dst->addr == run->start_addr)
                emit_fused_mem_check(*run, source_register(&R4300::g_state.reg[g_recomp.dst->f.lf.base]));
            const x86::Vec dst_xmm = result_fpr(ft, width);
            const auto delta = static_cast<uintptr_t>(static_cast<int32_t>(g_recomp.dst->f.lf.offset) - run->min_disp);
            a.movss(dst_xmm, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, x86::r9, 4));
            return;
        }
    }
    const auto &handlers = memory_helpers().reads[std::to_underlying(size)];
    const auto base = source_register(&R4300::g_state.reg[g_recomp.dst->f.lf.base]);
    const x86::Vec dst_xmm = result_fpr(ft, width);
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.lf.offset, size, false, slow);
    const auto direct = code_label();
    bind(direct);

    void *fpr_slot = is_double ? static_cast<void *>(&R4300::g_state.reg_cop1_double[ft])
                               : static_cast<void *>(&R4300::g_state.reg_cop1_simple[ft]);
    emit_rdram_offset();
    if (is_double)
    {
        a.mov(x86::r8, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), x86::r9, 8));
        a.ror(x86::r8, 32);
        a.movq(dst_xmm, x86::r8);
    }
    else
    {
        a.movss(dst_xmm, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), x86::r9, 4));
    }

    {
        const SlowPath path{slow};
        asmjit::Label addr_err;
        bool has_addr_err = false;
        emit_slow_memory_prelude(
            handlers, base, g_recomp.dst->f.lf.offset, size, false, direct, addr_err, has_addr_err);
        write_back_registers_for_call();
        emit_call_sync_before();
        emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr) + 4);
        a.mov(state_mem(&R4300::g_state.address, 4), x86::r8d);
        if (is_double)
        {
            a.mov(x86::r10, state_mem(fpr_slot, 8));
            a.mov(state_mem(&R4300::g_state.rdword, 8), x86::r10);
        }
        else
        {
            mov_m64_imm64(&R4300::g_state.rdword, reinterpret_cast<uintptr_t>(&R4300::g_state.read_temp));
        }
        emit_memory_handler_call(handlers);
        reload_registers_after_call();
        emit_call_sync_after();
        if (is_double)
        {
            a.mov(x86::r10, state_mem(fpr_slot, 8));
            a.movsd(dst_xmm, x86::qword_ptr(x86::r10));
        }
        else
        {
            a.movss(dst_xmm, state_mem(&R4300::g_state.read_temp, 4));
        }
        if (has_addr_err)
        {
            a.jmp(path.continuation());
            bind(addr_err);
            emit_address_error_slow_path(false);
        }
    }
}

static void emit_fp_store(bool is_double)
{
    auto &a = assembler();
    emit_check_cop1_unusable();

    const uint8_t ft = g_recomp.dst->f.lf.ft;
    const FprWidth width = is_double ? FprWidth::Double : FprWidth::Single;
    const auto size = is_double ? MemorySize::Doubleword : MemorySize::Word;
    if (!is_double)
    {
        if (const auto *run = find_fused_mem_run(g_recomp.dst->addr))
        {
            if (g_recomp.dst->addr == run->start_addr)
                emit_fused_mem_check(*run, source_register(&R4300::g_state.reg[g_recomp.dst->f.lf.base]));
            const x86::Vec src_xmm = source_fpr(ft, width);
            const auto delta = static_cast<uintptr_t>(static_cast<int32_t>(g_recomp.dst->f.lf.offset) - run->min_disp);
            a.movss(indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, x86::r9, 4), src_xmm);
            return;
        }
    }
    const auto &handlers = memory_helpers().writes[std::to_underlying(size)];
    const auto base = source_register(&R4300::g_state.reg[g_recomp.dst->f.lf.base]);
    const x86::Vec src_xmm = source_fpr(ft, width);
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.lf.offset, size, true, slow);
    const auto direct = code_label();
    bind(direct);

    void *fpr_slot = is_double ? static_cast<void *>(&R4300::g_state.reg_cop1_double[ft])
                               : static_cast<void *>(&R4300::g_state.reg_cop1_simple[ft]);
    emit_rdram_offset();
    if (is_double)
    {
        a.movq(x86::r10, src_xmm);
        a.ror(x86::r10, 32);
        a.mov(indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), x86::r9, 8), x86::r10);
    }
    else
    {
        a.movss(indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), x86::r9, 4), src_xmm);
    }

    {
        const SlowPath path{slow};
        asmjit::Label addr_err;
        bool has_addr_err = false;
        emit_slow_memory_prelude(handlers, base, g_recomp.dst->f.lf.offset, size, true, direct, addr_err, has_addr_err);
        write_back_registers_for_call();
        emit_call_sync_before();
        emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr) + 4);
        a.mov(state_mem(&R4300::g_state.address, 4), x86::r8d);
        a.mov(x86::r10, state_mem(fpr_slot, 8));
        if (is_double)
        {
            a.mov(x86::r10, x86::qword_ptr(x86::r10));
            a.mov(state_mem(&R4300::g_state.dword, 8), x86::r10);
        }
        else
        {
            a.mov(x86::r10d, x86::dword_ptr(x86::r10));
            a.mov(state_mem(&R4300::g_state.word, 4), x86::r10d);
        }
        emit_memory_handler_call(handlers);
        reload_registers_after_call();
        emit_call_sync_after();
        if (has_addr_err)
        {
            a.jmp(path.continuation());
            bind(addr_err);
            emit_address_error_slow_path(true);
        }
    }
}

void emit_lwc1()
{
    emit_fp_load(false);
}

void emit_ldc1()
{
    emit_fp_load(true);
}

void emit_cache()
{
}

void emit_ld()
{
    emit_integer_load(MemorySize::Doubleword, false);
}

void emit_swc1()
{
    emit_fp_store(false);
}

void emit_sdc1()
{
    emit_fp_store(true);
}

void emit_sd()
{
    emit_integer_store(MemorySize::Doubleword);
}
} // namespace Core::Dynarec
