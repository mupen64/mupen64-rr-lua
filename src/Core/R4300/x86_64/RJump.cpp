/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cstddef>
#include <cstdint>

#ifdef _WIN32
#include <windows.h>
#else
#include <csetjmp>
#endif

#include <Core.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/PerfMap.hpp>
#include <Alloc.hpp>

namespace Core::Dynarec
{
// NOTE: dynarec isn't compatible with the game debugger

namespace
{
struct ResumeTarget
{
    uintptr_t base;
    const uint32_t *offset;
};
static_assert(offsetof(ResumeTarget, offset) == 8);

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

void jump()
{
    // PC may be STALE: an older compilation of this page, kept alive by the deferred_free_list,
    // whose ->local_addr/->need_map/->jump_wrapper describe the OLD layout. Pairing a stale
    // local_addr with the CURRENT block->code overruns into non-executable memory (DEP fault).
    // Re-derive the instr from the current block so code/local_addr/need_map/jump_wrapper are all
    // from the live compilation (mirrors jump_to_func). A freshly-invalidated block yields a
    // NOTCOMPILED stub, which triggers compilation for the selected instruction.
    R4300::precomp_block *block = R4300::g_state.blocks[R4300::g_state.PC->addr >> 12];
    R4300::precomp_instr *cur;
    if (!block || !block->block)
    {
        // Page has no live block: nothing to re-derive from, and no newer compilation means PC
        // can't be stale here. Fall back to the pair x86 uses (see x86/RJump.cpp). Keep going
        // through the thunk below -- its `add rsp,8` balances the generated caller's `push r11`.
        block = R4300::g_state.actual;
        cur = R4300::g_state.PC;
    }
    else
    {
        cur = block->block + ((R4300::g_state.PC->addr - block->start) >> 2);
    }

    if (cur->reg_cache_infos.need_map)
    {
        g_rjumpi.resume_target.base = reinterpret_cast<uintptr_t>(cur->reg_cache_infos.jump_wrapper);
        g_rjumpi.resume_target.offset = nullptr;
    }
    else
    {
        g_rjumpi.resume_target.base = reinterpret_cast<uintptr_t>(&block->code);
        g_rjumpi.resume_target.offset = &cur->local_addr;
    }
    *g_state.runtime.return_address = reinterpret_cast<uintptr_t>(g_rjumpi.jump_thunk);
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

static void build_enter()
{
    unsigned char *p = (unsigned char *)Alloc::malloc_exec(384);
    g_rjumpi.enter = (void (*)(void (*)()))p;

    constexpr int32_t saved[] = {EBX, EBP, ESI, EDI, R12, R13, R14, R15};
    for (const int32_t host : saved)
    {
        if (host >= 8) *p++ = 0x41;
        *p++ = 0x50 + (host & 7);
    }

#ifdef _WIN32
    // Win64 ABI: XMM6-XMM15 are callee-saved (10 * 16 = 160 bytes) + 8 bytes stack alignment = 168.
    // sub rsp, 168 (48 81 EC A8 00 00 00)
    for (const unsigned char byte : {0x48, 0x81, 0xEC, 0xA8, 0x00, 0x00, 0x00}) *p++ = byte;
    for (int32_t xmm = 6; xmm <= 15; ++xmm)
    {
        const uint32_t offset = static_cast<uint32_t>((xmm - 6) * 16);
        *p++ = 0xF3;
        if (xmm >= 8) *p++ = 0x44;
        *p++ = 0x0F;
        *p++ = 0x7F;
        if (offset == 0)
        {
            *p++ = static_cast<unsigned char>(((xmm & 7) << 3) | 4);
            *p++ = 0x24;
        }
        else if (offset <= 127)
        {
            *p++ = static_cast<unsigned char>(0x40 | ((xmm & 7) << 3) | 4);
            *p++ = 0x24;
            *p++ = static_cast<unsigned char>(offset);
        }
        else
        {
            *p++ = static_cast<unsigned char>(0x80 | ((xmm & 7) << 3) | 4);
            *p++ = 0x24;
            for (int b = 0; b < 4; ++b) *p++ = static_cast<unsigned char>((offset >> (b * 8)) & 0xFF);
        }
    }
#else
    // sub rsp, 8
    *p++ = 0x48;
    *p++ = 0x83;
    *p++ = 0xEC;
    *p++ = 0x08;
#endif

    // mov r15, imm64(base)   (49 BF <8 bytes>)
    *p++ = 0x49;
    *p++ = 0xBF;
    uintptr_t base = get_base();
    for (int i = 0; i < 8; ++i) *p++ = (unsigned char)((base >> (i * 8)) & 0xFF);

    // call <arg register>  — the code pointer arrives in the first integer-arg register.
#ifdef _WIN32
    *p++ = 0xFF;
    *p++ = 0xD1; // call rcx (Win64 first arg)
#else
    *p++ = 0xFF;
    *p++ = 0xD7; // call rdi (System V first arg)
#endif

#ifdef _WIN32
    for (int32_t xmm = 6; xmm <= 15; ++xmm)
    {
        const uint32_t offset = static_cast<uint32_t>((xmm - 6) * 16);
        *p++ = 0xF3;
        if (xmm >= 8) *p++ = 0x44;
        *p++ = 0x0F;
        *p++ = 0x6F;
        if (offset == 0)
        {
            *p++ = static_cast<unsigned char>(((xmm & 7) << 3) | 4);
            *p++ = 0x24;
        }
        else if (offset <= 127)
        {
            *p++ = static_cast<unsigned char>(0x40 | ((xmm & 7) << 3) | 4);
            *p++ = 0x24;
            *p++ = static_cast<unsigned char>(offset);
        }
        else
        {
            *p++ = static_cast<unsigned char>(0x80 | ((xmm & 7) << 3) | 4);
            *p++ = 0x24;
            for (int b = 0; b < 4; ++b) *p++ = static_cast<unsigned char>((offset >> (b * 8)) & 0xFF);
        }
    }
    // add rsp, 168 (48 81 C4 A8 00 00 00)
    for (const unsigned char byte : {0x48, 0x81, 0xC4, 0xA8, 0x00, 0x00, 0x00}) *p++ = byte;
#else
    // add rsp, 8
    *p++ = 0x48;
    *p++ = 0x83;
    *p++ = 0xC4;
    *p++ = 0x08;
#endif
    for (size_t i = sizeof(saved) / sizeof(saved[0]); i > 0; --i)
    {
        const int32_t host = saved[i - 1];
        if (host >= 8) *p++ = 0x41;
        *p++ = 0x58 + (host & 7);
    }

    // ret   (C3)
    *p++ = 0xC3;

    g_rjumpi.jump_thunk = p;
    // add rsp, 8
    for (const unsigned char byte : {0x48, 0x83, 0xC4, 0x08}) *p++ = byte;
    // mov r11, &g_rjumpi.resume_target
    *p++ = 0x49;
    *p++ = 0xBB;
    const auto target_slot = reinterpret_cast<uintptr_t>(&g_rjumpi.resume_target);
    for (int i = 0; i < 8; ++i) *p++ = static_cast<unsigned char>(target_slot >> (i * 8));
    constexpr unsigned char resume[] = {
        0x4D,
        0x8B,
        0x53,
        0x08, // mov r10, [r11 + 8] (offset pointer)
        0x4D,
        0x8B,
        0x1B, // mov r11, [r11]     (base)
        0x4D,
        0x85,
        0xD2, // test r10, r10
        0x74,
        0x09, // jz jump
        0x4D,
        0x8B,
        0x1B, // mov r11, [r11]     (live code pointer)
        0x45,
        0x8B,
        0x12, // mov r10d, [r10]    (live offset, zero extended)
        0x4D,
        0x01,
        0xD3, // add r11, r10
        0x41,
        0xFF,
        0xE3, // jump: jmp r11
    };
    for (const auto byte : resume) *p++ = byte;
    if (perf_map_enabled())
    {
        const auto *enter = reinterpret_cast<const unsigned char *>(g_rjumpi.enter);
        perf_map_record(enter, static_cast<size_t>(g_rjumpi.jump_thunk - enter), "dynarec_enter");
        perf_map_record(g_rjumpi.jump_thunk, static_cast<size_t>(p - g_rjumpi.jump_thunk), "dynarec_jump_thunk");
        perf_map_flush();
    }
}

void start()
{
    const auto code = reinterpret_cast<void (*)()>(R4300::g_state.actual->code + R4300::g_state.PC->local_addr);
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
