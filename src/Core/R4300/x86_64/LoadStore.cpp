/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/Exception.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Emitters.hpp>
#include <R4300/x86_64/PerfMap.hpp>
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

namespace Core::Dynarec
{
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

const MemoryHelpers &memory_helpers()
{
    static const auto helpers = build_memory_helpers();
    return helpers;
}

struct MemoryAccess
{
    MemorySize size{};
    bool is_store{};
    x86::Gp base;
    int32_t disp{};

    [[nodiscard]] const MemoryHandlers &handlers() const
    {
        const auto &helpers = memory_helpers();
        return (is_store ? helpers.writes : helpers.reads)[std::to_underlying(size)];
    }
};

// Gets the 64-bit guest address in R8.
static void emit_slow_address(const x86::Gp &base, int32_t disp)
{
    assembler().lea(x86::r8, x86::ptr(base.r64(), disp));
}

// Gets the 32-bit guest address in R8 for a slow path. The carry flag is set if it's mapped to RDRAM, with the offset
// in R9. Like the memory_map of mupen64plus-core's new_dynarec, this is only necessary for addresses outside of KSEG0.
void emit_find_mapped_call(const x86::Gp &base, int32_t disp, uint32_t align_mask, bool is_store)
{
    const auto &helpers = memory_helpers();
    emit_slow_address(base, disp);
    assembler().mov(x86::r10d, align_mask);
    call_shared_helper(is_store ? &helpers.find_mapped_write : &helpers.find_mapped_read);
}

// Gets the RDRAM offset of an address, which is `disp` behind the base register, if the latter is known at compile
// time. Only addresses in KSEG0 count, with more than `size` bytes of RDRAM behind them and aligned to `align_mask`.
std::optional<uint32_t> known_rdram_offset(int32_t disp, uint32_t size, uint32_t align_mask)
{
    const auto base = known_base();
    if (!base) return {};
    const uint32_t offset = *base + static_cast<uint32_t>(disp) - 0x80000000u;
    if (offset >= sizeof(R4300::g_state.rdram) - size || (offset & align_mask)) return {};
    return offset;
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

static void emit_address_error_slow_path(const R4300::precomp_instr &instr, bool is_store)
{
    write_back_registers_for_call();
    emit_call_sync_before();
    emit_set_pc(static_cast<uint32_t>(instr.addr));
    assembler().mov(state_mem(&R4300::g_state.address, 4), x86::r8d);
    mov_reg64_imm64(
        x86::rax, reinterpret_cast<uintptr_t>(is_store ? raise_address_error_store : raise_address_error_load));
    call_reg64(x86::rax);
    reload_registers_after_call();
    emit_call_sync_after();
}

static void emit_alignment_check(const R4300::precomp_instr &instr, uint8_t align_mask, bool is_store)
{
    auto &a = assembler();
    if (!align_mask) return;
    a.test(x86::r8b, align_mask);
    const auto addr_err = code_label();
    a.jne(addr_err);
    const SlowPath path{addr_err};
    emit_address_error_slow_path(instr, is_store);
}

// Fast-memory path computes r9d = base + disp - 0x80000000 and tests range + alignment in one branch.
// On miss, the slow path recovers the guest address into r8d and splits alignment vs. non-RDRAM.
static void emit_memory_check(const R4300::precomp_instr &instr, const MemoryAccess &access, const asmjit::Label &slow)
{
    auto &a = assembler();
    const uint8_t align_mask = alignment_mask_for(access.size);
    if (R4300::g_state.fast_memory)
    {
        const int32_t adjusted_disp = static_cast<int32_t>(static_cast<uint32_t>(access.disp) - 0x80000000u);
        a.lea(x86::r9d, x86::ptr(access.base, adjusted_disp));
        // Fast path accepts KSEG0 RDRAM only (0x80000000..0x807FFFFF), so bit 29 is already clear.
        a.test(x86::r9d, 0xFF800000u | align_mask);
        a.jne(slow);
    }
    else
    {
        lea_reg32_reg32_imm32(x86::r8, access.base, access.disp);
        emit_alignment_check(instr, align_mask, access.is_store);
        emit_rdram_test(access.handlers());
        a.jne(slow);
    }
}

// Emits an access that uses `emit_direct` for RDRAM, whose offset is in R9. `emit_other` handles everything else, and
// can jump to the continuation of the slow path that it gets.
static void emit_rdram_access(
    const R4300::precomp_instr &instr, const MemoryAccess &access, const auto &emit_direct, const auto &emit_other)
{
    const uint32_t align_mask = alignment_mask_for(access.size);
    // With fast memory, those never leave the direct path.
    if (R4300::g_state.fast_memory)
    {
        if (const auto offset = known_rdram_offset(access.disp, align_mask, align_mask))
        {
            assembler().mov(x86::r9d, *offset);
            emit_direct();
            return;
        }
    }
    const auto slow = code_label();
    const auto direct = code_label();
    emit_memory_check(instr, access, slow);
    bind(direct);
    emit_rdram_offset();
    emit_direct();

    const SlowPath path{slow};
    if (R4300::g_state.fast_memory)
    {
        emit_find_mapped_call(access.base, access.disp, alignment_mask_for(access.size), access.is_store);
        assembler().jc(direct);
    }
    emit_other(path);
}

// Emits an access that calls the memory handlers for anything that isn't RDRAM. `emit_before_call` has to give them the
// value to store or tell them where to put the loaded one, and `emit_after_call` gets that value.
static void emit_memory_access(const R4300::precomp_instr &instr, const MemoryAccess &access, const auto &emit_direct,
    const auto &emit_before_call, const auto &emit_after_call)
{
    emit_rdram_access(instr, access, emit_direct, [&](const SlowPath &path) {
        auto &a = assembler();
        const auto &handlers = access.handlers();
        const auto align_mask = alignment_mask_for(access.size);
        std::optional<asmjit::Label> misaligned;
        if (!R4300::g_state.fast_memory)
        {
            emit_slow_address(access.base, access.disp);
            emit_translate_address();
            emit_memory_handler_lookup(handlers.table);
        }
        else if (align_mask)
        {
            misaligned = code_label();
            a.test(x86::r8b, align_mask);
            a.jne(*misaligned);
        }
        write_back_registers_for_call();
        emit_call_sync_before();
        emit_set_pc(static_cast<uint32_t>(instr.addr) + 4);
        a.mov(state_mem(&R4300::g_state.address, 4), x86::r8d);
        emit_before_call();
        emit_memory_handler_call(handlers);
        reload_registers_after_call();
        emit_call_sync_after();
        emit_after_call();
        if (!misaligned) return;
        a.jmp(path.continuation());
        bind(*misaligned);
        emit_address_error_slow_path(instr, access.is_store);
    });
}

static x86::Mem rdram_mem(uint32_t size)
{
    return indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram), x86::r9, size);
}

static void emit_extending_load(const x86::Gp &dst, const x86::Mem &source, bool sign_extend)
{
    auto &a = assembler();
    if (source.size() == 8)
        a.mov(dst, source);
    else if (source.size() == 4 && sign_extend)
        a.movsxd(dst, source);
    else if (source.size() == 4)
        a.mov(dst.r32(), source);
    else if (sign_extend)
        a.movsx(dst, source);
    else
        a.movzx(dst.r32(), source);
}

static void emit_integer_load(const R4300::precomp_instr &instr, MemorySize size, bool sign_extend)
{
    auto &a = assembler();
    const uint32_t bytes = 1u << std::to_underlying(size);
    const auto target = instr.f.i.rt;
    const bool write_target = target != R4300::g_state.reg;
    if (size != MemorySize::Doubleword)
    {
        if (const auto *run = find_fused_mem_run(instr.addr))
        {
            if (instr.addr == run->start_addr) emit_fused_mem_check(instr, *run, source_register(instr.f.i.rs));
            if (write_target)
            {
                const x86::Gp dst = result_register(target);
                emit_extending_load(dst, fused_mem_operand(*run, instr.f.i.immediate, bytes), sign_extend);
            }
            return;
        }
    }
    void *const load_dst = write_target ? static_cast<void *>(target) : static_cast<void *>(&R4300::g_state.read_temp);
    const MemoryAccess access{
        .size = size,
        .base = source_register(instr.f.i.rs),
        .disp = instr.f.i.immediate,
    };
    const x86::Gp dst = write_target ? result_register(target) : x86::Gp();
    emit_memory_access(
        instr, access,
        [&] {
            if (!write_target) return;
            if (bytes < 4) a.xor_(x86::r9d, 4 - bytes);
            emit_extending_load(dst, rdram_mem(bytes), sign_extend);
            if (size == MemorySize::Doubleword) a.ror(dst, 32);
        },
        [&] { mov_m64_imm64(&R4300::g_state.rdword, reinterpret_cast<uintptr_t>(load_dst)); },
        [&] {
            if (write_target) emit_extending_load(dst, state_mem(target, bytes), sign_extend);
        });
}

static void emit_integer_store(const R4300::precomp_instr &instr, MemorySize size)
{
    auto &a = assembler();
    const uint32_t bytes = 1u << std::to_underlying(size);
    const auto low_part = [&](const x86::Gp &value) {
        return bytes == 1 ? x86::Gp(value.r8()) : bytes == 2 ? x86::Gp(value.r16()) : x86::Gp(value.r32());
    };
    if (size != MemorySize::Doubleword)
    {
        if (const auto *run = find_fused_mem_run(instr.addr))
        {
            if (instr.addr == run->start_addr) emit_fused_mem_check(instr, *run, source_register(instr.f.i.rs));
            const auto value = source_register(instr.f.i.rt);
            a.mov(fused_mem_operand(*run, instr.f.i.immediate, bytes), low_part(value));
            return;
        }
    }
    const MemoryAccess access{
        .size = size,
        .is_store = true,
        .base = source_register(instr.f.i.rs),
        .disp = instr.f.i.immediate,
    };
    const auto value = source_register(instr.f.i.rt);
    emit_memory_access(
        instr, access,
        [&] {
            if (size == MemorySize::Doubleword)
            {
                mov_reg64_reg64(x86::r10, value);
                a.ror(x86::r10, 32);
                a.mov(rdram_mem(bytes), x86::r10);
                return;
            }
            if (bytes < 4) a.xor_(x86::r9d, 4 - bytes);
            a.mov(rdram_mem(bytes), low_part(value));
        },
        [&] {
            if (size == MemorySize::Byte) a.mov(state_mem(&R4300::g_state.byte, 1), value.r8());
            if (size == MemorySize::Half) a.mov(state_mem(&R4300::g_state.hword, 2), value.r16());
            if (size == MemorySize::Doubleword)
                a.mov(state_mem(&R4300::g_state.dword, 8), value);
            else
                a.mov(state_mem(&R4300::g_state.word, 4), value.r32());
        },
        [] {});
}

// Emits an access to a part of a word. `emit_direct` gets the offset of the word in R9. It can shift values by R10,
// which is the distance between the word and the part that the register holds. LWL and SWL use the bytes from the
// address on, and LWR and SWR the ones up to it. The interpreter handles anything that isn't RDRAM.
static void emit_unaligned_access(
    const R4300::precomp_instr &instr, bool is_left, bool is_store, uintptr_t handler, const auto &emit_direct)
{
    const MemoryAccess access{
        // Any alignment is fine.
        .size = MemorySize::Byte,
        .is_store = is_store,
        .base = source_register(instr.f.i.rs),
        .disp = instr.f.i.immediate,
    };
    const auto emit_shifted_direct = [&] {
        auto &a = assembler();
        a.lea(x86::r10d, x86::ptr(x86::r9, x86::r9, 3));
        a.sub(x86::r10d, x86::r9d);
        if (!is_left) a.not_(x86::r10d);
        a.and_(x86::r10d, 24);
        a.and_(x86::r9d, ~3);
        emit_direct();
    };
    emit_rdram_access(instr, access, emit_shifted_direct, [&](const SlowPath &) {
        write_back_registers_for_call();
        emit_call_sync_before();
        emit_prepare_interpreter_call(instr, handler);
        mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(run_interpreter_call));
        call_reg64(x86::rax);
        reload_registers_after_call();
        emit_call_sync_after();
    });
}

// Shifts R8D by R10, and sets R11 to a mask of the bits that keep their old value.
static void emit_unaligned_shift(asmjit::InstId shift)
{
    auto &a = assembler();
    a.mov(x86::r11d, -1);
    // RCX can hold another guest register.
    a.xchg(x86::rcx, x86::r10);
    a.emit(shift, x86::r8d, x86::cl);
    a.emit(shift, x86::r11d, x86::cl);
    a.xchg(x86::rcx, x86::r10);
    a.not_(x86::r11);
}

static void emit_unaligned_load(const R4300::precomp_instr &instr, bool is_left, uintptr_t handler)
{
    const auto target = instr.f.i.rt;
    const bool write_target = target != R4300::g_state.reg;
    const x86::Gp dst = write_target ? result_register(target) : x86::Gp();
    emit_unaligned_access(instr, is_left, false, handler, [&] {
        if (!write_target) return;
        auto &a = assembler();
        a.mov(x86::r8d, rdram_mem(4));
        emit_unaligned_shift(is_left ? x86::Inst::kIdShl : x86::Inst::kIdShr);
        a.and_(x86::r11, source_register(target));
        a.or_(x86::r8, x86::r11);
        if (is_left)
        {
            a.movsxd(dst, x86::r8d);
            return;
        }
        // Keeps the upper half unless the whole word gets replaced.
        a.movsxd(x86::r9, x86::r8d);
        a.test(x86::r10d, x86::r10d);
        a.cmove(x86::r8, x86::r9);
        a.mov(dst, x86::r8);
    });
}

static void emit_unaligned_store(const R4300::precomp_instr &instr, bool is_left, uintptr_t handler)
{
    const auto value = source_register(instr.f.i.rt);
    emit_unaligned_access(instr, is_left, true, handler, [&] {
        auto &a = assembler();
        mov_reg32_reg32(x86::r8, value);
        emit_unaligned_shift(is_left ? x86::Inst::kIdShr : x86::Inst::kIdShl);
        a.and_(x86::r11d, rdram_mem(4));
        a.or_(x86::r8d, x86::r11d);
        a.mov(rdram_mem(4), x86::r8d);
    });
}

void emit_lwl(const R4300::precomp_instr &instr)
{
    emit_unaligned_load(instr, true, reinterpret_cast<uintptr_t>(R4300::LWL));
}

void emit_lwr(const R4300::precomp_instr &instr)
{
    emit_unaligned_load(instr, false, reinterpret_cast<uintptr_t>(R4300::LWR));
}

void emit_swl(const R4300::precomp_instr &instr)
{
    emit_unaligned_store(instr, true, reinterpret_cast<uintptr_t>(R4300::SWL));
}

void emit_swr(const R4300::precomp_instr &instr)
{
    emit_unaligned_store(instr, false, reinterpret_cast<uintptr_t>(R4300::SWR));
}

void emit_lb(const R4300::precomp_instr &instr)
{
    emit_integer_load(instr, MemorySize::Byte, true);
}

void emit_lh(const R4300::precomp_instr &instr)
{
    emit_integer_load(instr, MemorySize::Half, true);
}

void emit_lw(const R4300::precomp_instr &instr)
{
    emit_integer_load(instr, MemorySize::Word, true);
}

void emit_lbu(const R4300::precomp_instr &instr)
{
    emit_integer_load(instr, MemorySize::Byte, false);
}

void emit_lhu(const R4300::precomp_instr &instr)
{
    emit_integer_load(instr, MemorySize::Half, false);
}

void emit_lwu(const R4300::precomp_instr &instr)
{
    emit_integer_load(instr, MemorySize::Word, false);
}

void emit_sb(const R4300::precomp_instr &instr)
{
    emit_integer_store(instr, MemorySize::Byte);
}

void emit_sh(const R4300::precomp_instr &instr)
{
    emit_integer_store(instr, MemorySize::Half);
}

void emit_sw(const R4300::precomp_instr &instr)
{
    emit_integer_store(instr, MemorySize::Word);
}

static void emit_fp_load(const R4300::precomp_instr &instr, bool is_double)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);

    const uint8_t ft = instr.f.lf.ft;
    const FprWidth width = is_double ? FprWidth::Double : FprWidth::Single;

    const auto size = is_double ? MemorySize::Doubleword : MemorySize::Word;
    if (!is_double)
    {
        if (const auto *run = find_fused_mem_run(instr.addr))
        {
            if (instr.addr == run->start_addr)
                emit_fused_mem_check(instr, *run, source_register(&R4300::g_state.reg[instr.f.lf.base]));
            const x86::Vec dst_xmm = result_fpr(ft, width);
            const auto delta = static_cast<uintptr_t>(static_cast<int32_t>(instr.f.lf.offset) - run->min_disp);
            a.movss(dst_xmm, indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, x86::r9, 4));
            return;
        }
    }
    const MemoryAccess access{
        .size = size,
        .base = source_register(&R4300::g_state.reg[instr.f.lf.base]),
        .disp = instr.f.lf.offset,
    };
    const x86::Vec dst_xmm = result_fpr(ft, width);
    void *const fpr_slot = is_double ? static_cast<void *>(&R4300::g_state.reg_cop1_double[ft])
                                     : static_cast<void *>(&R4300::g_state.reg_cop1_simple[ft]);
    emit_memory_access(
        instr, access,
        [&] {
            if (is_double)
            {
                a.mov(x86::r8, rdram_mem(8));
                a.ror(x86::r8, 32);
                a.movq(dst_xmm, x86::r8);
            }
            else
                a.movss(dst_xmm, rdram_mem(4));
        },
        [&] {
            if (is_double)
            {
                a.mov(x86::r10, state_mem(fpr_slot, 8));
                a.mov(state_mem(&R4300::g_state.rdword, 8), x86::r10);
            }
            else
                mov_m64_imm64(&R4300::g_state.rdword, reinterpret_cast<uintptr_t>(&R4300::g_state.read_temp));
        },
        [&] {
            if (is_double)
            {
                a.mov(x86::r10, state_mem(fpr_slot, 8));
                a.movsd(dst_xmm, x86::qword_ptr(x86::r10));
            }
            else
                a.movss(dst_xmm, state_mem(&R4300::g_state.read_temp, 4));
        });
}

static void emit_fp_store(const R4300::precomp_instr &instr, bool is_double)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);

    const uint8_t ft = instr.f.lf.ft;
    const FprWidth width = is_double ? FprWidth::Double : FprWidth::Single;
    const auto size = is_double ? MemorySize::Doubleword : MemorySize::Word;
    if (!is_double)
    {
        if (const auto *run = find_fused_mem_run(instr.addr))
        {
            if (instr.addr == run->start_addr)
                emit_fused_mem_check(instr, *run, source_register(&R4300::g_state.reg[instr.f.lf.base]));
            const x86::Vec src_xmm = source_fpr(ft, width);
            const auto delta = static_cast<uintptr_t>(static_cast<int32_t>(instr.f.lf.offset) - run->min_disp);
            a.movss(indexed_mem(reinterpret_cast<uintptr_t>(R4300::g_state.rdram) + delta, x86::r9, 4), src_xmm);
            return;
        }
    }
    const MemoryAccess access{
        .size = size,
        .is_store = true,
        .base = source_register(&R4300::g_state.reg[instr.f.lf.base]),
        .disp = instr.f.lf.offset,
    };
    const x86::Vec src_xmm = source_fpr(ft, width);
    void *const fpr_slot = is_double ? static_cast<void *>(&R4300::g_state.reg_cop1_double[ft])
                                     : static_cast<void *>(&R4300::g_state.reg_cop1_simple[ft]);
    emit_memory_access(
        instr, access,
        [&] {
            if (is_double)
            {
                a.movq(x86::r10, src_xmm);
                a.ror(x86::r10, 32);
                a.mov(rdram_mem(8), x86::r10);
            }
            else
                a.movss(rdram_mem(4), src_xmm);
        },
        [&] {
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
        },
        [] {});
}

void emit_lwc1(const R4300::precomp_instr &instr)
{
    emit_fp_load(instr, false);
}

void emit_ldc1(const R4300::precomp_instr &instr)
{
    emit_fp_load(instr, true);
}

void emit_ld(const R4300::precomp_instr &instr)
{
    emit_integer_load(instr, MemorySize::Doubleword, false);
}

void emit_swc1(const R4300::precomp_instr &instr)
{
    emit_fp_store(instr, false);
}

void emit_sdc1(const R4300::precomp_instr &instr)
{
    emit_fp_store(instr, true);
}

void emit_sd(const R4300::precomp_instr &instr)
{
    emit_integer_store(instr, MemorySize::Doubleword);
}
} // namespace Core::Dynarec
