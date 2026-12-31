/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Dynarec/CodeCache.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Precomp.hpp>

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

/**
 * The passes that run before any code of a fragment gets emitted. They decide which host registers hold which guest
 * registers at every instruction, so that the emitters only have to look them up.
 */
namespace Core::Dynarec
{
enum class FprWidth : uint8_t
{
    Single,
    Double,
};

/** A guest register that can be held in a host register: GPRs, HI, LO, and FPRs of either width. */
using GuestValue = uint8_t;
inline constexpr GuestValue value_hi = 32;
inline constexpr GuestValue value_lo = 33;
inline constexpr GuestValue value_fpr_single = 34;
inline constexpr GuestValue value_fpr_double = value_fpr_single + 32;
inline constexpr GuestValue value_none = 0xFF;

constexpr bool is_fpr(GuestValue value)
{
    return value >= value_fpr_single && value != value_none;
}

constexpr GuestValue fpr_value(uint8_t fpr, FprWidth width)
{
    return static_cast<GuestValue>((width == FprWidth::Double ? value_fpr_double : value_fpr_single) + fpr);
}

/** Gets the value that is stored at an address in the CPU state, which has to be the one of a GPR, HI or LO. */
GuestValue gpr_value(const int64_t *addr);

inline constexpr int32_t gpr_slot_count = 9;
inline constexpr int32_t xmm_slot_count = 12;
inline constexpr int32_t register_slot_count = gpr_slot_count + xmm_slot_count;

constexpr uint32_t slot_bit(int32_t slot)
{
    return uint32_t{1} << slot;
}

/** The guest registers that are held in host registers at some point in the code. The first slots are GPRs. */
struct RegisterMap
{
    std::array<GuestValue, register_slot_count> values;
    // Slots whose value hasn't been written back to the CPU state.
    uint32_t dirty{};
    // Slots whose value is known to be a sign-extended 32-bit word.
    uint32_t words{};
    // Slots of words whose upper half hasn't been sign-extended yet, and can contain anything. All of them are dirty,
    // since writing them back extends them.
    uint32_t narrow{};
    // Whether the previous instruction already made sure that COP1 is usable.
    bool cop1_checked{};

    RegisterMap() { values.fill(value_none); }

    [[nodiscard]] int32_t find(GuestValue value) const;
    /** Gets the slots that hold the same value in both maps. */
    [[nodiscard]] uint32_t matching(const RegisterMap &other) const;
    /** Returns whether everything that a target expects to be a word is known to be one. */
    [[nodiscard]] bool has_words_for(const RegisterMap &target) const;
    /** Gets the map after writing everything back. */
    [[nodiscard]] RegisterMap cleaned() const;
    [[nodiscard]] bool empty() const;
    void set(int32_t slot, GuestValue value, bool is_dirty);
    void keep(uint32_t slots);
};

/** Which bits of a register an instruction depends on. */
enum class WordUse : uint8_t
{
    Full,
    // Only the lower half, no matter what the upper one is.
    Low,
    // Only the lower half if all inputs are known to be words.
    Word,
};

enum class WordResult : uint8_t
{
    Unknown,
    // A word that always gets sign-extended.
    Extended,
    // A word that only has to be sign-extended once something needs the upper half.
    Word,
    // Like Word if all inputs are known to be words.
    SameAsInputs,
};

/** What the code that gets emitted for an instruction does with the guest registers. */
struct Operands
{
    std::array<GuestValue, 2> reads{value_none, value_none};
    std::array<GuestValue, 2> writes{value_none, value_none};
    // Whether everything gets written back and dropped, since the instruction calls into the interpreter.
    bool flush{};
    bool cop1{};
    // Whether the instruction can neither raise an exception nor leave the block.
    bool transparent{};
    std::array<WordUse, 2> uses{};
    WordResult result{};
    // Whether the instruction just copies the lower half of its only input.
    bool moves_word{};
};

enum class BranchType : uint8_t
{
    None,
    // Emitted by emit_local_branch(), which keeps the registers for the instruction behind the delay slot.
    Local,
    LocalLikely,
    // Writes everything back behind the delay slot.
    Other,
    // Writes everything back in front of the delay slot.
    OtherLikely,
};

struct InstructionPlan
{
    R4300::InstructionOpcode opcode{};
    Operands operands;
    BranchType branch{};
    // Whether the instruction only gets emitted as a part of the branch in front of it, and separately for entering it.
    bool inline_slot{};

    // The result, if the optimizer already knows it. The instruction then doesn't read any registers.
    std::optional<int64_t> constant;
    // Whether the instruction doesn't do anything that can be observed.
    bool removed{};
    // Whether this or a later instruction relies on constants from earlier ones. Entering the fragment here then needs
    // a separate copy of the original instruction.
    bool expects_constants{};
    // Bit mask of the GPRs, HI and LO that can still be observed behind the instruction.
    uint64_t live_after{};

    // The registers in front of the instruction. Code that enters the fragment here has to load them.
    RegisterMap entry;
    // The registers while the instruction runs, which include its inputs but not its results.
    RegisterMap active;
    RegisterMap exit;
    std::array<int8_t, 2> write_slots{-1, -1};
    // Whether the emitted code relies on the inputs being words.
    bool uses_words{};
    // The slots in `entry` that later code relies on being words. Entering the fragment here has to check that.
    uint32_t words_needed{};

    // The instructions that start with the registers from `exit`, or -1.
    int32_t next{-1};
    int32_t annulled_next{-1};
    // The target of the branch in front of this delay slot if that can keep the registers, or -1.
    int32_t taken{-1};
    // The start of the loop that the branch in front of this delay slot jumps back to, or -1.
    int32_t loop{-1};
    // Whether that jump can keep the registers.
    bool loop_linked{};

    // Slots of the maps above that get used later on.
    uint32_t entry_needed{};
    uint32_t active_needed{};
    uint32_t exit_needed{};
};

/** A branch to another instruction of the page, which doesn't write the registers back first. */
struct LocalJump
{
    // Offset of the displacement in the fragment's code.
    int32_t disp_pos{};
    uint32_t addr{};
    RegisterMap registers;
    // Whether the jump always stays in the fragment, even if that's outdated.
    bool is_loop{};
};

struct Fragment
{
    R4300::precomp_block *block{};
    // Instructions of the block's page, and the ones behind it.
    const int32_t *source{};
    // Index of the first instruction in the block.
    int32_t start{};
    int32_t end{};
    // The end of each part of the function, see R4300::find_function_parts().
    std::vector<int32_t> part_ends;
    // The decoded instructions, including the ones that follow the end. Only kept while compiling.
    std::vector<R4300::precomp_instr> instructions;
    // Offsets of the code for each of those instructions, which expects its guest registers to be loaded.
    std::vector<uint32_t> code_offsets;
    // Includes the delay slot of the last instruction, if that lies behind the end.
    std::vector<InstructionPlan> plans;
    std::vector<LocalJump> local_jumps;
    // The caches of the register jumps, which the code points to.
    std::deque<InlineJumpCache> inline_caches;

    [[nodiscard]] R4300::precomp_instr &instruction(int32_t index)
    {
        return instructions[static_cast<size_t>(index - start)];
    }
    [[nodiscard]] const R4300::precomp_instr &instruction(int32_t index) const
    {
        return instructions[static_cast<size_t>(index - start)];
    }
    [[nodiscard]] int32_t index_of(const R4300::precomp_instr &instruction) const
    {
        return start + static_cast<int32_t>(&instruction - instructions.data());
    }
    [[nodiscard]] uint32_t &code_offset(int32_t index) { return code_offsets[static_cast<size_t>(index - start)]; }
    [[nodiscard]] InstructionPlan &plan(int32_t index) { return plans[static_cast<size_t>(index - start)]; }
    [[nodiscard]] const InstructionPlan &plan(int32_t index) const { return plans[static_cast<size_t>(index - start)]; }
};

/** The code that is being compiled. */
extern Fragment g_fragment;

bool is_jump(R4300::InstructionOpcode opcode);
/** Returns whether branches to an instruction can keep the registers that it expects. */
bool can_keep_registers(const Fragment &fragment, int32_t index);
/** Returns whether an instruction gets emitted as a part of the branch in front of it. */
bool is_inline_delay_slot(R4300::InstructionOpcode opcode);
Operands describe_operands(R4300::InstructionOpcode opcode, const R4300::precomp_instr &instruction);

/** Runs the passes. The instructions have to be decoded already, except for a delay slot behind the end. */
void plan_fragment(Fragment &fragment, std::span<const R4300::InstructionOpcode> opcodes);
/** Plans the original instruction on its own, without any registers being loaded in front of it. */
InstructionPlan plan_standalone(const Fragment &fragment, int32_t index);
} // namespace Core::Dynarec
