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
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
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

namespace
{
struct JumpPatch
{
    int32_t disp_pos;
    uint32_t target;
};

struct CodeRange
{
    int32_t start;
    int32_t end;
};

// Emits the code between branches inside of the page and targets that expect other registers.
void emit_local_jumps(std::vector<JumpPatch> &patches)
{
    const auto start = g_fragment.start;
    for (const auto &jump : g_fragment.local_jumps)
    {
        // Jumps to code that doesn't expect the registers of the branch first have to write them back.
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
        const auto *const target = can_keep_registers(g_fragment, index) ? &g_fragment.plan(index).entry : nullptr;
        // Branches with another jump in their delay slot aren't a part of the plan, so their target might rely on words
        // that they don't have. Entering it from outside checks that.
        if (target && jump.registers.has_words_for(*target))
        {
            auto registers = jump.registers;
            direct = static_cast<uint32_t>(current_code_length());
            if (target->cop1_checked && !registers.cop1_checked)
            {
                set_current_registers(registers);
                clean_registers();
                emit_cop1_entry_check(jump.addr);
                registers = current_registers();
            }
            emit_register_transfer(registers, *target);
            const auto code_offset = g_fragment.code_offset(index);
            if (static_cast<uint32_t>(current_code_length()) == direct)
                direct = code_offset;
            else
                patches.push_back({emit_patchable_jump(Inst::kIdJmp), code_offset});
        }
        if (jump.is_loop)
        {
            patches.push_back({jump.disp_pos, direct});
            continue;
        }
        auto &added = add_jump(static_cast<uint32_t>(jump.disp_pos), jump.addr);
        added.direct = direct;
        added.exit_writes_back = writes_back;
        if (writes_back) added.exit = exit;
    }
    set_current_registers({});
}

// Emits the code that jumps go to while their target has no code.
void emit_jump_exits(R4300::precomp_block &block)
{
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
            assembler().ud2();
        }
        jump.exit = it->second;
    }
}

// Emits the code for entering the fragment at each instruction, which loads the registers that the instruction expects.
std::vector<uint32_t> emit_entry_points(std::span<const RegisterMap> entries, std::vector<JumpPatch> &patches)
{
    auto &a = assembler();
    const auto run_header = code_label();
    const auto interpret = code_label();
    std::vector<uint32_t> result;
    std::vector<std::pair<uint32_t, asmjit::Label>> mismatches;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const auto index = g_fragment.start + static_cast<int32_t>(i);
        const auto addr = static_cast<uint32_t>(g_fragment.instruction(index).addr);
        const auto &registers = entries[i];
        if (registers.empty() && !registers.cop1_checked)
        {
            result.push_back(g_fragment.code_offset(index));
            continue;
        }
        result.push_back(static_cast<uint32_t>(current_code_length()));
        if (registers.cop1_checked) emit_cop1_entry_check(addr);
        emit_register_loads(registers);
        if (const auto words = g_fragment.plan(index).words_needed)
            emit_word_checks(words, mismatches.emplace_back(addr, code_label()).second);
        patches.push_back({emit_patchable_jump(Inst::kIdJmp), g_fragment.code_offset(index)});
    }
    if (mismatches.empty()) return result;

    // The interpreter runs instructions whose code relies on words if the registers turn out to hold something else.
    for (const auto &[addr, label] : mismatches)
    {
        bind(label);
        emit_set_pc(addr);
        a.jmp(interpret);
    }
    bind(interpret);
    emit_interpret_run(run_header, interpret_mismatch);
    // Includes the delay slot of the last instruction.
    const auto start_addr = static_cast<uint32_t>(g_fragment.instruction(g_fragment.start).addr);
    emit_run_header(run_header, start_addr, start_addr + (g_fragment.end - g_fragment.start + 1) * 4);
    return result;
}

// Tells profilers which instruction each part of the code belongs to.
void record_perf_map(const unsigned char *code, uint32_t block_start, int32_t count, CodeRange slow, CodeRange stubs,
    CodeRange entry_points)
{
    struct InstructionCode
    {
        int32_t offset;
        int32_t index;
    };
    std::vector<InstructionCode> instructions;
    for (int32_t i = g_fragment.start; i < g_fragment.start + count; ++i)
        if (const auto offset = static_cast<int32_t>(g_fragment.code_offset(i)); offset < slow.start)
            instructions.push_back({offset, i});
    std::ranges::sort(instructions, {}, &InstructionCode::offset);

    const auto record = [&](CodeRange range, const std::string &name) {
        if (range.end > range.start)
            perf_map_record(code + range.start, static_cast<size_t>(range.end - range.start), name);
    };
    for (size_t i = 0; i < instructions.size(); ++i)
    {
        const auto [offset, index] = instructions[i];
        const auto word = static_cast<uint32_t>(g_fragment.source[index]);
        const auto end = i + 1 < instructions.size() ? instructions[i + 1].offset : slow.start;
        record(
            {offset, end}, std::format("dynarec_{:08x}_{}", static_cast<uint32_t>(g_fragment.instruction(index).addr),
                               word == 0 ? std::string_view{"NOP"} : opcode_name(R4300::identify_opcode(word))));
    }
    record(slow, std::format("dynarec_slow_{:08x}", block_start));
    record(stubs, std::format("dynarec_coalesced_stubs_{:08x}", block_start));
    record(entry_points, std::format("dynarec_entry_points_{:08x}", block_start));
    perf_map_flush();
}
} // namespace

void finalize_code(R4300::precomp_block &block, size_t range, std::span<RegisterMap> entries, bool restored)
{
    const auto hot_end = current_code_length();
    end_asmjit_block();

    begin_asmjit_block();
    const auto stubs_start = current_code_length();
    emit_coalesced_entry_stubs(block, entries);
    const auto stubs_end = current_code_length();

    std::vector<JumpPatch> patches;
    emit_local_jumps(patches);
    emit_jump_exits(block);
    const auto entry_points_start = current_code_length();
    auto entry_points = emit_entry_points(entries, patches);
    end_asmjit_block();
    const auto entry_points_end = current_code_length();
    for (const auto &patch : patches) patch_rel32(patch.disp_pos, static_cast<int32_t>(patch.target));

    CodeFragment fragment{
        .page = &block,
        .start = g_fragment.start,
        .entry_points = std::move(entry_points),
        .part_ends = g_fragment.part_ends,
        .jumps{jumps().begin(), jumps().end()},
        .inline_caches = std::move(g_fragment.inline_caches),
        .inputs = compile_inputs(block, g_fragment.source, block.ranges[range], g_fragment.end),
    };
    const auto *const code = insert_fragment(std::move(fragment), range,
        {*g_state.assembler.inst_pointer, static_cast<size_t>(g_state.assembler.code_length)}, restored)
                                 .code;
    if (perf_map_enabled())
        record_perf_map(code, static_cast<uint32_t>(block.start), static_cast<int32_t>(entries.size()),
            {hot_end, stubs_start}, {stubs_start, stubs_end}, {entry_points_start, entry_points_end});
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
