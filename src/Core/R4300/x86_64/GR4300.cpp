/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/Exception.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/PerfMap.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <Alloc.hpp>
#include <array>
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
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using x86::gpb;
using x86::gpd;
using x86::gpq;
using x86::gpw;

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

struct alignas(16) InlineJumpCacheEntry
{
    uint64_t key{};
    const unsigned char *target{};
};
static_assert(sizeof(InlineJumpCacheEntry) == 16);
static_assert(offsetof(InlineJumpCacheEntry, target) == 8);

struct alignas(16) InlineJumpCache
{
    std::array<InlineJumpCacheEntry, 2> ways{};
};
static_assert(sizeof(InlineJumpCache) == 32);

struct ShadowReturn
{
    uint32_t guest_pc;
    const unsigned char *stub;
};
static_assert(sizeof(ShadowReturn) == 16);
constexpr uint32_t shadow_return_capacity = 32;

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
};

struct CoalescedCountRun
{
    uint32_t start_addr{};
    uint32_t end_addr{};
    uint32_t last_branch_delay_addr{};
};

struct CodegenInternal
{
    R4300::precomp_instr fake_instr{};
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
    std::deque<InlineJumpCache> inline_caches;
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
    };
    std::vector<FusedMemRun> fused_mem_runs;
    uint32_t coalesced_run_start{};
    uint32_t coalesced_run_end{};
    const int32_t *block_source{};
    uint32_t loop_countdown_addr{};
    bool loop_countdown_in_delay_slot{};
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

void run_coalesced_slow_path()
{
    const uint32_t start = g_codegeni.coalesced_run_start;
    const uint32_t end = g_codegeni.coalesced_run_end;
    while (!R4300::g_state.stop && R4300::g_state.PC->addr >= start && R4300::g_state.PC->addr < end)
    {
        R4300::g_state.PC->ops();
    }
    if (R4300::g_state.stop)
        stop();
    else
        jump();
}
} // namespace

static void emit_memory_handler_lookup(MemoryHandler *table)
{
    mov_reg32_reg32(R9, R8);
    emit(Inst::kIdShr, x86::r9d, 16);
    emit(Inst::kIdMov, x86::r9, indexed_mem(reinterpret_cast<uintptr_t>(table), R9, 8, 3, R10));
}

static MemoryHelpers build_memory_helpers()
{
    MemoryHelpers helpers;
    constexpr int32_t capacity = 512;
    auto *code = static_cast<unsigned char *>(Alloc::malloc_exec(capacity));
    if (!code) return helpers;

    const auto saved_assembler = g_state.assembler;
    g_state.assembler = {.max_code_length = capacity, .inst_pointer = &code};

    for (auto *group : {&helpers.reads, &helpers.writes})
    {
        for (auto &handlers : *group)
        {
            handlers.entry = code + g_state.assembler.code_length;
            emit(Inst::kIdMov, state_mem(&g_state.runtime.return_address, 8), x86::rsp);
            emit_memory_handler_lookup(handlers.table);
            emit(Inst::kIdJmp, x86::r9);
        }
    }

    helpers.call_r9 = code + g_state.assembler.code_length;
    emit(Inst::kIdMov, state_mem(&g_state.runtime.return_address, 8), x86::rsp);
    emit(Inst::kIdJmp, x86::r9);

    helpers.cop1_unusable = code + g_state.assembler.code_length;
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(R4300::raise_cop1_unusable));
    call_reg64(EAX);
    emit(Inst::kIdUd2);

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
        perf_map_record(helpers.cop1_unusable,
            static_cast<size_t>((code + g_state.assembler.code_length) - helpers.cop1_unusable),
            "dynarec_cop1_unusable");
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

void invalidate_jump_cache()
{
    // Entries hold native pointers into compiled blocks.
    g_codegeni.shadow_return_top = 0;
    for (const auto &link : g_codegeni.patched_links)
        std::memcpy(link.patch_addr, link.original_bytes.data(), link.original_bytes.size());
    g_codegeni.patched_links.clear();
    if (++g_jump_cache.epoch == 0)
    {
        std::memset(g_jump_cache.entries, 0, sizeof(g_jump_cache.entries));
        for (auto &site : g_codegeni.inline_caches) site = {};
        g_jump_cache.epoch = 1;
    }
}

static void resolve_and_link_out()
{
    g_codegeni.link_request.resolved_target = nullptr;
    if (R4300::g_state.skip_jump) return;

    const uint32_t target = g_codegeni.link_request.target_addr;
    const uint32_t page = target >> 12;
    const uint32_t alias_page = (target ^ 0x20000000u) >> 12;
    if (R4300::g_state.invalid_code[page] || R4300::g_state.invalid_code[alias_page]) return;

    const R4300::precomp_block *block = R4300::g_state.blocks[page];
    if (!block || !block->block || !block->code) return;

    const R4300::precomp_instr &instr = block->block[(target & 0xFFF) >> 2];
    if (instr.ops == R4300::NOTCOMPILED || instr.ops == R4300::NOTCOMPILED2) return;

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

int32_t emit_not_compiled_stubs(R4300::precomp_instr *first, int32_t count)
{
    if (count == 0) return 0;

    constexpr int32_t stub_size = 5;
    const auto first_return = g_state.assembler.code_length + stub_size;
    reserve_code(g_state.assembler.code_length + static_cast<size_t>(count) * stub_size);
    for (int32_t i = 0; i < count; ++i) call_near_rj((count - i - 1) * stub_size);

    emit(Inst::kIdPop, x86::rax);
    emit(Inst::kIdLea, x86::rcx, x86::ptr(x86::rip, first_return - (g_state.assembler.code_length + 7)));
    emit(Inst::kIdSub, x86::eax, x86::ecx);
    emit(Inst::kIdImul, x86::eax, x86::eax,
        static_cast<int32_t>(0xCCCCCCCDu * static_cast<uint32_t>(sizeof(R4300::precomp_instr))));
    mov_reg64_imm64(ECX, reinterpret_cast<uintptr_t>(first));
    emit(Inst::kIdAdd, x86::rax, x86::rcx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 8), x86::rax);
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(R4300::NOTCOMPILED));
    call_reg64(EAX);
    emit(Inst::kIdUd2);
    return stub_size;
}

void emit_link_subblock()
{
    free_all_registers();
    jmp(g_recomp.dst->addr + 4);
}

void emit_debug()
{
    // free_all_registers();
    emit(Inst::kIdMov, state_mem(&g_codegeni.eax, 8), x86::rax);
    emit(Inst::kIdMov, state_mem(&g_codegeni.ebx, 8), x86::rbx);
    emit(Inst::kIdMov, state_mem(&g_codegeni.ecx, 8), x86::rcx);
    emit(Inst::kIdMov, state_mem(&g_codegeni.edx, 8), x86::rdx);
    emit(Inst::kIdMov, state_mem(&g_codegeni.esp, 8), x86::rsp);
    emit(Inst::kIdMov, state_mem(&g_codegeni.ebp, 8), x86::rbp);
    emit(Inst::kIdMov, state_mem(&g_codegeni.esi, 8), x86::rsi);
    emit(Inst::kIdMov, state_mem(&g_codegeni.edi, 8), x86::rdi);

    mov_m64_imm64((void *)(&R4300::g_state.PC), (uintptr_t)(g_recomp.dst));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.vr_op, 4), (uintptr_t)(g_recomp.src));
    mov_reg64_imm64(EAX, (uintptr_t)debug);
    call_reg64(EAX);

    emit(Inst::kIdMov, x86::rax, state_mem(&g_codegeni.eax, 8));
    emit(Inst::kIdMov, x86::rbx, state_mem(&g_codegeni.ebx, 8));
    emit(Inst::kIdMov, x86::rcx, state_mem(&g_codegeni.ecx, 8));
    emit(Inst::kIdMov, x86::rdx, state_mem(&g_codegeni.edx, 8));
    emit(Inst::kIdMov, x86::rsp, state_mem(&g_codegeni.esp, 8));
    emit(Inst::kIdMov, x86::rbp, state_mem(&g_codegeni.ebp, 8));
    emit(Inst::kIdMov, x86::rsi, state_mem(&g_codegeni.esi, 8));
    emit(Inst::kIdMov, x86::rdi, state_mem(&g_codegeni.edi, 8));
}

void emit_interpreter_call(uintptr_t addr, int32_t jump)
{
    free_all_registers();
    simplify_access();
    if (jump) emit(Inst::kIdMov, state_mem(&R4300::g_state.dynarec_interp, 1), 1);
    if (g_recomp.dst_block) mov_m64_imm64(&R4300::g_state.actual, reinterpret_cast<uintptr_t>(g_recomp.dst_block));
    mov_m64_imm64((void *)(&R4300::g_state.PC), (uintptr_t)(g_recomp.dst));
    mov_reg64_imm64(EAX, addr);
    call_reg64(EAX);
    if (jump)
    {
        emit(Inst::kIdMov, state_mem(&R4300::g_state.dynarec_interp, 1), 0);
        mov_reg64_imm64(EAX, (uintptr_t)jump);
        call_reg64(EAX);
    }
}

static void emit_count_from(const x86::Gp &count)
{
    emit(Inst::kIdSub, count, state_mem(&R4300::g_state.last_addr, 4));
    emit(Inst::kIdShr, count, 1);
    emit(Inst::kIdAdd, count, state_mem(&R4300::Count(), 4));
    emit(Inst::kIdMov, state_mem(&R4300::Count(), 4), count);
}

void emit_update_count(uint32_t addr)
{
    emit(Inst::kIdMov, x86::eax, addr);
    emit_count_from(x86::eax);
}

void clear_block_coalesced_counts()
{
    g_codegeni.coalesced_runs.clear();
    g_codegeni.fused_mem_runs.clear();
    g_codegeni.active_run = nullptr;
    g_codegeni.block_source = nullptr;
    g_codegeni.loop_countdown_addr = 0;
    g_codegeni.loop_countdown_in_delay_slot = false;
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

static bool is_fused_mem_fp_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    return op == LWC1 || op == SWC1;
}

static bool is_branch_or_jump_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case J:
    case JAL:
    case JR:
    case JALR:
    case BEQ:
    case BNE:
    case BLEZ:
    case BGTZ:
    case BEQL:
    case BNEL:
    case BLEZL:
    case BGTZL:
    case BLTZ:
    case BGEZ:
    case BLTZL:
    case BGEZL:
    case BLTZAL:
    case BGEZAL:
    case BLTZALL:
    case BGEZALL:
    case BC1F:
    case BC1T:
    case BC1FL:
    case BC1TL:
    case ERET:
        return true;
    default:
        return false;
    }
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

static void emit_fused_mem_check(const CodegenInternal::FusedMemRun &run, int32_t base)
{
    const int32_t adjusted_min = static_cast<int32_t>(static_cast<uint32_t>(run.min_disp) - 0x80000000u);
    emit(Inst::kIdLea, x86::r9d, x86::ptr(gpq(base), adjusted_min));
    cmp_reg32_imm32(R9, static_cast<int32_t>(sizeof(R4300::g_state.rdram)) - run.span);
    const auto slow = code_label();
    emit(Inst::kIdJae, slow);
    emit(Inst::kIdTest, x86::r9b, static_cast<uint8_t>(3));
    emit(Inst::kIdJne, slow);
    {
        const SlowPath path{slow};
        write_back_registers_for_call();
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(g_recomp.dst));
        emit(Inst::kIdMov, state_mem(&g_codegeni.coalesced_run_start, 4), run.start_addr);
        emit(Inst::kIdMov, state_mem(&g_codegeni.coalesced_run_end, 4), run.end_addr);
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(run_coalesced_slow_path));
        call_reg64(EAX);
        emit(Inst::kIdUd2);
    }
}

void analyze_block_coalesced_counts(const int32_t *source, const R4300::precomp_block &block, int32_t start)
{
    clear_block_coalesced_counts();
    g_codegeni.block_source = source;
    if (!g_params->cfg->is_compiled_jump_enabled || !source || !block.block) return;

    const auto length = static_cast<int32_t>((block.end - block.start) / 4);
    const bool restricted = block.start == 0xa4000000 || block.start >= 0xc0000000 || block.end < 0x80000000;
    const bool mapped = block.start >= 0xc0000000 || block.end < 0x80000000;
    if (restricted) return;

    constexpr int32_t max_slots = 1280;
    int32_t end = start;
    int32_t finished = 0;
    for (; finished != 2 && end < max_slots; ++end)
    {
        const auto op = R4300::identify_opcode(static_cast<uint32_t>(source[end]));
        if (end >= length - 2 + (length >> 2)) finished = 2;
        if (op == R4300::InstructionOpcode::ERET || finished == 1) finished = 2;
        if ((op == R4300::InstructionOpcode::J || op == R4300::InstructionOpcode::JR) &&
            !(end >= (length - 1) && mapped))
            finished = 1;
    }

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
                // prepare_block converts branches at block.end - 4 into *_OUT regardless of target.
                if (branch_addr == block.end - 4 || taken_addr < block.start || taken_addr >= block.end) break;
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
    std::vector<bool> blocked(static_cast<size_t>(std::max(0, length)), false);
    for (int32_t idx = start; idx < std::min(end, length); ++idx)
    {
        const auto word = static_cast<uint32_t>(source[idx]);
        const auto op = R4300::identify_opcode(word);
        if (is_branch_or_jump_opcode(op))
        {
            if (idx + 1 < length) blocked[static_cast<size_t>(idx + 1)] = true;
            if (op != R4300::InstructionOpcode::J && op != R4300::InstructionOpcode::JAL &&
                op != R4300::InstructionOpcode::JR && op != R4300::InstructionOpcode::JALR &&
                op != R4300::InstructionOpcode::ERET)
            {
                const int16_t imm = static_cast<int16_t>(word & 0xFFFFu);
                const uint32_t branch_addr = block.start + static_cast<uint32_t>(idx * 4);
                const uint32_t taken_addr = branch_addr + 4 + static_cast<uint32_t>(static_cast<int32_t>(imm) * 4);
                if (taken_addr >= block.start && taken_addr < block.end)
                {
                    const auto target_idx = static_cast<int32_t>((taken_addr - block.start) / 4);
                    if (target_idx >= 0 && target_idx < length) blocked[static_cast<size_t>(target_idx)] = true;
                }
            }
        }
    }

    auto in_coalesced = [&](uint32_t addr) {
        for (const auto &run : g_codegeni.coalesced_runs)
            if (addr >= run.start_addr && addr < run.end_addr) return true;
        return false;
    };

    const int32_t scan_end = std::min(end, length);
    for (int32_t run_i = start; run_i < scan_end;)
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
        bool has_aligned_4 = (disp0 & 3) == 0;
        int32_t min_disp = disp0 & ~3;
        int32_t max_end = (disp0 + sz0 + 3) & ~3;
        int32_t j = run_i + 1;
        bool stop_after = (is_fused_mem_load_opcode(op0) && static_cast<int32_t>((word0 >> 16) & 31u) == base_reg);
        while (!stop_after && j < scan_end)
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
            has_aligned_4 = has_aligned_4 || (disp & 3) == 0;
            ++j;
            if (is_fused_mem_load_opcode(op) && static_cast<int32_t>((word >> 16) & 31u) == base_reg) stop_after = true;
        }

        if (j - run_i >= 2 && has_aligned_4)
        {
            g_codegeni.fused_mem_runs.push_back({
                .start_addr = addr0,
                .end_addr = static_cast<uint32_t>(block.start) + static_cast<uint32_t>(j * 4),
                .min_disp = min_disp,
                .span = max_end - min_disp,
            });
            run_i = j;
        }
        else
        {
            ++run_i;
        }
    }
}

void begin_coalesced_instruction(R4300::precomp_instr &instruction)
{
    g_codegeni.active_run = find_coalesced_run(instruction.addr);
    if (!g_codegeni.active_run || instruction.addr != g_codegeni.active_run->start_addr) return;

    const auto &run = *g_codegeni.active_run;
    const uint32_t total_delta = (run.end_addr - run.start_addr) >> 1;
    // Use R8/R9 (scratch registers never allocated to the GPR cache or state_mem).
    // Fast path is only safe when Count() < next_interrupt (unsigned) and
    // next_interrupt - Count() > total_delta (unsigned), avoiding uint32_t wraparound.
    emit(Inst::kIdMov, x86::r8d, state_mem(&R4300::Count(), 4));
    emit(Inst::kIdMov, x86::r9d, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::r9d, x86::r8d);
    const auto slow = code_label();
    emit(Inst::kIdJbe, slow);
    emit(Inst::kIdSub, x86::r9d, x86::r8d);
    emit(Inst::kIdCmp, x86::r9d, static_cast<int32_t>(total_delta));
    emit(Inst::kIdJbe, slow);
    {
        const SlowPath path{slow};
        write_back_registers_for_call();
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&instruction));
        emit(Inst::kIdMov, state_mem(&g_codegeni.coalesced_run_start, 4), run.start_addr);
        emit(Inst::kIdMov, state_mem(&g_codegeni.coalesced_run_end, 4), run.end_addr);
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(run_coalesced_slow_path));
        call_reg64(EAX);
        emit(Inst::kIdUd2);
    }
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

void emit_coalesced_entry_stubs(R4300::precomp_instr *dest, R4300::precomp_block *block)
{
    auto emit_range = [&](uint32_t start_addr, uint32_t end_addr) {
        const auto start_idx = static_cast<int32_t>((start_addr - block->start) / 4);
        const auto end_idx = static_cast<int32_t>((end_addr - block->start) / 4);
        for (int32_t idx = start_idx + 1; idx < end_idx; ++idx)
        {
            auto &instr = dest[idx];
            instr.reg_cache_infos.need_map = false;
            instr.local_addr = g_state.assembler.code_length;
            mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&instr));
            emit(Inst::kIdMov, state_mem(&g_codegeni.coalesced_run_start, 4), start_addr);
            emit(Inst::kIdMov, state_mem(&g_codegeni.coalesced_run_end, 4), end_addr);
            mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(run_coalesced_slow_path));
            call_reg64(EAX);
            emit(Inst::kIdUd2);
        }
    };
    for (const auto &run : g_codegeni.coalesced_runs) emit_range(run.start_addr, run.end_addr);
    for (const auto &run : g_codegeni.fused_mem_runs) emit_range(run.start_addr, run.end_addr);
}

void emit_delay_slot()
{
    const bool nop = delay_slot_is_nop();
    if (!nop) emit(Inst::kIdMov, state_mem(&R4300::g_state.delay_slot, 1), 1);
    compile_delay_slot();

    free_all_registers();
    if (!g_codegeni.active_run) emit_update_count(g_recomp.dst->addr + 4);

    if (!nop) emit(Inst::kIdMov, state_mem(&R4300::g_state.delay_slot, 1), 0);
}

void emit_ni()
{
}

void emit_reserved()
{
    emit_interpreter_call(reinterpret_cast<uintptr_t>(R4300::RESERVED), 0);
}

void emit_check_interrupt(uintptr_t instr_structure)
{
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::eax, state_mem(&R4300::Count(), 4));
    const auto slow = code_label();
    emit(Inst::kIdJbe, slow);
    const SlowPath path{slow};
    mov_m64_imm64((void *)(&R4300::g_state.PC), instr_structure);
    mov_reg64_imm64(EAX, (uintptr_t)Interrupt::gen_interrupt);
    call_reg64(EAX);
}

static void emit_check_interrupt_out(uint32_t addr)
{
    // Callers run dynarec_emit_update_count right before this, leaving Count() in EAX.
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), addr);
    emit(Inst::kIdCmp, x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto slow = code_label();
    emit(Inst::kIdJae, slow);
    const SlowPath path{slow};
    emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), addr);
    mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(EAX);
}

// RCX points to the instruction and RDX points to the block.
static void emit_jump_to_slot()
{
    constexpr auto cache_offset = offsetof(R4300::precomp_instr, reg_cache_infos);
    emit(Inst::kIdCmp,
        x86::ptr(x86::rcx, static_cast<int32_t>(cache_offset + offsetof(R4300::reg_cache_struct, need_map)), 1), 0);
    const auto unmapped_entry = code_label();
    emit_short(Inst::kIdJe, unmapped_entry);
    emit(Inst::kIdLea, x86::rax, x86::ptr(x86::rcx, cache_offset + offsetof(R4300::reg_cache_struct, jump_wrapper), 0));
    emit(Inst::kIdJmp, x86::rax);

    bind(unmapped_entry);
    emit(Inst::kIdMov, x86::rax, x86::ptr(x86::rdx, offsetof(R4300::precomp_block, code), 8));
    emit(Inst::kIdMov, x86::edx,
        x86::ptr(x86::rcx, static_cast<int32_t>(offsetof(R4300::precomp_instr, local_addr)), 4));
    emit(Inst::kIdAdd, x86::rax, x86::rdx);
    emit(Inst::kIdJmp, x86::rax);
}

static void emit_dispatch_interrupt_check()
{
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), x86::ebx);
    emit(Inst::kIdMov, x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::r10d, state_mem(&R4300::Count(), 4));
    const auto slow = code_label();
    emit(Inst::kIdJbe, slow);
    const SlowPath path{slow};
    emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), x86::ebx);
    mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
    call_reg64(EAX);
}

static void emit_jump_cache_offset(int32_t dst_reg, int32_t scratch_reg)
{
    // Map aligned guest PC in EBX to byte offset ((EBX << 2) ^ (EBX >> 10)) & 0xFFF0.
    mov_reg32_reg32(dst_reg, EBX);
    emit(Inst::kIdShl, gpd(dst_reg), 2);
    mov_reg32_reg32(scratch_reg, EBX);
    emit(Inst::kIdShr, gpd(scratch_reg), 10);
    emit(Inst::kIdXor, gpd(dst_reg), gpd(scratch_reg));
    emit(Inst::kIdAnd, gpd(dst_reg), static_cast<int32_t>(jump_cache_offset_mask));
}

static JumpDispatcher build_jump_dispatcher()
{
    constexpr int32_t initial_size = 1024;
    auto *code = static_cast<unsigned char *>(Alloc::malloc_exec(initial_size));
    if (!code) return {};

    const DynarecAssemblerScope scope{true};
    g_state.assembler = {.max_code_length = initial_size, .inst_pointer = &code};

    AsmJitCode dispatcher_code;
    const auto fallback_entry = code_label();
    const auto cache_miss = code_label();
    const auto unmapped_entry = code_label();
    const auto target_ready = code_label();
    const auto fill_site = code_label();

    emit_dispatch_interrupt_check();
    const auto after_interrupt = current_code_length();

    constexpr uint32_t alias_bit = 0x20000000;
    const auto entries_base = reinterpret_cast<uintptr_t>(g_jump_cache.entries);
    const auto invalid_code_base = reinterpret_cast<uintptr_t>(R4300::g_state.invalid_code);

    emit(Inst::kIdCmp, state_mem(&R4300::g_state.skip_jump, 4), 0);
    emit(Inst::kIdJne, fallback_entry);

    // Fast path: probe the L2-resident direct-mapped jump cache.
    // Page invalidations bump g_jump_cache.epoch (see dynarec_mem_invalidate / check_memory / init_blocks),
    // so an epoch + guest_addr match avoids touching invalid_code[] on every hit.
    emit_jump_cache_offset(EAX, ECX);
    mov_reg64_imm64(R10, entries_base);
    emit(Inst::kIdAdd, x86::r10, x86::rax);
    emit(Inst::kIdCmp, x86::ptr(x86::r10, static_cast<int32_t>(offsetof(JumpCacheEntry, guest_addr)), 4), x86::ebx);
    emit_short(Inst::kIdJne, cache_miss);
    emit(Inst::kIdMov, x86::edx, state_mem(&g_jump_cache.epoch, 4));
    emit(Inst::kIdCmp, x86::ptr(x86::r10, static_cast<int32_t>(offsetof(JumpCacheEntry, epoch)), 4), x86::edx);
    emit_short(Inst::kIdJne, cache_miss);
    emit(Inst::kIdMov, x86::r10, x86::ptr(x86::r10, static_cast<int32_t>(offsetof(JumpCacheEntry, target)), 8));
    emit(Inst::kIdJmp, fill_site);

    // Cache miss path: full lookup + populate JumpCache for subsequent hits.
    check_asmjit(dispatcher_code.assembler().align(asmjit::AlignMode::kCode, 16));
    bind(cache_miss);
    const auto cache_miss_off = current_code_length();

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(~alias_bit));
    emit(Inst::kIdSub, x86::eax, static_cast<int32_t>(0x80000000));
    cmp_eax_imm32(sizeof(R4300::g_state.rdram));
    emit(Inst::kIdJae, fallback_entry);

    test_reg32_imm32(EBX, 3);
    emit(Inst::kIdJne, fallback_entry);

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdShr, x86::eax, 12);
    emit(Inst::kIdMov, gpb(EDX), indexed_mem(invalid_code_base, EAX, 1));
    mov_reg32_reg32(ECX, EAX);
    emit(Inst::kIdXor, x86::ecx, static_cast<int32_t>(alias_bit >> 12));
    emit(Inst::kIdOr, gpb(EDX), indexed_mem(invalid_code_base, ECX, 1));
    emit(Inst::kIdJne, fallback_entry);

    emit(Inst::kIdMov, x86::rdx, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.blocks), EAX, 8, 3, R10));
    emit(Inst::kIdTest, gpq(EDX), gpq(EDX));
    emit(Inst::kIdJe, fallback_entry);

    emit(Inst::kIdMov, x86::rax, x86::ptr(x86::rdx, offsetof(R4300::precomp_block, block), 8));
    emit(Inst::kIdTest, gpq(EAX), gpq(EAX));
    emit(Inst::kIdJe, fallback_entry);

    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdAnd, x86::ecx, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::ecx, 2);
    emit(Inst::kIdImul, x86::ecx, x86::ecx, static_cast<int32_t>(sizeof(R4300::precomp_instr)));
    emit(Inst::kIdAdd, x86::rcx, x86::rax);
    emit(Inst::kIdMov, x86::rax, x86::ptr(x86::rcx, offsetof(R4300::precomp_instr, ops), 8));
    cmp_rax_imm64(reinterpret_cast<uintptr_t>(R4300::NOTCOMPILED));
    emit(Inst::kIdJe, fallback_entry);
    cmp_rax_imm64(reinterpret_cast<uintptr_t>(R4300::NOTCOMPILED2));
    emit(Inst::kIdJe, fallback_entry);

    constexpr auto cache_offset = offsetof(R4300::precomp_instr, reg_cache_infos);
    emit(Inst::kIdCmp,
        x86::ptr(x86::rcx, static_cast<int32_t>(cache_offset + offsetof(R4300::reg_cache_struct, need_map)), 1), 0);
    emit_short(Inst::kIdJe, unmapped_entry);
    emit(Inst::kIdLea, x86::r10, x86::ptr(x86::rcx, cache_offset + offsetof(R4300::reg_cache_struct, jump_wrapper), 0));
    emit_short(Inst::kIdJmp, target_ready);

    bind(unmapped_entry);
    emit(Inst::kIdMov, x86::r10, x86::ptr(x86::rdx, offsetof(R4300::precomp_block, code), 8));
    emit(Inst::kIdMov, x86::eax,
        x86::ptr(x86::rcx, static_cast<int32_t>(offsetof(R4300::precomp_instr, local_addr)), 4));
    emit(Inst::kIdAdd, x86::r10, x86::rax);

    bind(target_ready);
    emit_jump_cache_offset(EAX, ECX);
    emit(Inst::kIdMov, indexed_mem(entries_base + offsetof(JumpCacheEntry, guest_addr), EAX, 4), x86::ebx);
    emit(Inst::kIdMov, x86::edx, state_mem(&g_jump_cache.epoch, 4));
    emit(Inst::kIdMov, indexed_mem(entries_base + offsetof(JumpCacheEntry, epoch), EAX, 4), x86::edx);
    emit(Inst::kIdMov, indexed_mem(entries_base + offsetof(JumpCacheEntry, target), EAX, 8), x86::r10);
    bind(fill_site);
    emit(Inst::kIdTest, x86::r8, x86::r8);
    const auto skip_ic_fill = code_label();
    emit_short(Inst::kIdJe, skip_ic_fill);
    // Shift the previous key/target pair to way 1 on either kind of dispatcher hit.
    emit(Inst::kIdMovdqu, x86::xmm0, x86::ptr(x86::r8));
    emit(Inst::kIdMovdqu, x86::ptr(x86::r8, sizeof(InlineJumpCacheEntry)), x86::xmm0);
    emit(Inst::kIdMov, x86::ptr(x86::r8), x86::ebx);
    emit(Inst::kIdMov, x86::ptr(x86::r8, sizeof(uint32_t)), x86::edx);
    emit(Inst::kIdMov, x86::ptr(x86::r8, offsetof(InlineJumpCacheEntry, target)), x86::r10);
    bind(skip_ic_fill);
    emit(Inst::kIdJmp, x86::r10);

    check_asmjit(dispatcher_code.assembler().align(asmjit::AlignMode::kCode, 16));
    const auto link_out = current_code_length();
    emit(Inst::kIdMov, state_mem(&g_codegeni.link_request.target_addr, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&g_codegeni.link_request.patch_end, 8), x86::r13);
    emit(Inst::kIdMov, state_mem(&g_codegeni.link_request.far_trampoline, 8), x86::r9);
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(resolve_and_link_out));
    call_reg64(EAX);
    emit(Inst::kIdMov, x86::rax, state_mem(&g_codegeni.link_request.resolved_target, 8));
    emit(Inst::kIdTest, gpq(EAX), gpq(EAX));
    emit_short(Inst::kIdJe, fallback_entry);
    emit(Inst::kIdJmp, x86::rax);

    check_asmjit(dispatcher_code.assembler().align(asmjit::AlignMode::kCode, 16));
    bind(fallback_entry);

    const auto fallback = current_code_length();
    emit(Inst::kIdMov, state_mem(&R4300::g_state.jump_to_address, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 8), x86::r14);
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(R4300::jump_to_func));
    call_reg64(EAX);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::Count(), 4));
    emit(Inst::kIdJmp, x86::r13);

    const auto dispatcher_text_end = current_code_length();
    dispatcher_code.finish();
    if (perf_map_enabled())
    {
        const auto dispatcher_end = g_state.assembler.code_length;
        perf_map_record(code, static_cast<size_t>(cache_miss_off), "dynarec_jump_dispatcher");
        perf_map_record(code + cache_miss_off, static_cast<size_t>(link_out - cache_miss_off),
            "dynarec_jump_dispatcher_cache_miss");
        perf_map_record(code + link_out, static_cast<size_t>(fallback - link_out), "dynarec_jump_dispatcher_link_out");
        perf_map_record(
            code + fallback, static_cast<size_t>(dispatcher_text_end - fallback), "dynarec_jump_dispatcher_fallback");
        if (dispatcher_end > dispatcher_text_end)
            perf_map_record(code + dispatcher_text_end, static_cast<size_t>(dispatcher_end - dispatcher_text_end),
                "dynarec_jump_dispatcher_slow");
        perf_map_flush();
    }
    return {code, code + after_interrupt, code + link_out, code + fallback};
}

static void emit_dispatch_jump(bool check_interrupt)
{
    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();
    const auto *entry = check_interrupt ? dispatcher->immediate : dispatcher->after_interrupt;
    if (entry)
    {
        mov_reg64_imm64(R14, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
        const auto continuation = code_label();
        emit(Inst::kIdLea, x86::r13, x86::ptr(continuation));
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(entry));
        emit(Inst::kIdJmp, x86::rax);
        bind(continuation);
        return;
    }

    if (check_interrupt) emit_dispatch_interrupt_check();
    emit(Inst::kIdMov, state_mem(&R4300::g_state.jump_to_address, 4), x86::ebx);
    mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(R4300::jump_to_func));
    call_reg64(EAX);
}

static void raise_address_error_fetch()
{
    Exception::address_error_exception(R4300::g_state.address, 2);
}

static void emit_shadow_return()
{
    const auto miss = code_label();
    emit(Inst::kIdMov, x86::eax, state_mem(&g_codegeni.shadow_return_top, 4));
    emit(Inst::kIdSub, x86::eax, sizeof(ShadowReturn));
    emit_short(Inst::kIdJb, miss);
    emit(Inst::kIdCmp,
        indexed_mem(
            reinterpret_cast<uintptr_t>(g_codegeni.shadow_returns.data()) + offsetof(ShadowReturn, guest_pc), EAX, 4),
        x86::ebx);
    emit_short(Inst::kIdJne, miss);
    emit(Inst::kIdCmp, state_mem(&R4300::g_state.skip_jump, 4), 0);
    emit_short(Inst::kIdJne, miss);
    emit(Inst::kIdMov, state_mem(&g_codegeni.shadow_return_top, 4), x86::eax);
    emit(Inst::kIdJmp,
        indexed_mem(
            reinterpret_cast<uintptr_t>(g_codegeni.shadow_returns.data()) + offsetof(ShadowReturn, stub), EAX, 8));
    bind(miss);
}

void emit_register_jump(bool returns_via_ra)
{
    emit(Inst::kIdTest, x86::bl, static_cast<uint8_t>(3));
    const auto addr_err = code_label();
    emit(Inst::kIdJne, addr_err);
    {
        const SlowPath path{addr_err};
        emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::ebx);
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(raise_address_error_fetch));
        call_reg64(EAX);
    }
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), x86::ebx);
    emit(Inst::kIdMov, x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::r10d, state_mem(&R4300::Count(), 4));
    const auto interrupt_slow = code_label();
    emit(Inst::kIdJbe, interrupt_slow);
    {
        const SlowPath path{interrupt_slow};
        emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), x86::ebx);
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
        call_reg64(EAX);
    }

    if (returns_via_ra) emit_shadow_return();

    mov_reg32_reg32(EAX, EBX);
    emit(Inst::kIdShr, x86::eax, 12);
    cmp_eax_imm32(g_recomp.dst_block->start >> 12);
    const auto cross_page = code_label();
    emit_short(Inst::kIdJne, cross_page);

    // Same-page jumps can index the originating block directly.
    mov_reg32_reg32(ECX, EBX);
    emit(Inst::kIdAnd, x86::ecx, static_cast<int32_t>(0xFFF));
    emit(Inst::kIdShr, x86::ecx, 2);
    emit(Inst::kIdImul, x86::ecx, x86::ecx, static_cast<int32_t>(sizeof(R4300::precomp_instr)));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(g_recomp.dst_block->block));
    emit(Inst::kIdAdd, x86::rcx, x86::rax);
    mov_reg64_imm64(EDX, reinterpret_cast<uintptr_t>(g_recomp.dst_block));
    emit_jump_to_slot();

    bind(cross_page);
    // 2-way per-site inline cache: keep both return addresses hot at shared callees.
    auto &ic = g_codegeni.inline_caches.emplace_back();
    const auto ic_miss = code_label();
    mov_reg64_imm64(R8, reinterpret_cast<uintptr_t>(&ic));
    emit(Inst::kIdCmp, state_mem(&R4300::g_state.skip_jump, 4), 0);
    emit(Inst::kIdJne, ic_miss);
    emit(Inst::kIdMov, x86::eax, state_mem(&g_jump_cache.epoch, 4));
    emit(Inst::kIdShl, x86::rax, 32);
    emit(Inst::kIdOr, x86::rax, x86::rbx);
    for (int32_t offset : {0, static_cast<int32_t>(sizeof(InlineJumpCacheEntry))})
    {
        const auto next = code_label();
        emit(Inst::kIdCmp, x86::ptr(x86::r8, offset), x86::rax);
        emit_short(Inst::kIdJne, next);
        emit(Inst::kIdJmp, x86::qword_ptr(x86::r8, offset + offsetof(InlineJumpCacheEntry, target)));
        bind(next);
    }
    emit(Inst::kIdJmp, ic_miss);
    const SlowPath miss{ic_miss};
    emit_dispatch_jump(false);
}

static void emit_jump_out_to(uint32_t target)
{
    constexpr uint32_t alias_bit = 0x20000000;
    const uint32_t rdram_offset = (target & ~alias_bit) - 0x80000000u;
    const bool fast_rdram_target = (target & 3) == 0 && rdram_offset < sizeof(R4300::g_state.rdram);

    auto &dispatcher = g_codegeni.dispatcher;
    if (!dispatcher) dispatcher = build_jump_dispatcher();

    if (!fast_rdram_target || !dispatcher->link_out || !dispatcher->fallback)
    {
        emit(Inst::kIdMov, x86::ebx, target);
        emit(Inst::kIdXor, x86::r8d, x86::r8d);
        emit_dispatch_jump(true);
        return;
    }

    emit_check_interrupt_out(target);

    // Every invalidation of a fast-RDRAM page (write, DMA, block free/init, savestate load) calls
    // invalidate_jump_cache(), which unpatches all direct links back to `call link`.
    const auto link = code_label();
    emit(Inst::kIdCall, link);

    // Unlinked site: resolve and patch the 5-byte call to a direct jmp.
    const SlowPath path{link};
    const auto trampoline = code_label();
    emit(Inst::kIdPop, x86::r13);
    emit(Inst::kIdMov, x86::ebx, target);
    mov_reg64_imm64(R14, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
    emit(Inst::kIdLea, x86::r9, x86::ptr(trampoline));
    emit(Inst::kIdJmp, state_mem(&dispatcher->link_out, 8));

    // The runtime linker fills in the pointer immediately following the indirect jump.
    bind(trampoline);
    emit(Inst::kIdJmp, x86::qword_ptr(x86::rip));
    embed_u64(*active_assembler(), 0);
}

void emit_check_interrupt_reg() // addr is in EAX
{
    emit(Inst::kIdMov, x86::ebx, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdCmp, x86::ebx, state_mem(&R4300::Count(), 4));
    const auto skip = code_label();
    emit_short(Inst::kIdJa, skip);
    emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), x86::eax);
    mov_m64_imm64((void *)(&R4300::g_state.PC), (uintptr_t)(&g_codegeni.fake_instr));
    mov_reg64_imm64(EAX, (uintptr_t)Interrupt::gen_interrupt);
    call_reg64(EAX);
    bind(skip);
}

void emit_nop()
{
}

void emit_j()
{
#ifdef INTERPRET_J
    emit_interpreter_call((uintptr_t)R4300::J, 1);
#else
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
#endif
}

void emit_j_out()
{
#ifdef INTERPRET_J_OUT
    emit_interpreter_call((uintptr_t)R4300::J_OUT, 1);
#else
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::J_OUT, 1);
        return;
    }

    emit_delay_slot();
    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit_jump_out_to(naddr);
#endif
}

static void emit_idle_count_advance()
{
    // Use scratch R10 so any dirty guest GPR cached in EAX survives until register flush.
    emit(Inst::kIdMov, x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdSub, x86::r10d, state_mem(&R4300::Count(), 4));
    cmp_reg32_imm8(R10, 3);
    const auto j = code_label();
    emit_short(Inst::kIdJbe, j);

    emit(Inst::kIdAnd, x86::r10d, static_cast<int32_t>(0xFFFFFFFC));
    emit(Inst::kIdAdd, state_mem(&R4300::Count(), 4), x86::r10d);
    bind(j);
}

void emit_j_idle()
{
#ifdef INTERPRET_J_IDLE
    emit_interpreter_call((uintptr_t)R4300::J_IDLE, 1);
#else
    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::J_IDLE, 1);
        return;
    }

    emit_idle_count_advance();
    emit_j();
#endif
}

static std::optional<asmjit::Label> emit_shadow_push(uint32_t return_pc)
{
    // Only the caller's own block can link this continuation through its normal guest jump table.
    if (return_pc >= g_recomp.dst_block->end) return {};

    const auto stub = code_label();
    const auto base = reinterpret_cast<uintptr_t>(g_codegeni.shadow_returns.data());
    emit(Inst::kIdMov, x86::r8d, state_mem(&g_codegeni.shadow_return_top, 4));
    // When full, overwrite the oldest entry and start tracking depth again from there.
    emit(Inst::kIdAnd, x86::r8d, shadow_return_capacity * sizeof(ShadowReturn) - 1);
    emit(Inst::kIdLea, x86::r9, x86::ptr(stub));
    emit(Inst::kIdMov, indexed_mem(base + offsetof(ShadowReturn, guest_pc), R8, 4), return_pc);
    emit(Inst::kIdMov, indexed_mem(base + offsetof(ShadowReturn, stub), R8, 8), x86::r9);
    emit(Inst::kIdAdd, x86::r8d, sizeof(ShadowReturn));
    emit(Inst::kIdMov, state_mem(&g_codegeni.shadow_return_top, 4), x86::r8d);
    return stub;
}

void emit_jal()
{
#ifdef INTERPRET_JAL
    emit_interpreter_call((uintptr_t)R4300::JAL, 1);
#else
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JAL, 1);
        return;
    }

    emit_delay_slot();

    const uint32_t return_pc = g_recomp.dst->addr + 4;
    mov_m64_imm64(&R4300::g_state.reg[31], static_cast<int32_t>(return_pc));

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    emit_check_interrupt_out(naddr);
    const auto stub = emit_shadow_push(return_pc);
    jmp(naddr);
    if (stub)
    {
        bind(*stub);
        jmp(return_pc);
    }
#endif
}

void emit_jal_out()
{
#ifdef INTERPRET_JAL_OUT
    emit_interpreter_call((uintptr_t)R4300::JAL_OUT, 1);
#else
    uint32_t naddr;

    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JAL_OUT, 1);
        return;
    }

    emit_delay_slot();

    const uint32_t return_pc = g_recomp.dst->addr + 4;
    mov_m64_imm64(&R4300::g_state.reg[31], static_cast<int32_t>(return_pc));

    naddr = ((g_recomp.dst - 1)->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);

    const auto stub = emit_shadow_push(return_pc);
    emit_jump_out_to(naddr);
    if (stub)
    {
        const auto continuation = code_label();
        emit_short(Inst::kIdJmp, continuation);
        bind(*stub);
        jmp(return_pc);
        bind(continuation);
    }
#endif
}

void emit_jal_idle()
{
#ifdef INTERPRET_JAL_IDLE
    emit_interpreter_call((uintptr_t)R4300::JAL_IDLE, 1);
#else
    if (!can_compile_jump())
    {
        emit_interpreter_call((uintptr_t)R4300::JAL_IDLE, 1);
        return;
    }

    emit_idle_count_advance();
    emit_jal();
#endif
}

static void emit_equality_flags()
{
    auto *rs = g_recomp.dst->f.i.rs;
    auto *rt = g_recomp.dst->f.i.rt;
    if (rs == rt)
    {
        emit(Inst::kIdCmp, x86::eax, x86::eax);
    }
    else if (rs == R4300::g_state.reg || rt == R4300::g_state.reg)
    {
        const auto host = allocate_register(rs == R4300::g_state.reg ? rt : rs);
        emit(Inst::kIdTest, gpq(host), gpq(host));
    }
    else
    {
        const auto lhs = allocate_register(rs);
        const auto rhs = allocate_register(rt);
        emit(Inst::kIdCmp, gpq(lhs), gpq(rhs));
    }
}

void emit_beq_test()
{
    emit_equality_flags();
    set_reg8_cc(branch_result_reg, X64Condition::Equal);
}

static void emit_compare_destination(uint32_t taken, uint32_t fallthrough)
{
    if (static_cast<uint8_t>(taken) != static_cast<uint8_t>(fallthrough))
        emit(Inst::kIdCmp, x86::r12b, static_cast<uint8_t>(taken));
    else
        emit(Inst::kIdCmp, x86::r12d, taken);
}

static void emit_selected_exit(uint32_t taken, uint32_t fallthrough)
{
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), x86::r12d);
    emit(Inst::kIdCmp, x86::eax, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto slow = code_label();
    emit(Inst::kIdJae, slow);
    {
        const SlowPath path{slow};
        emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), x86::r12d);
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
        call_reg64(EAX);
    }
    if (taken != fallthrough)
    {
        emit_compare_destination(taken, fallthrough);
        je_near(taken);
    }
    jmp(fallthrough);
}

static void emit_loop_call_sync_before()
{
    if (!g_codegeni.loop_countdown_addr) return;
    emit(Inst::kIdMov, x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdSub, x86::r10d, x86::r12d);
    emit(Inst::kIdMov, state_mem(&R4300::Count(), 4), x86::r10d);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), g_codegeni.loop_countdown_addr);
    if (g_codegeni.loop_countdown_in_delay_slot) emit(Inst::kIdMov, state_mem(&R4300::g_state.delay_slot, 1), 1);
}

static void emit_loop_call_sync_after()
{
    if (!g_codegeni.loop_countdown_addr) return;
    if (g_codegeni.loop_countdown_in_delay_slot) emit(Inst::kIdMov, state_mem(&R4300::g_state.delay_slot, 1), 0);
    // Clamp remaining cycles to 0 if the call scheduled an interrupt at or before Count().
    emit(Inst::kIdXor, x86::r10d, x86::r10d);
    emit(Inst::kIdMov, x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdSub, x86::r12d, state_mem(&R4300::Count(), 4));
    emit(Inst::kIdCmovbe, x86::r12d, x86::r10d);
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
    if (!g_codegeni.block_source || !g_recomp.dst_block || !active_assembler()) return false;
    if (g_ctx.tl_active && g_ctx.tl_active()) return false;
    if (branch_idx <= taken_idx || branch_idx - taken_idx > 20) return false;
    // Check body instructions [taken_idx, branch_idx) and the delay slot at branch_idx + 1.
    for (int32_t i = taken_idx; i < branch_idx; ++i)
    {
        if (!is_loop_fast_safe_opcode(R4300::identify_opcode(static_cast<uint32_t>(g_codegeni.block_source[i]))))
            return false;
    }
    const auto ds_op = R4300::identify_opcode(static_cast<uint32_t>(g_codegeni.block_source[branch_idx + 1]));
    return is_loop_fast_safe_opcode(ds_op);
}

static void emit_local_branch_flags(LocalBranchKind kind, asmjit::InstId &j_taken, asmjit::InstId &j_not_taken,
    asmjit::InstId &cmov_taken, asmjit::InstId &cmov_not_taken);

static void emit_loop_exit_with_countdown(R4300::precomp_instr *branch, LocalBranchKind kind, bool likely, bool nop,
    bool annul, uint32_t taken, uint32_t fallthrough, int32_t taken_idx, int32_t branch_idx, uint32_t offset,
    const CacheStateSnapshot &entry_snap)
{
    auto *const block = g_recomp.dst_block;
    auto *const saved_dst = g_recomp.dst;
    const uint32_t saved_src = g_recomp.src;
    const uint32_t branch_word = static_cast<uint32_t>(g_codegeni.block_source[branch_idx]);
    const uint32_t body_delta = (fallthrough - taken) >> 1;
    const uint32_t exit_delta = annul ? ((branch->addr - taken) >> 1) : body_delta;

    // First iteration uses the normal Count/last_addr update and interrupt check.
    emit_count_from(x86::r8d);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), x86::r12d);
    emit(Inst::kIdCmp, x86::r8d, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto interrupt = code_label();
    emit(Inst::kIdJae, interrupt);
    {
        const SlowPath path{interrupt};
        const auto deliver = code_label();
        if (annul)
        {
            emit_compare_destination(taken, fallthrough);
            emit(Inst::kIdJne, deliver);
        }
        write_back_registers_for_call();
        if (annul) bind(deliver);
        emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), x86::r12d);
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
        call_reg64(EAX);
        reload_registers_after_call();
        emit(Inst::kIdMov, x86::r8d, state_mem(&R4300::Count(), 4));
    }

    const auto fallthrough_label = code_label();
    const auto fallthrough_jmp = code_label();
    const auto loop_slow_taken = code_label();
    const auto loop_fast = code_label();

    emit_compare_destination(taken, fallthrough);
    emit(Inst::kIdJne, fallthrough_label);
    emit(Inst::kIdMov, x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdSub, x86::r12d, x86::r8d);
    emit(Inst::kIdJa, loop_fast);
    emit(Inst::kIdJmp, loop_slow_taken);

    bind(fallthrough_label);
    if (annul) discard_loop_registers();
    free_all_registers();
    bind(fallthrough_jmp);
    jmp(fallthrough);

    bind(loop_slow_taken);
    jmp_loop_body(offset);

    // Emit the cloned fast loop body with R12 holding remaining cycles until next_interrupt.
    // All metadata writes are suppressed so the original block's reg_cache_infos stay untouched.
    check_asmjit(active_assembler()->align(asmjit::AlignMode::kCode, 16));
    bind(loop_fast);

    const auto saved_snap = save_cache_state();
    // Date entry values before the body, so the allocator can't mistake them for operands of the current instruction.
    auto loop_snap = entry_snap;
    auto *const before_loop = block->block + taken_idx - 1;
    for (auto *&access : loop_snap.last_access)
        if (access) access = before_loop;
    for (auto *&access : loop_snap.xmm_last_access)
        if (access) access = before_loop;
    restore_cache_state(loop_snap);
    set_cache_metadata_suppressed(true);
    g_codegeni.loop_countdown_addr = taken;
    g_codegeni.loop_countdown_in_delay_slot = false;

    for (int32_t i = taken_idx; i < branch_idx; ++i)
    {
        g_recomp.dst = &block->block[i];
        g_recomp.src = static_cast<uint32_t>(g_codegeni.block_source[i]);
        begin_instruction_cop1_state();
        emit_instruction(R4300::decode_instruction(*g_recomp.dst, g_recomp.src));
    }

    g_recomp.dst = branch;
    g_recomp.src = branch_word;
    begin_instruction_cop1_state();
    asmjit::InstId j_taken{};
    asmjit::InstId j_not_taken{};
    asmjit::InstId cmov_taken{};
    asmjit::InstId cmov_not_taken{};
    emit_local_branch_flags(kind, j_taken, j_not_taken, cmov_taken, cmov_not_taken);

    const auto exit_fast = code_label();
    emit(j_not_taken, exit_fast);

    const auto pre_delay_snap = save_cache_state();
    if (!nop)
    {
        g_recomp.dst = &block->block[branch_idx + 1];
        g_recomp.src = static_cast<uint32_t>(g_codegeni.block_source[branch_idx + 1]);
        g_codegeni.loop_countdown_in_delay_slot = true;
        begin_instruction_cop1_state();
        emit_instruction(R4300::decode_instruction(*g_recomp.dst, g_recomp.src));
        g_codegeni.loop_countdown_in_delay_slot = false;
    }

    const auto interrupt_sync = code_label();
    const bool exact_match = can_match_cache_state(entry_snap);
    if (exact_match)
    {
        emit_match_cache_state_spills(entry_snap);
        emit(Inst::kIdSub, x86::r12d, static_cast<int32_t>(body_delta));
        emit(Inst::kIdJa, loop_fast);
        emit(Inst::kIdJmp, interrupt_sync);
    }
    else
    {
        // The original loop body expects its entry mapping, so reload it from the written-back values.
        write_back_registers_for_call();
        restore_cache_state(entry_snap);
        reload_registers_after_call();
        emit(Inst::kIdSub, x86::r12d, static_cast<int32_t>(body_delta));
        emit(Inst::kIdMov, x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
        emit(Inst::kIdSub, x86::r10d, x86::r12d);
        emit(Inst::kIdMov, state_mem(&R4300::Count(), 4), x86::r10d);
        emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), taken);
        emit(Inst::kIdJbe, interrupt_sync);
        emit(Inst::kIdJmp, loop_slow_taken);
    }

    {
        const SlowPath path{interrupt_sync};
        if (exact_match)
        {
            emit(Inst::kIdMov, x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
            emit(Inst::kIdSub, x86::r10d, x86::r12d);
            emit(Inst::kIdMov, state_mem(&R4300::Count(), 4), x86::r10d);
            emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), taken);
            write_back_registers_for_call();
        }
        emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), taken);
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
        call_reg64(EAX);
        reload_registers_after_call();
        emit(Inst::kIdMov, x86::r12d, state_mem(&R4300::g_state.next_interrupt, 4));
        emit(Inst::kIdSub, x86::r12d, state_mem(&R4300::Count(), 4));
        if (exact_match)
            emit(Inst::kIdJa, loop_fast);
        else
            emit(Inst::kIdJa, loop_slow_taken);
        emit(Inst::kIdJmp, loop_slow_taken);
    }

    // Exit path stays in .text so any delay-slot memory instruction can emit its own SlowPath.
    bind(exit_fast);
    restore_cache_state(pre_delay_snap);
    if (!likely && !nop)
    {
        g_recomp.dst = &block->block[branch_idx + 1];
        g_recomp.src = static_cast<uint32_t>(g_codegeni.block_source[branch_idx + 1]);
        g_codegeni.loop_countdown_in_delay_slot = true;
        begin_instruction_cop1_state();
        emit_instruction(R4300::decode_instruction(*g_recomp.dst, g_recomp.src));
        g_codegeni.loop_countdown_in_delay_slot = false;
    }
    write_back_registers_for_call();
    emit(Inst::kIdMov, x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    emit(Inst::kIdSub, x86::r10d, x86::r12d);
    if (exit_delta) emit(Inst::kIdAdd, x86::r10d, static_cast<int32_t>(exit_delta));
    emit(Inst::kIdMov, state_mem(&R4300::Count(), 4), x86::r10d);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), fallthrough);
    emit(Inst::kIdCmp, x86::r10d, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto exit_interrupt = code_label();
    emit(Inst::kIdJae, exit_interrupt);
    {
        const SlowPath path{exit_interrupt};
        emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), fallthrough);
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
        call_reg64(EAX);
    }
    emit(Inst::kIdJmp, fallthrough_jmp);

    g_codegeni.loop_countdown_addr = 0;
    g_codegeni.loop_countdown_in_delay_slot = false;
    set_cache_metadata_suppressed(false);
    g_recomp.dst = saved_dst;
    g_recomp.src = saved_src;
    restore_cache_state(saved_snap);
}

static void emit_loop_exit(uint32_t taken, uint32_t fallthrough, uint32_t offset, bool annul)
{
    // Count in scratch R8 so even EAX can carry a guest value around the loop.
    emit_count_from(x86::r8d);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), x86::r12d);
    emit(Inst::kIdCmp, x86::r8d, state_mem(&R4300::g_state.next_interrupt, 4));
    const auto interrupt = code_label();
    emit(Inst::kIdJae, interrupt);
    {
        const SlowPath path{interrupt};
        // An annulled slot already wrote back the pre-slot state.
        const auto deliver = code_label();
        if (annul)
        {
            emit_compare_destination(taken, fallthrough);
            emit(Inst::kIdJne, deliver);
        }
        write_back_registers_for_call();
        if (annul) bind(deliver);
        emit(Inst::kIdMov, state_mem(&g_codegeni.fake_instr.addr, 4), x86::r12d);
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&g_codegeni.fake_instr));
        mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(Interrupt::gen_interrupt));
        call_reg64(EAX);
        reload_registers_after_call();
    }
    emit_compare_destination(taken, fallthrough);
    je_loop_body(offset);
    // Only fallthrough reaches here. Likely branches already spilled before annulling.
    if (annul) discard_loop_registers();
    free_all_registers();
    jmp(fallthrough);
}

static void emit_coalesced_exit(uint32_t taken_addr, uint32_t fallthrough_addr, asmjit::InstId skip_taken)
{
    const auto &run = *g_codegeni.active_run;
    const uint32_t delta = (fallthrough_addr - run.start_addr) >> 1;
    const auto not_taken = code_label();
    emit_short(skip_taken, not_taken);
    emit(Inst::kIdAdd, state_mem(&R4300::Count(), 4), static_cast<int32_t>(delta));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), taken_addr);
    jmp(taken_addr);

    bind(not_taken);
    if (g_recomp.dst->addr == run.last_branch_delay_addr)
    {
        emit(Inst::kIdAdd, state_mem(&R4300::Count(), 4), static_cast<int32_t>(delta));
        emit(Inst::kIdMov, state_mem(&R4300::g_state.last_addr, 4), fallthrough_addr);
    }
    // Always skip BlockCache.cpp's standalone re-emission of the delay slot at i + 1.
    jmp(fallthrough_addr);
}

static void emit_local_branch_flags(LocalBranchKind kind, asmjit::InstId &j_taken, asmjit::InstId &j_not_taken,
    asmjit::InstId &cmov_taken, asmjit::InstId &cmov_not_taken)
{
    using enum LocalBranchKind;
    switch (kind)
    {
    case Eq:
        emit_equality_flags();
        j_taken = Inst::kIdJe;
        j_not_taken = Inst::kIdJne;
        cmov_taken = Inst::kIdCmove;
        cmov_not_taken = Inst::kIdCmovne;
        return;
    case Ne:
        emit_equality_flags();
        j_taken = Inst::kIdJne;
        j_not_taken = Inst::kIdJe;
        cmov_taken = Inst::kIdCmovne;
        cmov_not_taken = Inst::kIdCmove;
        return;
    case LtZero:
    case GeZero:
    case LeZero:
    case GtZero: {
        auto *rs = g_recomp.dst->f.i.rs;
        if (rs == R4300::g_state.reg)
        {
            emit(Inst::kIdCmp, x86::eax, x86::eax); // ZF=1, SF=0, OF=0
        }
        else
        {
            const auto host = allocate_register(rs);
            emit(Inst::kIdTest, gpq(host), gpq(host));
        }
        if (kind == LtZero)
        {
            j_taken = Inst::kIdJl;
            j_not_taken = Inst::kIdJge;
            cmov_taken = Inst::kIdCmovl;
            cmov_not_taken = Inst::kIdCmovge;
        }
        else if (kind == GeZero)
        {
            j_taken = Inst::kIdJge;
            j_not_taken = Inst::kIdJl;
            cmov_taken = Inst::kIdCmovge;
            cmov_not_taken = Inst::kIdCmovl;
        }
        else if (kind == LeZero)
        {
            j_taken = Inst::kIdJle;
            j_not_taken = Inst::kIdJg;
            cmov_taken = Inst::kIdCmovle;
            cmov_not_taken = Inst::kIdCmovg;
        }
        else
        {
            j_taken = Inst::kIdJg;
            j_not_taken = Inst::kIdJle;
            cmov_taken = Inst::kIdCmovg;
            cmov_not_taken = Inst::kIdCmovle;
        }
        return;
    }
    case Bc1f:
        emit_check_cop1_unusable();
        emit(Inst::kIdTest, state_mem(&R4300::g_state.FCR31, 4), 0x800000);
        j_taken = Inst::kIdJe;
        j_not_taken = Inst::kIdJne;
        cmov_taken = Inst::kIdCmove;
        cmov_not_taken = Inst::kIdCmovne;
        return;
    case Bc1t:
        emit_check_cop1_unusable();
        emit(Inst::kIdTest, state_mem(&R4300::g_state.FCR31, 4), 0x800000);
        j_taken = Inst::kIdJne;
        j_not_taken = Inst::kIdJe;
        cmov_taken = Inst::kIdCmovne;
        cmov_not_taken = Inst::kIdCmove;
        return;
    }
}

void emit_local_branch(LocalBranchKind kind, bool likely)
{
    auto *branch = g_recomp.dst;
    const uint32_t taken = branch->addr + 4 + branch->f.i.immediate * 4;
    const uint32_t fallthrough = branch->addr + 8;
    const bool nop = delay_slot_is_nop();
    asmjit::InstId j_taken{};
    asmjit::InstId j_not_taken{};
    asmjit::InstId cmov_taken{};
    asmjit::InstId cmov_not_taken{};
    emit_local_branch_flags(kind, j_taken, j_not_taken, cmov_taken, cmov_not_taken);
    if (g_codegeni.active_run)
    {
        if (nop)
        {
            // Coalesced NOP slots only emit flag-preserving register stores.
            emit_delay_slot();
            emit_coalesced_exit(taken, fallthrough, j_not_taken);
        }
        else
        {
            X64Condition cc = X64Condition::Equal;
            switch (kind)
            {
            case LocalBranchKind::Eq:
            case LocalBranchKind::Bc1f:
                cc = X64Condition::Equal;
                break;
            case LocalBranchKind::Ne:
            case LocalBranchKind::Bc1t:
                cc = X64Condition::NotEqual;
                break;
            case LocalBranchKind::LtZero:
                cc = X64Condition::Less;
                break;
            case LocalBranchKind::GeZero:
                cc = X64Condition::GreaterEqual;
                break;
            case LocalBranchKind::LeZero:
                cc = X64Condition::LessEqual;
                break;
            case LocalBranchKind::GtZero:
                cc = X64Condition::Greater;
                break;
            }
            set_reg8_cc(branch_result_reg, cc);
            emit_delay_slot();
            emit_branch_test();
        }
        return;
    }

    const bool annul = likely && !nop;

    const auto join = code_label();
    // Select the guest PC while the comparison flags are live. R12 survives
    // register allocation and helper calls made by the delay slot.
    emit(Inst::kIdMov, x86::r12d, fallthrough);
    if (annul)
    {
        const auto execute = code_label();
        emit(j_taken, execute);
        write_back_registers_for_call();
        emit(Inst::kIdMov, x86::r8d, branch->addr);
        emit(Inst::kIdJmp, join);
        bind(execute);
        emit(Inst::kIdMov, x86::r12d, taken);
    }
    else
    {
        const auto displacement = static_cast<int32_t>(taken - fallthrough);
        if (displacement >= -128 && displacement <= 127)
            lea_reg32_reg32_imm32(R8, R12, displacement);
        else
            emit(Inst::kIdMov, x86::r8d, taken);
        emit(cmov_taken, x86::r12d, x86::r8d);
        if (likely)
        {
            emit(Inst::kIdMov, x86::r8d, fallthrough);
            lea_reg32_reg32_imm32(R9, R8, -8);
            emit(cmov_not_taken, x86::r8d, x86::r9d);
        }
    }

    if (!nop) emit(Inst::kIdMov, state_mem(&R4300::g_state.delay_slot, 1), 1);
    compile_delay_slot();
    if (!nop) emit(Inst::kIdMov, state_mem(&R4300::g_state.delay_slot, 1), 0);

    if (taken < branch->addr && taken >= g_recomp.dst_block->start && !is_coalesced_interior_instruction(taken))
    {
        const auto taken_idx = static_cast<int32_t>((taken - g_recomp.dst_block->start) / 4);
        const auto branch_idx = static_cast<int32_t>((branch->addr - g_recomp.dst_block->start) / 4);
        auto &target = g_recomp.dst_block->block[taken_idx];
        if (prepare_loop_link(target))
        {
            if (!likely || annul) emit(Inst::kIdMov, x86::r8d, fallthrough);
            if (annul) bind(join);
            if (can_emit_fast_countdown_loop(taken_idx, branch_idx))
            {
                const auto entry_snap = save_cache_state();
                emit_loop_exit_with_countdown(branch, kind, likely, nop, annul, taken, fallthrough, taken_idx,
                    branch_idx, target.local_addr, entry_snap);
            }
            else
            {
                emit_loop_exit(taken, fallthrough, target.local_addr, annul);
            }
            return;
        }
    }

    free_all_registers();
    if (likely)
    {
        if (annul)
        {
            emit(Inst::kIdMov, x86::r8d, fallthrough);
            bind(join);
        }
        mov_reg32_reg32(EAX, R8);
        emit_count_from(x86::eax);
    }
    else
        emit_update_count(fallthrough);
    emit_selected_exit(taken, fallthrough);
}

void emit_branch_test()
{
    const uint32_t taken_addr = g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4;
    const uint32_t fallthrough_addr = g_recomp.dst->addr + 4;
    if (g_codegeni.active_run)
    {
        emit(Inst::kIdTest, gpb(branch_result_reg), gpb(branch_result_reg));
        emit_coalesced_exit(taken_addr, fallthrough_addr, Inst::kIdJe);
        return;
    }

    emit(Inst::kIdTest, gpb(branch_result_reg), gpb(branch_result_reg));
    emit(Inst::kIdMov, x86::r12d, fallthrough_addr);
    emit(Inst::kIdMov, x86::edx, taken_addr);
    emit(Inst::kIdCmovne, x86::r12d, x86::edx);
    emit_selected_exit(taken_addr, fallthrough_addr);
}

void emit_branch_test_out()
{
    emit(Inst::kIdTest, gpb(branch_result_reg), gpb(branch_result_reg));
    const auto skip = code_label();
    emit(Inst::kIdJe, skip);
    emit_jump_out_to(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    bind(skip);
    emit_check_interrupt_out(g_recomp.dst->addr + 4);
    jmp(g_recomp.dst->addr + 4);
}

void emit_branch_test_idle()
{
    emit(Inst::kIdTest, gpb(branch_result_reg), gpb(branch_result_reg));
    const auto skip = code_label();
    emit_short(Inst::kIdJe, skip);

    emit_idle_count_advance();

    bind(skip);
}

void emit_bne_test()
{
    emit_equality_flags();
    set_reg8_cc(branch_result_reg, X64Condition::NotEqual);
}

static void emit_compare_zero(X64Condition condition)
{
    const auto host = allocate_register(g_recomp.dst->f.i.rs);
    emit(Inst::kIdTest, gpq(host), gpq(host));
    set_reg8_cc(branch_result_reg, condition);
}

void emit_blez_test()
{
    emit_compare_zero(X64Condition::LessEqual);
}

void emit_bgtz_test()
{
    emit_compare_zero(X64Condition::Greater);
}

static void emit_add_imm32()
{
    const auto imm = g_recomp.dst->f.i.immediate;
    const auto result = g_recomp.dst->f.i.rt;
    if (result == R4300::g_state.reg) return;
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(allocate_register_w(result), imm);
        return;
    }

    const auto rs = allocate_register(g_recomp.dst->f.i.rs);
    const auto rt = allocate_register_w(result);
    if (!imm)
    {
        emit(Inst::kIdMovsxd, gpq(rt), gpd(rs));
        return;
    }
    if (rt == rs)
        emit(Inst::kIdAdd, gpd(rt), static_cast<int32_t>(imm));
    else
        lea_reg32_reg32_imm32(rt, rs, imm);
    emit(Inst::kIdMovsxd, gpq(rt), gpd(rt));
}

void emit_addi()
{
#ifdef INTERPRET_ADDI
    emit_interpreter_call((uintptr_t)R4300::ADDI, 0);
#else
    emit_add_imm32();
#endif
}

void emit_addiu()
{
#ifdef INTERPRET_ADDIU
    emit_interpreter_call((uintptr_t)R4300::ADDIU, 0);
#else
    emit_add_imm32();
#endif
}

static void emit_slt_imm(X64Condition condition)
{
    auto *rs = g_recomp.dst->f.i.rs;
    const auto result = g_recomp.dst->f.i.rt;
    const int32_t imm = g_recomp.dst->f.i.immediate;
    if (rs == R4300::g_state.reg)
    {
        const bool less = condition == X64Condition::Less ? (0 < imm) : (0u < static_cast<uint32_t>(imm));
        mov_reg64_imm32(allocate_register_w(result), less ? 1 : 0);
        return;
    }

    const auto rs_reg = allocate_register(rs);
    const auto rt_reg = allocate_register_w(result);
    cmp_reg64_imm32(rs_reg, imm);
    set_reg32_cc(rt_reg, condition);
}

void emit_slti()
{
#ifdef INTERPRET_SLTI
    emit_interpreter_call((uintptr_t)R4300::SLTI, 0);
#else
    emit_slt_imm(X64Condition::Less);
#endif
}

void emit_sltiu()
{
#ifdef INTERPRET_SLTIU
    emit_interpreter_call((uintptr_t)R4300::SLTIU, 0);
#else
    emit_slt_imm(X64Condition::Below);
#endif
}

void emit_andi()
{
#ifdef INTERPRET_ANDI
    emit_interpreter_call((uintptr_t)R4300::ANDI, 0);
#else
    const auto result = g_recomp.dst->f.i.rt;
    const auto imm = static_cast<uint16_t>(g_recomp.dst->f.i.immediate);
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg || !imm)
    {
        const auto rt = allocate_register_w(result);
        emit(Inst::kIdXor, gpd(rt), gpd(rt));
        return;
    }

    const auto rs = allocate_register(g_recomp.dst->f.i.rs);
    const auto rt = allocate_register_w(result);
    mov_reg32_reg32(rt, rs);
    emit(Inst::kIdAnd, gpd(rt), static_cast<int32_t>(imm));
#endif
}

static void emit_add_imm64()
{
    const auto imm = g_recomp.dst->f.i.immediate;
    const auto result = g_recomp.dst->f.i.rt;
    if (g_recomp.dst->f.i.rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(allocate_register_w(result), imm);
        return;
    }

    const auto src = allocate_register(g_recomp.dst->f.i.rs);
    const auto rt = allocate_register_w(result);
    if (!imm)
        mov_reg64_reg64(rt, src);
    else if (rt == src)
        add_reg64_imm32(rt, imm);
    else
        emit(Inst::kIdLea, gpq(rt), x86::ptr(gpq(src), imm, 0));
}

static void emit_bitwise_imm(uint16_t imm, void (*emit64)(int32_t, int32_t))
{
    auto *rs = g_recomp.dst->f.i.rs;
    const auto result = g_recomp.dst->f.i.rt;
    if (rs == R4300::g_state.reg)
    {
        mov_reg64_imm32(allocate_register_w(result), imm);
        return;
    }

    const auto src = allocate_register(rs);
    const auto rt = allocate_register_w(result);
    mov_reg64_reg64(rt, src);
    if (imm) emit64(rt, imm);
}

void emit_ori()
{
#ifdef INTERPRET_ORI
    emit_interpreter_call((uintptr_t)R4300::ORI, 0);
#else
    emit_bitwise_imm(static_cast<uint16_t>(g_recomp.dst->f.i.immediate), or_reg64_imm32);
#endif
}

void emit_xori()
{
#ifdef INTERPRET_XORI
    emit_interpreter_call((uintptr_t)R4300::XORI, 0);
#else
    emit_bitwise_imm(static_cast<uint16_t>(g_recomp.dst->f.i.immediate), xor_reg64_imm32);
#endif
}

void emit_lui()
{
#ifdef INTERPRET_LUI
    emit_interpreter_call((uintptr_t)R4300::LUI, 0);
#else
    const auto rt = allocate_register_w(g_recomp.dst->f.i.rt);
    mov_reg64_imm32(rt, static_cast<int32_t>(static_cast<uint32_t>(g_recomp.dst->f.i.immediate) << 16));
#endif
}

void emit_likely_branch_test()
{
    emit(Inst::kIdTest, gpb(branch_result_reg), gpb(branch_result_reg));
    const auto skip = code_label();
    emit(Inst::kIdJe, skip);
    emit_delay_slot();
    emit_check_interrupt_out(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);
    jmp(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    bind(skip);
    emit_update_count(g_recomp.dst->addr - 4);
    emit_check_interrupt_out(g_recomp.dst->addr + 4);
    jmp(g_recomp.dst->addr + 4);
}

void emit_likely_branch_test_out()
{
    emit(Inst::kIdTest, gpb(branch_result_reg), gpb(branch_result_reg));
    const auto skip = code_label();
    emit(Inst::kIdJe, skip);
    emit_delay_slot();
    emit_jump_out_to(g_recomp.dst->addr + (g_recomp.dst - 1)->f.i.immediate * 4);

    bind(skip);
    emit_update_count(g_recomp.dst->addr - 4);
    emit_check_interrupt_out(g_recomp.dst->addr + 4);
    jmp(g_recomp.dst->addr + 4);
}

void emit_daddi()
{
#ifdef INTERPRET_DADDI
    emit_interpreter_call((uintptr_t)R4300::DADDI, 0);
#else
    if (g_recomp.dst->f.i.rt == R4300::g_state.reg) return;
    emit_add_imm64();
#endif
}

void emit_daddiu()
{
#ifdef INTERPRET_DADDIU
    emit_interpreter_call((uintptr_t)R4300::DADDIU, 0);
#else
    emit_add_imm64();
#endif
}

// R8 holds the guest address. R9 holds the handler pointer on the table path.
static void emit_rdram_test(const MemoryHandlers &handlers)
{
    if (R4300::g_state.fast_memory)
    {
        lea_reg32_reg32_imm32(R9, R8, INT32_MIN);
        test_reg32_imm32(R9, 0xDF800000);
    }
    else
    {
        emit_memory_handler_lookup(handlers.table);
        mov_reg64_imm64(R10, reinterpret_cast<uintptr_t>(handlers.rdram));
        emit(Inst::kIdCmp, x86::r9, x86::r10);
    }
}

static void emit_rdram_offset()
{
    if (!R4300::g_state.fast_memory)
    {
        mov_reg32_reg32(R9, R8);
        emit(Inst::kIdAnd, x86::r9d, static_cast<int32_t>(0x7FFFFF));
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
    call_reg64(R9);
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
    emit_loop_call_sync_before();
    mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(g_recomp.dst));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::r8d);
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(is_store ? raise_address_error_store : raise_address_error_load));
    call_reg64(EAX);
    reload_registers_after_call();
    emit_loop_call_sync_after();
}

static void emit_alignment_check(uint8_t align_mask, bool is_store)
{
    if (!align_mask) return;
    emit(Inst::kIdTest, x86::r8b, align_mask);
    const auto addr_err = code_label();
    emit(Inst::kIdJne, addr_err);
    const SlowPath path{addr_err};
    emit_address_error_slow_path(is_store);
}

// Fast-memory path computes r9d = base + disp - 0x80000000 and tests range + alignment in one branch.
// On miss, the slow path recovers the guest address into r8d and splits alignment vs. non-RDRAM.
static void emit_memory_check(const MemoryHandlers &handlers, int32_t base, int16_t disp, MemorySize size,
    bool is_store, const asmjit::Label &slow)
{
    const uint8_t align_mask = alignment_mask_for(size);
    if (R4300::g_state.fast_memory)
    {
        const int32_t adjusted_disp =
            static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(disp)) - 0x80000000u);
        emit(Inst::kIdLea, x86::r9d, x86::ptr(gpq(base), adjusted_disp));
        // Fast path accepts KSEG0 RDRAM only (0x80000000..0x807FFFFF), so bit 29 is already clear.
        test_reg32_imm32(R9, 0xFF800000u | align_mask);
        emit(Inst::kIdJne, slow);
    }
    else
    {
        lea_reg32_reg32_imm32(R8, base, disp);
        emit_alignment_check(align_mask, is_store);
        emit_rdram_test(handlers);
        emit(Inst::kIdJne, slow);
    }
}

static void emit_slow_memory_prelude(
    MemorySize size, bool is_store, const asmjit::Label &continuation, asmjit::Label &addr_err, bool &has_addr_err)
{
    has_addr_err = false;
    if (!R4300::g_state.fast_memory) return;
    lea_reg32_reg32_imm32(R8, R9, INT32_MIN);
    const uint8_t align_mask = alignment_mask_for(size);
    if (align_mask)
    {
        emit(Inst::kIdTest, x86::r8b, align_mask);
        addr_err = code_label();
        emit(Inst::kIdJne, addr_err);
        has_addr_err = true;
    }
    (void)continuation;
}

static void emit_integer_load(MemorySize size, bool sign_extend)
{
    const auto &handlers = memory_helpers().reads[std::to_underlying(size)];
    const auto target = g_recomp.dst->f.i.rt;
    const bool write_target = target != R4300::g_state.reg;
    if (size != MemorySize::Doubleword)
    {
        if (const auto *run = find_fused_mem_run(g_recomp.dst->addr))
        {
            if (g_recomp.dst->addr == run->start_addr)
                emit_fused_mem_check(*run, allocate_register(g_recomp.dst->f.i.rs));
            if (write_target)
            {
                const int32_t dst = reserve_register_w(target);
                auto delta = static_cast<uint32_t>(static_cast<int32_t>(g_recomp.dst->f.i.immediate) - run->min_disp);
                switch (size)
                {
                case MemorySize::Byte:
                    delta ^= 3u;
                    if (sign_extend)
                        emit(Inst::kIdMovsx, gpq(dst),
                            indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 1));
                    else
                        emit(Inst::kIdMovzx, gpd(dst),
                            indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 1));
                    break;
                case MemorySize::Half:
                    delta ^= 2u;
                    if (sign_extend)
                        emit(Inst::kIdMovsx, gpq(dst),
                            indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 2));
                    else
                        emit(Inst::kIdMovzx, gpd(dst),
                            indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 2));
                    break;
                case MemorySize::Word:
                    if (sign_extend)
                        emit(Inst::kIdMovsxd, gpq(dst),
                            indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 4));
                    else
                        emit(Inst::kIdMov, gpd(dst),
                            indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 4));
                    break;
                case MemorySize::Doubleword:
                    break;
                }
                commit_register_w(dst, target);
            }
            return;
        }
    }
    void *const load_dst = write_target ? static_cast<void *>(target) : static_cast<void *>(&R4300::g_state.read_temp);
    const auto base = allocate_register(g_recomp.dst->f.i.rs);
    const int32_t dst = write_target ? reserve_register_w(target) : -1;
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.i.immediate, size, false, slow);

    emit_rdram_offset();
    if (write_target)
    {
        switch (size)
        {
        case MemorySize::Byte:
            emit(Inst::kIdXor, x86::r9d, 3);
            if (sign_extend)
                emit(Inst::kIdMovsx, gpq(dst), indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 1));
            else
                emit(Inst::kIdMovzx, gpd(dst), indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 1));
            break;
        case MemorySize::Half:
            emit(Inst::kIdXor, x86::r9d, 2);
            if (sign_extend)
                emit(Inst::kIdMovsx, gpq(dst), indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 2));
            else
                emit(Inst::kIdMovzx, gpd(dst), indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 2));
            break;
        case MemorySize::Doubleword:
            emit(Inst::kIdMov, gpq(dst), indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 8));
            emit(Inst::kIdRor, gpq(dst), 32);
            break;
        case MemorySize::Word:
            if (sign_extend)
                emit(Inst::kIdMovsxd, gpq(dst), indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 4));
            else
                emit(Inst::kIdMov, gpd(dst), indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 4));
            break;
        }
    }

    {
        const SlowPath path{slow};
        asmjit::Label addr_err;
        bool has_addr_err = false;
        emit_slow_memory_prelude(size, false, path.continuation(), addr_err, has_addr_err);
        write_back_registers_for_call();
        emit_loop_call_sync_before();
        mov_m64_imm64(&R4300::g_state.PC, (uintptr_t)(g_recomp.dst + 1));
        emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::r8d);
        mov_m64_imm64(&R4300::g_state.rdword, reinterpret_cast<uintptr_t>(load_dst));
        emit_memory_handler_call(handlers);
        reload_registers_after_call(write_target ? target : nullptr);
        emit_loop_call_sync_after();

        if (write_target)
        {
            switch (size)
            {
            case MemorySize::Byte:
                if (sign_extend)
                    emit(Inst::kIdMovsx, gpq(dst), state_mem(target, 1));
                else
                    emit(Inst::kIdMovzx, gpd(dst), state_mem(target, 1));
                break;
            case MemorySize::Half:
                if (sign_extend)
                    emit(Inst::kIdMovsx, gpq(dst), state_mem(target, 2));
                else
                    emit(Inst::kIdMovzx, gpd(dst), state_mem(target, 2));
                break;
            case MemorySize::Doubleword:
                emit(Inst::kIdMov, gpq(dst), state_mem(target, 8));
                break;
            case MemorySize::Word:
                if (sign_extend)
                    emit(Inst::kIdMovsxd, gpq(dst), state_mem(target, 4));
                else
                    emit(Inst::kIdMov, gpd(dst), state_mem(target, 4));
                break;
            }
        }
        if (has_addr_err)
        {
            emit(Inst::kIdJmp, path.continuation());
            bind(addr_err);
            emit_address_error_slow_path(false);
        }
    }

    if (write_target) commit_register_w(dst, target);
}

static void emit_integer_store(MemorySize size)
{
    if (size != MemorySize::Doubleword)
    {
        if (const auto *run = find_fused_mem_run(g_recomp.dst->addr))
        {
            if (g_recomp.dst->addr == run->start_addr)
                emit_fused_mem_check(*run, allocate_register(g_recomp.dst->f.i.rs));
            const auto value = allocate_register(g_recomp.dst->f.i.rt);
            auto delta = static_cast<uint32_t>(static_cast<int32_t>(g_recomp.dst->f.i.immediate) - run->min_disp);
            switch (size)
            {
            case MemorySize::Byte:
                delta ^= 3u;
                emit(Inst::kIdMov, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 1),
                    gpb(value));
                break;
            case MemorySize::Half:
                delta ^= 2u;
                emit(Inst::kIdMov, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 2),
                    gpw(value));
                break;
            case MemorySize::Word:
                emit(Inst::kIdMov, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 4),
                    gpd(value));
                break;
            case MemorySize::Doubleword:
                break;
            }
            return;
        }
    }
    const auto &handlers = memory_helpers().writes[std::to_underlying(size)];
    const auto base = allocate_register(g_recomp.dst->f.i.rs);
    const auto value = allocate_register(g_recomp.dst->f.i.rt);
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.i.immediate, size, true, slow);

    emit_rdram_offset();
    switch (size)
    {
    case MemorySize::Byte:
        emit(Inst::kIdXor, x86::r9d, 3);
        emit(Inst::kIdMov, indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 1), gpb(value));
        break;
    case MemorySize::Half:
        emit(Inst::kIdXor, x86::r9d, 2);
        emit(Inst::kIdMov, indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 2), gpw(value));
        break;
    case MemorySize::Doubleword:
        mov_reg64_reg64(R10, value);
        emit(Inst::kIdRor, x86::r10, 32);
        emit(Inst::kIdMov, indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 8), x86::r10);
        break;
    case MemorySize::Word:
        emit(Inst::kIdMov, indexed_mem((uintptr_t)R4300::g_state.rdram, R9, 4), gpd(value));
        break;
    }

    {
        const SlowPath path{slow};
        asmjit::Label addr_err;
        bool has_addr_err = false;
        emit_slow_memory_prelude(size, true, path.continuation(), addr_err, has_addr_err);
        write_back_registers_for_call();
        emit_loop_call_sync_before();
        emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::r8d);
        switch (size)
        {
        case MemorySize::Byte:
            emit(Inst::kIdMov, state_mem(&R4300::g_state.byte, 1), gpb(value));
            break;
        case MemorySize::Half:
            emit(Inst::kIdMov, state_mem(&R4300::g_state.hword, 2), gpw(value));
            break;
        case MemorySize::Word:
            emit(Inst::kIdMov, state_mem(&R4300::g_state.word, 4), gpd(value));
            break;
        case MemorySize::Doubleword:
            emit(Inst::kIdMov, state_mem(&R4300::g_state.dword, 8), gpq(value));
            break;
        }
        mov_m64_imm64(&R4300::g_state.PC, (uintptr_t)(g_recomp.dst + 1));
        emit_memory_handler_call(handlers);
        reload_registers_after_call();
        emit_loop_call_sync_after();
        if (has_addr_err)
        {
            emit(Inst::kIdJmp, path.continuation());
            bind(addr_err);
            emit_address_error_slow_path(true);
        }
    }
}

void emit_lb()
{
#ifdef INTERPRET_LB
    emit_interpreter_call((uintptr_t)R4300::LB, 0);
#else
    emit_integer_load(MemorySize::Byte, true);
#endif
}

void emit_lh()
{
#ifdef INTERPRET_LH
    emit_interpreter_call((uintptr_t)R4300::LH, 0);
#else
    emit_integer_load(MemorySize::Half, true);
#endif
}

void emit_lw()
{
#ifdef INTERPRET_LW
    emit_interpreter_call((uintptr_t)R4300::LW, 0);
#else
    emit_integer_load(MemorySize::Word, true);
#endif
}

void emit_lbu()
{
#ifdef INTERPRET_LBU
    emit_interpreter_call((uintptr_t)R4300::LBU, 0);
#else
    emit_integer_load(MemorySize::Byte, false);
#endif
}

void emit_lhu()
{
#ifdef INTERPRET_LHU
    emit_interpreter_call((uintptr_t)R4300::LHU, 0);
#else
    emit_integer_load(MemorySize::Half, false);
#endif
}

void emit_lwu()
{
#ifdef INTERPRET_LWU
    emit_interpreter_call((uintptr_t)R4300::LWU, 0);
#else
    emit_integer_load(MemorySize::Word, false);
#endif
}

void emit_sb()
{
#ifdef INTERPRET_SB
    emit_interpreter_call((uintptr_t)R4300::SB, 0);
#else
    emit_integer_store(MemorySize::Byte);
#endif
}

void emit_sh()
{
#ifdef INTERPRET_SH
    emit_interpreter_call((uintptr_t)R4300::SH, 0);
#else
    emit_integer_store(MemorySize::Half);
#endif
}

void emit_sw()
{
#ifdef INTERPRET_SW
    emit_interpreter_call((uintptr_t)R4300::SW, 0);
#else
    emit_integer_store(MemorySize::Word);
#endif
}

void emit_jump_cop1_unusable()
{
    const auto &entry = memory_helpers().cop1_unusable;
    if (entry)
    {
        emit(Inst::kIdJmp, state_mem(&entry, 8));
        return;
    }
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(R4300::raise_cop1_unusable));
    call_reg64(EAX);
    emit(Inst::kIdUd2);
}

void emit_check_cop1_unusable()
{
    if (try_skip_cop1_check()) return;

    // CU1 lives in the high byte of the little-endian Status register.
    // Keep cached GPRs alive on the fast path; flush only if raising the exception.
    emit(Inst::kIdTest, state_mem(reinterpret_cast<const unsigned char *>(&R4300::Status()) + 3, 1),
        static_cast<uint8_t>(R4300::cop1_usable_mask >> 24));
    const auto slow = code_label();
    emit(Inst::kIdJe, slow);
    const SlowPath path{slow};

    write_back_registers_for_call();
    emit_loop_call_sync_before();
    mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(g_recomp.dst));
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(R4300::raise_cop1_unusable));
    call_reg64(EAX);
    reload_registers_after_call();
    emit_loop_call_sync_after();
}

static void emit_fp_load(bool is_double)
{
    emit_check_cop1_unusable();

    const uint8_t ft = g_recomp.dst->f.lf.ft;
    const FprWidth width = is_double ? FprWidth::Double : FprWidth::Single;
    flush_aliasing_fprs(ft, width);

    const auto size = is_double ? MemorySize::Doubleword : MemorySize::Word;
    if (!is_double)
    {
        if (const auto *run = find_fused_mem_run(g_recomp.dst->addr))
        {
            if (g_recomp.dst->addr == run->start_addr)
                emit_fused_mem_check(*run, allocate_register(&R4300::g_state.reg[g_recomp.dst->f.lf.base]));
            const int32_t dst_xmm = reserve_fpr_w(ft, width);
            const auto delta = static_cast<uintptr_t>(static_cast<int32_t>(g_recomp.dst->f.lf.offset) - run->min_disp);
            emit(Inst::kIdMovss, x86::xmm(dst_xmm),
                indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 4));
            commit_fpr_w(dst_xmm, ft, width);
            return;
        }
    }
    const auto &handlers = memory_helpers().reads[std::to_underlying(size)];
    const auto base = allocate_register(&R4300::g_state.reg[g_recomp.dst->f.lf.base]);
    const int32_t dst_xmm = reserve_fpr_w(ft, width);
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.lf.offset, size, false, slow);

    void *fpr_slot = is_double ? static_cast<void *>(&R4300::g_state.reg_cop1_double[ft])
                               : static_cast<void *>(&R4300::g_state.reg_cop1_simple[ft]);
    emit_rdram_offset();
    if (is_double)
    {
        emit(Inst::kIdMov, x86::r8, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), R9, 8));
        emit(Inst::kIdRor, x86::r8, 32);
        emit(Inst::kIdMovq, x86::xmm(dst_xmm), x86::r8);
    }
    else
    {
        emit(Inst::kIdMovss, x86::xmm(dst_xmm), indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), R9, 4));
    }

    {
        const SlowPath path{slow};
        asmjit::Label addr_err;
        bool has_addr_err = false;
        emit_slow_memory_prelude(size, false, path.continuation(), addr_err, has_addr_err);
        write_back_registers_for_call();
        emit_loop_call_sync_before();
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
        emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::r8d);
        if (is_double)
        {
            emit(Inst::kIdMov, x86::r10, state_mem(fpr_slot, 8));
            emit(Inst::kIdMov, state_mem(&R4300::g_state.rdword, 8), x86::r10);
        }
        else
        {
            mov_m64_imm64(&R4300::g_state.rdword, reinterpret_cast<uintptr_t>(&R4300::g_state.read_temp));
        }
        emit_memory_handler_call(handlers);
        reload_registers_after_call();
        emit_loop_call_sync_after();
        if (is_double)
        {
            emit(Inst::kIdMov, x86::r10, state_mem(fpr_slot, 8));
            emit(Inst::kIdMovsd, x86::xmm(dst_xmm), x86::qword_ptr(x86::r10));
        }
        else
        {
            emit(Inst::kIdMovss, x86::xmm(dst_xmm), state_mem(&R4300::g_state.read_temp, 4));
        }
        if (has_addr_err)
        {
            emit(Inst::kIdJmp, path.continuation());
            bind(addr_err);
            emit_address_error_slow_path(false);
        }
    }

    commit_fpr_w(dst_xmm, ft, width);
}

static void emit_fp_store(bool is_double)
{
    emit_check_cop1_unusable();

    const uint8_t ft = g_recomp.dst->f.lf.ft;
    const FprWidth width = is_double ? FprWidth::Double : FprWidth::Single;
    const auto size = is_double ? MemorySize::Doubleword : MemorySize::Word;
    if (!is_double)
    {
        if (const auto *run = find_fused_mem_run(g_recomp.dst->addr))
        {
            if (g_recomp.dst->addr == run->start_addr)
                emit_fused_mem_check(*run, allocate_register(&R4300::g_state.reg[g_recomp.dst->f.lf.base]));
            const int32_t src_xmm = allocate_fpr(ft, width);
            const auto delta = static_cast<uintptr_t>(static_cast<int32_t>(g_recomp.dst->f.lf.offset) - run->min_disp);
            emit(Inst::kIdMovss, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, R9, 4),
                x86::xmm(src_xmm));
            return;
        }
    }
    const auto &handlers = memory_helpers().writes[std::to_underlying(size)];
    const auto base = allocate_register(&R4300::g_state.reg[g_recomp.dst->f.lf.base]);
    const int32_t src_xmm = allocate_fpr(ft, width);
    const auto slow = code_label();
    emit_memory_check(handlers, base, g_recomp.dst->f.lf.offset, size, true, slow);

    void *fpr_slot = is_double ? static_cast<void *>(&R4300::g_state.reg_cop1_double[ft])
                               : static_cast<void *>(&R4300::g_state.reg_cop1_simple[ft]);
    emit_rdram_offset();
    if (is_double)
    {
        emit(Inst::kIdMovq, x86::r10, x86::xmm(src_xmm));
        emit(Inst::kIdRor, x86::r10, 32);
        emit(Inst::kIdMov, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), R9, 8), x86::r10);
    }
    else
    {
        emit(Inst::kIdMovss, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), R9, 4), x86::xmm(src_xmm));
    }

    {
        const SlowPath path{slow};
        asmjit::Label addr_err;
        bool has_addr_err = false;
        emit_slow_memory_prelude(size, true, path.continuation(), addr_err, has_addr_err);
        write_back_registers_for_call();
        emit_loop_call_sync_before();
        mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(g_recomp.dst + 1));
        emit(Inst::kIdMov, state_mem(&R4300::g_state.address, 4), x86::r8d);
        emit(Inst::kIdMov, x86::r10, state_mem(fpr_slot, 8));
        if (is_double)
        {
            emit(Inst::kIdMov, x86::r10, x86::qword_ptr(x86::r10));
            emit(Inst::kIdMov, state_mem(&R4300::g_state.dword, 8), x86::r10);
        }
        else
        {
            emit(Inst::kIdMov, x86::r10d, x86::dword_ptr(x86::r10));
            emit(Inst::kIdMov, state_mem(&R4300::g_state.word, 4), x86::r10d);
        }
        emit_memory_handler_call(handlers);
        reload_registers_after_call();
        emit_loop_call_sync_after();
        if (has_addr_err)
        {
            emit(Inst::kIdJmp, path.continuation());
            bind(addr_err);
            emit_address_error_slow_path(true);
        }
    }
}

void emit_lwc1()
{
#ifdef INTERPRET_LWC1
    emit_interpreter_call((uintptr_t)R4300::LWC1, 0);
#else
    emit_fp_load(false);
#endif
}

void emit_ldc1()
{
#ifdef INTERPRET_LDC1
    emit_interpreter_call((uintptr_t)R4300::LDC1, 0);
#else
    emit_fp_load(true);
#endif
}

void emit_cache()
{
}

void emit_ld()
{
#ifdef INTERPRET_LD
    emit_interpreter_call((uintptr_t)R4300::LD, 0);
#else
    emit_integer_load(MemorySize::Doubleword, false);
#endif
}

void emit_swc1()
{
#ifdef INTERPRET_SWC1
    emit_interpreter_call((uintptr_t)R4300::SWC1, 0);
#else
    emit_fp_store(false);
#endif
}

void emit_sdc1()
{
#ifdef INTERPRET_SDC1
    emit_interpreter_call((uintptr_t)R4300::SDC1, 0);
#else
    emit_fp_store(true);
#endif
}

void emit_sd()
{
#ifdef INTERPRET_SD
    emit_interpreter_call((uintptr_t)R4300::SD, 0);
#else
    emit_integer_store(MemorySize::Doubleword);
#endif
}
} // namespace Core::Dynarec
