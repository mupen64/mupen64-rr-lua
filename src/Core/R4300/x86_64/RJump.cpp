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
#include <R4300/R4300.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/Dynarec/AsmJitErrorHandler.hpp>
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
// Both the code and the entry points of the block can still move before resuming.
struct ResumeTarget
{
    const R4300::precomp_block *block;
    uint32_t index;
};
static_assert(offsetof(ResumeTarget, index) == 8);

struct RJumpInternal
{
    unsigned char *jump_thunk{};
    volatile ResumeTarget resume_target{};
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

void resume_at(const R4300::precomp_block &block, uint32_t index)
{
    g_state.runtime.run = nullptr;
    g_state.runtime.block = nullptr;
    // An invalidated block has a stub for every instruction that isn't compiled, which looks up the address again.
    g_rjumpi.resume_target.block = &block;
    g_rjumpi.resume_target.index = index;
    *g_state.runtime.return_address = reinterpret_cast<uintptr_t>(g_rjumpi.jump_thunk);
}

void jump()
{
    const auto addr = static_cast<uint32_t>(R4300::g_state.PC->addr);
    const auto *block = R4300::g_state.blocks[addr >> 12];
    if (block && block->code)
        resume_at(*block, (addr & 0xFFF) / 4);
    else
        // This comes back here once the block exists.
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

/// Emits the thunk that helpers return through after jump() has filled RJumpInternal::resume_target.
/// Drops the caller's saved R11 and enters the block at the instruction with that index.
static void emit_jump_thunk(x86::Assembler &a)
{
    a.add(x86::rsp, 8);
    a.mov(x86::r11, reinterpret_cast<uintptr_t>(&g_rjumpi.resume_target));
    a.mov(x86::r10d, x86::dword_ptr(x86::r11, offsetof(ResumeTarget, index)));
    a.mov(x86::r11, x86::qword_ptr(x86::r11, offsetof(ResumeTarget, block)));
    a.shl(x86::r10, 2);
    a.add(x86::r10, x86::qword_ptr(x86::r11, offsetof(R4300::precomp_block, entry_points)));
    a.mov(x86::r10d, x86::dword_ptr(x86::r10));
    a.add(x86::r10, x86::qword_ptr(x86::r11, offsetof(R4300::precomp_block, code)));
    a.jmp(x86::r10);
}

static void build_enter()
{
    asmjit::CodeHolder code;
    x86::Assembler a;
    init_code_holder(code, a, asmjit::Arch::kX64);
    emit_enter(a);
    const auto thunk_offset = a.offset();
    emit_jump_thunk(a);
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
    const auto addr = static_cast<uint32_t>(current_instruction().addr);
    const auto &block = *R4300::g_state.blocks[addr >> 12];
    const auto code = reinterpret_cast<void (*)()>(block.code + block.entry_points[(addr & 0xFFF) / 4]);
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
        g_rjumpi.enter(code);
    }
}

void stop()
{
    g_rjumpi.stopped = true;
    dynarec_restore_context();
}
} // namespace Core::Dynarec
