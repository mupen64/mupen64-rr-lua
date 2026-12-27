/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/x86_64/Assemble.hpp>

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
#include <vector>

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
            jmp_reg64(X64_JUMP_STUB_REG);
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

template <typename T> static void emit_value(const T &value)
{
    constexpr int32_t size = sizeof(value);
    if (g_dynarec.assembler.max_code_length - g_dynarec.assembler.code_length < size) [[unlikely]]
        grow_buffer(static_cast<size_t>(g_dynarec.assembler.code_length) + size);
    const auto pos = g_dynarec.assembler.code_length;
    g_dynarec.assembler.code_length = pos + size;
    std::memcpy(*g_dynarec.assembler.inst_pointer + pos, &value, size);
}

void put8(unsigned char octet)
{
    emit_value(octet);
}

void put32(uint32_t dword)
{
    emit_value(dword);
}

static void put64(uint64_t qword)
{
    emit_value(qword);
}

static void put16(uint16_t word)
{
    emit_value(word);
}

template <typename... Bytes> static void put_bytes(Bytes... bytes)
{
    const unsigned char data[] = {static_cast<unsigned char>(bytes)...};
    emit_value(data);
}

// x64 helper: load a 64-bit immediate into R11 (scratch register)
static void mov_r11_imm64(uintptr_t imm64)
{
    put_bytes(0x49, 0xBB); // mov r11, imm64
    put64(imm64);
}

uintptr_t dynarec_get_base()
{
    return reinterpret_cast<uintptr_t>(&g_r4300.reg[16]);
}

static uint8_t displacement_mode(int32_t disp, int32_t base)
{
    if (disp == 0 && (base & 7) != EBP) return 0;
    return disp >= INT8_MIN && disp <= INT8_MAX ? 0x40 : 0x80;
}

static void emit_displacement(uint8_t mode, int32_t disp)
{
    if (mode == 0x40)
        put8(static_cast<uint8_t>(disp));
    else if (mode == 0x80)
        put32(static_cast<uint32_t>(disp));
}

static bool try_r15_mem_idx(
    const void *addr, int32_t reg, int32_t index, uint8_t scale, bool rex_w, uint16_t opcode, uint8_t prefix = 0)
{
    if (index == ESP) return false;
    const auto disp = static_cast<int64_t>(reinterpret_cast<uintptr_t>(addr) - dynarec_get_base());
    if (disp < INT32_MIN || disp > INT32_MAX) return false;

    const bool indexed = index >= 0;
    const auto mode = displacement_mode(static_cast<int32_t>(disp), R15);
    if (prefix) put8(prefix);
    put8(0x41 | (rex_w ? 8 : 0) | ((reg & 8) >> 1) | (indexed ? (index & 8) >> 2 : 0));
    if (opcode > UINT8_MAX) put8(opcode >> 8);
    put_bytes(opcode, mode | ((reg & 7) << 3) | (indexed ? 4 : 7));
    if (indexed) put8((scale << 6) | ((index & 7) << 3) | 7);
    emit_displacement(mode, static_cast<int32_t>(disp));
    return true;
}

static bool try_r15_mem(const void *addr, int32_t reg, bool rex_w, uint16_t opcode, uint8_t prefix = 0)
{
    return try_r15_mem_idx(addr, reg, -1, 0, rex_w, opcode, prefix);
}

static void emit_fixed_mem(const void *addr, int32_t reg, bool rex_w, uint16_t opcode, uint8_t prefix = 0)
{
    if (try_r15_mem(addr, reg, rex_w, opcode, prefix)) return;
    mov_r11_imm64(reinterpret_cast<uintptr_t>(addr));
    if (prefix) put8(prefix);
    put8(0x41 | (rex_w ? 8 : 0) | ((reg & 8) >> 1));
    if (opcode > UINT8_MAX) put8(opcode >> 8);
    put_bytes(opcode, ((reg & 7) << 3) | 3);
}

void push_reg32(int32_t reg32)
{
    if (reg32 >= 8) put8(0x41);
    put8(0x50 + (reg32 & 7));
}

void pop_reg32(int32_t reg32)
{
    if (reg32 >= 8) put8(0x41);
    put8(0x58 + (reg32 & 7));
}

void mov_eax_memoffs32(void *_memoffs32)
{
    emit_fixed_mem(_memoffs32, EAX, false, 0x8B);
}

void mov_memoffs32_eax(void *_memoffs32)
{
    emit_fixed_mem(_memoffs32, EAX, false, 0x89);
}

void mov_ax_memoffs16(uint16_t *memoffs16)
{
    emit_fixed_mem(memoffs16, EAX, false, 0x8B, 0x66);
}

void mov_memoffs16_ax(uint16_t *memoffs16)
{
    emit_fixed_mem(memoffs16, EAX, false, 0x89, 0x66);
}

void mov_al_memoffs8(unsigned char *memoffs8)
{
    emit_fixed_mem(memoffs8, EAX, false, 0x8A);
}

void or_al_memoffs8(const unsigned char *memoffs8)
{
    emit_fixed_mem(memoffs8, EAX, false, 0x0A);
}

void call_near_rj(uint32_t rel32)
{
    put8(0xE8);
    put32(rel32);
}

void jmp_m64(const void *mem)
{
    emit_fixed_mem(mem, 4, false, 0xFF);
}

void jmp_rip_rel_indirect()
{
    put_bytes(0xFF, 0x25);
    put32(0);
}

void mov_memoffs8_al(unsigned char *memoffs8)
{
    emit_fixed_mem(memoffs8, EAX, false, 0x88);
}

static void emit_base_mem(uint8_t opcode, int32_t reg, int32_t base, int32_t disp, bool rex_w)
{
    const auto mode = displacement_mode(disp, base);
    const auto rex = 0x40 | (rex_w ? 8 : 0) | ((reg & 8) >> 1) | ((base & 8) >> 3);
    if (rex != 0x40) put8(rex);
    put_bytes(opcode, mode | ((reg & 7) << 3) | (base & 7));
    if ((base & 7) == ESP) put8(0x24);
    emit_displacement(mode, disp);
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
        test_m8_imm8(reinterpret_cast<const unsigned char *>(&core_Status) + 3, cop1_usable_mask >> 24);
        jne_rj(0);
        const int32_t cop1_ok = g_dynarec.assembler.code_length - 1;
        const auto instr_rip_offset = wrapper_offset + g_dynarec.assembler.code_length + 7;
        lea_reg64_rip_relative(R10, -instr_rip_offset);
        mov_m64_reg64(&g_r4300.PC, R10);
        dynarec_emit_jump_cop1_unusable();
        rj_patch(cop1_ok);
    }

    for (const auto host : cache_registers)
    {
        if (auto *source = instr->reg_cache_infos.needed_register(host)) mov_reg64_m64(host, source);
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
                movsd_xmm_m64(xmm, &g_r4300.reg_cop1_fgr_64[0]);
            else
                movss_xmm_m32(xmm, &g_r4300.reg_cop1_fgr_64[0]);
        }
        else if (is_double)
        {
            mov_reg64_m64(R10, &g_r4300.reg_cop1_double[fpr]);
            movsd_xmm_preg64(xmm, R10);
        }
        else
        {
            mov_reg64_m64(R10, &g_r4300.reg_cop1_simple[fpr]);
            movss_xmm_preg64(xmm, R10);
        }
    }

    mov_reg64_m64(R10, &block->code);

    constexpr int32_t local_addr_offset = offsetof(precomp_instr, local_addr);
    put_bytes(0x44, 0x8B, 0x1D); // mov r11d, [rip + disp32]
    const auto next_rip_offset = wrapper_offset + g_dynarec.assembler.code_length + int32_t{sizeof(int32_t)};
    put32(static_cast<uint32_t>(local_addr_offset - next_rip_offset));
    add_reg64_reg64(R10, R11);
    jmp_reg64(R10);

    assert(g_dynarec.assembler.code_length <= g_dynarec.assembler.max_code_length);
    g_dynarec.assembler.inst_pointer = saved_pointer;
    g_dynarec.assembler.code_length = saved_length;
    g_dynarec.assembler.max_code_length = saved_capacity;
}

static void emit_reg32(uint16_t opcode, uint32_t reg, uint32_t rm)
{
    if ((reg | rm) & 8) put8(0x40 | ((reg & 8) >> 1) | ((rm & 8) >> 3));
    if (opcode > UINT8_MAX) put8(opcode >> 8);
    put_bytes(static_cast<uint8_t>(opcode), 0xC0 | ((reg & 7) << 3) | (rm & 7));
}

static void emit_reg64(uint16_t opcode, uint32_t reg, uint32_t rm)
{
    put8(0x48 | ((reg & 8) >> 1) | ((rm & 8) >> 3));
    if (opcode > UINT8_MAX) put8(opcode >> 8);
    put_bytes(static_cast<uint8_t>(opcode), 0xC0 | ((reg & 7) << 3) | (rm & 7));
}

static void emit_reg64_alu_imm(int32_t reg, uint8_t operation, int32_t imm)
{
    if (imm >= INT8_MIN && imm <= INT8_MAX)
    {
        emit_reg64(0x83, operation, reg);
        put8(static_cast<uint8_t>(imm));
    }
    else
    {
        if (reg == EAX)
            put_bytes(0x48, static_cast<uint8_t>(0x05 + (operation << 3)));
        else
            emit_reg64(0x81, operation, reg);
        put32(static_cast<uint32_t>(imm));
    }
}

static bool fits_signed_byte(uint32_t imm)
{
    return static_cast<int32_t>(imm) >= INT8_MIN && static_cast<int32_t>(imm) <= INT8_MAX;
}

static void emit_reg32_alu_imm(int32_t reg, uint8_t operation, uint32_t imm)
{
    if (fits_signed_byte(imm))
    {
        emit_reg32(0x83, operation, reg);
        put8(static_cast<uint8_t>(imm));
    }
    else
    {
        if (reg == EAX)
            put8(0x05 + (operation << 3));
        else
            emit_reg32(0x81, operation, reg);
        put32(imm);
    }
}

static void emit_mem32_alu_imm(void *mem, uint8_t operation, uint32_t imm)
{
    const bool short_imm = fits_signed_byte(imm);
    emit_fixed_mem(mem, operation, false, short_imm ? 0x83 : 0x81);
    if (short_imm)
        put8(static_cast<uint8_t>(imm));
    else
        put32(imm);
}

void test_reg32(int32_t reg)
{
    emit_reg32(0x85, reg, reg);
}

void test_reg64(int32_t reg)
{
    emit_reg64(0x85, reg, reg);
}

void btr_reg32_imm8(int32_t reg, uint8_t bit)
{
    emit_reg32(0x0FBA, 6, reg);
    put8(bit);
}

void cmp_m32_reg32_indexed(int32_t index_reg, uintptr_t addr64, int32_t reg32)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), reg32, index_reg, 0, false, 0x39)) return;
    mov_r11_imm64(addr64);
    put_bytes(0x49 | (((index_reg >> 3) & 1) << 2), 0x01, 0xC0 | ((index_reg & 7) << 3) | 3);
    put_bytes(0x41 | ((reg32 & 8) >> 1), 0x39, ((reg32 & 7) << 3) | 3);
}

void mov_m64_reg64_indexed(int32_t index_reg, uintptr_t addr64, int32_t reg64)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), reg64, index_reg, 0, true, 0x89)) return;
    mov_r11_imm64(addr64);
    put_bytes(0x49 | (((index_reg >> 3) & 1) << 2), 0x01, 0xC0 | ((index_reg & 7) << 3) | 3);
    put_bytes(0x49 | ((reg64 & 8) >> 1), 0x89, ((reg64 & 7) << 3) | 3);
}

void jmp_m64_indexed(int32_t index_reg, uintptr_t addr64)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), 4, index_reg, 0, false, 0xFF)) return;
    mov_r11_imm64(addr64);
    put_bytes(0x49 | (((index_reg >> 3) & 1) << 2), 0x01, 0xC0 | ((index_reg & 7) << 3) | 3);
    put_bytes(0x41, 0xFF, 0x23);
}

void mov_reg8_m8_indexed(int32_t reg8, int32_t index_reg, uintptr_t addr64)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), reg8, index_reg, 0, false, 0x8A)) return;
    mov_r11_imm64(addr64);
    put_bytes(0x49 | (((index_reg >> 3) & 1) << 2), 0x01, 0xC0 | ((index_reg & 7) << 3) | 3);
    put_bytes(0x41 | ((reg8 & 8) >> 1), 0x8A, ((reg8 & 7) << 3) | 3);
}

void or_reg8_m8_indexed(int32_t reg8, int32_t index_reg, uintptr_t addr64)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), reg8, index_reg, 0, false, 0x0A)) return;
    mov_r11_imm64(addr64);
    put_bytes(0x49 | (((index_reg >> 3) & 1) << 2), 0x01, 0xC0 | ((index_reg & 7) << 3) | 3);
    put_bytes(0x41 | ((reg8 & 8) >> 1), 0x0A, ((reg8 & 7) << 3) | 3);
}

void jae_near_rj(uint32_t saut)
{
    put_bytes(0x0F, 0x83);
    put32(saut);
}

void jz_near_rj(uint32_t saut)
{
    je_near_rj(saut);
}

void jp_near_rj(uint32_t saut)
{
    put_bytes(0x0F, 0x8A);
    put32(saut);
}

void cmovne_reg32_reg32(int32_t dst, int32_t src)
{
    emit_reg32(0x0F45, dst, src);
}

void cmp_reg64_imm32(int32_t reg64, int32_t imm32)
{
    if (imm32 == 0)
        test_reg64(reg64);
    else
        emit_reg64_alu_imm(reg64, 7, imm32);
}

void mov_reg64_imm32(int32_t reg64, int32_t imm32)
{
    if (!imm32)
    {
        xor_reg32_reg32(reg64, reg64);
        return;
    }
    if (imm32 > 0)
    {
        mov_reg32_imm32(reg64, static_cast<uint32_t>(imm32));
        return;
    }
    emit_reg64(0xC7, 0, reg64);
    put32(static_cast<uint32_t>(imm32));
}

void movsx_reg64_m8(int32_t reg64, const void *m8)
{
    emit_fixed_mem(m8, reg64, true, 0x0FBE);
}

void movsx_reg64_m16(int32_t reg64, const void *m16)
{
    emit_fixed_mem(m16, reg64, true, 0x0FBF);
}

void movsxd_reg64_m32(int32_t reg64, const void *m32)
{
    emit_fixed_mem(m32, reg64, true, 0x63);
}

void set_reg8_cc_np(int32_t reg)
{
    if (reg >= 4) put8(0x40 | ((reg & 8) >> 3));
    put_bytes(0x0F, 0x9B, 0xC0 | (reg & 7));
}

void set_reg8_cc_p(int32_t reg)
{
    if (reg >= 4) put8(0x40 | ((reg & 8) >> 3));
    put_bytes(0x0F, 0x9A, 0xC0 | (reg & 7));
}

void set_reg8_cc_be(int32_t reg)
{
    if (reg >= 4) put8(0x40 | ((reg & 8) >> 3));
    put_bytes(0x0F, 0x96, 0xC0 | (reg & 7));
}

void ror_reg64_imm8(int32_t reg64, uint8_t imm8)
{
    put_bytes(0x48 | ((reg64 & 8) >> 3), 0xC1, 0xC8 | (reg64 & 7), imm8);
}

void mov_reg64_m64_indexed(int32_t dst_reg, int32_t index_reg, uintptr_t addr64)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), dst_reg, index_reg, 0, true, 0x8B)) return;
    mov_r11_imm64(addr64);
    put_bytes(0x49 | (((index_reg >> 3) & 1) << 2), 0x01, 0xC0 | ((index_reg & 7) << 3) | 3);
    put_bytes(0x49 | ((dst_reg & 8) >> 1), 0x8B, ((dst_reg & 7) << 3) | 3);
}

void mov_reg64_reg64(int32_t dst, int32_t src)
{
    if (dst != src) emit_reg64(0x89, src, dst);
}

void sub_reg64_reg64(int32_t dst, int32_t src)
{
    emit_reg64(0x29, src, dst);
}

void and_reg64_reg64(int32_t dst, int32_t src)
{
    emit_reg64(0x21, src, dst);
}

void or_reg64_reg64(int32_t dst, int32_t src)
{
    emit_reg64(0x09, src, dst);
}

void xor_reg64_reg64(int32_t dst, int32_t src)
{
    emit_reg64(0x31, src, dst);
}

void not_reg64(int32_t reg)
{
    emit_reg64(0xF7, 2, reg);
}

void neg_reg64(int32_t reg)
{
    emit_reg64(0xF7, 3, reg);
}

void mul_reg64(int32_t reg)
{
    emit_reg64(0xF7, 4, reg);
}

void add_reg64_imm32(int32_t reg, int32_t imm32)
{
    if (imm32) emit_reg64_alu_imm(reg, 0, imm32);
}

void or_reg64_imm32(int32_t reg, int32_t imm32)
{
    if (imm32) emit_reg64_alu_imm(reg, 1, imm32);
}

void xor_reg64_imm32(int32_t reg, int32_t imm32)
{
    if (imm32) emit_reg64_alu_imm(reg, 6, imm32);
}

static void emit_shift64_imm(int32_t reg, uint8_t operation, uint8_t count)
{
    if (!count) return;
    emit_reg64(count == 1 ? 0xD1 : 0xC1, operation, reg);
    if (count != 1) put8(count);
}

void shl_reg64_imm8(int32_t reg, uint8_t imm8)
{
    emit_shift64_imm(reg, 4, imm8);
}

void shr_reg64_imm8(int32_t reg, uint8_t imm8)
{
    emit_shift64_imm(reg, 5, imm8);
}

void sar_reg64_imm8(int32_t reg, uint8_t imm8)
{
    emit_shift64_imm(reg, 7, imm8);
}

void shl_reg64_cl(int32_t reg)
{
    emit_reg64(0xD3, 4, reg);
}

void shr_reg64_cl(int32_t reg)
{
    emit_reg64(0xD3, 5, reg);
}

void sar_reg64_cl(int32_t reg)
{
    emit_reg64(0xD3, 7, reg);
}

void lea_reg64_reg64_reg64(int32_t dst, int32_t base, int32_t index)
{
    const bool disp8 = (base & 7) == EBP;
    put8(0x48 | ((dst & 8) >> 1) | ((index & 8) >> 2) | ((base & 8) >> 3));
    put_bytes(0x8D, (disp8 ? 0x40 : 0) | ((dst & 7) << 3) | 4, ((index & 7) << 3) | (base & 7));
    if (disp8) put8(0);
}

void mov_reg8_imm8(int32_t reg, uint8_t imm)
{
    // Use the low byte even for registers whose legacy encoding names a high byte.
    if (reg >= 4) put8(0x40 | ((reg & 8) >> 3));
    put_bytes(0xB0 + (reg & 7), imm);
}

void test_reg8(int32_t reg)
{
    if (reg >= 4 && reg < 8) put8(0x40);
    emit_reg32(0x84, reg, reg);
}

void set_reg8_cc(int32_t reg, X64Condition condition)
{
    if (reg >= 4) put8(0x40 | ((reg & 8) >> 3));
    put_bytes(0x0F, static_cast<uint8_t>(condition), 0xC0 | (reg & 7));
}

void set_reg32_cc(int32_t reg, X64Condition condition)
{
    set_reg8_cc(reg, condition);
    if (reg >= 4) put8(0x40 | ((reg & 8) >> 1) | ((reg & 8) >> 3));
    put_bytes(0x0F, 0xB6, 0xC0 | ((reg & 7) << 3) | (reg & 7)); // movzx reg32, reg8
}

void mov_m8_imm8(void *mem, uint8_t imm)
{
    emit_fixed_mem(mem, 0, false, 0xC6);
    put8(imm);
}

void mov_m8_reg8(unsigned char *m8, int32_t reg8)
{
    emit_fixed_mem(m8, reg8, false, 0x88);
}

void mov_reg16_m16(int32_t reg16, uint16_t *m16)
{
    emit_fixed_mem(m16, reg16, false, 0x8B, 0x66);
}

void mov_m16_reg16(uint16_t *m16, int32_t reg16)
{
    emit_fixed_mem(m16, reg16, false, 0x89, 0x66);
}

void cmp_reg32_m32(int32_t reg32, void *_m32)
{
    emit_fixed_mem(_m32, reg32, false, 0x3B);
}

void cmp_reg64_reg64(int32_t reg1, int32_t reg2)
{
    emit_reg64(0x39, reg2, reg1);
}

void cmp_reg32_imm8(int32_t reg32, unsigned char imm8)
{
    if (!imm8)
    {
        test_reg32(reg32);
        return;
    }
    emit_reg32(0x83, 7, reg32);
    put8(imm8);
}

void cmp_preg32pimm32_imm8(int32_t reg32, uint32_t imm32, unsigned char imm8)
{
    put_bytes(0x80, 0xB8 + reg32);
    put32(imm32);
    put8(imm8);
}

void cmp_preg32pimm32_imm8_r11(int32_t reg32, uintptr_t addr64, unsigned char imm8)
{
    if (try_r15_mem_idx((const void *)addr64, 7, reg32, 0, false, 0x80))
    {
        put8(imm8);
        return;
    }
    mov_r11_imm64(addr64);
    // add r11, reg32 (64-bit)
    put_bytes(0x49 | (((reg32 >> 3) & 1) << 2), 0x01, 0xC0 | ((reg32 & 7) << 3) | 3);
    // cmp byte [r11], imm8
    put_bytes(0x41, 0x80, 0x3B, imm8);
}

void cmp_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    if (!imm32)
    {
        test_reg32(reg32);
        return;
    }
    emit_reg32_alu_imm(reg32, 7, imm32);
}

void test_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    if (imm32 <= 0x7F)
    {
        if (reg32 == EAX)
            put8(0xA8);
        else
        {
            if (reg32 >= 4) put8(0x40 | ((reg32 & 8) >> 3));
            put_bytes(0xF6, 0xC0 | (reg32 & 7));
        }
        put8(static_cast<uint8_t>(imm32));
        return;
    }
    if (reg32 == EAX)
        put8(0xA9);
    else
        emit_reg32(0xF7, 0, reg32);
    put32(imm32);
}

void test_m32_imm32(void *_m32, uint32_t imm32)
{
    emit_fixed_mem(_m32, 0, false, 0xF7);
    put32(imm32);
}

void test_m8_imm8(const void *mem, uint8_t imm)
{
    emit_fixed_mem(mem, 0, false, 0xF6);
    put8(imm);
}

void test_al_imm8(unsigned char imm8)
{
    put_bytes(0xA8, imm8);
}

void cmp_al_imm8(unsigned char imm8)
{
    put_bytes(0x3C, imm8);
}

void add_m32_reg32(void *_m32, int32_t reg32)
{
    emit_fixed_mem(_m32, reg32, false, 0x01);
}

void sub_reg32_m32(int32_t reg32, void *_m32)
{
    emit_fixed_mem(_m32, reg32, false, 0x2B);
}

void sub_reg32_reg32(int32_t reg1, int32_t reg2)
{
    emit_reg32(0x29, reg2, reg1);
}

void sub_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    emit_reg32_alu_imm(reg32, 5, imm32);
}

void sub_eax_imm32(uint32_t imm32)
{
    sub_reg32_imm32(EAX, imm32);
}

void jne_rj(unsigned char saut)
{
    put_bytes(0x75, saut);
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
    code[disp_pos - 2] = 0x74;
    code[disp_pos - 1] = static_cast<unsigned char>(rel);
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
    put8(0xE8); // call rel32
    g_assembleri.interrupt_delivery_calls.push_back(g_dynarec.assembler.code_length);
    put32(0);
}

static void finalize_interrupt_delivery(precomp_block *block)
{
    auto &calls = g_assembleri.interrupt_delivery_calls;
    if (calls.empty()) return;

    if (!block->interrupt_delivery_offset)
    {
        ud2();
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
    ud2();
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
    put_bytes(0x74, saut);
}

void jb_rj(unsigned char saut)
{
    put_bytes(0x72, saut);
}

void jbe_rj(unsigned char saut)
{
    put_bytes(0x76, saut);
}

void ja_rj(unsigned char saut)
{
    put_bytes(0x77, saut);
}

void jae_rj(unsigned char saut)
{
    put_bytes(0x73, saut);
}

void jle_rj(unsigned char saut)
{
    put_bytes(0x7E, saut);
}

void jge_rj(unsigned char saut)
{
    put_bytes(0x7D, saut);
}

void jg_rj(unsigned char saut)
{
    put_bytes(0x7F, saut);
}

void jl_rj(unsigned char saut)
{
    put_bytes(0x7C, saut);
}

void jp_rj(unsigned char saut)
{
    put_bytes(0x7A, saut);
}

void je_near(uint32_t mi_addr)
{
    put_bytes(0x0F, 0x84);
    put32(0);
    dynarec_add_jump(g_dynarec.assembler.code_length - 4, mi_addr);
}

void je_near_rj(uint32_t saut)
{
    put_bytes(0x0F, 0x84);
    put32(saut);
}

void jl_near(uint32_t mi_addr)
{
    put_bytes(0x0F, 0x8C);
    put32(0);
    dynarec_add_jump(g_dynarec.assembler.code_length - 4, mi_addr);
}

void jl_near_rj(uint32_t saut)
{
    put_bytes(0x0F, 0x8C);
    put32(saut);
}

void jne_near(uint32_t mi_addr)
{
    put_bytes(0x0F, 0x85);
    put32(0);
    dynarec_add_jump(g_dynarec.assembler.code_length - 4, mi_addr);
}

void jne_near_rj(uint32_t saut)
{
    put_bytes(0x0F, 0x85);
    put32(saut);
}

void jge_near(uint32_t mi_addr)
{
    put_bytes(0x0F, 0x8D);
    put32(0);
    dynarec_add_jump(g_dynarec.assembler.code_length - 4, mi_addr);
}

void jge_near_rj(uint32_t saut)
{
    put_bytes(0x0F, 0x8D);
    put32(saut);
}

void jg_near(uint32_t mi_addr)
{
    put_bytes(0x0F, 0x8F);
    put32(0);
    dynarec_add_jump(g_dynarec.assembler.code_length - 4, mi_addr);
}

void jle_near(uint32_t mi_addr)
{
    put_bytes(0x0F, 0x8E);
    put32(0);
    dynarec_add_jump(g_dynarec.assembler.code_length - 4, mi_addr);
}

void jle_near_rj(uint32_t saut)
{
    put_bytes(0x0F, 0x8E);
    put32(saut);
}

void mov_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    if (reg32 >= 8) put8(0x41);
    put8(0xB8 + (reg32 & 7));
    put32(imm32);
}

void mov_reg64_imm64(int32_t reg32, uintptr_t imm64)
{
    if (imm64 <= UINT32_MAX)
    {
        mov_reg32_imm32(reg32, static_cast<uint32_t>(imm64));
        return;
    }
    if (static_cast<int64_t>(imm64) == static_cast<int32_t>(imm64))
    {
        put_bytes(0x48 | ((reg32 & 8) >> 3), 0xC7, 0xC0 | (reg32 & 7));
        put32(static_cast<uint32_t>(imm64));
        return;
    }
    if (try_r15_mem(reinterpret_cast<const void *>(imm64), reg32, true, 0x8D)) return;

    put_bytes(0x48 | ((reg32 & 8) >> 3), 0xB8 + (reg32 & 7));
    put64(imm64);
}

// x64 helpers for full 64-bit pointer arithmetic / loads. The dynarec's jr/jalr
// same-page fast path must manipulate 64-bit pointers (block/code buffers are
// allocated above 4GB on x64); using the 32-bit emitters truncates the high
// half and makes the computed jump land in a non-executable low address.

void add_reg64_reg64(uint32_t reg1, uint32_t reg2)
{
    emit_reg64(0x01, reg2, reg1);
}

void mov_reg32_preg64(int32_t dst, int32_t base)
{
    // mov r32, [r64]  (32-bit load, 64-bit base, mod=00). base must not be RSP/RBP.
    unsigned char rex = 0x40 | (((dst >> 3) & 1) << 2) | ((base >> 3) & 1);
    if (rex != 0x40) put8(rex);
    put_bytes(0x8B, ((dst & 7) << 3) | (base & 7));
}

void mov_reg64_preg64(int32_t dst, int32_t base)
{
    // mov r64, [r64]  (64-bit load, 64-bit base, mod=00). base must not be RSP/RBP.
    put_bytes(0x48 | (((dst >> 3) & 1) << 2) | ((base >> 3) & 1), 0x8B, ((dst & 7) << 3) | (base & 7));
}

void mov_reg64_preg64pimm32(int32_t dst, int32_t base, int32_t disp)
{
    emit_base_mem(0x8B, dst, base, disp, true);
}

void jmp_imm(int32_t saut)
{
    put8(0xE9);
    put32(saut);
}

void jmp_imm_short(char saut)
{
    put_bytes(0xEB, saut);
}

void dec_reg32(int32_t reg32)
{
    put_bytes(0x48 | ((reg32 >> 3) & 1), 0xFF, 0xC8 | (reg32 & 7));
}

void inc_reg32(int32_t reg32)
{
    // In 64-bit mode, 0x40+reg are REX prefixes, not INC.
    // Use FF /0 (inc r/m) with REX.W for proper 64-bit INC.
    put_bytes(0x48 | ((reg32 >> 3) & 1), 0xFF, 0xC0 | (reg32 & 7));
}

void or_m32_imm32(void *_m32, uint32_t imm32)
{
    emit_mem32_alu_imm(_m32, 1, imm32);
}

void or_m32_reg32(void *_m32, uint32_t reg32)
{
    emit_fixed_mem(_m32, reg32, false, 0x09);
}

void or_reg32_m32(uint32_t reg32, void *_m32)
{
    emit_fixed_mem(_m32, reg32, false, 0x0B);
}

void or_reg32_reg32(uint32_t reg1, uint32_t reg2)
{
    emit_reg32(0x09, reg2, reg1);
}

void and_reg32_reg32(uint32_t reg1, uint32_t reg2)
{
    emit_reg32(0x21, reg2, reg1);
}

void and_m32_imm32(void *_m32, uint32_t imm32)
{
    emit_mem32_alu_imm(_m32, 4, imm32);
}

void and_reg32_m32(uint32_t reg32, void *_m32)
{
    emit_fixed_mem(_m32, reg32, false, 0x23);
}

void xor_reg32_reg32(uint32_t reg1, uint32_t reg2)
{
    emit_reg32(0x31, reg2, reg1);
}

void xor_reg32_m32(uint32_t reg32, void *_m32)
{
    emit_fixed_mem(_m32, reg32, false, 0x33);
}

void add_m32_imm32(void *_m32, uint32_t imm32)
{
    emit_mem32_alu_imm(_m32, 0, imm32);
}

void add_m32_imm8(void *_m32, unsigned char imm8)
{
    emit_fixed_mem(_m32, 0, false, 0x83);
    put8(imm8);
}

void sub_m32_imm32(void *_m32, uint32_t imm32)
{
    emit_mem32_alu_imm(_m32, 5, imm32);
}

void push_imm32(uint32_t imm32)
{
    put8(0x68);
    put32(imm32);
}

void add_reg32_imm8(uint32_t reg32, unsigned char imm8)
{
    emit_reg32(0x83, 0, reg32);
    put8(imm8);
}

void add_reg32_imm32(uint32_t reg32, uint32_t imm32)
{
    emit_reg32_alu_imm(reg32, 0, imm32);
}

void lea_reg32_reg32_reg32(int32_t dst, int32_t base, int32_t index)
{
    // An EBP or R13 base with mod=00 would encode no base.
    const bool disp8 = (base & 7) == EBP;
    if ((dst | base | index) & 8) put8(0x40 | ((dst & 8) >> 1) | ((index & 8) >> 2) | ((base & 8) >> 3));
    put_bytes(0x8D, (disp8 ? 0x40 : 0) | ((dst & 7) << 3) | 4, ((index & 7) << 3) | (base & 7));
    if (disp8) put8(0);
}

void lea_reg32_reg32_imm32(int32_t dst, int32_t base, int32_t disp)
{
    if (!disp)
    {
        mov_reg32_reg32(dst, base);
        return;
    }
    emit_base_mem(0x8D, dst, base, disp, false);
}

void lea_reg64_reg64_imm32(int32_t dst, int32_t base, int32_t disp)
{
    emit_base_mem(0x8D, dst, base, disp, true);
}

void lea_reg64_rip_relative(int32_t dst, int32_t disp)
{
    put_bytes(0x48 | ((dst & 8) >> 1), 0x8D, ((dst & 7) << 3) | 5);
    put32(static_cast<uint32_t>(disp));
}

void inc_m32(void *_m32)
{
    emit_fixed_mem(_m32, 0, false, 0xFF);
}

void cmp_m32_imm32(void *_m32, uint32_t imm32)
{
    emit_mem32_alu_imm(_m32, 7, imm32);
}

void cmp_m32_imm8(void *_m32, unsigned char imm8)
{
    emit_fixed_mem(_m32, 7, false, 0x83);
    put8(imm8);
}

void cmp_m8_imm8(const void *mem, uint8_t imm)
{
    emit_fixed_mem(mem, 7, false, 0x80);
    put8(imm);
}

void cmp_eax_imm32(uint32_t imm32)
{
    cmp_reg32_imm32(EAX, imm32);
}

void cmp_eax_r11()
{
    // REX.W=1, REX.B=1 for r11
    put_bytes(0x49, 0x39, 0xC3); // cmp eax, r11
}

void cmp_rax_r11()
{
    // REX.W=1, REX.B=1 for r11 ; cmp rax, r11
    put_bytes(0x49, 0x3B, 0xC3);
}

// mov rax, [readmemb + index_reg*8] - load 64-bit function pointer from dispatch table
// Uses R11 as scratch to hold the base address
void mov_rax_preg32x4pimm32(int32_t dst_reg, int32_t idx_reg, uintptr_t base_addr)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(base_addr), dst_reg, idx_reg, 3, true, 0x8B)) return;
    // mov r11, base_addr (10 bytes)
    mov_r11_imm64(base_addr);
    // mov rax, [r11 + idx_reg*8] with REX.WB + 8B /r + SIB
    // REX.WB = 0x49 (REX.W=1, REX.B=1 for r11)
    // 8B /r : mod=00, reg=dst_reg (rax=0), r/m=SIB=4 → 0x04 | (dst_reg << 3)
    // SIB : scale=3 (x8), index=idx_reg, base=3 (r11, with REX.B from 0x49)
    put_bytes(0x49, 0x8B, 0x04 | (dst_reg << 3), 0xC0 | (idx_reg << 3) | 3);
}

void mov_rax_r11_idx4(int32_t idx_reg)
{
    // mov rax, [r11 + idx*8] - used after mov_r11_imm64(base)
    // REX.WB = 0x49 (W=1 for rax, B=1 for r11)
    put_bytes(0x49, 0x8B, 0x04, 0xC0 | (idx_reg << 3) | 3);
}

void cmp_rax_imm64(uintptr_t imm64)
{
    mov_reg64_imm64(R11, imm64);
    cmp_rax_r11();
}

void mov_m32_imm32(void *_m32, uint32_t imm32)
{
    emit_fixed_mem(_m32, 0, false, 0xC7);
    put32(imm32);
}

void mov_m64_imm64(void *_m64, uintptr_t imm64)
{
    if (static_cast<int64_t>(imm64) == static_cast<int32_t>(imm64))
    {
        emit_fixed_mem(_m64, 0, true, 0xC7);
        put32(static_cast<uint32_t>(imm64));
        return;
    }

    mov_reg64_imm64(EAX, imm64);
    mov_m64_reg64(_m64, EAX);
}

void jmp(uint32_t mi_addr)
{
    put8(0xE9);
    put32(0);
    dynarec_add_jump(g_dynarec.assembler.code_length - 4, mi_addr);
}

void cdq()
{
    put8(0x99);
}

void cwde()
{
    put8(0x98);
}

void cbw()
{
    put_bytes(0x66, 0x98);
}

void mov_m32_reg32(void *_m32, uint32_t reg32)
{
    emit_fixed_mem(_m32, reg32, false, 0x89);
}

// 64-bit store: mov [mem], reg64 (full 64-bit register save)
void mov_m64_reg64(void *_m64, uint32_t reg64)
{
    emit_fixed_mem(_m64, reg64, true, 0x89);
}

// 64-bit load: mov reg64, [mem] (full 64-bit register load)
void mov_reg64_m64(uint32_t reg64, void *_m64)
{
    emit_fixed_mem(_m64, reg64, true, 0x8B);
}

void ret()
{
    put8(0xC3);
}

void call_reg32(uint32_t reg32)
{
    put_bytes(0xFF, 0xD0 + reg32);
}

// 64-bit call: in long mode, FF /2 (CALL r/m64) uses the full 64-bit
// register by default — no REX.W needed. REX.B only extends the r/m field
// to access r8-r15. Emitting REX.B unconditionally would shift regs 0-7
// to r8-r15 (e.g. EAX=0 → r8 instead of rax), causing calls to wild addresses.
static void call_reg64_impl(uint32_t reg32)
{
    uint8_t rm = reg32 & 7;
    if (reg32 & 8) put8(0x41); // REX.B for r8-r15
    put_bytes(0xFF, 0xD0 + rm);
}

void call_reg64(uint32_t reg32)
{
    // x64 ABI needs RSP%16==0 before CALL (callee then sees %16==8). This code runs at RSP%16==8
    // (from the NOTCOMPILED stub or prior dynarec code), so `push r11` both saves r11 and aligns.
    // We publish the address of the CALL return slot (RSP-8) so
    // dynarec_jump can repoint it; a normal return just pops r11. rcx is scratch (volatile, never the
    // target reg); r10 is the reserved lookup-table base, untouched here.
    //
    // Stack layout (X := entry RSP, %16==8):
    //   push r11           ; RSP = X-8  (save r11 + align)
    //   lea rcx, [rsp-8]   ; rcx = X-16 (retaddr slot)
    //   mov [g_dynarec.runtime.return_address], rcx (publish slot)
    //   call reg32         ; RSP = X-16 in callee (ABI-correct)
    //   (normal return) pop r11  ; RSP = X

    put_bytes(0x41, 0x53, 0x48, 0x8D, 0x4C, 0x24, 0xF8);

    mov_m64_reg64(&g_dynarec.runtime.return_address, ECX);

    // call reg64
    call_reg64_impl(reg32);

    // pop r11 (41 5B)
    put_bytes(0x41, 0x5B);
}

void call_shared_helper(const unsigned char *const *entry)
{
    // Keep the same stack layout as call_reg64. The helper publishes the return slot.
    push_reg32(R11);
    emit_fixed_mem(entry, 2, false, 0xFF);
    pop_reg32(R11);
}

void shr_reg32_imm8(uint32_t reg32, unsigned char imm8)
{
    if ((imm8 & 31) == 1)
        emit_reg32(0xD1, 5, reg32);
    else
    {
        emit_reg32(0xC1, 5, reg32);
        put8(imm8);
    }
}

void shr_reg32_cl(uint32_t reg32)
{
    emit_reg32(0xD3, 5, reg32);
}

void sar_reg32_cl(uint32_t reg32)
{
    emit_reg32(0xD3, 7, reg32);
}

void shl_reg32_cl(uint32_t reg32)
{
    emit_reg32(0xD3, 4, reg32);
}

void sar_reg32_imm8(uint32_t reg32, unsigned char imm8)
{
    if ((imm8 & 31) == 1)
        emit_reg32(0xD1, 7, reg32);
    else
    {
        emit_reg32(0xC1, 7, reg32);
        put8(imm8);
    }
}

void movzx_reg32_m8(int32_t reg, void *mem)
{
    emit_fixed_mem(mem, reg, false, 0x0FB6);
}

void movzx_reg32_m16(int32_t reg, void *mem)
{
    emit_fixed_mem(mem, reg, false, 0x0FB7);
}

void mul_m32(void *_m32)
{
    emit_fixed_mem(_m32, 4, false, 0xF7);
}

void imul_m32(void *_m32)
{
    emit_fixed_mem(_m32, 5, false, 0xF7);
}

void imul_reg32(uint32_t reg32)
{
    emit_reg32(0xF7, 5, reg32);
}

void imul_reg32_imm32(int32_t reg, uint32_t imm)
{
    if (fits_signed_byte(imm))
    {
        emit_reg32(0x6B, reg, reg);
        put8(static_cast<uint8_t>(imm));
    }
    else
    {
        emit_reg32(0x69, reg, reg);
        put32(imm);
    }
}

void mul_reg32(uint32_t reg32)
{
    emit_reg32(0xF7, 4, reg32);
}

void idiv_reg32(uint32_t reg32)
{
    emit_reg32(0xF7, 7, reg32);
}

void div_reg32(uint32_t reg32)
{
    emit_reg32(0xF7, 6, reg32);
}

void idiv_m32(void *_m32)
{
    emit_fixed_mem(_m32, 7, false, 0xF7);
}

void div_m32(void *_m32)
{
    emit_fixed_mem(_m32, 6, false, 0xF7);
}

void add_reg32_reg32(uint32_t reg1, uint32_t reg2)
{
    emit_reg32(0x01, reg2, reg1);
}

void add_reg32_m32(uint32_t reg32, void *_m32)
{
    emit_fixed_mem(_m32, reg32, false, 0x03);
}

void jmp_reg32(uint32_t reg32)
{
    put_bytes(0xFF, 0xE0 + (reg32 & 7));
}

void jmp_reg64(uint32_t reg64)
{
    if (reg64 >= 8) put8(0x41);
    put_bytes(0xFF, 0xE0 + (reg64 & 7));
}

void jmp_m32(void *_m32)
{
    emit_fixed_mem(_m32, 4, false, 0xFF);
}

void mov_reg32_preg32(uint32_t reg1, uint32_t reg2)
{
    put_bytes(0x8B, (reg1 << 3) | reg2);
}

void mov_preg32_reg32(int32_t reg1, int32_t reg2)
{
    put_bytes(0x89, (reg2 << 3) | reg1);
}

void mov_reg32_preg32preg32pimm32(int32_t reg1, int32_t reg2, int32_t reg3, uint32_t imm32)
{
    put_bytes(0x8B, (reg1 << 3) | 0x84, reg2 | (reg3 << 3));
    put32(imm32);
}

void mov_reg32_preg32pimm32(int32_t reg1, int32_t reg2, uint32_t imm32)
{
    emit_base_mem(0x8B, reg1, reg2, static_cast<int32_t>(imm32), false);
}

// x64: mov reg1, [addr64 + reg2]. Fast path: mov reg1, [r15 + reg2 + disp32] (one instruction,
// the base is a fixed array like rdram). Fallback: mov_r11_imm64(addr64) + add r11, reg2 + [r11].
void mov_reg32_preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64)
{
    if (try_r15_mem_idx((const void *)addr64, reg1, reg2, 0 /*x1*/, false, 0x8B)) return;
    mov_r11_imm64(addr64);
    // add r11, reg2 (64-bit): opcode 0x01 (ADD r/m64, r64) with r/m=r11, reg=reg2.
    // REX.W=1, REX.B=1 (r/m is r11), REX.R = high bit of reg2. The old encoding
    // used 0x4C (REX.W|REX.R) with B from reg2 — R and B were swapped, so for the
    // usual reg2 in 0-7 it emitted `add rbx, r11` and r11 (the rdram base) never
    // advanced: every fast-path RDRAM load read rdram[0] instead of rdram[offset].
    put_bytes(0x49 | (((reg2 >> 3) & 1) << 2), 0x01, 0xC0 | ((reg2 & 7) << 3) | 3);
    // mov reg1, [r11]
    put_bytes(0x41 | ((reg1 & 8) >> 1), 0x8B, ((reg1 & 7) << 3) | 0x03);
}

void mov_reg32_preg32x4preg32(int32_t reg1, int32_t reg2, int32_t reg3)
{
    put_bytes(0x8B, (reg1 << 3) | 4, 0x80 | (reg2 << 3) | reg3);
}

void mov_reg32_preg32x4preg32pimm32(int32_t reg1, int32_t reg2, int32_t reg3, uint32_t imm32)
{
    put_bytes(0x8B, (reg1 << 3) | 0x84, 0x80 | (reg2 << 3) | reg3);
    put32(imm32);
}

void mov_reg32_preg32x4pimm32(int32_t reg1, int32_t reg2, uint32_t imm32)
{
    put_bytes(0x8B, (reg1 << 3) | 4, 0x80 | (reg2 << 3) | 5);
    put32(imm32);
}

// x64: load a 64-bit function pointer into R10, then dereference [index*4 + R10].
// This replaces mov_reg32_preg32x4pimm32 which truncates 64-bit pointers to 32 bits
// in the instruction's disp32 field, causing crashes when function pointers live
// above 4 GB. R10 is reserved exclusively for lookup-table base pointers in
// the dynarec. call_reg64 uses RCX as scratch (not R10) to avoid clobbering
// the table base between mov_reg32_preg32x4_r10 and the subsequent CALL.
void mov_reg32_preg32x4_r10(int32_t dst_reg, int32_t index_reg, uint64_t func_ptr)
{
    mov_reg32_preg32x4pimm64(dst_reg, index_reg, func_ptr);
}

// Like above but also emit a comparison against a 64-bit value held in R11.
// Used for the fast-memory path check (e.g. checking if accessed memory is in RDRAM
// by comparing the loaded function pointer against read_rdramb stored in R11).
// R11 is used here because call_reg64 saves/restores it, so it is pre-populated
// by the caller with the comparison value.
void cmp_reg32_prx4_r10(int32_t index_reg, uint64_t func_ptr)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(func_ptr), R11, index_reg, 3, true, 0x8B)) return;

    // mov r10, imm64  (REX.WB=1 => 0x49, opcode 0xB8+2=0xBA)
    put_bytes(0x49, 0xBA);
    put64(func_ptr);

    // mov r11, [index_reg*8 + r10]
    // REX.WRB=1 => 0x4D (W=1 for 64-bit, R=1 for R11, B=1 for R10)
    // opcode 0x8B, ModR/M: mod=00, reg=11(R11), r/m=100(SIB)
    // SIB: scale=3 (index*8), index=index_reg, base=R10
    put_bytes(0x4D, 0x8B, (3 << 3) | 4, (3 << 6) | (index_reg << 3) | 2);
}

// x64: mov with scaled-indexed addressing using a 64-bit pointer embedded as an
// immediate. Since x86 does not support 64-bit disp in ModR/M, we load the pointer
// into R10 then emit [index*4+R10] indexed dereference — same as mov_reg32_preg32x4_r10.
void mov_reg32_preg32x4pimm64(int32_t dst_reg, int32_t index_reg, uint64_t ptr)
{
    // Fast path: mov dst_reg, [r15 + index_reg*8 + disp32] (one instruction; table is a fixed array).
    if (try_r15_mem_idx((const void *)ptr, dst_reg, index_reg, 3 /*x8*/, true, 0x8B)) return;

    // mov r10, imm64  (REX.WB=1 => 0x49, opcode 0xB8+2=0xBA)
    put_bytes(0x49, 0xBA);
    put64(ptr);

    // mov dst_reg, [index_reg*8 + r10]
    // REX.WB=1 (64-bit operand + r10 base) => 0x49
    // opcode 0x8B, ModR/M: mod=00, reg=dst, r/m=100(SIB)
    // SIB: scale=3 (index*8), index=index_reg, base=R10 (reg2=2, REX.B=1 => R10)
    put_bytes(0x49 | ((dst_reg & 8) >> 1) | ((index_reg & 8) >> 2), 0x8B, ((dst_reg & 7) << 3) | 4,
        (3 << 6) | ((index_reg & 7) << 3) | 2);
}

void mov_preg32preg32pimm32_reg8(int32_t reg1, int32_t reg2, uint32_t imm32, int32_t reg8)
{
    put_bytes(0x88, 0x84 | (reg8 << 3), (reg2 << 3) | reg1);
    put32(imm32);
}

void mov_preg32pimm32_reg8(int32_t reg32, uint32_t imm32, int32_t reg8)
{
    put_bytes(0x88, 0x80 | reg32 | (reg8 << 3));
    put32(imm32);
}

void mov_preg32pimm32_reg8_r11(int32_t reg32, uintptr_t addr64, int32_t reg8)
{
    // Like the absolute fallback, this REX encoding uses low-byte registers.
    if (try_r15_mem_idx((const void *)addr64, reg8, reg32, 0, false, 0x88)) return;
    mov_r11_imm64(addr64);
    // add r11, reg32 (64-bit)
    put_bytes(0x49 | (((reg32 >> 3) & 1) << 2), 0x01, 0xC0 | ((reg32 & 7) << 3) | 3);
    // mov [r11], reg8
    put_bytes(0x41 | ((reg8 & 8) >> 1), 0x88, ((reg8 & 7) << 3) | 0x03);
}

void mov_preg32pimm32_imm8(int32_t reg32, uint32_t imm32, unsigned char imm8)
{
    put_bytes(0xC6, 0x80 + reg32);
    put32(imm32);
    put8(imm8);
}

// x64: mov byte [r11], imm8 — after mov_r11_imm64(addr64) + add r11, reg32
void mov_preg32pimm32_imm8_r11(int32_t reg32, uintptr_t addr64, unsigned char imm8)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), 0, reg32, 0, false, 0xC6))
    {
        put8(imm8);
        return;
    }
    mov_r11_imm64(addr64);
    // add r11, reg32 (64-bit)
    put_bytes(0x49 | (((reg32 >> 3) & 1) << 2), 0x01, 0xC0 | ((reg32 & 7) << 3) | 3);
    // mov byte [r11], imm8
    put_bytes(0x41, 0xC6, 0x03, imm8);
}

void mov_preg32pimm32_reg16(int32_t reg32, uint32_t imm32, int32_t reg16)
{
    put_bytes(0x66, 0x89, 0x80 | reg32 | (reg16 << 3));
    put32(imm32);
}

void mov_preg32pimm32_reg16_r11(int32_t reg32, uintptr_t addr64, int32_t reg16)
{
    if (try_r15_mem_idx((const void *)addr64, reg16, reg32, 0, false, 0x89, 0x66)) return;
    mov_r11_imm64(addr64);
    // add r11, reg32 (64-bit)
    put_bytes(0x49 | (((reg32 >> 3) & 1) << 2), 0x01, 0xC0 | ((reg32 & 7) << 3) | 3);
    // mov word [r11], reg16
    put_bytes(0x66, 0x41 | ((reg16 & 8) >> 1), 0x89, ((reg16 & 7) << 3) | 0x03);
}

void mov_preg32pimm32_reg32(int32_t reg1, uint32_t imm32, int32_t reg2)
{
    emit_base_mem(0x89, reg2, reg1, static_cast<int32_t>(imm32), false);
}

void mov_preg32pimm32_reg32_r11(int32_t reg1, uintptr_t addr64, int32_t reg2)
{
    if (try_r15_mem_idx((const void *)addr64, reg2, reg1, 0, false, 0x89)) return;
    mov_r11_imm64(addr64);
    // add r11, reg1 (64-bit)
    put_bytes(0x49 | (((reg1 >> 3) & 1) << 2), 0x01, 0xC0 | ((reg1 & 7) << 3) | 3);
    // mov [r11], reg2
    put_bytes(0x41 | ((reg2 & 8) >> 1), 0x89, ((reg2 & 7) << 3) | 0x03);
}

void add_eax_imm32(uint32_t imm32)
{
    add_reg32_imm32(EAX, imm32);
}

void shl_reg32_imm8(uint32_t reg32, unsigned char imm8)
{
    if ((imm8 & 31) == 1)
        emit_reg32(0xD1, 4, reg32);
    else
    {
        emit_reg32(0xC1, 4, reg32);
        put8(imm8);
    }
}

void mov_reg32_m32(uint32_t reg32, void *_m32)
{
    emit_fixed_mem(_m32, reg32, false, 0x8B);
}

void mov_reg8_m8(int32_t reg8, unsigned char *m8)
{
    emit_fixed_mem(m8, reg8, false, 0x8A);
}

void and_eax_imm32(uint32_t imm32)
{
    and_reg32_imm32(EAX, imm32);
}

void and_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    emit_reg32_alu_imm(reg32, 4, imm32);
}

void or_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    emit_reg32_alu_imm(reg32, 1, imm32);
}

void and_reg32_imm8(int32_t reg32, unsigned char imm8)
{
    put_bytes(0x83, 0xE0 + reg32, imm8);
}

void and_ax_imm16(uint16_t imm16)
{
    put_bytes(0x66, 0x25);
    put16(imm16);
}

void and_al_imm8(unsigned char imm8)
{
    put_bytes(0x24, imm8);
}

void or_ax_imm16(uint16_t imm16)
{
    put_bytes(0x66, 0x0D);
    put16(imm16);
}

void or_eax_imm32(uint32_t imm32)
{
    or_reg32_imm32(EAX, imm32);
}

void xor_ax_imm16(uint16_t imm16)
{
    put_bytes(0x66, 0x35);
    put16(imm16);
}

void xor_al_imm8(unsigned char imm8)
{
    put_bytes(0x34, imm8);
}

void xor_reg32_imm32(int32_t reg32, uint32_t imm32)
{
    emit_reg32_alu_imm(reg32, 6, imm32);
}

void xor_reg8_imm8(int32_t reg8, unsigned char imm8)
{
    if (reg8 >= 8) put8(0x41);
    put_bytes(0x80, 0xF0 + (reg8 & 7), imm8);
}

void nop()
{
    put8(0x90);
}

void mov_reg32_reg32(uint32_t reg1, uint32_t reg2)
{
    if (reg1 != reg2) emit_reg32(0x89, reg2, reg1);
}

// Sign-extend a 32-bit register into a full 64-bit register: movsxd dst64, src32.
// Needed because 32-bit x86 ALU ops zero-extend into the upper 32 bits, while
// cached MIPS GPRs always hold their full sign-extended 64-bit architectural value.
void movsxd_reg64_reg32(uint32_t dst, uint32_t src)
{
    emit_reg64(0x63, dst, src);
}

void neg_reg32(int32_t reg)
{
    emit_reg32(0xF7, 3, reg);
}

static void mov_extend_indexed(int32_t dst, int32_t index, uintptr_t base, uint16_t opcode, bool rex_w)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(base), dst, index, 0, rex_w, opcode)) return;
    mov_r11_imm64(base);
    add_reg64_reg64(R11, index);
    put8((rex_w ? 0x49 : 0x41) | ((dst & 8) >> 1));
    if (opcode > UINT8_MAX) put8(opcode >> 8);
    put_bytes(opcode, ((dst & 7) << 3) | 3);
}

void movsx_reg64_8preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64)
{
    mov_extend_indexed(reg1, reg2, addr64, 0x0FBE, true);
}

void movsx_reg64_16preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64)
{
    mov_extend_indexed(reg1, reg2, addr64, 0x0FBF, true);
}

void movsxd_reg64_32preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64)
{
    mov_extend_indexed(reg1, reg2, addr64, 0x63, true);
}

void movzx_reg32_8preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64)
{
    mov_extend_indexed(reg1, reg2, addr64, 0x0FB6, false);
}

void movzx_reg32_16preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64)
{
    mov_extend_indexed(reg1, reg2, addr64, 0x0FB7, false);
}

void fldcw_m16(uint16_t *m16)
{
    emit_fixed_mem(m16, 5, false, 0xD9);
}

void fld_fpreg(int32_t fpreg)
{
    put_bytes(0xD9, 0xC0 + fpreg);
}

void fld_preg32_dword(int32_t reg32)
{
    put_bytes(0xD9, reg32);
}

// --- SSE single-precision emitters (FP JIT port) ---
// Memory forms address through [reg64] with mod=00; reg64 must be a GPR whose low
// 3 bits are not 4 (RSP/R12) or 5 (RBP/R13).
static void sse_mem(uint8_t prefix, uint8_t opcode, int32_t reg, int32_t base, bool rex_w = false)
{
    if (prefix) put8(prefix);
    const uint8_t rex = 0x40 | (rex_w ? 8 : 0) | ((reg & 8) >> 1) | ((base & 8) >> 3);
    if (rex != 0x40) put8(rex);
    put_bytes(0x0F, opcode, ((reg & 7) << 3) | (base & 7));
}

static void sse_scalar_reg(uint8_t prefix, uint8_t opcode, int32_t dst, int32_t src, bool rex_w = false)
{
    if (prefix) put8(prefix);
    const uint8_t rex = 0x40 | (rex_w ? 8 : 0) | ((dst & 8) >> 1) | ((src & 8) >> 3);
    if (rex != 0x40) put8(rex);
    put_bytes(0x0F, opcode, 0xC0 | ((dst & 7) << 3) | (src & 7));
}

void movaps_xmm_xmm(int32_t dst, int32_t src)
{
    emit_reg32(0x0F28, dst, src);
}

void andps_xmm_m128(int32_t dst, const void *mask)
{
    emit_fixed_mem(mask, dst, false, 0x0F54);
}

void xorps_xmm_m128(int32_t dst, const void *mask)
{
    emit_fixed_mem(mask, dst, false, 0x0F57);
}

void ucomis_xmm_mem(int32_t xmm, const void *value, bool single_precision)
{
    emit_fixed_mem(value, xmm, false, 0x0F2E, single_precision ? 0 : 0x66);
}

void movss_xmm_preg64(int32_t xmm, int32_t reg64) // movss xmm, [reg64]
{
    sse_mem(0xF3, 0x10, xmm, reg64);
}
void movss_preg64_xmm(int32_t reg64, int32_t xmm) // movss [reg64], xmm
{
    sse_mem(0xF3, 0x11, xmm, reg64);
}
void movss_xmm_m32(int32_t xmm, const void *mem)
{
    emit_fixed_mem(mem, xmm, false, 0x0F10, 0xF3);
}
void movss_m32_xmm(void *mem, int32_t xmm)
{
    emit_fixed_mem(mem, xmm, false, 0x0F11, 0xF3);
}
void movss_xmm_m32_indexed(int32_t xmm, int32_t index_reg, uintptr_t addr64)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), xmm, index_reg, 0, false, 0x0F10, 0xF3)) return;
    mov_r11_imm64(addr64);
    put_bytes(0x49 | (((index_reg >> 3) & 1) << 2), 0x01, 0xC0 | ((index_reg & 7) << 3) | 3);
    sse_mem(0xF3, 0x10, xmm, R11);
}
void movss_m32_indexed_xmm(int32_t index_reg, uintptr_t addr64, int32_t xmm)
{
    if (try_r15_mem_idx(reinterpret_cast<const void *>(addr64), xmm, index_reg, 0, false, 0x0F11, 0xF3)) return;
    mov_r11_imm64(addr64);
    put_bytes(0x49 | (((index_reg >> 3) & 1) << 2), 0x01, 0xC0 | ((index_reg & 7) << 3) | 3);
    sse_mem(0xF3, 0x11, xmm, R11);
}
void movsd_xmm_m64(int32_t xmm, const void *mem)
{
    emit_fixed_mem(mem, xmm, false, 0x0F10, 0xF2);
}
void movsd_m64_xmm(void *mem, int32_t xmm)
{
    emit_fixed_mem(mem, xmm, false, 0x0F11, 0xF2);
}
void movd_reg32_xmm(int32_t dst_gpr, int32_t src_xmm)
{
    sse_scalar_reg(0x66, 0x7E, src_xmm, dst_gpr, false);
}
void movd_xmm_reg32(int32_t dst_xmm, int32_t src_gpr)
{
    sse_scalar_reg(0x66, 0x6E, dst_xmm, src_gpr, false);
}
void movq_reg64_xmm(int32_t dst_gpr, int32_t src_xmm)
{
    sse_scalar_reg(0x66, 0x7E, src_xmm, dst_gpr, true);
}
void movq_xmm_reg64(int32_t dst_xmm, int32_t src_gpr)
{
    sse_scalar_reg(0x66, 0x6E, dst_xmm, src_gpr, true);
}
void cvttss2si_reg32_xmm(int32_t dst, int32_t xmm)
{
    sse_scalar_reg(0xF3, 0x2C, dst, xmm, false);
}
void cvtss2si_reg32_xmm(int32_t dst, int32_t xmm)
{
    sse_scalar_reg(0xF3, 0x2D, dst, xmm, false);
}
void cvttss2si_reg64_xmm(int32_t dst, int32_t xmm)
{
    sse_scalar_reg(0xF3, 0x2C, dst, xmm, true);
}
void cvtss2si_reg64_xmm(int32_t dst, int32_t xmm)
{
    sse_scalar_reg(0xF3, 0x2D, dst, xmm, true);
}
void cvtsi2ss_xmm_reg32(int32_t dst_xmm, int32_t src_gpr)
{
    sse_scalar_reg(0xF3, 0x2A, dst_xmm, src_gpr, false);
}
void cvtsi2ssq_xmm_reg64(int32_t dst_xmm, int32_t src_gpr)
{
    sse_scalar_reg(0xF3, 0x2A, dst_xmm, src_gpr, true);
}
void cvtsi2sd_xmm_reg32(int32_t dst_xmm, int32_t src_gpr)
{
    sse_scalar_reg(0xF2, 0x2A, dst_xmm, src_gpr, false);
}
void cvtsi2sdq_xmm_reg64(int32_t dst_xmm, int32_t src_gpr)
{
    sse_scalar_reg(0xF2, 0x2A, dst_xmm, src_gpr, true);
}
void addss_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF3, 0x58, dst, src);
}
void addss_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF3, 0x58, xmm, reg64);
}
void subss_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF3, 0x5C, dst, src);
}
void subss_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF3, 0x5C, xmm, reg64);
}
void mulss_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF3, 0x59, dst, src);
}
void mulss_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF3, 0x59, xmm, reg64);
}
void divss_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF3, 0x5E, dst, src);
}
void divss_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF3, 0x5E, xmm, reg64);
}
void sqrtss_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF3, 0x51, xmm, reg64);
}
void andps_xmm_xmm(int32_t dst, int32_t src) // andps dst, src (register form, no prefix)
{
    sse_scalar_reg(0, 0x54, dst, src);
}
void xorps_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0, 0x57, dst, src);
}
void ucomiss_xmm_xmm(int32_t a, int32_t b) // ucomiss a, b (sets ZF/PF/CF)
{
    sse_scalar_reg(0, 0x2E, a, b);
}
void ucomiss_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0, 0x2E, xmm, reg64);
}

// --- SSE double-precision emitters (FP JIT port) ---
void movsd_xmm_preg64(int32_t xmm, int32_t reg64) // movsd xmm, [reg64]
{
    sse_mem(0xF2, 0x10, xmm, reg64);
}
void movsd_preg64_xmm(int32_t reg64, int32_t xmm) // movsd [reg64], xmm
{
    sse_mem(0xF2, 0x11, xmm, reg64);
}
void addsd_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF2, 0x58, dst, src);
}
void addsd_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF2, 0x58, xmm, reg64);
}
void subsd_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF2, 0x5C, dst, src);
}
void subsd_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF2, 0x5C, xmm, reg64);
}
void mulsd_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF2, 0x59, dst, src);
}
void mulsd_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF2, 0x59, xmm, reg64);
}
void divsd_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF2, 0x5E, dst, src);
}
void divsd_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF2, 0x5E, xmm, reg64);
}
void sqrtsd_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0xF2, 0x51, xmm, reg64);
}
void andpd_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0x66, 0x54, dst, src);
}
void xorpd_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0x66, 0x57, dst, src);
}
void ucomisd_xmm_xmm(int32_t a, int32_t b)
{
    sse_scalar_reg(0x66, 0x2E, a, b);
}
void ucomisd_xmm_preg64(int32_t xmm, int32_t reg64)
{
    sse_mem(0x66, 0x2E, xmm, reg64);
}
void sqrtsd_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF2, 0x51, dst, src);
}
void cvtsd2ss_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF2, 0x5A, dst, src);
}
// MXCSR save/load (the SSE analogue of x87 fnstcw/fldcw), used to swap the SSE rounding
// mode for ROUND/CEIL/FLOOR the way the interpreter does with fesetround.
void stmxcsr_m32(void *m32) // stmxcsr [m32]
{
    emit_fixed_mem(m32, 3, false, 0x0FAE);
}
void ldmxcsr_m32(void *m32) // ldmxcsr [m32]
{
    emit_fixed_mem(m32, 2, false, 0x0FAE);
}
void cvtss2sd_xmm_xmm(int32_t dst, int32_t src)
{
    sse_scalar_reg(0xF3, 0x5A, dst, src);
}
void cvtss2sd_xmm_preg64(int32_t xmm, int32_t reg64) // xmm(double) = (double)[reg64](float)
{
    sse_mem(0xF3, 0x5A, xmm, reg64);
}
void cvtsd2ss_xmm_preg64(int32_t xmm, int32_t reg64) // xmm(float) = (float)[reg64](double)
{
    sse_mem(0xF2, 0x5A, xmm, reg64);
}

// FP -> int conversions (result in a GP reg32). Match the interpreter, which does the
// same _mm_cvtss_si32 / _mm_cvttss_si32. base must not be RSP/RBP.
void cvttss2si_reg32_preg64(int32_t dst, int32_t base) // cvttss2si r32, dword [base] (truncate)
{
    sse_mem(0xF3, 0x2C, dst, base);
}
void cvtss2si_reg32_preg64(int32_t dst, int32_t base) // cvtss2si r32, dword [base] (round per MXCSR)
{
    sse_mem(0xF3, 0x2D, dst, base);
}
void mov_preg64_reg32(int32_t base, int32_t src) // mov dword [base], r32 (store). base != RSP/RBP.
{
    unsigned char rex = 0x40 | (((src >> 3) & 1) << 2) | ((base >> 3) & 1);
    if (rex != 0x40) put8(rex);
    put_bytes(0x89, (((src & 7) << 3) | (base & 7)));
}
// 64-bit-result variants (.L conversions): source is still a 32-bit float (dword), dest is r64.
void cvttss2si_reg64_preg64(int32_t dst, int32_t base) // cvttss2si r64, dword [base]
{
    sse_mem(0xF3, 0x2C, dst, base, true);
}
void cvtss2si_reg64_preg64(int32_t dst, int32_t base) // cvtss2si r64, dword [base]
{
    sse_mem(0xF3, 0x2D, dst, base, true);
}
void mov_preg64_reg64(int32_t base, int32_t src) // mov qword [base], r64 (store). base != RSP/RBP.
{
    put_bytes((0x48 | (((src >> 3) & 1) << 2) | ((base >> 3) & 1)), 0x89, (((src & 7) << 3) | (base & 7)));
}
// double -> int (source is a qword double in [base]). F2 prefix.
void cvttsd2si_reg32_xmm(int32_t dst, int32_t xmm)
{
    sse_scalar_reg(0xF2, 0x2C, dst, xmm);
}
void cvttsd2si_reg64_xmm(int32_t dst, int32_t xmm)
{
    sse_scalar_reg(0xF2, 0x2C, dst, xmm, true);
}
void cvttsd2si_reg32_preg64(int32_t dst, int32_t base) // cvttsd2si r32, qword [base]
{
    sse_mem(0xF2, 0x2C, dst, base);
}
void cvtsd2si_reg32_xmm(int32_t dst, int32_t xmm)
{
    sse_scalar_reg(0xF2, 0x2D, dst, xmm);
}
void cvtsd2si_reg64_xmm(int32_t dst, int32_t xmm)
{
    sse_scalar_reg(0xF2, 0x2D, dst, xmm, true);
}
void cvtsd2si_reg32_preg64(int32_t dst, int32_t base) // cvtsd2si r32, qword [base]
{
    sse_mem(0xF2, 0x2D, dst, base);
}
void cvttsd2si_reg64_preg64(int32_t dst, int32_t base) // cvttsd2si r64, qword [base]
{
    sse_mem(0xF2, 0x2C, dst, base, true);
}
void cvtsd2si_reg64_preg64(int32_t dst, int32_t base) // cvtsd2si r64, qword [base]
{
    sse_mem(0xF2, 0x2D, dst, base, true);
}
// int -> FP (source is an int in [base]; result in xmm). Rounds per MXCSR = FCR31.
void cvtsi2ss_xmm_preg64(int32_t xmm, int32_t base) // cvtsi2ss xmm, dword [base] (int32->float)
{
    sse_mem(0xF3, 0x2A, xmm, base);
}
void cvtsi2ssq_xmm_preg64(int32_t xmm, int32_t base) // cvtsi2ss xmm, qword [base] (int64->float)
{
    sse_mem(0xF3, 0x2A, xmm, base, true);
}
void cvtsi2sd_xmm_preg64(int32_t xmm, int32_t base) // cvtsi2sd xmm, dword [base] (int32->double)
{
    sse_mem(0xF2, 0x2A, xmm, base);
}
void cvtsi2sdq_xmm_preg64(int32_t xmm, int32_t base) // cvtsi2sd xmm, qword [base] (int64->double)
{
    sse_mem(0xF2, 0x2A, xmm, base, true);
}

void fdiv_preg32_dword(int32_t reg32)
{
    put_bytes(0xD8, 0x30 + reg32);
}

void fstp_fpreg(int32_t fpreg)
{
    put_bytes(0xDD, 0xD8 + fpreg);
}

void fstp_preg32_dword(int32_t reg32)
{
    put_bytes(0xD9, 0x18 + reg32);
}

void fldz()
{
    put_bytes(0xD9, 0xEE);
}

void fchs()
{
    put_bytes(0xD9, 0xE0);
}

void fstp_preg32_qword(int32_t reg32)
{
    put_bytes(0xDD, 0x18 + reg32);
}

void fadd_preg32_dword(int32_t reg32)
{
    put_bytes(0xD8, reg32);
}

void fsub_preg32_dword(int32_t reg32)
{
    put_bytes(0xD8, 0x20 + reg32);
}

void fmul_preg32_dword(int32_t reg32)
{
    put_bytes(0xD8, 0x08 + reg32);
}

void fcomp_preg32_dword(int32_t reg32)
{
    put_bytes(0xD8, 0x18 + reg32);
}

void fistp_preg32_dword(int32_t reg32)
{
    put_bytes(0xDB, 0x18 + reg32);
}

void fistp_m32(void *_m32)
{
    emit_fixed_mem(_m32, 3, false, 0xDB);
}

void fistp_preg32_qword(int32_t reg32)
{
    put_bytes(0xDF, 0x38 + reg32);
}

void fistp_m64(uint64_t *m64)
{
    emit_fixed_mem(m64, 7, false, 0xDF);
}

void fld_preg32_qword(int32_t reg32)
{
    put_bytes(0xDD, reg32);
}

void fild_preg32_qword(int32_t reg32)
{
    put_bytes(0xDF, 0x28 + reg32);
}

void fild_preg32_dword(int32_t reg32)
{
    put_bytes(0xDB, reg32);
}

void fadd_preg32_qword(int32_t reg32)
{
    put_bytes(0xDC, reg32);
}

void fdiv_preg32_qword(int32_t reg32)
{
    put_bytes(0xDC, 0x30 + reg32);
}

void fsub_preg32_qword(int32_t reg32)
{
    put_bytes(0xDC, 0x20 + reg32);
}

void fmul_preg32_qword(int32_t reg32)
{
    put_bytes(0xDC, 0x08 + reg32);
}

void fsqrt()
{
    put_bytes(0xD9, 0xFA);
}

void fabs_()
{
    put_bytes(0xD9, 0xE1);
}

void fcomip_fpreg(int32_t fpreg)
{
    put_bytes(0xDF, 0xF0 + fpreg);
}

void fucomi_fpreg(int32_t fpreg)
{
    put_bytes(0xDB, 0xE8 + fpreg);
}

void fucomip_fpreg(int32_t fpreg)
{
    put_bytes(0xDF, 0xE8 + fpreg);
}

void ffree_fpreg(int32_t fpreg)
{
    put_bytes(0xDD, 0xC0 + fpreg);
}

void fclex()
{
    put_bytes(0x9B, 0xDB, 0xE2);
}

void fstsw_ax()
{
    put_bytes(0x9B, 0xDF, 0xE0);
}

void ud2()
{
    put_bytes(0x0F, 0x0B);
}
