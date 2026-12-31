/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <Core.hpp>
#include <R4300/BlockCache.hpp>
#include <R4300/R4300.hpp>

#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <R4300/x86_64/RegisterPlan.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/mman.h>
#endif

#include <array>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <tuple>
#include <utility>
#include <vector>

namespace Core::Dynarec
{
namespace
{
constexpr size_t rdram_page_size = 0x1000;
constexpr size_t rdram_page_count = sizeof(R4300::g_state.rdram) / rdram_page_size;

std::array<bool, rdram_page_count> g_rdram_protected{};
bool g_any_rdram_protected{};

bool handle_rdram_write_fault(uintptr_t fault_addr)
{
    const auto rdram_base = reinterpret_cast<uintptr_t>(R4300::g_state.rdram);
    if (fault_addr < rdram_base || fault_addr >= rdram_base + sizeof(R4300::g_state.rdram)) return false;

    const auto page_idx = static_cast<size_t>((fault_addr - rdram_base) / rdram_page_size);
    if (!g_rdram_protected[page_idx]) return false;

    auto *page_ptr = R4300::g_state.rdramb + page_idx * rdram_page_size;
#ifdef _WIN32
    DWORD old_protect{};
    if (!VirtualProtect(page_ptr, rdram_page_size, PAGE_READWRITE, &old_protect)) return false;
#else
    if (mprotect(page_ptr, rdram_page_size, PROT_READ | PROT_WRITE) != 0) return false;
#endif

    g_rdram_protected[page_idx] = false;
    const uint32_t page_offset = static_cast<uint32_t>(page_idx * rdram_page_size);
    R4300::invalidate_page((0x80000000u + page_offset) >> 12);
    R4300::invalidate_page((0xA0000000u + page_offset) >> 12);
    invalidate_jump_table();
    return true;
}

#ifdef _WIN32
LONG CALLBACK rdram_vectored_handler(PEXCEPTION_POINTERS info)
{
    const auto *record = info->ExceptionRecord;
    if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2 &&
        record->ExceptionInformation[0] == 1 &&
        handle_rdram_write_fault(static_cast<uintptr_t>(record->ExceptionInformation[1])))
        return EXCEPTION_CONTINUE_EXECUTION;

    return EXCEPTION_CONTINUE_SEARCH;
}
#else
struct sigaction g_prev_sigsegv{};

void rdram_sigsegv_handler(int sig, siginfo_t *info, void *context)
{
    if (info && handle_rdram_write_fault(reinterpret_cast<uintptr_t>(info->si_addr))) return;

    if (g_prev_sigsegv.sa_flags & SA_SIGINFO)
        g_prev_sigsegv.sa_sigaction(sig, info, context);
    else if (g_prev_sigsegv.sa_handler == SIG_DFL)
    {
        signal(sig, SIG_DFL);
        raise(sig);
    }
    else if (g_prev_sigsegv.sa_handler != SIG_IGN)
        g_prev_sigsegv.sa_handler(sig);
}
#endif

void ensure_rdram_fault_handler()
{
#ifdef _WIN32
    static bool installed{};
    if (installed) return;
#else
    // Something else can have replaced the handler since it was installed, such as Catch2, which does so for every run
    // of a test case.
    struct sigaction current{};
    if (sigaction(SIGSEGV, nullptr, &current) == 0 && (current.sa_flags & SA_SIGINFO) &&
        current.sa_sigaction == rdram_sigsegv_handler)
        return;
#endif
    if ((reinterpret_cast<uintptr_t>(R4300::g_state.rdram) & (rdram_page_size - 1)) != 0)
    {
        g_params->log_error("[Dynarec] RDRAM is not 4 KiB aligned; cannot enable write protection");
        std::abort();
    }
#ifdef _WIN32
    if (!AddVectoredExceptionHandler(1, rdram_vectored_handler))
    {
        g_params->log_error("[Dynarec] Failed to install RDRAM write-fault handler");
        std::abort();
    }
    installed = true;
#else
    struct sigaction sa{};
    sa.sa_sigaction = rdram_sigsegv_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSEGV, &sa, &g_prev_sigsegv) != 0)
    {
        g_params->log_error("[Dynarec] Failed to install RDRAM SIGSEGV handler");
        std::abort();
    }
#endif
}
} // namespace

RecompState g_recomp;
Fragment g_fragment;
DynarecState g_state;

DynarecAssemblerScope::DynarecAssemblerScope(bool active)
{
    if (active)
    {
        m_saved = g_state.assembler;
        m_code = *m_saved.inst_pointer;
    }
}

DynarecAssemblerScope::~DynarecAssemblerScope()
{
    if (!m_saved.inst_pointer) return;
    g_state.assembler = m_saved;
    *m_saved.inst_pointer = m_code;
}

static void begin_block(R4300::precomp_block &block)
{
    g_recomp.dst_block = &block;
    init_assembler();
    set_current_registers({});
    begin_asmjit_block();
}

static void select_instruction(int32_t index)
{
    g_recomp.dst = &g_fragment.instruction(index);
    g_recomp.src = static_cast<uint32_t>(g_fragment.source[index]);
}

static void emit_plan(const InstructionPlan &plan)
{
    begin_operands(plan);
    if (plan.constant && !plan.removed)
        mov_reg64_imm64(result_register(plan.operands.writes[0]), static_cast<uintptr_t>(*plan.constant));
    else if (!plan.removed)
        emit_instruction(plan.opcode);
    // Branches end with the registers of their delay slot, which has its own plan.
    if (plan.branch == BranchType::None) finish_operands();
}

void emit_planned_instruction(int32_t index)
{
    select_instruction(index);
    const auto &plan = g_fragment.plan(index);
    enter_instruction(plan);
    emit_plan(plan);
}

// Emits an instruction that the block can be entered at.
static void emit_entry(int32_t index, const InstructionPlan &plan)
{
    const auto &instruction = g_fragment.instruction(index);
    resolve_fallthrough(instruction.addr);
    select_instruction(index);
    enter_instruction(plan);
    g_fragment.code_offset(index) = static_cast<uint32_t>(current_code_length());
    begin_coalesced_instruction(static_cast<uint32_t>(instruction.addr));
    emit_plan(plan);
}

static void emit_block_end(int32_t index)
{
    auto &instruction = g_fragment.instruction(index);
    resolve_fallthrough(instruction.addr);
    flush_registers();
    g_recomp.dst = &instruction;
    g_fragment.code_offset(index) = static_cast<uint32_t>(current_code_length());
    emit_fin_block();
}

// Decodes the instructions of the current fragment.
static std::vector<R4300::InstructionOpcode> decode_fragment()
{
    const auto &block = *g_fragment.block;
    // The delay slot of the last instruction and the ones that end the block follow the end.
    const auto count = static_cast<size_t>(g_fragment.end - g_fragment.start + R4300::block_end_slots);
    g_fragment.instructions.assign(count, {});
    g_fragment.code_offsets.assign(count, 0);
    const auto start_addr = static_cast<uint32_t>(block.start) + g_fragment.start * 4;
    for (size_t i = 0; i < count; ++i) g_fragment.instructions[i].addr = start_addr + static_cast<uint32_t>(i) * 4;

    std::vector<R4300::InstructionOpcode> opcodes;
    opcodes.reserve(static_cast<size_t>(g_fragment.end - g_fragment.start));
    for (int32_t i = g_fragment.start; i < g_fragment.end; ++i)
    {
        const auto word = static_cast<uint32_t>(g_fragment.source[i]);
        opcodes.push_back(
            R4300::prepare_instruction(g_fragment.instruction(i), word, block, g_fragment.source[i + 1] == 0));
    }
    return opcodes;
}

CompileInputs compile_inputs(
    const R4300::precomp_block &block, const int32_t *source, const R4300::CompiledRange &range, int32_t end)
{
    return {
        .start = range.start,
        .end = end,
        .ends_block = range.ends_block,
        .can_leave_page = R4300::can_leave_page(block),
        .code_end = block.code_end,
        .settings = CompileSettings::current(),
        .words{source + range.start, source + end + 1},
    };
}

// Compiles one of the block's ranges, along with the rest of its function.
static void compile_range(R4300::precomp_block &block, const int32_t *source, size_t range_index,
    std::vector<int32_t> part_ends, bool restored)
{
    const auto range = block.ranges[range_index];
    const auto [start, end, ends_block] = std::tuple{range.start, part_ends.back(), range.ends_block};
    begin_block(block);
    g_fragment.block = &block;
    g_fragment.source = source;
    g_fragment.start = start;
    g_fragment.end = end;
    g_fragment.part_ends = std::move(part_ends);
    const auto opcodes = decode_fragment();
    analyze_block_coalesced_counts(source, block, start, end);
    plan_fragment(g_fragment, opcodes);

    // The registers that have to be loaded when entering the block at each instruction.
    std::vector<RegisterMap> entries(opcodes.size() + (ends_block ? R4300::block_end_slots : 0));
    // Delay slots are a part of their branch, and optimized instructions can rely on the ones in front of them. Both
    // need another copy for entering them on their own. Those are rarely used, so they get emitted after the rest of
    // the code, which also lets branches fall through to the instruction after their delay slot.
    std::vector<int32_t> standalone_copies;
    for (int32_t i = start; i < end; ++i)
    {
        const auto &plan = g_fragment.plan(i);
        // Runs already have an entry for every instruction inside of them.
        const bool needs_copy =
            (plan.inline_slot || plan.expects_constants) &&
            !is_coalesced_interior_instruction(static_cast<uint32_t>(g_fragment.instruction(i).addr));
        if (needs_copy) standalone_copies.push_back(i);
        if (plan.inline_slot) continue;
        if (!needs_copy) entries[static_cast<size_t>(i - start)] = plan.entry;
        emit_entry(i, plan);
    }

    if (ends_block)
    {
        for (int32_t i = 0; i < R4300::block_end_slots; ++i) emit_block_end(end + i);
    }
    else
    {
        emit_link_subblock(static_cast<uint32_t>(block.start) + end * 4);
    }

    for (const auto index : standalone_copies)
    {
        const auto next = static_cast<uint32_t>(g_fragment.instruction(index).addr) + 4;
        emit_entry(index, plan_standalone(g_fragment, index));
        flush_registers();
        emit_coalesced_run_entry(next);
        jmp(next);
    }
    const auto body_size = current_code_length();
    finalize_code(block, range_index, entries, restored);
    clear_block_coalesced_counts();
    g_params->log_trace(std::format("[Dynarec] compiled block={:#010x} entry={:#010x} guest_slots={} body_bytes={} "
                                    "code_bytes={} restored={}",
        block.start, static_cast<uint32_t>(block.start) + start * 4, end - start, body_size,
        g_state.assembler.code_length, restored));
    g_recomp = {};
    g_fragment = {};
}

void compile_fragment(R4300::precomp_block &block, const int32_t *source, int32_t start, int32_t end, bool ends_block)
{
    block.ranges.push_back({start, end, ends_block, block.code_end, nullptr});
    const auto range = block.ranges.size() - 1;
    if (use_function_part(block, source, range, false))
    {
        g_params->log_trace(std::format("[Dynarec] entered part block={:#010x} entry={:#010x} guest_slots={}",
            block.start, static_cast<uint32_t>(block.start) + start * 4, end - start));
        return;
    }
    auto part_ends = R4300::find_function_parts(source, block, start, end);
    if (reuse_fragment(block, compile_inputs(block, source, block.ranges.back(), part_ends.back())))
    {
        g_params->log_trace(std::format("[Dynarec] reused block={:#010x} entry={:#010x} guest_slots={}", block.start,
            static_cast<uint32_t>(block.start) + start * 4, end - start));
        return;
    }
    compile_range(block, source, range, std::move(part_ends), false);
}

bool restore_fragment(R4300::precomp_block &block, int32_t index)
{
    size_t range = block.ranges.size() - 1;
    while (index < block.ranges[range].start || index >= block.ranges[range].slot_end()) --range;

    const auto *source = R4300::find_source(block, static_cast<uint32_t>(block.start));
    if (!source) return false;
    const auto code_end = std::exchange(block.code_end, block.ranges[range].code_end);
    if (!use_function_part(block, source, range, true))
    {
        const auto &[start, end, ends_block, _, fragment] = block.ranges[range];
        compile_range(block, source, range, R4300::find_function_parts(source, block, start, end), true);
    }
    block.code_end = code_end;
    return true;
}

R4300::InstructionOpcode delay_slot_opcode()
{
    return g_fragment.plan(g_fragment.index_of(*g_recomp.dst) + 1).opcode;
}

void compile_delay_slot()
{
    const auto index = g_fragment.index_of(*g_recomp.dst) + 1;
    // Jumps in delay slots get ignored.
    if (is_jump(g_fragment.plan(index).opcode))
        select_instruction(index);
    else
        emit_planned_instruction(index);
}

void protect_rdram_page(uint32_t guest_addr)
{
    if ((guest_addr & 0xDF800000u) != 0x80000000u) return;

    const auto page_idx = static_cast<size_t>((guest_addr & 0x7FF000u) >> 12);
    if (g_rdram_protected[page_idx]) return;

    ensure_rdram_fault_handler();
    auto *page_ptr = R4300::g_state.rdramb + page_idx * rdram_page_size;
#ifdef _WIN32
    DWORD old_protect{};
    if (!VirtualProtect(page_ptr, rdram_page_size, PAGE_READONLY, &old_protect)) std::abort();
#else
    if (mprotect(page_ptr, rdram_page_size, PROT_READ) != 0) std::abort();
#endif
    g_rdram_protected[page_idx] = true;
    g_any_rdram_protected = true;
}

void invalidate_rdram_page(uint32_t guest_addr)
{
    if ((guest_addr & 0xDF800000u) == 0x80000000u)
    {
        const auto page_idx = static_cast<size_t>((guest_addr & 0x7FF000u) >> 12);
        if (g_rdram_protected[page_idx])
        {
            auto *page_ptr = R4300::g_state.rdramb + page_idx * rdram_page_size;
#ifdef _WIN32
            DWORD old_protect{};
            if (!VirtualProtect(page_ptr, rdram_page_size, PAGE_READWRITE, &old_protect)) std::abort();
#else
            if (mprotect(page_ptr, rdram_page_size, PROT_READ | PROT_WRITE) != 0) std::abort();
#endif
            g_rdram_protected[page_idx] = false;
        }
        const uint32_t page_offset = static_cast<uint32_t>(page_idx * rdram_page_size);
        R4300::invalidate_page((0x80000000u + page_offset) >> 12);
        R4300::invalidate_page((0xA0000000u + page_offset) >> 12);
    }
    invalidate_jump_table();
}

void unprotect_all_rdram()
{
    if (!g_any_rdram_protected) return;
#ifdef _WIN32
    DWORD old_protect{};
    if (!VirtualProtect(R4300::g_state.rdram, sizeof(R4300::g_state.rdram), PAGE_READWRITE, &old_protect)) std::abort();
#else
    if (mprotect(R4300::g_state.rdram, sizeof(R4300::g_state.rdram), PROT_READ | PROT_WRITE) != 0) std::abort();
#endif
    g_rdram_protected.fill(false);
    g_any_rdram_protected = false;
}

void free_blocks()
{
    unprotect_all_rdram();
    invalidate_jump_table();
}
} // namespace Core::Dynarec
