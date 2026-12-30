/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/x86_64/Assemble.hpp>

#include <asmjit/x86.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <Core.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Dynarec/Assembler.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/PerfMap.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <Alloc.hpp>
#include <format>
#include <unordered_map>
#include <vector>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
using x86::gpq;
namespace Inst = x86::Inst;

static void patch_rel32(int32_t disp_pos, int32_t target);

// Emits a jump whose target is filled in later by patch_rel32(), and returns the position of its displacement.
static int32_t emit_patchable_jump(asmjit::InstId id)
{
    auto &a = assembler();
    const auto next = code_label();
    a.long_().emit(id, next);
    a.bind(next);
    return current_code_length() - static_cast<int32_t>(sizeof(int32_t));
}

void reserve_code_buffer(size_t required)
{
    reserve_code(required);
}

void init_assembler(void *block_jumps_table, int32_t block_jumps_number)
{
    invalidate_jump_cache();
    init_jumps(block_jumps_table, block_jumps_number);
}

// Sets the zero flag if COP1 isn't usable.
static void emit_cop1_usable_test()
{
    // CU1 is in the high byte of the little-endian Status register.
    assembler().test(state_mem(reinterpret_cast<const unsigned char *>(&R4300::Status()) + 3, 1),
        static_cast<uint8_t>(R4300::cop1_usable_mask >> 24));
}

static bool needs_wrapper(R4300::reg_cache_struct &info)
{
    return info.need_cop1_check ||
           std::ranges::any_of(cache_registers, [&](int32_t host) { return info.needed_register(host) != nullptr; }) ||
           std::ranges::any_of(info.needed_xmm, [](uint8_t encoded) { return encoded != 0; });
}

// Loads the registers that the code behind a wrapper expects to be cached.
static void emit_wrapper_loads(R4300::reg_cache_struct &info)
{
    auto &a = assembler();
    for (const auto host : cache_registers)
    {
        if (auto *source = info.needed_register(host)) a.mov(gpq(host), state_mem(source, 8));
    }

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        const uint8_t encoded = info.needed_xmm[slot];
        if (!encoded) continue;
        const x86::Vec xmm = x86::xmm(xmm_cache_first + slot);
        const bool is_double = encoded > 32;
        const uint8_t fpr = static_cast<uint8_t>(is_double ? encoded - 33 : encoded - 1);
        if (fpr == 0)
        {
            if (is_double)
                a.movsd(xmm, state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 8));
            else
                a.movss(xmm, state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 4));
        }
        else if (is_double)
        {
            a.mov(x86::r10, state_mem(&R4300::g_state.reg_cop1_double[fpr], 8));
            a.movsd(xmm, x86::qword_ptr(x86::r10));
        }
        else
        {
            a.mov(x86::r10, state_mem(&R4300::g_state.reg_cop1_simple[fpr], 8));
            a.movss(xmm, x86::dword_ptr(x86::r10));
        }
    }
}

static void leave_block()
{
    R4300::jump_to(static_cast<uint32_t>(R4300::g_state.PC->addr));
}

// NOTE: This can run inside of the write fault handler, so it must not allocate.
void redirect_local_jumps(R4300::precomp_block &block)
{
    const auto *entries = static_cast<const DynarecJump *>(block.jumps_table);
    for (int32_t i = 0; i < block.jumps_number; ++i)
    {
        const auto &jump = entries[i];
        const auto target = jump.mi_addr < block.end
                                ? static_cast<int32_t>((jump.mi_addr - block.start) / 4) * not_compiled_stub_size
                                : static_cast<int32_t>(jump.exit);
        const int32_t rel = target - static_cast<int32_t>(jump.pc_addr + 4);
        std::memcpy(block.code + jump.pc_addr, &rel, sizeof(rel));
    }
}

void finalize_code(R4300::precomp_instr *dest, int32_t start, int32_t end, R4300::precomp_block *block)
{
    const auto hot_start = static_cast<int32_t>(block->code_length);
    const auto hot_end = current_code_length();
    end_asmjit_block();
    const auto after_asmjit = current_code_length();

    begin_asmjit_block();
    auto &a = assembler();
    const auto coalesced_start = current_code_length();
    emit_coalesced_entry_stubs(dest, block);
    const auto coalesced_end = current_code_length();

    struct PendingMapEntry
    {
        int32_t offset;
        int32_t size;
        uint32_t addr;
    };
    const bool record_map = perf_map_enabled();
    std::vector<PendingMapEntry> wrapper_entries;

    struct JumpPatch
    {
        int32_t disp_pos;
        int32_t target;
    };
    std::vector<JumpPatch> patches;
    patches.reserve(jumps().size() + static_cast<size_t>(end - start));

    // Targets in other pages need code for looking them up again. The others can use the stubs of the block.
    std::unordered_map<uint32_t, uint32_t> exits;
    for (auto &jump : jumps())
    {
        if (jump.mi_addr < block->end || jump.exit) continue;
        const auto [it, inserted] = exits.emplace(jump.mi_addr, current_code_length());
        if (inserted)
        {
            mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&dest[(jump.mi_addr - dest[0].addr) / 4]));
            mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(leave_block));
            call_reg64(x86::rax);
            a.ud2();
        }
        jump.exit = it->second;
    }

    // Code can only be entered at any instruction once the registers that it expects have been loaded.
    for (int32_t i = start; i < end; ++i)
    {
        auto &instr = dest[i];
        auto &info = instr.reg_cache_infos;
        instr.entry_addr = instr.local_addr;
        if (!needs_wrapper(info)) continue;

        const auto wrapper_start = current_code_length();
        instr.entry_addr = static_cast<uint32_t>(wrapper_start);
        if (info.need_cop1_check)
        {
            const auto usable = code_label();
            emit_cop1_usable_test();
            a.short_().jne(usable);
            mov_m64_imm64(&R4300::g_state.PC, reinterpret_cast<uintptr_t>(&instr));
            emit_jump_cop1_unusable();
            bind(usable);
        }
        emit_wrapper_loads(info);
        patches.push_back({emit_patchable_jump(Inst::kIdJmp), static_cast<int32_t>(instr.local_addr)});
        if (record_map)
            wrapper_entries.push_back(
                {wrapper_start, current_code_length() - wrapper_start, static_cast<uint32_t>(instr.addr)});
    }

    // Revisit every jump in the block, since this fragment may have compiled the target of an older one.
    for (const auto &jump : jumps())
    {
        const auto &target = dest[(jump.mi_addr - dest[0].addr) / 4];
        patches.push_back({static_cast<int32_t>(jump.pc_addr), static_cast<int32_t>(target.entry_addr)});
    }
    end_asmjit_block();
    for (const auto &patch : patches) patch_rel32(patch.disp_pos, patch.target);

    if (record_map && block->code)
    {
        struct InstrRange
        {
            uint32_t local_addr;
            uint32_t addr;
            uint32_t src;
        };
        std::vector<InstrRange> instrs;
        instrs.reserve(static_cast<size_t>(std::max(0, end - start)));
        for (int32_t i = start; i < end; ++i)
        {
            const auto loc = dest[i].local_addr;
            if (static_cast<int32_t>(loc) >= hot_start && static_cast<int32_t>(loc) < hot_end)
                instrs.push_back({loc, static_cast<uint32_t>(dest[i].addr), dest[i].src});
        }
        std::sort(instrs.begin(), instrs.end(),
            [](const InstrRange &lhs, const InstrRange &rhs) { return lhs.local_addr < rhs.local_addr; });
        for (size_t i = 0; i < instrs.size(); ++i)
        {
            const uint32_t next = (i + 1 < instrs.size()) ? instrs[i + 1].local_addr : static_cast<uint32_t>(hot_end);
            if (next <= instrs[i].local_addr) continue;
            const auto op =
                instrs[i].src == 0 ? std::string_view{"NOP"} : opcode_name(R4300::identify_opcode(instrs[i].src));
            perf_map_record_in_buffer(block->code, instrs[i].local_addr, next - instrs[i].local_addr,
                std::format("dynarec_{:08x}_{}", instrs[i].addr, op));
        }

        if (after_asmjit > hot_end)
            perf_map_record_in_buffer(block->code, static_cast<size_t>(hot_end),
                static_cast<size_t>(after_asmjit - hot_end),
                std::format("dynarec_slow_{:08x}", static_cast<uint32_t>(block->start)));
        if (coalesced_end > coalesced_start)
            perf_map_record_in_buffer(block->code, static_cast<size_t>(coalesced_start),
                static_cast<size_t>(coalesced_end - coalesced_start),
                std::format("dynarec_coalesced_stubs_{:08x}", static_cast<uint32_t>(block->start)));
        for (const auto &entry : wrapper_entries)
            perf_map_record_in_buffer(block->code, static_cast<size_t>(entry.offset), static_cast<size_t>(entry.size),
                std::format("dynarec_wrapper_{:08x}", entry.addr));
        perf_map_flush();
    }
    invalidate_jump_cache();
}

void debug()
{
}

static void grow_buffer(size_t required)
{
    constexpr auto capacity_limit = static_cast<size_t>(INT32_MAX);
    const auto old_size = static_cast<size_t>(g_state.assembler.max_code_length);
    const auto new_size = std::max(required, std::min(old_size + old_size / 2, capacity_limit));
    const auto old_buffer = *g_state.assembler.inst_pointer;
    auto *new_buffer = new_size <= capacity_limit ? Alloc::grow_dynarec_code(old_buffer, old_size, new_size) : nullptr;
    if (!new_buffer)
    {
        g_params->log_error(
            std::format("[Dynarec] FATAL: code buffer growth failed (code_length={}, max_code_length={})",
                g_state.assembler.code_length, g_state.assembler.max_code_length));
        abort();
    }
    if (perf_map_enabled()) perf_map_relocate(old_buffer, new_buffer);
    *g_state.assembler.inst_pointer = new_buffer;
    g_state.assembler.max_code_length = static_cast<int32_t>(new_size);
}

void reserve_code(size_t required)
{
    if (required > static_cast<size_t>(g_state.assembler.max_code_length)) [[unlikely]]
        grow_buffer(required);
}

uintptr_t get_base()
{
    return reinterpret_cast<uintptr_t>(&R4300::g_state.reg[16]);
}

namespace
{
void emit_guest_jump(asmjit::InstId id, uint32_t guest_addr)
{
    add_jump(emit_patchable_jump(id), guest_addr);
}

int64_t base_displacement(uintptr_t addr)
{
    return static_cast<int64_t>(addr - get_base());
}

} // namespace

x86::Mem state_mem(const void *addr, uint32_t size)
{
    const auto address = reinterpret_cast<uintptr_t>(addr);
    const auto disp = base_displacement(address);
    if (disp >= INT32_MIN && disp <= INT32_MAX) return x86::ptr(x86::r15, static_cast<int32_t>(disp), size);

    assembler().mov(x86::r11, address);
    return x86::ptr(x86::r11, 0, size);
}

x86::Mem indexed_mem(uintptr_t addr, const x86::Gp &index, uint32_t size, uint32_t shift, const x86::Gp &scratch)
{
    auto &a = assembler();
    const auto disp = base_displacement(addr);
    if (index != x86::rsp && disp >= INT32_MIN && disp <= INT32_MAX)
        return x86::ptr(x86::r15, index, shift, static_cast<int32_t>(disp), size);

    a.mov(scratch, addr);
    if (shift) return x86::ptr(scratch, index, shift, 0, size);

    a.add(scratch, index);
    return x86::ptr(scratch, 0, size);
}

void cmp_reg64_imm32(const x86::Gp &reg, int32_t imm32)
{
    auto &a = assembler();
    if (imm32 == 0)
        a.test(reg, reg);
    else
        a.cmp(reg, imm32);
}

void mov_reg64_imm32(const x86::Gp &reg, int32_t imm32)
{
    auto &a = assembler();
    if (!imm32)
        a.xor_(reg.r32(), reg.r32());
    else if (imm32 > 0)
        a.mov(reg.r32(), static_cast<uint32_t>(imm32));
    else
        a.mov(reg, imm32);
}

void mov_reg64_reg64(const x86::Gp &dst, const x86::Gp &src)
{
    if (dst != src) assembler().mov(dst, src);
}

void set_reg32_cc(const x86::Gp &reg, x86::CondCode condition)
{
    auto &a = assembler();
    a.set(condition, reg.r8());
    a.movzx(reg.r32(), reg.r8());
}

static void patch_rel32(int32_t disp_pos, int32_t target)
{
    const int32_t rel = target - (disp_pos + 4);
    std::memcpy(*g_state.assembler.inst_pointer + disp_pos, &rel, sizeof(rel));
}

void je_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJe, mi_addr);
}

void mov_reg64_imm64(const x86::Gp &reg, uintptr_t imm64)
{
    auto &a = assembler();
    if (imm64 <= UINT32_MAX)
        a.mov(reg.r32(), static_cast<uint32_t>(imm64));
    else if (static_cast<int64_t>(imm64) == static_cast<int32_t>(imm64))
        a.mov(reg, static_cast<int32_t>(imm64));
    else if (const auto disp = base_displacement(imm64); disp >= INT32_MIN && disp <= INT32_MAX)
        a.lea(reg, x86::ptr(x86::r15, static_cast<int32_t>(disp)));
    else
        a.mov(reg, imm64);
}

void lea_reg32_reg32_imm32(const x86::Gp &dst, const x86::Gp &base, int32_t disp)
{
    if (disp)
        assembler().lea(dst.r32(), x86::ptr(base, disp));
    else
        mov_reg32_reg32(dst, base);
}

void mov_m64_imm64(void *_m64, uintptr_t imm64)
{
    auto &a = assembler();
    if (static_cast<int64_t>(imm64) == static_cast<int32_t>(imm64))
    {
        a.mov(state_mem(_m64, 8), static_cast<int32_t>(imm64));
        return;
    }

    mov_reg64_imm64(x86::rax, imm64);
    a.mov(state_mem(_m64, 8), x86::rax);
}

void je_loop_body(uint32_t offset)
{
    // Both endpoints are in the same already-laid-out text fragment.
    assembler().je(AsmJitCode::active()->label_at(offset));
}

void jmp_loop_body(uint32_t offset)
{
    assembler().jmp(AsmJitCode::active()->label_at(offset));
}

void jmp(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJmp, mi_addr);
}

void call_reg64(const x86::Gp &reg)
{
    auto &a = assembler();
    // Preserve R11 and align the stack before publishing the callee's return slot.
    a.push(x86::r11);
    a.lea(x86::rcx, x86::ptr(x86::rsp, -8));
    a.mov(state_mem(&g_state.runtime.return_address, 8), x86::rcx);
    a.call(reg);
    a.pop(x86::r11);
}

void call_shared_helper(const unsigned char *const *entry)
{
    auto &a = assembler();
    // Keep the same stack layout as call_reg64. The helper publishes the return slot.
    a.push(x86::r11);
    a.call(state_mem(entry, 8));
    a.pop(x86::r11);
}

void mov_reg32_reg32(const x86::Gp &dst, const x86::Gp &src)
{
    if (dst != src) assembler().mov(dst.r32(), src.r32());
}

} // namespace Core::Dynarec
