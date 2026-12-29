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
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
using x86::gpb;
using x86::gpd;
using x86::gpq;
namespace Inst = x86::Inst;

namespace
{
std::vector<int32_t> g_interrupt_delivery_calls;
std::optional<asmjit::Label> g_interrupt_delivery_label;
} // namespace

static void patch_rel32(int32_t disp_pos, int32_t target);
static void finalize_interrupt_delivery(R4300::precomp_block *block);

void reserve_code_buffer(size_t required)
{
    reserve_code(required);
}

void init_assembler(void *block_jumps_table, int32_t block_jumps_number)
{
    invalidate_jump_cache();
    g_interrupt_delivery_calls.clear();
    g_interrupt_delivery_label.reset();
    init_jumps(block_jumps_table, block_jumps_number);
}

constexpr auto jump_stub_reg = EDX;

void finalize_code(R4300::precomp_instr *dest, int32_t start, int32_t end, R4300::precomp_block *block)
{
    const auto hot_start = static_cast<int32_t>(block->code_length);
    const auto hot_end = current_code_length();
    const bool had_interrupt_delivery = block->interrupt_delivery_offset != 0;
    build_wrappers(dest, start, end, block);
    if (g_interrupt_delivery_label)
    {
        emit(Inst::kIdUd2);
        block->interrupt_delivery_offset = current_code_length();
        bind(*g_interrupt_delivery_label);
        g_interrupt_delivery_label.reset();
        emit_interrupt_delivery();
    }
    const auto text_end = current_code_length();
    if (auto *code = AsmJitCode::active())
    {
        code->finish();
        code->deactivate();
    }
    const auto after_asmjit = g_state.assembler.code_length;
    finalize_interrupt_delivery(block);
    const auto coalesced_start = g_state.assembler.code_length;
    emit_coalesced_entry_stubs(dest, block);
    const auto coalesced_end = g_state.assembler.code_length;

    struct PendingMapEntry
    {
        int32_t offset;
        int32_t size;
        uint32_t addr;
    };
    const bool record_map = perf_map_enabled();
    std::vector<PendingMapEntry> inline_wrapper_entries;

    std::unordered_map<uint32_t, int32_t> inline_wrappers;
    for (const auto &jump : jumps())
    {
        auto &target = dest[(jump.mi_addr - dest[0].addr) / 4];
        if (!target.reg_cache_infos.need_map || is_coalesced_interior_instruction(jump.mi_addr))
        {
            patch_rel32(jump.pc_addr, target.local_addr);
            continue;
        }
        if (target.reg_cache_infos.need_cop1_check)
        {
            patch_rel32(jump.pc_addr, g_state.assembler.code_length);
            mov_reg64_imm64(jump_stub_reg, reinterpret_cast<uintptr_t>(target.reg_cache_infos.jump_wrapper));
            emit(Inst::kIdJmp, gpq(jump_stub_reg));
            continue;
        }

        const auto wrapper_start = g_state.assembler.code_length;
        auto [it, inserted] = inline_wrappers.emplace(jump.mi_addr, wrapper_start);
        if (inserted)
        {
            // Emit the register reload stub inline in block->code and finish with a direct jmp rel32
            // to target.local_addr, avoiding the cold jump_wrapper hop and both indirect jumps.
            for (const auto host : cache_registers)
            {
                if (auto *source = target.reg_cache_infos.needed_register(host))
                    emit(Inst::kIdMov, gpq(host), state_mem(source, 8));
            }
            for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
            {
                const uint8_t encoded = target.reg_cache_infos.needed_xmm[slot];
                if (!encoded) continue;
                const int32_t xmm = xmm_cache_first + slot;
                const bool is_double = encoded > 32;
                const uint8_t fpr = static_cast<uint8_t>(is_double ? encoded - 33 : encoded - 1);
                if (fpr == 0)
                {
                    if (is_double)
                        emit(Inst::kIdMovsd, x86::xmm(xmm), state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 8));
                    else
                        emit(Inst::kIdMovss, x86::xmm(xmm), state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 4));
                }
                else if (is_double)
                {
                    emit(Inst::kIdMov, x86::r10, state_mem(&R4300::g_state.reg_cop1_double[fpr], 8));
                    emit(Inst::kIdMovsd, x86::xmm(xmm), x86::qword_ptr(x86::r10));
                }
                else
                {
                    emit(Inst::kIdMov, x86::r10, state_mem(&R4300::g_state.reg_cop1_simple[fpr], 8));
                    emit(Inst::kIdMovss, x86::xmm(xmm), x86::dword_ptr(x86::r10));
                }
            }
            const auto rel = static_cast<int32_t>(target.local_addr) - (g_state.assembler.code_length + 5);
            append_code(instruction_encoder().encode_relative(Inst::kIdJmp, rel));
            if (record_map)
                inline_wrapper_entries.push_back(
                    {wrapper_start, g_state.assembler.code_length - wrapper_start, jump.mi_addr});
        }
        patch_rel32(jump.pc_addr, it->second);
    }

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
            [](const InstrRange &a, const InstrRange &b) { return a.local_addr < b.local_addr; });
        for (size_t i = 0; i < instrs.size(); ++i)
        {
            const uint32_t next = (i + 1 < instrs.size()) ? instrs[i + 1].local_addr : static_cast<uint32_t>(hot_end);
            if (next <= instrs[i].local_addr) continue;
            const auto op =
                instrs[i].src == 0 ? std::string_view{"NOP"} : opcode_name(R4300::identify_opcode(instrs[i].src));
            perf_map_record_in_buffer(block->code, instrs[i].local_addr, next - instrs[i].local_addr,
                std::format("dynarec_{:08x}_{}", instrs[i].addr, op));
        }

        if (!had_interrupt_delivery && block->interrupt_delivery_offset > 0)
        {
            const auto id_end =
                (block->interrupt_delivery_offset >= hot_end && block->interrupt_delivery_offset < text_end)
                    ? text_end
                    : coalesced_start;
            if (id_end > block->interrupt_delivery_offset)
                perf_map_record_in_buffer(block->code, static_cast<size_t>(block->interrupt_delivery_offset),
                    static_cast<size_t>(id_end - block->interrupt_delivery_offset),
                    std::format("dynarec_interrupt_delivery_{:08x}", static_cast<uint32_t>(block->start)));
        }
        if (after_asmjit > text_end)
            perf_map_record_in_buffer(block->code, static_cast<size_t>(text_end),
                static_cast<size_t>(after_asmjit - text_end),
                std::format("dynarec_slow_{:08x}", static_cast<uint32_t>(block->start)));
        if (coalesced_end > coalesced_start)
            perf_map_record_in_buffer(block->code, static_cast<size_t>(coalesced_start),
                static_cast<size_t>(coalesced_end - coalesced_start),
                std::format("dynarec_coalesced_stubs_{:08x}", static_cast<uint32_t>(block->start)));
        for (const auto &entry : inline_wrapper_entries)
            perf_map_record_in_buffer(block->code, static_cast<size_t>(entry.offset), static_cast<size_t>(entry.size),
                std::format("dynarec_inline_wrapper_{:08x}", entry.addr));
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

void append_code(std::span<const unsigned char> bytes)
{
    if (auto *assembler = active_assembler())
    {
        check_asmjit(assembler->embed(bytes.data(), bytes.size()));
        return;
    }

    const auto pos = g_state.assembler.code_length;
    reserve_code(static_cast<size_t>(pos) + bytes.size());
    std::memcpy(*g_state.assembler.inst_pointer + pos, bytes.data(), bytes.size());
    g_state.assembler.code_length = pos + static_cast<int32_t>(bytes.size());
}

uintptr_t get_base()
{
    return reinterpret_cast<uintptr_t>(&R4300::g_state.reg[16]);
}

AsmJitEncoder &instruction_encoder()
{
    static AsmJitEncoder encoder{asmjit::Arch::kX64};
    return encoder;
}

namespace
{
template <typename Displacement> void emit_relative(asmjit::InstId id, Displacement displacement)
{
    append_code(instruction_encoder().encode_relative(id, displacement));
}

void emit_guest_jump(asmjit::InstId id, uint32_t guest_addr)
{
    emit_relative(id, int32_t{0});
    add_jump(current_code_length() - sizeof(int32_t), guest_addr);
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

    emit(Inst::kIdMov, x86::r11, address);
    return x86::ptr(x86::r11, 0, size);
}

x86::Mem indexed_mem(uintptr_t addr, int32_t index, uint32_t size, uint32_t shift, int32_t scratch)
{
    const auto disp = base_displacement(addr);
    if (index != ESP && disp >= INT32_MIN && disp <= INT32_MAX)
        return x86::ptr(x86::r15, gpq(index), shift, static_cast<int32_t>(disp), size);

    emit(Inst::kIdMov, gpq(scratch), addr);
    if (shift) return x86::ptr(gpq(scratch), gpq(index), shift, 0, size);

    emit(Inst::kIdAdd, gpq(scratch), gpq(index));
    return x86::ptr(gpq(scratch), 0, size);
}

void call_near_rj(uint32_t rel32)
{
    emit_relative(Inst::kIdCall, rel32);
}

void build_wrapper(R4300::precomp_instr *instr, R4300::precomp_block *block)
{
    auto *code = instr->reg_cache_infos.jump_wrapper;
    const DynarecAssemblerScope scope{true};
    g_state.assembler = {.max_code_length = sizeof(instr->reg_cache_infos.jump_wrapper), .inst_pointer = &code};
    AsmJitCode wrapper;
    const auto entry = code_label();
    bind(entry);

    constexpr int32_t wrapper_offset =
        offsetof(R4300::precomp_instr, reg_cache_infos) + offsetof(R4300::reg_cache_struct, jump_wrapper);

    if (instr->reg_cache_infos.need_cop1_check)
    {
        emit(Inst::kIdTest, state_mem(reinterpret_cast<const unsigned char *>(&R4300::Status()) + 3, 1),
            static_cast<uint8_t>(R4300::cop1_usable_mask >> 24));
        const auto cop1_ok = code_label();
        emit_short(Inst::kIdJne, cop1_ok);
        emit(Inst::kIdLea, x86::r10, x86::ptr(entry, -wrapper_offset));
        emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 8), x86::r10);
        emit_jump_cop1_unusable();
        bind(cop1_ok);
    }

    for (const auto host : cache_registers)
    {
        if (auto *source = instr->reg_cache_infos.needed_register(host))
            emit(Inst::kIdMov, gpq(host), state_mem(source, 8));
    }

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        const uint8_t encoded = instr->reg_cache_infos.needed_xmm[slot];
        if (!encoded) continue;
        const int32_t xmm = xmm_cache_first + slot;
        const bool is_double = encoded > 32;
        const uint8_t fpr = static_cast<uint8_t>(is_double ? encoded - 33 : encoded - 1);
        if (fpr == 0)
        {
            if (is_double)
                emit(Inst::kIdMovsd, x86::xmm(xmm), state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 8));
            else
                emit(Inst::kIdMovss, x86::xmm(xmm), state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 4));
        }
        else if (is_double)
        {
            emit(Inst::kIdMov, x86::r10, state_mem(&R4300::g_state.reg_cop1_double[fpr], 8));
            emit(Inst::kIdMovsd, x86::xmm(xmm), x86::qword_ptr(x86::r10));
        }
        else
        {
            emit(Inst::kIdMov, x86::r10, state_mem(&R4300::g_state.reg_cop1_simple[fpr], 8));
            emit(Inst::kIdMovss, x86::xmm(xmm), x86::dword_ptr(x86::r10));
        }
    }

    emit(Inst::kIdMov, x86::r10, state_mem(&block->code, 8));

    constexpr int32_t local_addr_offset = offsetof(R4300::precomp_instr, local_addr);
    emit(Inst::kIdMov, x86::r11d, x86::dword_ptr(entry, local_addr_offset - wrapper_offset));
    emit(Inst::kIdAdd, x86::r10, x86::r11);
    emit(Inst::kIdJmp, x86::r10);

    assert(g_state.assembler.code_length <= g_state.assembler.max_code_length);
    wrapper.finish();
    if (perf_map_enabled())
        perf_map_record(instr->reg_cache_infos.jump_wrapper, static_cast<size_t>(g_state.assembler.code_length),
            std::format("dynarec_wrapper_{:08x}", static_cast<uint32_t>(instr->addr)));
}

void cmp_reg64_imm32(int32_t reg64, int32_t imm32)
{
    if (imm32 == 0)
        emit(Inst::kIdTest, gpq(reg64), gpq(reg64));
    else
        emit(Inst::kIdCmp, gpq(reg64), imm32);
}

void mov_reg64_imm32(int32_t reg64, int32_t imm32)
{
    if (!imm32)
        emit(Inst::kIdXor, gpd(reg64), gpd(reg64));
    else if (imm32 > 0)
        emit(Inst::kIdMov, gpd(reg64), static_cast<uint32_t>(imm32));
    else
        emit(Inst::kIdMov, gpq(reg64), imm32);
}

void mov_reg64_reg64(int32_t dst, int32_t src)
{
    if (dst != src) emit(Inst::kIdMov, gpq(dst), gpq(src));
}

void add_reg64_imm32(int32_t reg, int32_t imm32)
{
    if (imm32) emit(Inst::kIdAdd, gpq(reg), imm32);
}

void or_reg64_imm32(int32_t reg, int32_t imm32)
{
    if (imm32) emit(Inst::kIdOr, gpq(reg), imm32);
}

void xor_reg64_imm32(int32_t reg, int32_t imm32)
{
    if (imm32) emit(Inst::kIdXor, gpq(reg), imm32);
}

void shl_reg64_imm8(int32_t reg, uint8_t imm8)
{
    if (imm8) emit(Inst::kIdShl, gpq(reg), imm8);
}

void shr_reg64_imm8(int32_t reg, uint8_t imm8)
{
    if (imm8) emit(Inst::kIdShr, gpq(reg), imm8);
}

void sar_reg64_imm8(int32_t reg, uint8_t imm8)
{
    if (imm8) emit(Inst::kIdSar, gpq(reg), imm8);
}

void set_reg8_cc(int32_t reg, X64Condition condition)
{
    const auto cc = static_cast<x86::CondCode>(static_cast<uint8_t>(condition) & 0xF);
    if (auto *assembler = active_assembler())
    {
        check_asmjit(assembler->set(cc, gpb(reg)));
        return;
    }
    auto &encoder = instruction_encoder();
    check_asmjit(encoder.begin().set(cc, gpb(reg)));
    append_code(encoder.bytes());
}

void set_reg32_cc(int32_t reg, X64Condition condition)
{
    set_reg8_cc(reg, condition);
    emit(Inst::kIdMovzx, gpd(reg), gpb(reg));
}

void cmp_reg32_imm8(int32_t reg32, unsigned char imm8)
{
    if (!imm8)
    {
        emit(Inst::kIdTest, gpd(reg32), gpd(reg32));
        return;
    }
    emit(Inst::kIdCmp, gpd(reg32), static_cast<int8_t>(imm8));
}

void cmp_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    if (!imm32)
    {
        emit(Inst::kIdTest, gpd(reg32), gpd(reg32));
        return;
    }
    emit(Inst::kIdCmp, gpd(reg32), static_cast<int32_t>(imm32));
}

void test_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    if (imm32 <= 0x7F)
        emit(Inst::kIdTest, gpb(reg32), imm32);
    else
        emit(Inst::kIdTest, gpd(reg32), imm32);
}

static void patch_rel32(int32_t disp_pos, int32_t target)
{
    const int32_t rel = target - (disp_pos + 4);
    std::memcpy(*g_state.assembler.inst_pointer + disp_pos, &rel, sizeof(rel));
}

void call_interrupt_delivery()
{
    if (g_recomp.dst_block && !g_recomp.dst_block->interrupt_delivery_offset && active_assembler())
    {
        if (!g_interrupt_delivery_label) g_interrupt_delivery_label = code_label();
        emit(Inst::kIdCall, *g_interrupt_delivery_label);
        return;
    }

    // This stub can live in an earlier fragment of the same executable block.
    // Patch these block-relative calls after placing the new fragment.
    call_near_rj(0);
    g_interrupt_delivery_calls.push_back(current_code_length() - sizeof(int32_t));
}

static void finalize_interrupt_delivery(R4300::precomp_block *block)
{
    auto &calls = g_interrupt_delivery_calls;
    if (calls.empty()) return;

    if (!block->interrupt_delivery_offset)
    {
        emit(Inst::kIdUd2);
        block->interrupt_delivery_offset = g_state.assembler.code_length;
        emit_interrupt_delivery();
    }

    for (const int32_t call : calls) patch_rel32(call, block->interrupt_delivery_offset);
    calls.clear();
}

void je_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJe, mi_addr);
}

void jl_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJl, mi_addr);
}

void jne_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJne, mi_addr);
}

void jge_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJge, mi_addr);
}

void jg_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJg, mi_addr);
}

void jle_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJle, mi_addr);
}

void mov_reg64_imm64(int32_t reg32, uintptr_t imm64)
{
    if (imm64 <= UINT32_MAX)
        emit(Inst::kIdMov, gpd(reg32), static_cast<uint32_t>(imm64));
    else if (static_cast<int64_t>(imm64) == static_cast<int32_t>(imm64))
        emit(Inst::kIdMov, gpq(reg32), static_cast<int32_t>(imm64));
    else if (const auto disp = base_displacement(imm64); disp >= INT32_MIN && disp <= INT32_MAX)
        emit(Inst::kIdLea, gpq(reg32), x86::ptr(x86::r15, static_cast<int32_t>(disp)));
    else
        emit(Inst::kIdMov, gpq(reg32), imm64);
}

void lea_reg32_reg32_imm32(int32_t dst, int32_t base, int32_t disp)
{
    if (disp)
        emit(Inst::kIdLea, gpd(dst), x86::ptr(gpq(base), disp));
    else
        mov_reg32_reg32(dst, base);
}

void cmp_eax_imm32(uint32_t imm32)
{
    cmp_reg32_imm32(EAX, imm32);
}

void cmp_rax_imm64(uintptr_t imm64)
{
    mov_reg64_imm64(R11, imm64);
    emit(Inst::kIdCmp, x86::rax, x86::r11);
}

void mov_m64_imm64(void *_m64, uintptr_t imm64)
{
    if (static_cast<int64_t>(imm64) == static_cast<int32_t>(imm64))
    {
        emit(Inst::kIdMov, state_mem(_m64, 8), static_cast<int32_t>(imm64));
        return;
    }

    mov_reg64_imm64(EAX, imm64);
    emit(Inst::kIdMov, state_mem(_m64, 8), x86::rax);
}

void je_loop_body(uint32_t offset)
{
    // Both endpoints are in the same already-laid-out text fragment.
    emit_relative(Inst::kIdJe, static_cast<int32_t>(offset) - current_code_length() - 6);
}

void jmp_loop_body(uint32_t offset)
{
    emit_relative(Inst::kIdJmp, static_cast<int32_t>(offset) - current_code_length() - 5);
}

void jmp(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJmp, mi_addr);
}

void call_reg64(uint32_t reg32)
{
    // Preserve R11 and align the stack before publishing the callee's return slot.
    emit(Inst::kIdPush, x86::r11);
    emit(Inst::kIdLea, x86::rcx, x86::ptr(x86::rsp, -8));
    emit(Inst::kIdMov, state_mem(&g_state.runtime.return_address, 8), x86::rcx);
    emit(Inst::kIdCall, gpq(reg32));
    emit(Inst::kIdPop, x86::r11);
}

void call_shared_helper(const unsigned char *const *entry)
{
    // Keep the same stack layout as call_reg64. The helper publishes the return slot.
    emit(Inst::kIdPush, x86::r11);
    emit(Inst::kIdCall, state_mem(entry, 8));
    emit(Inst::kIdPop, x86::r11);
}

void mov_reg32_reg32(uint32_t reg1, uint32_t reg2)
{
    if (reg1 != reg2) emit(Inst::kIdMov, gpd(reg1), gpd(reg2));
}

void ucomis_xmm_mem(int32_t xmm, const void *value, bool single_precision)
{
    if (single_precision)
        emit(Inst::kIdUcomiss, x86::xmm(xmm), state_mem(value, 4));
    else
        emit(Inst::kIdUcomisd, x86::xmm(xmm), state_mem(value, 8));
}
} // namespace Core::Dynarec
