/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Optimizer.hpp>
#include <R4300/x86_64/RegisterPlan.hpp>

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace Core::Dynarec
{
namespace
{
constexpr uint32_t slot_bit(int32_t slot)
{
    return uint32_t{1} << slot;
}

// Conservative across both Status.FR=0 and Status.FR=1 (including the legacy FR=0 odd-double mapping).
bool may_alias(GuestValue first, GuestValue second)
{
    if (first == second || !is_fpr(first) || !is_fpr(second)) return false;
    const auto fpr = [](GuestValue value) { return (value - value_fpr_single) % 32; };
    if (first < value_fpr_double && second < value_fpr_double) return false;
    return (fpr(first) >> 1) == (fpr(second) >> 1);
}

uint32_t aliases(const RegisterMap &map, GuestValue value)
{
    uint32_t result = 0;
    if (!is_fpr(value)) return result;
    for (int32_t slot = gpr_slot_count; slot < register_slot_count; ++slot)
        if (may_alias(map.values[slot], value)) result |= slot_bit(slot);
    return result;
}

bool contains(const std::array<GuestValue, 2> &values, GuestValue value)
{
    return std::ranges::find(values, value) != values.end();
}

using ValueSet = std::bitset<value_fpr_double + 32>;

/** What an earlier attempt at allocating the registers has found out about a loop. */
struct LoopHint
{
    int32_t first{};
    // Index of the delay slot at the end of the loop.
    int32_t last{};
    // Values to write back in front of the loop, since it would have to load them again otherwise.
    ValueSet written_back;
    // Values that count as modified in front of the loop, so that it doesn't have to write them back every time.
    ValueSet modified;
    // Whether the branches in the loop can't make it load anything for them.
    bool is_isolated{};
    // Values that don't stay words in the loop, so that it can't rely on that.
    ValueSet not_words;
    // Values that the end of the loop doesn't have to sign-extend.
    ValueSet narrow;
};

class Allocator
{
  public:
    explicit Allocator(Fragment &fragment) : m_fragment(fragment) {}

    /** Selects the loops that jump back to their start without leaving outdated code, by the index of their end. */
    void set_loops(const std::vector<bool> &loops, std::span<const LoopHint> hints)
    {
        m_loops = &loops;
        m_hints = hints;
    }

    void run()
    {
        const auto count = m_fragment.end - m_fragment.start;
        RegisterMap state;
        for (int32_t i = 0; i < count;)
        {
            auto &plan = m_fragment.plans[static_cast<size_t>(i)];
            if (m_loops) merge_words(state, i);
            apply_hints(state, i);
            allocate(plan, state, i);
            if (plan.branch != BranchType::None)
            {
                state = allocate_delay_slot(i);
                i += m_fragment.plans[static_cast<size_t>(i) + 1].inline_slot ? 2 : 1;
                continue;
            }
            drop_dead_registers(plan.exit, plan.live_after);
            state = plan.exit;
            ++i;
            if (i < count) plan.next = i;
        }
    }

    /** Assigns host registers to the operands of an instruction, given the registers in front of it. */
    void allocate(InstructionPlan &plan, const RegisterMap &state, int32_t index) const
    {
        const auto &operands = plan.operands;
        // Writes everything back in front of the instruction, so that entering it doesn't need any registers.
        if (operands.flush && operands.reads[0] == value_none) return;

        plan.entry = state;
        plan.entry.cop1_checked = state.cop1_checked && operands.cop1;
        auto map = plan.entry;
        uint32_t pinned = 0;
        for (const auto value : operands.reads)
        {
            if (value == value_none) continue;
            map.dirty &= ~aliases(map, value);
            auto slot = map.find(value);
            if (slot < 0)
            {
                slot = pick_slot(map, is_fpr(value), pinned, index);
                map.set(slot, value, false);
            }
            pinned |= slot_bit(slot);
        }
        extend_inputs(plan, map);
        const bool has_word_inputs = are_words(map, operands.reads);
        for (size_t i = 0; i < operands.writes.size(); ++i)
        {
            const auto value = operands.writes[i];
            if (value == value_none) continue;
            map.dirty &= ~aliases(map, value);
            auto slot = map.find(value);
            if (slot < 0)
            {
                slot = pick_slot(map, is_fpr(value), pinned, index);
                map.set(slot, value_none, false);
            }
            pinned |= slot_bit(slot);
            plan.write_slots[i] = static_cast<int8_t>(slot);
        }
        plan.active = map;
        if (operands.flush) return;

        for (size_t i = 0; i < operands.writes.size(); ++i)
        {
            const auto value = operands.writes[i];
            if (value == value_none) continue;
            map.keep(~aliases(map, value));
            map.set(plan.write_slots[i], value, true);
            if (is_fpr(value)) continue;
            const auto [is_word, is_narrow] = describe_result(plan, has_word_inputs);
            if (is_word) map.words |= slot_bit(plan.write_slots[i]);
            if (is_narrow) map.narrow |= slot_bit(plan.write_slots[i]);
        }
        map.cop1_checked = operands.cop1;
        plan.exit = map;
    }

  private:
    static bool are_words(const RegisterMap &map, const std::array<GuestValue, 2> &values)
    {
        return std::ranges::all_of(values, [&](GuestValue value) {
            return value == value_none || is_fpr(value) || (map.words & slot_bit(map.find(value)));
        });
    }

    /** Decides whether an instruction can use just the lower half of its inputs, and sign-extends them otherwise. */
    static void extend_inputs(InstructionPlan &plan, RegisterMap &map)
    {
        const auto &operands = plan.operands;
        bool all_words = true;
        uint32_t used_words = 0;
        uint32_t extended = 0;
        for (size_t i = 0; i < operands.reads.size(); ++i)
        {
            const auto value = operands.reads[i];
            if (value == value_none || is_fpr(value)) continue;
            const auto slot = slot_bit(map.find(value));
            if (operands.uses[i] == WordUse::Full) extended |= slot;
            if (operands.uses[i] == WordUse::Word) used_words |= slot;
            if (operands.moves_word) plan.uses_words = (map.words & slot) && !(map.narrow & slot);
        }
        all_words = !(used_words & ~map.words);
        // Without any narrow inputs, there's no reason to rely on them being words.
        if (used_words & map.narrow) plan.uses_words = all_words;
        if (!plan.uses_words) extended |= used_words;
        map.narrow &= ~extended;
    }

    struct Result
    {
        bool is_word{};
        bool is_narrow{};
    };

    static Result describe_result(const InstructionPlan &plan, bool has_word_inputs)
    {
        if (plan.constant) return {.is_word = *plan.constant == static_cast<int32_t>(*plan.constant)};
        switch (plan.operands.result)
        {
        case WordResult::Unknown:
            return {};
        case WordResult::Extended:
            return {.is_word = true};
        case WordResult::Word:
            // Copying a word that is already sign-extended keeps it that way.
            return {.is_word = true, .is_narrow = !(plan.operands.moves_word && plan.uses_words)};
        case WordResult::SameAsInputs:
            return {.is_word = has_word_inputs, .is_narrow = plan.uses_words};
        }
        std::unreachable();
    }

    /** Forgets about words that earlier branches to an instruction don't know to be ones. */
    void merge_words(RegisterMap &map, int32_t index) const
    {
        for (const auto &[slot_index, target] : m_jumps)
        {
            if (target != index) continue;
            const auto &source = m_fragment.plans[static_cast<size_t>(slot_index)].exit;
            for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
            {
                if (!(map.words & slot_bit(slot))) continue;
                const auto other = source.find(map.values[slot]);
                if (other < 0 || !(source.words & slot_bit(other))) map.forget_words(slot_bit(slot));
            }
        }
    }

    void apply_hints(RegisterMap &map, int32_t index) const
    {
        for (const auto &hint : m_hints)
        {
            if (hint.first != index) continue;
            for (int32_t slot = 0; slot < register_slot_count; ++slot)
            {
                const auto value = map.values[slot];
                if (value == value_none) continue;
                if (hint.modified[value]) map.dirty |= slot_bit(slot);
                if (hint.narrow[value]) map.narrow |= map.dirty & map.words & slot_bit(slot);
                if (hint.written_back[value])
                {
                    map.dirty &= ~slot_bit(slot);
                    map.narrow &= ~slot_bit(slot);
                }
                if (hint.not_words[value]) map.forget_words(slot_bit(slot));
            }
        }
    }

    static void drop_dead_registers(RegisterMap &map, uint64_t live)
    {
        for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
        {
            const auto value = map.values[slot];
            if (value != value_none && !(live & (uint64_t{1} << value))) map.set(slot, value_none, false);
        }
    }

    /** Gets the distance to the next instruction that needs a value. */
    [[nodiscard]] int32_t next_use(GuestValue value, int32_t index) const
    {
        constexpr int32_t max_distance = 64;
        const auto count = static_cast<int32_t>(m_fragment.plans.size());
        for (int32_t distance = 1; distance < max_distance && index + distance < count; ++distance)
        {
            const auto &operands = m_fragment.plans[static_cast<size_t>(index + distance)].operands;
            if (contains(operands.reads, value)) return distance;
            if (operands.flush || contains(operands.writes, value)) break;
        }
        return max_distance;
    }

    [[nodiscard]] int32_t pick_slot(const RegisterMap &map, bool fpr, uint32_t pinned, int32_t index) const
    {
        const int32_t first = fpr ? gpr_slot_count : 0;
        const int32_t last = fpr ? register_slot_count : gpr_slot_count;
        int32_t best = -1;
        int32_t best_score = -1;
        for (int32_t slot = first; slot < last; ++slot)
        {
            if (pinned & slot_bit(slot)) continue;
            const auto value = map.values[slot];
            if (value == value_none) return slot;
            // Out of equally distant ones, prefer a register that doesn't have to be written back.
            const auto score = next_use(value, index) * 2 + (map.dirty & slot_bit(slot) ? 0 : 1);
            if (score <= best_score) continue;
            best = slot;
            best_score = score;
        }
        return best;
    }

    /** Allocates the delay slot of a branch, and returns the registers that the instruction behind it starts with. */
    RegisterMap allocate_delay_slot(int32_t index)
    {
        auto &branch = m_fragment.plans[static_cast<size_t>(index)];
        auto &slot = m_fragment.plans[static_cast<size_t>(index) + 1];
        slot.inline_slot = is_inline_delay_slot(slot.opcode);
        if (!slot.inline_slot) return {};

        if (branch.branch == BranchType::OtherLikely)
        {
            allocate(slot, {}, index + 1);
            return {};
        }
        allocate(slot, branch.exit, index + 1);
        branch.next = index + 1;
        if (branch.branch == BranchType::Other) return {};

        const auto &instruction = m_fragment.instruction(m_fragment.start + index);
        const int32_t target = index + 1 + instruction.f.i.immediate;
        const int32_t following = index + 2;
        const bool annul = branch.branch == BranchType::LocalLikely && slot.opcode != R4300::InstructionOpcode::NOP;
        const auto loop = find_loop(index, target);
        if (!m_loops)
        {
            slot.loop = loop;
            if (annul && (loop >= 0 || target == following)) return {};
            if (following < m_fragment.end - m_fragment.start) (annul ? branch.annulled_next : slot.next) = following;
            return (annul ? branch : slot).exit.cleaned();
        }

        if ((*m_loops)[static_cast<size_t>(index) + 1]) slot.loop = loop;
        if (target >= 0 && target < m_fragment.end - m_fragment.start)
        {
            slot.taken = target;
            m_jumps.emplace_back(index + 1, target);
        }

        // Without the slot, the registers are the ones in front of it.
        // NOTE: Loops share the interrupt check of both paths, which can only reload the registers of one of them.
        if (annul && slot.loop >= 0) return {};
        if (following < m_fragment.end - m_fragment.start) (annul ? branch.annulled_next : slot.next) = following;
        auto result = (annul ? branch : slot).exit;
        // Loops write everything back once they end.
        if (slot.loop >= 0) return result.cleaned();
        result.cop1_checked = false;
        return result;
    }

    /** Gets the target of a branch if it can jump back there without writing everything back, or -1. */
    [[nodiscard]] int32_t find_loop(int32_t branch, int32_t target) const
    {
        if (target < 0 || target >= branch) return -1;
        // COMPAT: Each part of a function used to be compiled on its own, so loops always were inside of one.
        const auto is_between = [&](int32_t end) {
            return end > m_fragment.start + target && end <= m_fragment.start + branch;
        };
        if (std::ranges::any_of(m_fragment.part_ends, is_between)) return -1;
        const auto &plan = m_fragment.plans[static_cast<size_t>(target)];
        const auto address = [&](int32_t index) {
            return static_cast<uint32_t>(m_fragment.block->start) + (m_fragment.start + index) * 4;
        };
        // The entry of such a delay slot is a separate copy that hasn't been emitted yet.
        if (plan.inline_slot || plan.entry.cop1_checked) return -1;
        if (is_in_coalesced_run(address(branch)) || is_coalesced_interior_instruction(address(target))) return -1;
        return target;
    }

    Fragment &m_fragment;
    // Null while finding the loops.
    const std::vector<bool> *m_loops{};
    std::span<const LoopHint> m_hints;
    // The delay slots of the previous branches inside the fragment, and their targets.
    std::vector<std::pair<int32_t, int32_t>> m_jumps;
};

uint32_t slots_of(const RegisterMap &map, const std::array<GuestValue, 2> &values)
{
    uint32_t result = 0;
    for (const auto value : values)
        if (const auto slot = value == value_none ? -1 : map.find(value); slot >= 0) result |= slot_bit(slot);
    return result;
}

uint32_t write_slots_of(const InstructionPlan &plan)
{
    uint32_t result = 0;
    for (const auto slot : plan.write_slots)
        if (slot >= 0) result |= slot_bit(slot);
    return result;
}

/** Gets the slots of a branch's registers that hold something its target needs, even if that's in other slots. */
uint32_t slots_needed_by(const RegisterMap &map, const InstructionPlan &target)
{
    uint32_t result = 0;
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
        if (target.entry_needed & slot_bit(slot))
            if (const auto source = map.find(target.entry.values[slot]); source >= 0) result |= slot_bit(source);
    return result;
}

bool can_link(const InstructionPlan &slot, const InstructionPlan &target)
{
    return target.entry_needed && !(target.entry_needed & ~slot.exit.matching(target.entry));
}

/** Finds the registers that get used again, so that entering the fragment doesn't have to load the other ones. */
void find_needed_registers(Fragment &fragment, std::span<const LoopHint> hints)
{
    auto &plans = fragment.plans;
    for (size_t i = 0; i < plans.size(); ++i)
    {
        auto &taken = plans[i].taken;
        const auto is_in_isolated_loop = [&](const LoopHint &hint) {
            const auto index = static_cast<int32_t>(i);
            return hint.is_isolated && index >= hint.first && index < hint.last;
        };
        if (taken < 0) continue;
        if (!can_keep_registers(fragment, fragment.start + taken)) taken = -1;
        plans[i].is_isolated = std::ranges::any_of(hints, is_in_isolated_loop);
    }
    const auto plan_at = [&](int32_t index) -> auto & { return plans[static_cast<size_t>(index)]; };

    // Loops need the registers of an earlier instruction, so repeat this until nothing changes.
    bool changed = true;
    while (changed)
    {
        changed = false;
        for (size_t i = plans.size(); i-- > 0;)
        {
            auto &plan = plans[i];
            plan.exit_needed |= plan.exit.dirty;
            for (const auto next : {plan.next, plan.annulled_next})
                if (next >= 0) plan.exit_needed |= plan.exit.matching(plan_at(next).entry) & plan_at(next).entry_needed;
            if (plan.loop >= 0 && can_link(plan, plan_at(plan.loop)))
                plan.exit_needed |= plan_at(plan.loop).entry_needed;
            else if (plan.taken >= 0 && !plan.is_isolated)
                plan.exit_needed |= slots_needed_by(plan.exit, plan_at(plan.taken));

            plan.active_needed = slots_of(plan.active, plan.operands.reads) | plan.active.dirty |
                                 (plan.active.matching(plan.exit) & plan.exit_needed & ~write_slots_of(plan));
            const auto needed = plan.entry.dirty | (plan.entry.matching(plan.active) & plan.active_needed);
            changed |= needed != plan.entry_needed;
            plan.entry_needed = needed;
        }
    }

    for (auto &plan : plans) plan.loop_linked = plan.loop >= 0 && can_link(plan, plan_at(plan.loop));
}

/**
 * Finds the registers that have to be words when entering each instruction. That's the case if they still get
 * sign-extended, or if something uses just their lower half instead of all bits.
 */
void find_needed_words(Fragment &fragment)
{
    auto &plans = fragment.plans;
    const auto plan_at = [&](int32_t index) -> auto & { return plans[static_cast<size_t>(index)]; };
    bool changed = true;
    while (changed)
    {
        changed = false;
        for (size_t i = plans.size(); i-- > 0;)
        {
            auto &plan = plans[i];
            auto exit = plan.exit.narrow;
            for (const auto next : {plan.next, plan.annulled_next})
                if (next >= 0) exit |= plan.exit.matching(plan_at(next).entry) & plan_at(next).words_needed;
            if (const auto target = plan.loop_linked ? plan.loop : plan.taken; target >= 0)
            {
                // Branches check the other ones, since they aren't known to be words.
                const auto &first = plan_at(target);
                for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
                {
                    if (!(first.words_needed & slot_bit(slot))) continue;
                    const auto source = plan.exit.find(first.entry.values[slot]);
                    if (source >= 0) exit |= plan.exit.words & slot_bit(source);
                }
            }

            const auto writes = write_slots_of(plan);
            auto active = plan.active.narrow | (exit & plan.active.matching(plan.exit) & ~writes);
            const bool passes_words_on = plan.operands.result == WordResult::SameAsInputs && (exit & writes);
            if (plan.uses_words || passes_words_on) active |= slots_of(plan.active, plan.operands.reads);
            auto needed = plan.entry.narrow | (plan.entry.matching(plan.active) & active);
            for (int32_t slot = 0; slot < register_slot_count; ++slot)
                if (is_fpr(plan.entry.values[slot]) || plan.entry.values[slot] == 0) needed &= ~slot_bit(slot);
            changed |= needed != plan.words_needed;
            plan.words_needed = needed;
        }
    }
    // Those loops have to check their registers, like other branches.
    for (auto &plan : plans)
        if (plan.loop_linked && (plan_at(plan.loop).words_needed & ~plan.exit.words)) plan.loop_linked = false;
}

/** Looks for loops that would be faster with a different allocation. Returns whether there are any new ones. */
bool find_loop_hints(const Fragment &fragment, std::vector<LoopHint> &hints)
{
    bool found = false;
    for (size_t i = 0; i < fragment.plans.size(); ++i)
    {
        const auto &end = fragment.plans[i];
        const bool is_loop = end.loop >= 0;
        const auto target = is_loop ? end.loop : end.taken;
        if (target < 0 || target >= static_cast<int32_t>(i)) continue;
        const auto &first = fragment.plans[static_cast<size_t>(target)];
        if (!first.entry_needed) continue;

        const auto matching = end.exit.matching(first.entry);
        const auto last = static_cast<int32_t>(i);
        const auto known = std::ranges::find(hints, last, &LoopHint::last);
        LoopHint hint{.first = target, .last = last};
        if (known != hints.end()) hint = *known;
        // Later attempts can only restrict the registers further, so that this ends.
        const auto values = [&](uint32_t slots) {
            ValueSet result;
            for (int32_t slot = 0; slot < register_slot_count; ++slot)
                if (slots & slot_bit(slot)) result.set(first.entry.values[slot]);
            return result;
        };
        uint32_t not_words = 0;
        uint32_t narrow = 0;
        for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
        {
            const auto source = first.entry.values[slot] == value_none ? -1 : end.exit.find(first.entry.values[slot]);
            const auto has = [&](uint32_t slots) { return source >= 0 && (slots & slot_bit(source)); };
            if (!has(end.exit.words)) not_words |= first.words_needed & slot_bit(slot);
            if (has(end.exit.narrow)) narrow |= first.entry_needed & first.entry.words & slot_bit(slot);
        }
        const auto new_not_words = values(not_words) & ~hint.not_words;
        const auto new_narrow = values(narrow & ~first.entry.narrow) & ~hint.narrow & ~hint.not_words;
        const bool has_new_words = (new_not_words | new_narrow).any();
        hint.not_words |= new_not_words;
        hint.narrow |= new_narrow;

        bool has_new_registers = false;
        if (!is_loop || not_words)
        {
            // Loops that only have to check their registers can still be linked in the next attempt.
        }
        else if (!end.loop_linked)
        {
            const auto lost = values(first.entry.dirty & ~matching);
            has_new_registers = !hint.is_isolated || (lost & ~hint.written_back).any();
            hint.is_isolated = true;
            hint.written_back |= lost;
        }
        else
        {
            const auto modified = values(first.entry_needed & end.exit.dirty & ~first.entry.dirty);
            has_new_registers = (modified & ~hint.modified & ~hint.written_back).any();
            hint.modified |= modified;
        }
        if (!has_new_words && !has_new_registers) continue;
        found = true;
        if (known != hints.end())
            *known = hint;
        else
            hints.push_back(hint);
    }
    return found;
}

/** Whether an instruction used to be interpreted, so that all registers got written back in front of it. */
bool was_interpreted(R4300::InstructionOpcode opcode)
{
    using enum R4300::InstructionOpcode;
    switch (opcode)
    {
    case LWL:
    case LWR:
    case SWL:
    case SWR:
    case DMULT:
    case DDIV:
    case DDIVU:
        return true;
    default:
        return false;
    }
}

/**
 * COMPAT: Loops only stay in outdated code if they could always keep their registers, even when branches still wrote
 * all registers back. That decides which instructions get interpreted after a page has been written to, and annulled
 * branches count differently there, so this has to keep selecting the same loops.
 */
std::vector<bool> find_loops(Fragment &fragment)
{
    std::vector<bool> loops(fragment.plans.size());
    const auto jumps_back = [&](const InstructionPlan &plan) {
        const auto index = fragment.start + static_cast<int32_t>(&plan - fragment.plans.data());
        return (plan.branch == BranchType::Local || plan.branch == BranchType::LocalLikely) &&
               fragment.instruction(index).f.i.immediate < -1;
    };
    if (std::ranges::none_of(fragment.plans, jumps_back)) return loops;

    const auto unallocated = fragment.plans;
    for (auto &plan : fragment.plans)
        if (was_interpreted(plan.opcode)) plan.operands = {.flush = true};
    Allocator{fragment}.run();
    find_needed_registers(fragment, {});
    for (size_t i = 0; i < loops.size(); ++i) loops[i] = fragment.plans[i].loop_linked;
    fragment.plans = unallocated;
    return loops;
}

void allocate_registers(Fragment &fragment)
{
    const auto loops = find_loops(fragment);
    constexpr int32_t max_attempts = 6;
    std::vector<LoopHint> hints;
    const auto unallocated = fragment.plans;
    for (int32_t attempt = 1;; ++attempt)
    {
        Allocator allocator{fragment};
        allocator.set_loops(loops, hints);
        allocator.run();
        find_needed_registers(fragment, hints);
        find_needed_words(fragment);
        if (attempt == max_attempts || !find_loop_hints(fragment, hints)) break;
        fragment.plans = unallocated;
    }
    for (auto &plan : fragment.plans)
    {
        plan.entry.keep(plan.entry_needed);
        plan.words_needed &= plan.entry_needed;
        plan.active.keep(plan.active_needed);
        plan.exit.keep(plan.exit_needed);
    }
}

BranchType get_branch_type(R4300::InstructionOpcode opcode)
{
    using enum R4300::InstructionOpcode;
    switch (opcode)
    {
#define LOCAL_BRANCH(op)                                                                                               \
    case op:                                                                                                           \
    case op##_IDLE:                                                                                                    \
        return BranchType::Local;                                                                                      \
    case op##_OUT:                                                                                                     \
        return BranchType::Other;                                                                                      \
    case op##L:                                                                                                        \
    case op##L_IDLE:                                                                                                   \
        return BranchType::LocalLikely;                                                                                \
    case op##L_OUT:                                                                                                    \
        return BranchType::OtherLikely;
        LOCAL_BRANCH(BEQ)
        LOCAL_BRANCH(BNE)
        LOCAL_BRANCH(BLEZ)
        LOCAL_BRANCH(BGTZ)
        LOCAL_BRANCH(BLTZ)
        LOCAL_BRANCH(BGEZ)
        LOCAL_BRANCH(BC1F)
        LOCAL_BRANCH(BC1T)
#undef LOCAL_BRANCH
    case BLTZALL:
    case BLTZALL_IDLE:
    case BLTZALL_OUT:
    case BGEZALL:
    case BGEZALL_IDLE:
    case BGEZALL_OUT:
        return BranchType::OtherLikely;
    default:
        return is_jump(opcode) ? BranchType::Other : BranchType::None;
    }
}
} // namespace

int32_t RegisterMap::find(GuestValue value) const
{
    const auto it = std::ranges::find(values, value);
    return it == values.end() ? -1 : static_cast<int32_t>(it - values.begin());
}

uint32_t RegisterMap::matching(const RegisterMap &other) const
{
    uint32_t result = 0;
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
        if (values[slot] != value_none && values[slot] == other.values[slot]) result |= slot_bit(slot);
    return result;
}

RegisterMap RegisterMap::cleaned() const
{
    RegisterMap result;
    result.values = values;
    result.words = words;
    return result;
}

bool RegisterMap::empty() const
{
    return std::ranges::all_of(values, [](GuestValue value) { return value == value_none; });
}

void RegisterMap::set(int32_t slot, GuestValue value, bool is_dirty)
{
    values[slot] = value;
    dirty = is_dirty ? dirty | slot_bit(slot) : dirty & ~slot_bit(slot);
    // $zero is one as well.
    words = value == 0 ? words | slot_bit(slot) : words & ~slot_bit(slot);
    narrow &= ~slot_bit(slot);
}

void RegisterMap::forget_words(uint32_t slots)
{
    words &= ~slots;
    narrow &= ~slots;
}

void RegisterMap::keep(uint32_t slots)
{
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
        if (!(slots & slot_bit(slot))) set(slot, value_none, false);
}

bool is_jump(R4300::InstructionOpcode opcode)
{
    using enum R4300::InstructionOpcode;
    switch (opcode)
    {
    case JR:
    case JALR:
#define OP(...)
#define BRANCH(op, ...)                                                                                                \
    case op:                                                                                                           \
    case op##_IDLE:                                                                                                    \
    case op##_OUT:
#include <R4300/InstructionTable.inc>
#undef BRANCH
#undef OP
        return true;
    default:
        return false;
    }
}

bool can_keep_registers(const Fragment &fragment, int32_t index)
{
    if (index < fragment.start || index >= fragment.end) return false;
    const auto &plan = fragment.plan(index);
    // The code that jumps lead to is a copy of such an instruction, or doesn't expect any registers.
    return !plan.inline_slot && !plan.expects_constants &&
           !is_coalesced_interior_instruction(static_cast<uint32_t>(fragment.instruction(index).addr));
}

bool is_inline_delay_slot(R4300::InstructionOpcode opcode)
{
    return !is_jump(opcode) && opcode != R4300::InstructionOpcode::ERET;
}

static void describe_instructions(Fragment &fragment, std::span<const R4300::InstructionOpcode> opcodes)
{
    const auto &block = *fragment.block;
    fragment.plans.assign(opcodes.size(), {});
    const auto describe = [&](InstructionPlan &plan, R4300::InstructionOpcode opcode, int32_t index) {
        plan.opcode = opcode;
        plan.operands = describe_operands(opcode, fragment.instruction(index));
    };
    for (size_t i = 0; i < opcodes.size(); ++i)
    {
        auto &plan = fragment.plans[i];
        const auto index = fragment.start + static_cast<int32_t>(i);
        describe(plan, opcodes[i], index);
        if (!is_jump(opcodes[i])) continue;
        // Otherwise the interpreter runs the branch and its delay slot.
        if (can_compile_jump(block, static_cast<uint32_t>(fragment.instruction(index).addr)))
            plan.branch = get_branch_type(opcodes[i]);
        else
            plan.operands = {.flush = true};
    }
    if (!fragment.plans.empty() && fragment.plans.back().branch != BranchType::None)
    {
        auto &slot = fragment.instruction(fragment.end);
        const auto opcode = R4300::decode_instruction(slot, static_cast<uint32_t>(fragment.source[fragment.end]));
        describe(fragment.plans.emplace_back(), opcode, fragment.end);
    }
}

void plan_fragment(Fragment &fragment, std::span<const R4300::InstructionOpcode> opcodes)
{
    describe_instructions(fragment, opcodes);
    constexpr std::array passes{fold_constants, remove_dead_writes, allocate_registers};
    for (const auto pass : passes) pass(fragment);
}

InstructionPlan plan_standalone(const Fragment &fragment, int32_t index)
{
    InstructionPlan result;
    result.opcode = fragment.plan(index).opcode;
    result.operands = describe_operands(result.opcode, fragment.instruction(index));
    Fragment empty;
    Allocator{empty}.allocate(result, {}, 0);
    return result;
}
} // namespace Core::Dynarec
