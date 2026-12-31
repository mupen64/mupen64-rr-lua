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
#include <R4300/Dynarec/CodeCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/PerfMap.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <format>
#include <map>
#include <span>
#include <unordered_map>
#include <vector>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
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

namespace
{
// Code gets emitted here first, since its size is needed for placing it in the code cache.
std::vector<unsigned char> g_scratch(64 * 1024);
unsigned char *g_scratch_code{};
} // namespace

void reserve_code_buffer(size_t required)
{
    reserve_code(required);
}

void init_assembler()
{
    g_scratch_code = g_scratch.data();
    g_state.assembler = {.max_code_length = static_cast<int32_t>(g_scratch.size()), .inst_pointer = &g_scratch_code};
    init_jumps();
}

// Sets the zero flag if COP1 isn't usable.
static void emit_cop1_usable_test()
{
    // CU1 is in the high byte of the little-endian Status register.
    assembler().test(state_mem(reinterpret_cast<const unsigned char *>(&R4300::Status()) + 3, 1),
        static_cast<uint8_t>(R4300::cop1_usable_mask >> 24));
}

void emit_fin_block()
{
    emit_set_pc(static_cast<uint32_t>(g_recomp.dst->addr));
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(enter_next_block));
    call_reg64(x86::rax);
    assembler().ud2();
}

// Emits the code in front of an instruction that makes sure that COP1 is usable. All registers have to be clean.
static void emit_cop1_entry_check(uint32_t addr)
{
    const auto usable = code_label();
    emit_cop1_usable_test();
    assembler().short_().jne(usable);
    emit_set_pc(addr);
    emit_jump_cop1_unusable();
    bind(usable);
}

// Gets the registers after loading them from memory, which could hold anything.
static RegisterMap loaded_registers(const RegisterMap &registers)
{
    auto result = registers;
    result.forget_words(UINT32_MAX);
    return result;
}

void finalize_code(R4300::precomp_block &block, size_t range, std::span<RegisterMap> entries, bool restored)
{
    const auto start = g_fragment.start;
    const auto end = start + static_cast<int32_t>(entries.size());
    const auto hot_end = current_code_length();
    end_asmjit_block();
    const auto after_asmjit = current_code_length();

    begin_asmjit_block();
    auto &a = assembler();
    const auto coalesced_start = current_code_length();
    emit_coalesced_entry_stubs(block, entries);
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
    patches.reserve(static_cast<size_t>(end - start));

    // The interpreter runs instructions whose code relies on words if the registers turn out to hold something else.
    const auto run_header = code_label();
    std::map<int32_t, asmjit::Label> mismatches;
    const auto mismatch_label = [&](int32_t index) {
        const auto [it, inserted] = mismatches.try_emplace(index);
        if (inserted) it->second = code_label();
        return it->second;
    };

    // Jumps to code that doesn't expect the registers of the branch first have to write them back.
    for (const auto &jump : g_fragment.local_jumps)
    {
        const auto exit = static_cast<uint32_t>(current_code_length());
        const bool writes_back = jump.registers.dirty != 0 && !jump.is_loop;
        if (writes_back)
        {
            set_current_registers(jump.registers);
            flush_registers();
            jmp(jump.addr);
        }
        uint32_t direct = 0;
        const auto index = start + static_cast<int32_t>((jump.addr - g_fragment.instruction(start).addr) / 4);
        if (can_keep_registers(g_fragment, index))
        {
            const auto &target_plan = g_fragment.plan(index);
            const auto &target = target_plan.entry;
            const auto mismatch = code_label();
            const auto checks_start = current_code_length();
            emit_word_checks(jump.registers, target, target_plan.words_needed, mismatch);
            const bool has_checks = current_code_length() != checks_start;
            direct = static_cast<uint32_t>(checks_start);
            auto registers = jump.registers;
            if (target.cop1_checked && !registers.cop1_checked)
            {
                set_current_registers(registers);
                clean_registers();
                emit_cop1_entry_check(jump.addr);
                registers = registers.cleaned();
            }
            emit_register_transfer(registers, target);
            const auto code_offset = g_fragment.code_offset(index);
            if (static_cast<uint32_t>(current_code_length()) == direct)
                direct = code_offset;
            else
                patches.push_back({emit_patchable_jump(Inst::kIdJmp), static_cast<int32_t>(code_offset)});
            if (has_checks)
            {
                bind(mismatch);
                set_current_registers(jump.registers);
                flush_registers();
                a.jmp(mismatch_label(index));
            }
        }
        if (jump.is_loop)
        {
            patches.push_back({jump.disp_pos, static_cast<int32_t>(direct)});
            continue;
        }
        auto &added = add_jump(static_cast<uint32_t>(jump.disp_pos), jump.addr);
        added.direct = direct;
        added.exit_writes_back = writes_back;
        if (writes_back) added.exit = exit;
    }
    set_current_registers({});

    // Jumps need somewhere to go while their target has no code.
    std::unordered_map<uint32_t, uint32_t> exits;
    for (auto &jump : jumps())
    {
        if (jump.exit_writes_back) continue;
        const auto [it, inserted] = exits.emplace(jump.mi_addr, current_code_length());
        if (inserted)
        {
            emit_set_pc(jump.mi_addr);
            mov_m64_imm64(&g_state.runtime.block, reinterpret_cast<uintptr_t>(&block));
            mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(leave_fragment));
            call_reg64(x86::rax);
            a.ud2();
        }
        jump.exit = it->second;
    }

    CodeFragment fragment{.page = &block, .start = start};
    fragment.inputs = compile_inputs(block, g_fragment.source, block.ranges[range], g_fragment.end);
    fragment.part_ends = g_fragment.part_ends;
    fragment.entry_points.resize(entries.size());

    // Code can only be entered at any instruction once the registers that it expects have been loaded.
    for (int32_t i = start; i < end; ++i)
    {
        const auto addr = static_cast<uint32_t>(g_fragment.instruction(i).addr);
        const auto code_offset = g_fragment.code_offset(i);
        auto &entry_point = fragment.entry_points[static_cast<size_t>(i - start)];
        const auto &registers = entries[static_cast<size_t>(i - start)];
        entry_point = code_offset;
        if (registers.empty() && !registers.cop1_checked) continue;

        const auto wrapper_start = current_code_length();
        entry_point = static_cast<uint32_t>(wrapper_start);
        if (registers.cop1_checked)
        {
            emit_cop1_entry_check(addr);
        }
        emit_register_loads(registers);
        if (const auto words = g_fragment.plan(i).words_needed)
            emit_word_checks(loaded_registers(registers), registers, words, mismatch_label(i));
        patches.push_back({emit_patchable_jump(Inst::kIdJmp), static_cast<int32_t>(code_offset)});
        if (record_map) wrapper_entries.push_back({wrapper_start, current_code_length() - wrapper_start, addr});
    }
    if (!mismatches.empty())
    {
        const auto interpret = code_label();
        for (const auto &[index, label] : mismatches)
        {
            bind(label);
            emit_set_pc(static_cast<uint32_t>(g_fragment.instruction(index).addr));
            a.jmp(interpret);
        }
        bind(interpret);
        emit_interpret_run(run_header, interpret_mismatch);
        // Includes the delay slot of the last instruction.
        const auto start_addr = static_cast<uint32_t>(g_fragment.instruction(start).addr);
        emit_run_header(run_header, start_addr, start_addr + (g_fragment.end - start + 1) * 4);
    }
    end_asmjit_block();
    for (const auto &patch : patches) patch_rel32(patch.disp_pos, patch.target);

    fragment.jumps.assign(jumps().begin(), jumps().end());
    fragment.inline_caches = std::move(g_fragment.inline_caches);
    const auto *const code = insert_fragment(std::move(fragment), range,
        {*g_state.assembler.inst_pointer, static_cast<size_t>(g_state.assembler.code_length)}, restored)
                                 .code;

    if (record_map)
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
            const auto loc = g_fragment.code_offset(i);
            if (static_cast<int32_t>(loc) < hot_end)
                instrs.push_back({loc, static_cast<uint32_t>(g_fragment.instruction(i).addr),
                    static_cast<uint32_t>(g_fragment.source[i])});
        }
        std::sort(instrs.begin(), instrs.end(),
            [](const InstrRange &lhs, const InstrRange &rhs) { return lhs.local_addr < rhs.local_addr; });
        for (size_t i = 0; i < instrs.size(); ++i)
        {
            const uint32_t next = (i + 1 < instrs.size()) ? instrs[i + 1].local_addr : static_cast<uint32_t>(hot_end);
            if (next <= instrs[i].local_addr) continue;
            const auto op =
                instrs[i].src == 0 ? std::string_view{"NOP"} : opcode_name(R4300::identify_opcode(instrs[i].src));
            perf_map_record(code + instrs[i].local_addr, next - instrs[i].local_addr,
                std::format("dynarec_{:08x}_{}", instrs[i].addr, op));
        }

        if (after_asmjit > hot_end)
            perf_map_record(code + hot_end, static_cast<size_t>(after_asmjit - hot_end),
                std::format("dynarec_slow_{:08x}", static_cast<uint32_t>(block.start)));
        if (coalesced_end > coalesced_start)
            perf_map_record(code + coalesced_start, static_cast<size_t>(coalesced_end - coalesced_start),
                std::format("dynarec_coalesced_stubs_{:08x}", static_cast<uint32_t>(block.start)));
        for (const auto &entry : wrapper_entries)
            perf_map_record(code + entry.offset, static_cast<size_t>(entry.size),
                std::format("dynarec_wrapper_{:08x}", entry.addr));
        perf_map_flush();
    }
}

void debug()
{
}

void reserve_code(size_t required)
{
    if (required <= static_cast<size_t>(g_state.assembler.max_code_length)) [[likely]]
        return;

    // The buffers of the shared helpers can't grow.
    const auto size = std::max(required, g_scratch.size() * 2);
    if (g_state.assembler.inst_pointer != &g_scratch_code || size > INT32_MAX)
    {
        g_params->log_error(
            std::format("[Dynarec] FATAL: code buffer growth failed (code_length={}, max_code_length={})",
                g_state.assembler.code_length, g_state.assembler.max_code_length));
        std::abort();
    }
    g_scratch.resize(size);
    g_scratch_code = g_scratch.data();
    g_state.assembler.max_code_length = static_cast<int32_t>(size);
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

void cmp_reg_imm32(const x86::Gp &reg, int32_t imm32)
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

void emit_set_pc(uint32_t addr)
{
    assembler().mov(state_mem(&current_instruction().addr, 4), addr);
}

void emit_set_pc(const x86::Gp &addr)
{
    assembler().mov(state_mem(&current_instruction().addr, 4), addr.r32());
}

static void emit_jump_with_registers(asmjit::InstId id, uint32_t mi_addr, bool is_loop)
{
    const auto &registers = current_registers();
    if (registers.empty() && !is_loop)
        emit_guest_jump(id, mi_addr);
    else
        g_fragment.local_jumps.push_back({emit_patchable_jump(id), mi_addr, registers, is_loop});
}

void jmp_with_registers(uint32_t mi_addr, bool is_loop)
{
    emit_jump_with_registers(Inst::kIdJmp, mi_addr, is_loop);
}

void je_with_registers(uint32_t mi_addr, bool is_loop)
{
    emit_jump_with_registers(Inst::kIdJe, mi_addr, is_loop);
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
