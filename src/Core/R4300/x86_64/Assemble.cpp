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
#include <optional>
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

namespace
{
dynarec::AsmJitCode *g_active_code{};
std::optional<dynarec::AsmJitCode> g_block_code;
std::vector<int32_t> g_interrupt_delivery_calls;
std::optional<asmjit::Label> g_interrupt_delivery_label;

template <typename Assembler> asmjit::Section *current_section(const Assembler &assembler)
{
    if constexpr (requires { assembler.current_section(); })
        return assembler.current_section();
    else
        return assembler.currentSection();
}

template <typename Code> asmjit::Section *text_section(Code &code)
{
    if constexpr (requires { code.text_section(); })
        return code.text_section();
    else
        return code.textSection();
}

template <typename Code> asmjit::Section *new_slow_section(Code &code)
{
    asmjit::Section *section{};
    constexpr auto flags = asmjit::SectionFlags::kExecutable;
    if constexpr (requires { code.text_section(); })
    {
        const auto create = [&]<typename Out, typename... Args>(asmjit::Error (Code::*method)(Out, Args...) noexcept) {
            return (code.*method)(Out(section), ".slow", SIZE_MAX, flags, 1, 0);
        };
        dynarec::check_asmjit(create(&Code::new_section));
    }
    else
        dynarec::check_asmjit(code.newSection(&section, ".slow", SIZE_MAX, flags));
    return section;
}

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
    m_slow_section = nullptr;
    m_code.reset(asmjit::ResetPolicy::kSoft);
    check_asmjit(m_code.init(asmjit::Environment(asmjit::Arch::kX64)));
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

asmjit::Section *dynarec::AsmJitCode::slow_section()
{
    if (!m_slow_section) m_slow_section = new_slow_section(m_code);
    return m_slow_section;
}

int32_t dynarec::AsmJitCode::code_length() const
{
    const auto base = m_slow_section && current_section(m_assembler) == m_slow_section ? 0 : m_start;
    return static_cast<int32_t>(base + m_assembler.offset());
}

void dynarec::AsmJitCode::finish()
{
    assert(current_section(m_assembler) == text_section(m_code));
    if (m_slow_section)
    {
        // Guard the end of the main body against falling into a cold entry.
        emit(Inst::kIdUd2);
    }

    const auto size = flatten_code(m_code);
    const auto end = m_start + size;
    reserve_code(end);
    copy_code(m_code, *m_output + m_start, size);
    g_dynarec.assembler.code_length = static_cast<int32_t>(end);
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

dynarec::SlowPath::SlowPath(const asmjit::Label &entry)
    : m_hot_section(current_section(*active_assembler())), m_hot_length(current_code_length()),
      m_continuation(code_label())
{
    bind(m_continuation);
    auto &code = *AsmJitCode::active();
    auto *section = code.slow_section();
    assert(m_hot_section != section);
    check_asmjit(code.assembler().section(section));
    if (code.assembler().offset() == 0) check_asmjit(code.assembler().align(asmjit::AlignMode::kCode, 16));
    bind(entry);
}

dynarec::SlowPath::~SlowPath()
{
    emit(Inst::kIdJmp, m_continuation);
    check_asmjit(active_assembler()->section(m_hot_section));
    g_dynarec.assembler.code_length = m_hot_length;
}

static void patch_rel32(int32_t disp_pos, int32_t target);
static void finalize_interrupt_delivery(precomp_block *block);

void dynarec_init_assembler(void *block_jumps_table, int32_t block_jumps_number)
{
    dynarec_invalidate_jump_cache();
    g_interrupt_delivery_calls.clear();
    g_interrupt_delivery_label.reset();
    dynarec_init_jumps(block_jumps_table, block_jumps_number);
}

constexpr auto jump_stub_reg = EDX;

void dynarec_finalize_code(precomp_instr *dest, int32_t start, int32_t end, precomp_block *block)
{
    build_wrappers(dest, start, end, block);
    if (g_interrupt_delivery_label)
    {
        emit(Inst::kIdUd2);
        block->interrupt_delivery_offset = dynarec::current_code_length();
        dynarec::bind(*g_interrupt_delivery_label);
        g_interrupt_delivery_label.reset();
        dynarec_emit_interrupt_delivery();
    }
    g_block_code->finish();
    g_block_code->deactivate();
    finalize_interrupt_delivery(block);

    for (const auto &jump : dynarec_jumps())
    {
        const auto &target = dest[(jump.mi_addr - dest[0].addr) / 4];
        if (target.reg_cache_infos.need_map)
        {
            patch_rel32(jump.pc_addr, g_dynarec.assembler.code_length);
            mov_reg64_imm64(jump_stub_reg, reinterpret_cast<uintptr_t>(target.reg_cache_infos.jump_wrapper));
            emit(Inst::kIdJmp, gpq(jump_stub_reg));
        }
        else
        {
            patch_rel32(jump.pc_addr, target.local_addr);
        }
    }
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
    if (auto *assembler = active_assembler())
    {
        check_asmjit(assembler->embed(bytes.data(), bytes.size()));
        return;
    }

    const auto pos = g_dynarec.assembler.code_length;
    reserve_code(static_cast<size_t>(pos) + bytes.size());
    std::memcpy(*g_dynarec.assembler.inst_pointer + pos, bytes.data(), bytes.size());
    g_dynarec.assembler.code_length = pos + static_cast<int32_t>(bytes.size());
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
    dynarec_add_jump(dynarec::current_code_length() - sizeof(int32_t), guest_addr);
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
    const DynarecAssemblerScope scope{true};
    g_dynarec.assembler = {.max_code_length = sizeof(instr->reg_cache_infos.jump_wrapper), .inst_pointer = &code};
    dynarec::AsmJitCode wrapper;
    const auto entry = dynarec::code_label();
    dynarec::bind(entry);

    constexpr int32_t wrapper_offset =
        offsetof(precomp_instr, reg_cache_infos) + offsetof(reg_cache_struct, jump_wrapper);

    if (instr->reg_cache_infos.need_cop1_check)
    {
        emit(Inst::kIdTest, state_mem(reinterpret_cast<const unsigned char *>(&core_Status) + 3, 1),
            static_cast<uint8_t>(cop1_usable_mask >> 24));
        const auto cop1_ok = dynarec::code_label();
        dynarec::emit_short(Inst::kIdJne, cop1_ok);
        emit(Inst::kIdLea, x86::r10, x86::ptr(entry, -wrapper_offset));
        emit(Inst::kIdMov, state_mem(&g_r4300.PC, 8), x86::r10);
        dynarec_emit_jump_cop1_unusable();
        dynarec::bind(cop1_ok);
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
    emit(Inst::kIdMov, x86::r11d, x86::dword_ptr(entry, local_addr_offset - wrapper_offset));
    emit(Inst::kIdAdd, x86::r10, x86::r11);
    emit(Inst::kIdJmp, x86::r10);

    assert(g_dynarec.assembler.code_length <= g_dynarec.assembler.max_code_length);
    wrapper.finish();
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
    if (auto *assembler = dynarec::active_assembler())
    {
        dynarec::check_asmjit(assembler->set(cc, gpb(reg)));
        return;
    }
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

static void patch_rel32(int32_t disp_pos, int32_t target)
{
    const int32_t rel = target - (disp_pos + 4);
    std::memcpy(*g_dynarec.assembler.inst_pointer + disp_pos, &rel, sizeof(rel));
}

void call_interrupt_delivery()
{
    if (g_recomp.dst_block && !g_recomp.dst_block->interrupt_delivery_offset && dynarec::active_assembler())
    {
        if (!g_interrupt_delivery_label) g_interrupt_delivery_label = dynarec::code_label();
        emit(Inst::kIdCall, *g_interrupt_delivery_label);
        return;
    }

    // This stub can live in an earlier fragment of the same executable block.
    // Patch these block-relative calls after placing the new fragment.
    call_near_rj(0);
    g_interrupt_delivery_calls.push_back(dynarec::current_code_length() - sizeof(int32_t));
}

static void finalize_interrupt_delivery(precomp_block *block)
{
    auto &calls = g_interrupt_delivery_calls;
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
