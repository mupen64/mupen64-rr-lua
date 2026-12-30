/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <Alloc.hpp>
#include <Core.hpp>
#include <R4300/BlockCache.hpp>
#include <R4300/Macros.hpp>
#include <R4300/R4300.hpp>

#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/PerfMap.hpp>
#include <R4300/x86_64/RegCache.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/mman.h>
#endif

#include <array>
#include <cstdlib>
#include <format>

namespace Core::Dynarec
{
namespace
{
constexpr size_t rdram_page_size = 0x1000;
constexpr size_t rdram_page_count = sizeof(R4300::g_state.rdram) / rdram_page_size;

std::array<bool, rdram_page_count> g_rdram_protected{};
bool g_any_rdram_protected{};
bool g_fault_handler_installed{};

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
    invalidate_jump_cache();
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
    if (g_fault_handler_installed) return;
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
    g_fault_handler_installed = true;
}
} // namespace

RecompState g_recomp;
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

void init_block_code(R4300::precomp_block &block, int32_t length, [[maybe_unused]] bool new_block)
{
    if (!block.code)
    {
        block.code = Alloc::alloc_dynarec_code(R4300::CODE_BLOCK_SIZE);
        if (!block.code)
        {
            g_params->log_error(
                std::format("[Dynarec] Failed to allocate code buffer for block {:#010x}", block.start));
            std::abort();
        }
        g_state.assembler.max_code_length = R4300::CODE_BLOCK_SIZE;
    }
    else
    {
        g_state.assembler.max_code_length = block.max_code_length;
    }
    g_state.assembler.code_length = 0;
    g_state.assembler.inst_pointer = &block.code;

    free(block.jumps_table);
    block.jumps_table = nullptr;
    init_assembler(nullptr, 0);
    init_cache(block.block);

    const auto stub_size = emit_not_compiled_stubs(block.block, length);
    for (int32_t i = 0; i < length; ++i) block.block[i].local_addr = i * stub_size;

    for (int32_t i = 0; i < length; ++i) block.block[i].entry_addr = block.block[i].local_addr;

    if (length) g_recomp.dst = &block.block[length - 1];
    free_all_registers();
    block.code_length = g_state.assembler.code_length;
    block.max_code_length = g_state.assembler.max_code_length;
    finish_assembler(&block.jumps_table, &block.jumps_number);
    if (perf_map_enabled())
    {
        perf_map_record_in_buffer(block.code, 0, static_cast<size_t>(block.code_length),
            std::format("dynarec_not_compiled_stubs_{:08x}", static_cast<uint32_t>(block.start)));
        perf_map_flush();
    }
    g_params->log_trace(std::format("[Dynarec] stubs block={:#010x} guest_slots={} code_bytes={} capacity_bytes={}",
        block.start, length, block.code_length, block.max_code_length));
}

void begin_block(
    R4300::precomp_block &block, int32_t start, [[maybe_unused]] int32_t end, [[maybe_unused]] const int32_t *source)
{
    g_recomp.dst_block = &block;
    g_state.assembler.code_length = block.code_length;
    g_state.assembler.max_code_length = block.max_code_length;
    g_state.assembler.inst_pointer = &block.code;
    init_assembler(block.jumps_table, block.jumps_number);
    init_cache(block.block + start);
    begin_asmjit_block();
    analyze_block_liveness(source, block, start, end);
    analyze_block_coalesced_counts(source, block, start, end);
}

void begin_instruction(R4300::precomp_instr &instruction, uint32_t word)
{
    resolve_fallthrough(instruction.addr);
    g_recomp.dst = &instruction;
    g_recomp.src = word;
    instruction.local_addr = current_code_length();
    if (perf_map_enabled()) instruction.src = word;
    begin_instruction_cop1_state();
    record_entry_dirty_registers();
    begin_coalesced_instruction(instruction);
}

void begin_delay_slot_instruction()
{
    if (perf_map_enabled() && g_recomp.dst) g_recomp.dst->src = g_recomp.src;
    begin_instruction_cop1_state();
}

void emit_standalone_delay_slot(R4300::precomp_instr &instruction, uint32_t word, R4300::InstructionOpcode opcode)
{
    init_cache(&instruction);
    begin_instruction(instruction, word);
    emit_instruction(opcode);
    free_all_registers();
    emit_coalesced_run_entry(instruction.addr + 4);
    jmp(instruction.addr + 4);
}

void emit_block_end(R4300::precomp_instr &instruction)
{
    resolve_fallthrough(instruction.addr);
    g_recomp.dst = &instruction;
    instruction.local_addr = current_code_length();
    emit_fin_block();
}

void finish_block(R4300::precomp_block &block, uint32_t addr, int32_t start, int32_t end, int32_t guest_slots)
{
    clear_block_liveness();
    free_all_registers();
    const auto previous_length = block.code_length;
    const auto body_end = current_code_length();
    finalize_code(block.block, start, end, &block);
    clear_block_coalesced_counts();
    block.code_length = g_state.assembler.code_length;
    block.max_code_length = g_state.assembler.max_code_length;
    finish_assembler(&block.jumps_table, &block.jumps_number);
    g_params->log_trace(std::format("[Dynarec] compiled block={:#010x} entry={:#010x} guest_slots={} appended_bytes={} "
                                    "body_bytes={} finalization_bytes={} code_bytes={} capacity_bytes={}",
        block.start, addr, guest_slots, block.code_length - previous_length, body_end - previous_length,
        g_state.assembler.code_length - body_end, block.code_length, block.max_code_length));
}

void flush_registers()
{
    free_all_registers();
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
    invalidate_jump_cache();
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
    invalidate_jump_cache();
}
} // namespace Core::Dynarec
