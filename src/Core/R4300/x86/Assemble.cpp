/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <span>
#include <vector>

#include <R4300/Macros.hpp>
#include <R4300/Dynarec/Assembler.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86/Assemble.hpp>
#include <R4300/x86/RegCache.hpp>
#include <Alloc.hpp>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using x86::gpd;

namespace
{
void ensure_capacity(int32_t required)
{
    auto &state = g_state.assembler;
    if (required <= state.max_code_length) return;
    const auto capacity = required + R4300::JUMP_TABLE_SIZE;
    auto *code = static_cast<unsigned char *>(Alloc::realloc_exec(*state.inst_pointer, state.code_length, capacity));
    if (!code) std::abort();
    *state.inst_pointer = code;
    state.max_code_length = capacity;
}
} // namespace

void reserve_code_buffer(size_t required)
{
    ensure_capacity(static_cast<int32_t>(required));
}

void init_assembler(void *block_jumps_table, int32_t block_jumps_number)
{
    init_jumps(block_jumps_table, block_jumps_number);
}

AsmJitEncoder &instruction_encoder()
{
    static AsmJitEncoder encoder{asmjit::Arch::kX86};
    return encoder;
}

void append_code(std::span<const unsigned char> bytes)
{
    if (auto *assembler = active_assembler())
    {
        check_asmjit(assembler->embed(bytes.data(), bytes.size()));
        return;
    }

    auto &state = g_state.assembler;
    const auto end = state.code_length + static_cast<int32_t>(bytes.size());
    ensure_capacity(end);
    std::memcpy(*state.inst_pointer + state.code_length, bytes.data(), bytes.size());
    state.code_length = end;
}

namespace
{
template <typename Displacement> int32_t emit_relative(asmjit::InstId id, Displacement displacement)
{
    append_code(instruction_encoder().encode_relative(id, displacement));
    return current_code_length() - static_cast<int32_t>(sizeof(displacement));
}

void emit_guest_jump(asmjit::InstId id, uint32_t guest_addr)
{
    add_jump(emit_relative(id, int32_t{0}), guest_addr);
}

} // namespace

void finalize_code(R4300::precomp_instr *dest, int32_t start, int32_t end, R4300::precomp_block *block)
{
    struct JumpPatch
    {
        uint32_t disp_pos;
        uint32_t target;
    };
    std::vector<JumpPatch> patches;

    // Code can only be entered at any instruction once the registers that it expects have been loaded.
    for (int32_t i = start; i < end; ++i)
    {
        auto &instr = dest[i];
        const auto &needed = instr.reg_cache_infos.needed_registers;
        instr.entry_addr = instr.local_addr;
        if (std::ranges::all_of(needed, [](const void *source) { return source == nullptr; })) continue;

        instr.entry_addr = static_cast<uint32_t>(current_code_length());
        for (int32_t reg = 0; reg < 8; ++reg)
        {
            if (needed[reg]) emit(Inst::kIdMov, gpd(reg), state_mem(needed[reg], 4));
        }
        patches.push_back({static_cast<uint32_t>(emit_relative(Inst::kIdJmp, int32_t{0})), instr.local_addr});
    }
    if (auto *code = AsmJitCode::active())
    {
        code->finish();
        code->deactivate();
    }

    for (const auto &jump : jumps())
        patches.push_back({jump.pc_addr, dest[(jump.mi_addr - dest[0].addr) / 4].entry_addr});
    for (const auto &patch : patches)
    {
        const uint32_t disp = patch.target - patch.disp_pos - static_cast<uint32_t>(sizeof(uint32_t));
        std::memcpy(block->code + patch.disp_pos, &disp, sizeof(disp));
    }
}

void debug()
{
}

x86::Mem state_mem(const void *addr, uint32_t size)
{
    return x86::ptr_abs(reinterpret_cast<uintptr_t>(addr), size);
}

int32_t jne_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJne, saut);
}

int32_t je_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJe, saut);
}

int32_t jb_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJb, saut);
}

int32_t jbe_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJbe, saut);
}

int32_t ja_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJa, saut);
}

int32_t jae_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJae, saut);
}

int32_t jle_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJle, saut);
}

int32_t jge_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJge, saut);
}

int32_t jg_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJg, saut);
}

int32_t jl_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJl, saut);
}

int32_t jp_rj(unsigned char saut)
{
    return emit_relative(Inst::kIdJp, saut);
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

void jmp_imm(int32_t saut)
{
    emit_relative(Inst::kIdJmp, saut);
}

int32_t jmp_imm_short(char saut)
{
    return emit_relative(Inst::kIdJmp, static_cast<uint8_t>(saut));
}

void jmp(uint32_t mi_addr)
{
    emit_guest_jump(Inst::kIdJmp, mi_addr);
}

void mov_reg32_reg32(uint32_t reg1, uint32_t reg2)
{
    if (reg1 != reg2) emit(Inst::kIdMov, gpd(reg1), gpd(reg2));
}
} // namespace Core::Dynarec
