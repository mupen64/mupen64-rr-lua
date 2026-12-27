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
#include <R4300/x86_64/RegCache.hpp>
#include <Alloc.hpp>
#include <format>
#include <span>
#include <vector>

namespace x86 = asmjit::x86;
using x86::gpb;
using x86::gpd;
using x86::gpq;
namespace Inst = x86::Inst;
using dynarec::emit;
using dynarec::indexed_mem;
using dynarec::state_mem;

struct SlowPath
{
    int32_t branch;
    int32_t branch2{-1};
    int32_t entry2_offset{};
    int32_t continuation;
    int32_t start;
    int32_t return_branch;
};

namespace
{
struct AssemblerInternal
{
    std::vector<SlowPath> slow_paths;
    std::vector<unsigned char> slow_path_code;
    std::vector<int32_t> interrupt_delivery_calls;
};

AssemblerInternal g_assembleri;
} // namespace

static void patch_rel32(int32_t disp_pos, int32_t target);
static void emit_slow_paths();
static void finalize_interrupt_delivery(precomp_block *block);

void dynarec_init_assembler(void *block_jumps_table, int32_t block_jumps_number)
{
    dynarec_invalidate_jump_cache();
    g_assembleri.slow_paths.clear();
    g_assembleri.slow_path_code.clear();
    g_assembleri.interrupt_delivery_calls.clear();
    dynarec_init_jumps(block_jumps_table, block_jumps_number);
}

#define X64_JUMP_STUB_REG 2

void dynarec_finalize_code(precomp_instr *dest, int32_t start, int32_t end, precomp_block *block)
{
    uint32_t real_code_length;
    uintptr_t addr_dest;
    build_wrappers(dest, start, end, block);
    emit_slow_paths();
    finalize_interrupt_delivery(block);
    real_code_length = g_dynarec.assembler.code_length;

    for (const auto &jump : dynarec_jumps())
    {
        g_dynarec.assembler.code_length = jump.pc_addr;
        uintptr_t jmp_pc = (uintptr_t)block->code + g_dynarec.assembler.code_length;
        uintptr_t jmp_next = jmp_pc + 4;

        if (dest[(jump.mi_addr - dest[0].addr) / 4].reg_cache_infos.need_map)
        {
            addr_dest = (uintptr_t)&dest[(jump.mi_addr - dest[0].addr) / 4].reg_cache_infos.jump_wrapper[0];
            uintptr_t stub_addr = (uintptr_t)block->code + real_code_length;
            int32_t disp = (int32_t)(stub_addr - jmp_next);
            put32((uint32_t)disp);
            g_dynarec.assembler.code_length = real_code_length;
            mov_reg64_imm64(X64_JUMP_STUB_REG, addr_dest);
            emit(Inst::kIdJmp, gpq(X64_JUMP_STUB_REG));
            real_code_length = g_dynarec.assembler.code_length;
        }
        else
        {
            uintptr_t target = (uintptr_t)block->code + (uintptr_t)dest[(jump.mi_addr - dest[0].addr) / 4].local_addr;
            int32_t disp = (int32_t)(target - jmp_next);
            put32((uint32_t)disp);
        }
    }
    g_dynarec.assembler.code_length = real_code_length;
    dynarec_invalidate_jump_cache();
}

void debug()
{
}

static void grow_buffer(size_t required)
{
    constexpr auto capacity_limit = static_cast<size_t>(INT32_MAX);
    const auto old_size = static_cast<size_t>(g_dynarec.assembler.max_code_length);
    const auto new_size = std::max(required, std::min(old_size + old_size / 2, capacity_limit));
    auto *new_buffer =
        new_size <= capacity_limit ? grow_dynarec_code(*g_dynarec.assembler.inst_pointer, old_size, new_size) : nullptr;
    if (!new_buffer)
    {
        g_core->log_error(std::format("[Dynarec] FATAL: code buffer growth failed (code_length={}, max_code_length={})",
            g_dynarec.assembler.code_length, g_dynarec.assembler.max_code_length));
        abort();
    }
    *g_dynarec.assembler.inst_pointer = new_buffer;
    g_dynarec.assembler.max_code_length = static_cast<int32_t>(new_size);
}

void reserve_code(size_t required)
{
    if (required > static_cast<size_t>(g_dynarec.assembler.max_code_length)) [[unlikely]]
        grow_buffer(required);
}

void dynarec::append_code(std::span<const unsigned char> bytes)
{
    const auto pos = g_dynarec.assembler.code_length;
    reserve_code(static_cast<size_t>(pos) + bytes.size());
    std::memcpy(*g_dynarec.assembler.inst_pointer + pos, bytes.data(), bytes.size());
    g_dynarec.assembler.code_length = pos + static_cast<int32_t>(bytes.size());
}

void put32(uint32_t value)
{
    dynarec::append_code({reinterpret_cast<const unsigned char *>(&value), sizeof(value)});
}

uintptr_t dynarec_get_base()
{
    return reinterpret_cast<uintptr_t>(&g_r4300.reg[16]);
}

dynarec::AsmJitEncoder &dynarec::instruction_encoder()
{
    static dynarec::AsmJitEncoder encoder{asmjit::Arch::kX64};
    return encoder;
}

namespace
{
template <typename Displacement> void emit_relative(asmjit::InstId id, Displacement displacement)
{
    dynarec::append_code(dynarec::instruction_encoder().encode_relative(id, displacement));
}

void emit_guest_jump(asmjit::InstId id, uint32_t guest_addr)
{
    emit_relative(id, int32_t{0});
    dynarec_add_jump(g_dynarec.assembler.code_length - sizeof(int32_t), guest_addr);
}

int64_t base_displacement(uintptr_t addr)
{
    return static_cast<int64_t>(addr - dynarec_get_base());
}

} // namespace

x86::Mem dynarec::state_mem(const void *addr, uint32_t size)
{
    const auto address = reinterpret_cast<uintptr_t>(addr);
    const auto disp = base_displacement(address);
    if (disp >= INT32_MIN && disp <= INT32_MAX) return x86::ptr(x86::r15, static_cast<int32_t>(disp), size);

    emit(Inst::kIdMov, x86::r11, address);
    return x86::ptr(x86::r11, 0, size);
}

x86::Mem dynarec::indexed_mem(uintptr_t addr, int32_t index, uint32_t size, uint32_t shift, int32_t scratch)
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

void build_wrapper(precomp_instr *instr, precomp_block *block)
{
    auto *code = instr->reg_cache_infos.jump_wrapper;
    const auto saved_pointer = g_dynarec.assembler.inst_pointer;
    const auto saved_length = g_dynarec.assembler.code_length;
    const auto saved_capacity = g_dynarec.assembler.max_code_length;
    g_dynarec.assembler.inst_pointer = &code;
    g_dynarec.assembler.code_length = 0;
    g_dynarec.assembler.max_code_length = sizeof(instr->reg_cache_infos.jump_wrapper);

    constexpr int32_t wrapper_offset =
        offsetof(precomp_instr, reg_cache_infos) + offsetof(reg_cache_struct, jump_wrapper);

    if (instr->reg_cache_infos.need_cop1_check)
    {
        emit(Inst::kIdTest, state_mem(reinterpret_cast<const unsigned char *>(&core_Status) + 3, 1),
            static_cast<uint8_t>(cop1_usable_mask >> 24));
        jne_rj(0);
        const int32_t cop1_ok = g_dynarec.assembler.code_length - 1;
        const auto instr_rip_offset = wrapper_offset + g_dynarec.assembler.code_length + 7;
        emit(Inst::kIdLea, x86::r10, x86::ptr(x86::rip, -instr_rip_offset));
        emit(Inst::kIdMov, state_mem(&g_r4300.PC, 8), x86::r10);
        dynarec_emit_jump_cop1_unusable();
        rj_patch(cop1_ok);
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
                emit(Inst::kIdMovsd, x86::xmm(xmm), state_mem(&g_r4300.reg_cop1_fgr_64[0], 8));
            else
                emit(Inst::kIdMovss, x86::xmm(xmm), state_mem(&g_r4300.reg_cop1_fgr_64[0], 4));
        }
        else if (is_double)
        {
            emit(Inst::kIdMov, x86::r10, state_mem(&g_r4300.reg_cop1_double[fpr], 8));
            emit(Inst::kIdMovsd, x86::xmm(xmm), x86::qword_ptr(x86::r10));
        }
        else
        {
            emit(Inst::kIdMov, x86::r10, state_mem(&g_r4300.reg_cop1_simple[fpr], 8));
            emit(Inst::kIdMovss, x86::xmm(xmm), x86::dword_ptr(x86::r10));
        }
    }

    emit(Inst::kIdMov, x86::r10, state_mem(&block->code, 8));

    constexpr int32_t local_addr_offset = offsetof(precomp_instr, local_addr);
    emit(Inst::kIdMov, x86::r11d, x86::dword_ptr(x86::rip));
    patch_rel32(g_dynarec.assembler.code_length - sizeof(int32_t), local_addr_offset - wrapper_offset);
    emit(Inst::kIdAdd, x86::r10, x86::r11);
    emit(Inst::kIdJmp, x86::r10);

    assert(g_dynarec.assembler.code_length <= g_dynarec.assembler.max_code_length);
    g_dynarec.assembler.inst_pointer = saved_pointer;
    g_dynarec.assembler.code_length = saved_length;
    g_dynarec.assembler.max_code_length = saved_capacity;
}

void jae_near_rj(uint32_t saut)
{
    emit_relative(Inst::kIdJae, saut);
}

void jz_near_rj(uint32_t saut)
{
    je_near_rj(saut);
}

void jp_near_rj(uint32_t saut)
{
    emit_relative(Inst::kIdJp, saut);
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
    auto &encoder = dynarec::instruction_encoder();
    dynarec::check_asmjit(encoder.begin().set(cc, gpb(reg)));
    dynarec::append_code(encoder.bytes());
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

void jne_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJne, saut);
}

void rj_patch(int32_t disp_pos)
{
    int32_t rel = g_dynarec.assembler.code_length - (disp_pos + 1);
    // rel8 range check: forward short jumps must fit in a signed byte.
    if (rel < -128 || rel > 127)
    {
        g_core->log_error(
            std::format("[Dynarec] FATAL: rj_patch rel8 out of range ({}) at disp_pos={}", rel, disp_pos));
        abort();
    }
    (*g_dynarec.assembler.inst_pointer)[disp_pos] = (unsigned char)(int8_t)rel;
}

static void patch_rel32(int32_t disp_pos, int32_t target)
{
    const int32_t rel = target - (disp_pos + 4);
    std::memcpy(*g_dynarec.assembler.inst_pointer + disp_pos, &rel, sizeof(rel));
}

void rj_patch_near(int32_t disp_pos)
{
    patch_rel32(disp_pos, g_dynarec.assembler.code_length);
}

void dynarec_patch_local_je(int32_t disp_pos, precomp_instr *delay_slot)
{
    constexpr int32_t bytes_saved = 4;
    const int32_t body_start = disp_pos + bytes_saved;
    const int32_t rel = g_dynarec.assembler.code_length - body_start;
    if (rel > INT8_MAX)
    {
        rj_patch_near(disp_pos);
        return;
    }

    auto *code = *g_dynarec.assembler.inst_pointer;
    const auto branch = dynarec::instruction_encoder().encode_relative(Inst::kIdJe, static_cast<uint8_t>(rel));
    std::memcpy(code + disp_pos - branch.size(), branch.data(), branch.size());
    std::memmove(code + disp_pos, code + body_start, rel);
    dynarec_adjust_jump_offsets(body_start, bytes_saved);

    for (auto path = g_assembleri.slow_paths.rbegin();
        path != g_assembleri.slow_paths.rend() && path->branch >= body_start; ++path)
    {
        path->branch -= bytes_saved;
        if (path->branch2 >= body_start) path->branch2 -= bytes_saved;
        path->continuation -= bytes_saved;
    }

    auto &calls = g_assembleri.interrupt_delivery_calls;
    for (auto call = calls.rbegin(); call != calls.rend() && *call >= body_start; ++call) *call -= bytes_saved;

    if (delay_slot && delay_slot->local_addr >= static_cast<uint32_t>(body_start) &&
        delay_slot->local_addr <= static_cast<uint32_t>(g_dynarec.assembler.code_length))
        delay_slot->local_addr -= bytes_saved;
    g_dynarec.assembler.code_length -= bytes_saved;
}

void call_interrupt_delivery()
{
    call_near_rj(0);
    g_assembleri.interrupt_delivery_calls.push_back(g_dynarec.assembler.code_length - sizeof(int32_t));
}

static void finalize_interrupt_delivery(precomp_block *block)
{
    auto &calls = g_assembleri.interrupt_delivery_calls;
    if (calls.empty()) return;

    if (!block->interrupt_delivery_offset)
    {
        emit(Inst::kIdUd2);
        block->interrupt_delivery_offset = g_dynarec.assembler.code_length;
        dynarec_emit_interrupt_delivery();
    }

    for (const int32_t call : calls) patch_rel32(call, block->interrupt_delivery_offset);
    calls.clear();
}

void defer_slow_path_with_entry(int32_t branch, int32_t branch2, int32_t entry2_offset, int32_t continuation)
{
    // Emit with the current register cache and guest PC, then set the bytes aside.
    // All references in the body must be position independent when copied.
    jmp_imm(0);
    const auto start = static_cast<int32_t>(g_assembleri.slow_path_code.size());
    const auto return_branch = start + g_dynarec.assembler.code_length - continuation - 4;
    g_assembleri.slow_paths.push_back({branch, branch2, entry2_offset, continuation, start, return_branch});
    g_assembleri.slow_path_code.insert(g_assembleri.slow_path_code.end(),
        *g_dynarec.assembler.inst_pointer + continuation,
        *g_dynarec.assembler.inst_pointer + g_dynarec.assembler.code_length);
    g_dynarec.assembler.code_length = continuation;
}

void defer_slow_path(int32_t branch, int32_t continuation)
{
    defer_slow_path_with_entry(branch, -1, 0, continuation);
}

static void emit_slow_paths()
{
    if (g_assembleri.slow_paths.empty()) return;

    // The main code ends in a block exit. Guard against falling into a helper
    // that expects registers prepared by a particular memory instruction.
    emit(Inst::kIdUd2);
    const int32_t start = g_dynarec.assembler.code_length;
    const auto size = static_cast<int32_t>(g_assembleri.slow_path_code.size());
    reserve_code(static_cast<size_t>(start) + size);
    std::memcpy(*g_dynarec.assembler.inst_pointer + start, g_assembleri.slow_path_code.data(), size);
    g_dynarec.assembler.code_length = start + size;

    for (const auto &path : g_assembleri.slow_paths)
    {
        patch_rel32(path.branch, start + path.start);
        if (path.branch2 >= 0) patch_rel32(path.branch2, start + path.start + path.entry2_offset);
        patch_rel32(start + path.return_branch, path.continuation);
    }

    g_assembleri.slow_paths.clear();
    g_assembleri.slow_path_code.clear();
}

void je_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJe, saut);
}

void jb_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJb, saut);
}

void jbe_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJbe, saut);
}

void ja_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJa, saut);
}

void jae_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJae, saut);
}

void jle_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJle, saut);
}

void jge_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJge, saut);
}

void jg_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJg, saut);
}

void jl_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJl, saut);
}

void jp_rj(unsigned char saut)
{
    emit_relative(Inst::kIdJp, saut);
}

void je_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJe, mi_addr);
}

void je_near_rj(uint32_t saut)
{
    emit_relative(Inst::kIdJe, saut);
}

void jl_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJl, mi_addr);
}

void jl_near_rj(uint32_t saut)
{
    emit_relative(Inst::kIdJl, saut);
}

void jne_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJne, mi_addr);
}

void jne_near_rj(uint32_t saut)
{
    emit_relative(Inst::kIdJne, saut);
}

void jge_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJge, mi_addr);
}

void jge_near_rj(uint32_t saut)
{
    emit_relative(Inst::kIdJge, saut);
}

void jg_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJg, mi_addr);
}

void jle_near(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJle, mi_addr);
}

void jle_near_rj(uint32_t saut)
{
    emit_relative(Inst::kIdJle, saut);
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

void jmp_imm(int32_t saut)
{
    emit_relative(Inst::kIdJmp, saut);
}

void jmp_imm_short(char saut)
{
    emit_relative(Inst::kIdJmp, static_cast<uint8_t>(saut));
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

void jmp(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJmp, mi_addr);
}

void call_reg64(uint32_t reg32)
{
    // Preserve R11 and align the stack before publishing the callee's return slot.
    emit(Inst::kIdPush, x86::r11);
    emit(Inst::kIdLea, x86::rcx, x86::ptr(x86::rsp, -8));
    emit(Inst::kIdMov, state_mem(&g_dynarec.runtime.return_address, 8), x86::rcx);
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
