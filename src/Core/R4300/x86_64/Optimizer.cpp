/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/x86_64/Optimizer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace Core::Dynarec
{
namespace
{
constexpr uint64_t all_gprs = ~uint64_t{0};

uint64_t gpr_mask(const std::array<GuestValue, 2> &values)
{
    uint64_t result = 0;
    for (const auto value : values)
        if (value < value_fpr_single) result |= uint64_t{1} << value;
    return result;
}

constexpr int64_t sign_extend_word(uint64_t value)
{
    return static_cast<int32_t>(static_cast<uint32_t>(value));
}

/** Computes the result of an instruction from the registers that it reads, in the order of its operands. */
std::optional<int64_t> evaluate(
    R4300::InstructionOpcode opcode, const R4300::precomp_instr &instruction, int64_t first, int64_t second)
{
    const auto a = static_cast<uint64_t>(first);
    const auto b = static_cast<uint64_t>(second);
    // Only valid for the respective operand formats.
    const auto immediate = [&] { return static_cast<int64_t>(instruction.f.i.immediate); };
    const auto zero_extended = [&] { return static_cast<uint64_t>(static_cast<uint16_t>(instruction.f.i.immediate)); };
    const auto shift = [&] { return instruction.f.r.sa & 31; };

    using enum R4300::InstructionOpcode;
    switch (opcode)
    {
    case LUI:
        return sign_extend_word(zero_extended() << 16);
    case ADDIU:
        return sign_extend_word(a + static_cast<uint64_t>(immediate()));
    case DADDIU:
        return static_cast<int64_t>(a + static_cast<uint64_t>(immediate()));
    case ANDI:
        return static_cast<int64_t>(a & zero_extended());
    case ORI:
        return static_cast<int64_t>(a | zero_extended());
    case XORI:
        return static_cast<int64_t>(a ^ zero_extended());
    case SLTI:
        return first < immediate();
    case SLTIU:
        return a < static_cast<uint64_t>(immediate());
    case ADDU:
        return sign_extend_word(a + b);
    case SUBU:
        return sign_extend_word(a - b);
    case DADDU:
        return static_cast<int64_t>(a + b);
    case DSUBU:
        return static_cast<int64_t>(a - b);
    case AND:
        return first & second;
    case OR:
        return first | second;
    case XOR:
        return first ^ second;
    case NOR:
        return ~(first | second);
    case SLT:
        return first < second;
    case SLTU:
        return a < b;
    case SLL:
        return sign_extend_word(a << shift());
    case SRL:
        return sign_extend_word(static_cast<uint32_t>(a) >> shift());
    case SRA:
        // The VR4300 shifts all 64 bits.
        return sign_extend_word(static_cast<uint64_t>(first >> shift()));
    case DSLL:
        return static_cast<int64_t>(a << shift());
    case DSRL:
        return static_cast<int64_t>(a >> shift());
    case DSRA:
        return first >> shift();
    case DSLL32:
        return static_cast<int64_t>(a << (32 + shift()));
    case DSRL32:
        return static_cast<int64_t>(a >> (32 + shift()));
    case DSRA32:
        return first >> (32 + shift());
    default:
        return std::nullopt;
    }
}

/** Gets the instructions that branches in the fragment can jump to without leaving it. */
std::vector<bool> find_branch_targets(const Fragment &fragment)
{
    const auto count = static_cast<int32_t>(fragment.plans.size());
    std::vector<bool> targets(fragment.plans.size());
    for (int32_t i = 0; i < count; ++i)
    {
        const auto branch = fragment.plans[static_cast<size_t>(i)].branch;
        if (branch != BranchType::Local && branch != BranchType::LocalLikely) continue;
        const int32_t target = i + 1 + fragment.instruction(fragment.start + i).f.i.immediate;
        if (target >= 0 && target < count) targets[static_cast<size_t>(target)] = true;
    }
    return targets;
}
/** Gets the GPRs, HI and LO that some slots of a map hold. */
uint64_t held_gprs(const RegisterMap &map, uint32_t slots = UINT32_MAX)
{
    uint64_t result = 0;
    for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
        if ((slots & slot_bit(slot)) && map.values[slot] != value_none) result |= uint64_t{1} << map.values[slot];
    return result;
}

uint32_t slots_holding(const RegisterMap &map, uint64_t gprs)
{
    uint32_t result = 0;
    for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
        if (map.values[slot] != value_none && (gprs & (uint64_t{1} << map.values[slot]))) result |= slot_bit(slot);
    return result;
}

/** Bit masks of the GPRs, HI and LO that hold words. */
struct Words
{
    // Registers that are known to be words. $zero always is.
    uint64_t known{1};
    // Words that might not have been sign-extended yet.
    uint64_t narrow{};

    /** Forgets about the registers that aren't loaded. Only modified ones can still be narrow. */
    void restrict_to(RegisterMap &map)
    {
        known = (known & held_gprs(map)) | 1;
        narrow &= known & held_gprs(map, map.dirty);
        map.words = slots_holding(map, known);
        map.narrow = slots_holding(map, narrow);
    }
};

/** Decides which inputs an instruction only needs the lower half of, and gets the words behind it. */
Words track_instruction(InstructionPlan &plan, Words words)
{
    const auto &operands = plan.operands;
    const auto reads = gpr_mask(operands.reads);
    std::array<uint64_t, 3> uses{};
    for (size_t i = 0; i < operands.reads.size(); ++i)
        uses[static_cast<size_t>(operands.uses[i])] |= gpr_mask({operands.reads[i], value_none});
    const auto word_uses = uses[static_cast<size_t>(WordUse::Word)];

    // Without any narrow inputs, there's no reason to rely on them being words.
    if (operands.moves_word)
        plan.uses_words = reads & words.known & ~words.narrow;
    else
        plan.uses_words = (word_uses & words.narrow) && !(word_uses & ~words.known);
    words.narrow &= ~(uses[static_cast<size_t>(WordUse::Full)] | (plan.uses_words ? 0 : word_uses));
    words.restrict_to(plan.active);
    if (operands.flush) return {};

    const bool has_word_inputs = !(reads & ~words.known);
    bool is_word = false;
    bool is_narrow = false;
    if (plan.constant)
        is_word = *plan.constant == static_cast<int32_t>(*plan.constant);
    else if (operands.result == WordResult::SameAsInputs)
        std::tie(is_word, is_narrow) = std::pair{has_word_inputs, plan.uses_words};
    else
        is_word = operands.result != WordResult::Unknown;
    // Copying a word that is already sign-extended keeps it that way.
    if (operands.result == WordResult::Word) is_narrow = !plan.constant && !(operands.moves_word && plan.uses_words);

    const auto writes = gpr_mask(operands.writes);
    words.known = is_word ? words.known | writes : words.known & ~writes;
    words.narrow = is_narrow ? words.narrow | writes : words.narrow & ~writes;
    words.restrict_to(plan.exit);
    return words;
}
} // namespace

void fold_constants(Fragment &fragment)
{
    auto &plans = fragment.plans;
    const auto targets = find_branch_targets(fragment);
    std::vector<uint64_t> folded_reads(plans.size());

    std::array<int64_t, value_fpr_single> constants{};
    // Bit mask of the registers whose value is in `constants`. $zero always is.
    uint64_t known = 1;
    for (size_t i = 0; i < plans.size(); ++i)
    {
        auto &plan = plans[i];
        const auto &operands = plan.operands;
        // NOTE: Coalesced runs start behind a delay slot, and fused ones with a memory access. Both can continue in the
        // interpreter from there, which therefore never happens in the middle of a folded sequence.
        const bool behind_slot = i >= 2 && is_jump(plans[i - 2].opcode);
        if (!operands.transparent || behind_slot || targets[i]) known = 1;
        if (!operands.transparent) continue;

        const auto reads = gpr_mask(operands.reads);
        const auto writes = gpr_mask(operands.writes);
        if (writes && !(reads & ~known))
        {
            const auto get = [&](GuestValue value) { return value == value_none ? 0 : constants[value]; };
            plan.constant = evaluate(plan.opcode, fragment.instruction(fragment.start + static_cast<int32_t>(i)),
                get(operands.reads[0]), get(operands.reads[1]));
        }
        known &= ~writes;
        if (!plan.constant) continue;

        constants[operands.writes[0]] = *plan.constant;
        known |= writes;
        folded_reads[i] = reads & ~uint64_t{1};
        plan.operands.reads = {value_none, value_none};
    }

    // Registers that later instructions expect to hold a constant.
    uint64_t expected = 0;
    for (size_t i = plans.size(); i-- > 0;)
    {
        expected = (expected & ~gpr_mask(plans[i].operands.writes)) | folded_reads[i];
        plans[i].expects_constants = expected != 0;
    }
}

void remove_dead_writes(Fragment &fragment)
{
    auto &plans = fragment.plans;
    uint64_t live = all_gprs;
    for (size_t i = plans.size(); i-- > 0;)
    {
        auto &plan = plans[i];
        // The branch in front of a delay slot decides about what comes behind it.
        if (i > 0 && is_jump(plans[i - 1].opcode)) live = all_gprs;
        plan.live_after = live;
        if (!plan.operands.transparent)
        {
            live = all_gprs;
            continue;
        }
        const auto writes = gpr_mask(plan.operands.writes);
        if (writes && !(writes & live))
        {
            plan.removed = true;
            plan.operands = {.transparent = true};
            continue;
        }
        live = (live & ~writes) | gpr_mask(plan.operands.reads);
    }
}

void track_words(Fragment &fragment)
{
    auto &plans = fragment.plans;
    const auto index = [](int32_t value) { return static_cast<size_t>(value); };
    const auto for_each_successor = [](const InstructionPlan &plan, auto &&function) {
        for (const auto next : {plan.next, plan.annulled_next, plan.loop_linked ? plan.loop : plan.taken})
            if (next >= 0) function(next);
    };

    // Registers count as words until something that leads to an instruction proves otherwise.
    std::vector<Words> entries(plans.size(), {.known = all_gprs});
    for (bool changed = true; changed;)
    {
        changed = false;
        for (size_t i = 0; i < plans.size(); ++i)
        {
            auto words = entries[i];
            words.restrict_to(plans[i].entry);
            const auto exit = track_instruction(plans[i], words);
            for_each_successor(plans[i], [&](int32_t next) {
                auto &entry = entries[index(next)];
                changed |= (entry.known & ~exit.known) || (exit.narrow & ~entry.narrow);
                entry.known &= exit.known;
                entry.narrow |= exit.narrow;
            });
        }
    }

    // Entering the code in the middle has to check the words that something relies on.
    std::vector<uint64_t> needed(plans.size());
    for (bool changed = true; changed;)
    {
        changed = false;
        for (size_t i = plans.size(); i-- > 0;)
        {
            auto &plan = plans[i];
            auto words = held_gprs(plan.exit, plan.exit.narrow);
            for_each_successor(plan, [&](int32_t next) { words |= needed[index(next)]; });
            const auto writes = gpr_mask(plan.operands.writes);
            const bool passes_words_on = plan.operands.result == WordResult::SameAsInputs && (words & writes);
            words = (words & ~writes) | held_gprs(plan.active, plan.active.narrow);
            if (plan.uses_words || passes_words_on) words |= gpr_mask(plan.operands.reads);
            words = (words | held_gprs(plan.entry, plan.entry.narrow)) & ~uint64_t{1};
            changed |= words != needed[i];
            needed[i] = words;
        }
    }
    for (size_t i = 0; i < plans.size(); ++i) plans[i].words_needed = slots_holding(plans[i].entry, needed[i]);
}
} // namespace Core::Dynarec
