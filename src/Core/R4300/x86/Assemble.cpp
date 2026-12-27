/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>

#include <R4300/Macros.hpp>
#include <R4300/Dynarec/Assembler.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86/Assemble.hpp>
#include <R4300/x86/RegCache.hpp>
#include <Alloc.hpp>

namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using dynarec::emit;
using x86::gpd;

namespace
{
dynarec::AsmJitCode *g_active_code{};
std::optional<dynarec::AsmJitCode> g_block_code;

template <typename Code> size_t flatten_code(Code &code)
{
    dynarec::check_asmjit(code.flatten());
    if constexpr (requires { code.resolve_cross_section_fixups(); })
    {
        dynarec::check_asmjit(code.resolve_cross_section_fixups());
        if (code.has_unresolved_fixups()) std::abort();
        return code.code_size();
    }
    else
    {
        dynarec::check_asmjit(code.resolveUnresolvedLinks());
        if (code.hasUnresolvedLinks()) std::abort();
        return code.codeSize();
    }
}

template <typename Code> void copy_code(Code &code, unsigned char *destination, size_t size)
{
    if constexpr (requires { code.copy_flattened_data(destination, size); })
        dynarec::check_asmjit(code.copy_flattened_data(destination, size));
    else
        dynarec::check_asmjit(code.copyFlattenedData(destination, size));
}

void ensure_capacity(int32_t required)
{
    auto &state = g_dynarec.assembler;
    if (required <= state.max_code_length) return;
    const auto capacity = required + JUMP_TABLE_SIZE;
    auto *code = static_cast<unsigned char *>(realloc_exec(*state.inst_pointer, state.code_length, capacity));
    if (!code) std::abort();
    *state.inst_pointer = code;
    state.max_code_length = capacity;
}
} // namespace

dynarec::AsmJitCode::AsmJitCode()
{
    activate();
}

dynarec::AsmJitCode::~AsmJitCode()
{
    deactivate();
}

void dynarec::AsmJitCode::activate()
{
    assert(!m_active);
    m_previous = g_active_code;
    m_output = g_dynarec.assembler.inst_pointer;
    m_start = g_dynarec.assembler.code_length;
    m_code.reset(asmjit::ResetPolicy::kSoft);
    check_asmjit(m_code.init(asmjit::Environment(asmjit::Arch::kX86)));
    check_asmjit(m_code.attach(&m_assembler));
    g_active_code = this;
    m_active = true;
}

void dynarec::AsmJitCode::deactivate()
{
    if (!m_active) return;
    assert(g_active_code == this);
    g_active_code = m_previous;
    m_previous = nullptr;
    m_active = false;
}

dynarec::AsmJitCode *dynarec::AsmJitCode::active()
{
    return g_active_code && g_active_code->m_output == g_dynarec.assembler.inst_pointer ? g_active_code : nullptr;
}

int32_t dynarec::AsmJitCode::code_length() const
{
    return m_start + static_cast<int32_t>(m_assembler.offset());
}

void dynarec::AsmJitCode::finish()
{
    const auto size = static_cast<int32_t>(flatten_code(m_code));
    const auto end = m_start + size;
    ensure_capacity(end);
    copy_code(m_code, *m_output + m_start, static_cast<size_t>(size));
    g_dynarec.assembler.code_length = end;
}

asmjit::x86::Assembler *dynarec::active_assembler()
{
    auto *code = AsmJitCode::active();
    return code ? &code->assembler() : nullptr;
}

int32_t dynarec::current_code_length()
{
    if (auto *code = AsmJitCode::active()) return code->code_length();
    return g_dynarec.assembler.code_length;
}

void dynarec::begin_asmjit_block()
{
    if (!g_block_code)
        g_block_code.emplace();
    else
        g_block_code->activate();
}

asmjit::Label dynarec::code_label()
{
    return new_label(*active_assembler());
}

void dynarec::bind(const asmjit::Label &label)
{
    check_asmjit(active_assembler()->bind(label));
}

void dynarec::emit_short(asmjit::InstId id, const asmjit::Label &target)
{
    active_assembler()->short_();
    emit(id, target);
}

void dynarec_init_assembler(void *block_jumps_table, int32_t block_jumps_number)
{
    dynarec_init_jumps(block_jumps_table, block_jumps_number);
}

void dynarec_finalize_code(precomp_instr *dest, int32_t start, int32_t end, precomp_block *block)
{
    build_wrappers(dest, start, end, block);
    g_block_code->finish();
    g_block_code->deactivate();
    for (const auto &jump : dynarec_jumps())
    {
        const auto &target = dest[(jump.mi_addr - dest[0].addr) / 4];
        const auto target_offset = target.reg_cache_infos.need_map
                                       ? reinterpret_cast<uintptr_t>(target.reg_cache_infos.jump_wrapper) -
                                             reinterpret_cast<uintptr_t>(block->code)
                                       : target.local_addr;
        const auto disp = static_cast<uint32_t>(target_offset - jump.pc_addr - sizeof(uint32_t));
        std::memcpy(block->code + jump.pc_addr, &disp, sizeof(disp));
    }
}

void debug()
{
}

dynarec::AsmJitEncoder &dynarec::instruction_encoder()
{
    static dynarec::AsmJitEncoder encoder{asmjit::Arch::kX86};
    return encoder;
}

void dynarec::append_code(std::span<const unsigned char> bytes)
{
    if (auto *assembler = active_assembler())
    {
        check_asmjit(assembler->embed(bytes.data(), bytes.size()));
        return;
    }

    auto &state = g_dynarec.assembler;
    const auto end = state.code_length + static_cast<int32_t>(bytes.size());
    ensure_capacity(end);
    std::memcpy(*state.inst_pointer + state.code_length, bytes.data(), bytes.size());
    state.code_length = end;
}

namespace
{
template <typename Displacement> int32_t emit_relative(asmjit::InstId id, Displacement displacement)
{
    dynarec::append_code(dynarec::instruction_encoder().encode_relative(id, displacement));
    return dynarec::current_code_length() - static_cast<int32_t>(sizeof(displacement));
}

void emit_guest_jump(asmjit::InstId id, uint32_t guest_addr)
{
    dynarec_add_jump(emit_relative(id, int32_t{0}), guest_addr);
}

} // namespace

x86::Mem dynarec::state_mem(const void *addr, uint32_t size)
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

void rj_patch(int32_t disp_pos)
{
    if (auto *assembler = dynarec::active_assembler())
    {
        const auto start = dynarec::current_code_length() - static_cast<int32_t>(assembler->offset());
        const auto local_pos = disp_pos - start;
        const int32_t rel = static_cast<int32_t>(assembler->offset()) - (local_pos + 1);
        if (rel < INT8_MIN || rel > INT8_MAX) std::abort();
        dynarec::encoder_data(*assembler)[local_pos] = static_cast<unsigned char>(rel);
        return;
    }
    const int32_t rel = g_dynarec.assembler.code_length - (disp_pos + 1);
    if (rel < INT8_MIN || rel > INT8_MAX) std::abort();
    (*g_dynarec.assembler.inst_pointer)[disp_pos] = static_cast<unsigned char>(rel);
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
