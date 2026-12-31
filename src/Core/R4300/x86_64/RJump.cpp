/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ranges>

#ifdef _WIN32
#include <windows.h>
#else
#include <csetjmp>
#endif

#include <Core.hpp>
#include <Memory/TLB.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/Dynarec/AsmJitErrorHandler.hpp>
#include <R4300/Dynarec/CodeCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/PerfMap.hpp>
#include <Alloc.hpp>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;

// NOTE: dynarec isn't compatible with the game debugger

namespace
{
struct ResumeTarget
{
    R4300::precomp_block *block;
    uint32_t index;
};

struct RJumpInternal
{
    // Helpers return through this after resume_at() has set the target.
    unsigned char *jump_thunk{};
    // Enters the code at the target.
    unsigned char *enter_thunk{};
    // Continues with the code that the target has turned out to have.
    unsigned char *code_thunk{};
    ResumeTarget resume_target{};
    const unsigned char *resume_code{};
    void (*enter)(void (*code)()){};

#ifdef _WIN32
    CONTEXT context{};
#else
    jmp_buf context{};
#endif

    // RtlCaptureContext returns through the same instruction on entry and resume.
    volatile bool stopped{};
};

RJumpInternal g_rjumpi;
} // namespace

void resume_at(R4300::precomp_block &block, uint32_t index)
{
    g_state.runtime.run = nullptr;
    g_state.runtime.block = nullptr;
    g_rjumpi.resume_target = {&block, index};
    *g_state.runtime.return_address = reinterpret_cast<uintptr_t>(g_rjumpi.jump_thunk);
}

void jump()
{
    const auto addr = static_cast<uint32_t>(R4300::g_state.PC->addr);
    auto *block = R4300::g_state.blocks[addr >> 12];
    if (block)
        resume_at(*block, (addr & 0xFFF) / 4);
    else
        // This comes back here once the block exists.
        R4300::jump_to(addr);
}

// Finds the code for the target. This happens as late as possible, since code can be invalidated or expire after
// resume_at().
static void enter_target()
{
    auto &block = *g_rjumpi.resume_target.block;
    const auto index = g_rjumpi.resume_target.index;
    const auto addr = static_cast<uint32_t>(block.start) + index * 4;
    const auto *code = find_code(block, addr);
    // Instructions that only have lost their code don't get interpreted again.
    if (!code && block.compiled[index] && !R4300::g_state.invalid_code[block.start >> 12])
    {
        // Otherwise the exception has set another target.
        if (!restore_fragment(block, static_cast<int32_t>(index))) return;
        code = find_code(block, addr);
    }

    if (code)
    {
        g_rjumpi.resume_code = code;
        *g_state.runtime.return_address = reinterpret_cast<uintptr_t>(g_rjumpi.code_thunk);
        return;
    }

    current_instruction().addr = addr;
    if (index < R4300::page_slots)
        enter_not_compiled();
    else
        R4300::jump_to(addr);
}

// dynarec_stop() jumps out of recompiled code back to dynarec_start() over the intervening JIT/C frames.
// MSVC x64 longjmp can't be used: it unwinds via RtlUnwindEx, which walks SEH tables that
// recompiled code / thunks don't register -> faults. RtlRestoreContext restores registers without
// unwinding, which is what we want. Nothing is cleaned up, so dynarec callouts must not throw.

[[noreturn]] static void dynarec_restore_context() noexcept
{
#ifdef _WIN32
    RtlRestoreContext(&g_rjumpi.context, nullptr);
    std::unreachable(); // RtlRestoreContext isn't declared noreturn, but never comes back
#else
    longjmp(g_rjumpi.context, 1);
#endif
}

/// Emits the C++ to generated code trampoline behind RJumpInternal::enter.
/// Saves the callee-saved registers, loads the state base into R15 and calls the code pointer passed as its argument.
static void emit_enter(x86::Assembler &a)
{
    const x86::Gp saved[] = {x86::rbx, x86::rbp, x86::rsi, x86::rdi, x86::r12, x86::r13, x86::r14, x86::r15};
#ifdef _WIN32
    // Win64 also preserves XMM6-XMM15.
    constexpr int32_t first_saved_xmm = 6;
    constexpr int32_t last_saved_xmm = 15;
    constexpr int32_t xmm_size = 16;
    constexpr int32_t frame_size = (last_saved_xmm - first_saved_xmm + 1) * xmm_size + 8;
    const x86::Gp code = x86::rcx;
#else
    constexpr int32_t frame_size = 8;
    const x86::Gp code = x86::rdi;
#endif

    for (const auto &reg : saved) a.push(reg);
    // The extra 8 bytes keep the stack 16-byte aligned at the call.
    a.sub(x86::rsp, frame_size);
#ifdef _WIN32
    for (int32_t i = first_saved_xmm; i <= last_saved_xmm; ++i)
        a.movdqu(x86::xmmword_ptr(x86::rsp, (i - first_saved_xmm) * xmm_size), x86::xmm(i));
#endif

    a.mov(x86::r15, get_base());
    a.call(code);

#ifdef _WIN32
    for (int32_t i = first_saved_xmm; i <= last_saved_xmm; ++i)
        a.movdqu(x86::xmm(i), x86::xmmword_ptr(x86::rsp, (i - first_saved_xmm) * xmm_size));
#endif
    a.add(x86::rsp, frame_size);
    for (const auto &reg : saved | std::views::reverse) a.pop(reg);
    a.ret();
}

/// Emits the thunks between helpers and compiled code. They expect the stack to be the one of compiled code, apart from
/// the saved R11 that helpers return to.
static void emit_thunks(x86::Assembler &a, size_t &enter_offset, size_t &code_offset)
{
    // Drops the caller's saved R11.
    a.add(x86::rsp, 8);

    // Calls enter_target() the same way that compiled code calls helpers.
    enter_offset = a.offset();
    a.push(x86::r11);
    a.lea(x86::rcx, x86::ptr(x86::rsp, -8));
    a.mov(x86::rax, reinterpret_cast<uintptr_t>(&g_state.runtime.return_address));
    a.mov(x86::qword_ptr(x86::rax), x86::rcx);
    a.mov(x86::rax, reinterpret_cast<uintptr_t>(enter_target));
    a.call(x86::rax);
    a.ud2();

    code_offset = a.offset();
    a.add(x86::rsp, 8);
    a.mov(x86::rax, reinterpret_cast<uintptr_t>(&g_rjumpi.resume_code));
    a.jmp(x86::qword_ptr(x86::rax));
}

static void build_enter()
{
    asmjit::CodeHolder code;
    x86::Assembler a;
    init_code_holder(code, a, asmjit::Arch::kX64);
    emit_enter(a);
    const auto thunk_offset = a.offset();
    size_t enter_offset{};
    size_t code_offset{};
    emit_thunks(a, enter_offset, code_offset);
    const auto size = a.offset();

    auto *buffer = static_cast<unsigned char *>(Alloc::malloc_exec(size));
    if (!buffer)
    {
        g_params->log_error("[Dynarec] Failed to allocate the entry trampoline");
        std::abort();
    }
    std::memcpy(buffer, a.buffer_data(), size);
    g_rjumpi.enter = reinterpret_cast<void (*)(void (*)())>(buffer);
    g_rjumpi.jump_thunk = buffer + thunk_offset;
    g_rjumpi.enter_thunk = buffer + enter_offset;
    g_rjumpi.code_thunk = buffer + code_offset;

    if (perf_map_enabled())
    {
        perf_map_record(buffer, thunk_offset, "dynarec_enter");
        perf_map_record(g_rjumpi.jump_thunk, size - thunk_offset, "dynarec_jump_thunk");
        perf_map_flush();
    }
}

void start()
{
    // Can still be set if the last run has been stopped while interpreting.
    g_state.runtime.run = nullptr;
    g_state.runtime.block = nullptr;
    g_state.runtime.fixed_mapping_start = TLB::has_fixed_mapping() ? TLB::fixed_mapping_start : UINT32_MAX;
    const auto addr = static_cast<uint32_t>(current_instruction().addr);
    g_rjumpi.resume_target = {R4300::g_state.blocks[addr >> 12], (addr & 0xFFF) / 4};
    R4300::g_state.core_executing = true;
    g_params->callbacks.core_executing_changed(R4300::g_state.core_executing);

    g_rjumpi.stopped = false;
    invalidate_jump_cache();

    if (!g_rjumpi.enter) build_enter();

    // Capture the resume point in this frame so stop() can return here from generated code.
#ifdef _WIN32
    RtlCaptureContext(&g_rjumpi.context);
    if (!g_rjumpi.stopped)
#else
    if (setjmp(g_rjumpi.context) == 0)
#endif
    {
        g_rjumpi.enter(reinterpret_cast<void (*)()>(g_rjumpi.enter_thunk));
    }
}

void stop()
{
    g_rjumpi.stopped = true;
    dynarec_restore_context();
}
} // namespace Core::Dynarec
