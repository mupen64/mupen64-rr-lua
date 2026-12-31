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

/** A backwards branch in the fragment, given by the indexes of its target and its delay slot. */
struct Loop
{
    int32_t first{};
    int32_t last{};
};

class Allocator
{
  public:
    explicit Allocator(Fragment &fragment) : m_fragment(fragment) {}

    /** Selects the loops that jump back to their start without leaving outdated code, by the index of their end. */
    void set_loops(const std::vector<bool> &linkable, std::span<const Loop> loops)
    {
        m_linkable = &linkable;
        m_loops = loops;
    }

    void run()
    {
        const auto count = m_fragment.end - m_fragment.start;
        RegisterMap state;
        for (int32_t i = 0; i < count;)
        {
            auto &plan = m_fragment.plans[static_cast<size_t>(i)];
            if (std::ranges::contains(m_loops, i, &Loop::first)) enter_loop(state, i);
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
        }
        map.cop1_checked = operands.cop1;
        plan.exit = map;
    }

  private:
    /**
     * Makes registers count as modified in front of a loop if it modifies them, so that it doesn't have to write them
     * back every time. The other ones get written back first, since it would have to keep them loaded otherwise.
     */
    void enter_loop(RegisterMap &map, int32_t index) const
    {
        for (int32_t slot = 0; slot < register_slot_count; ++slot)
        {
            if (map.values[slot] == value_none) continue;
            const auto writes_value = [&](const InstructionPlan &plan) {
                return contains(plan.operands.writes, map.values[slot]);
            };
            const auto modifies_value = [&](const Loop &loop) {
                const auto body = std::span{m_fragment.plans}.subspan(
                    static_cast<size_t>(loop.first), static_cast<size_t>(loop.last - loop.first + 1));
                return loop.first == index && std::ranges::any_of(body, writes_value);
            };
            map.set(slot, map.values[slot], std::ranges::any_of(m_loops, modifies_value));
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
        if (!m_linkable)
        {
            slot.loop = loop;
            if (annul && (loop >= 0 || target == following)) return {};
            if (following < m_fragment.end - m_fragment.start) (annul ? branch.annulled_next : slot.next) = following;
            return (annul ? branch : slot).exit.cleaned();
        }

        if ((*m_linkable)[static_cast<size_t>(index) + 1]) slot.loop = loop;
        if (target >= 0 && target < m_fragment.end - m_fragment.start) slot.taken = target;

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
    const std::vector<bool> *m_linkable{};
    std::span<const Loop> m_loops;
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
void find_needed_registers(Fragment &fragment)
{
    auto &plans = fragment.plans;
    for (auto &plan : plans)
        if (plan.taken >= 0 && !can_keep_registers(fragment, fragment.start + plan.taken)) plan.taken = -1;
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
            else if (plan.taken >= 0)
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
    find_needed_registers(fragment);
    for (size_t i = 0; i < loops.size(); ++i) loops[i] = fragment.plans[i].loop_linked;
    fragment.plans = unallocated;
    return loops;
}

void allocate_registers(Fragment &fragment)
{
    const auto linkable = find_loops(fragment);
    std::vector<Loop> loops;
    for (int32_t i = 0; i < static_cast<int32_t>(fragment.plans.size()); ++i)
    {
        const auto branch = fragment.plans[static_cast<size_t>(i)].branch;
        if (branch != BranchType::Local && branch != BranchType::LocalLikely) continue;
        const int32_t target = i + 1 + fragment.instruction(fragment.start + i).f.i.immediate;
        if (target >= 0 && target <= i) loops.push_back({target, i + 1});
    }

    Allocator allocator{fragment};
    allocator.set_loops(linkable, loops);
    allocator.run();
    find_needed_registers(fragment);
    for (auto &plan : fragment.plans)
    {
        plan.entry.keep(plan.entry_needed);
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

bool RegisterMap::has_words_for(const RegisterMap &target) const
{
    for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
    {
        // $zero always is one.
        if (!(target.words & slot_bit(slot)) || target.values[slot] == 0) continue;
        const auto source = find(target.values[slot]);
        if (source < 0 || !(words & slot_bit(source))) return false;
    }
    return true;
}

RegisterMap RegisterMap::cleaned() const
{
    RegisterMap result;
    result.values = values;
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
    constexpr std::array passes{fold_constants, remove_dead_writes, allocate_registers, track_words};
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
