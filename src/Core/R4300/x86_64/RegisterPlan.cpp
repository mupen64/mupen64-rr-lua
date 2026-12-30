/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegisterPlan.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Core::Dynarec
{
namespace
{
constexpr uint32_t slot_bit(int32_t slot)
{
    return uint32_t{1} << slot;
}

constexpr uint64_t all_gprs = ~uint64_t{0};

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

/** Gets the GPRs whose value in front of each instruction can still be observed. */
std::vector<uint64_t> analyze_liveness(const Fragment &fragment)
{
    const auto &plans = fragment.plans;
    std::vector<uint64_t> live_before(plans.size() + 1, all_gprs);
    const auto mask = [](const std::array<GuestValue, 2> &values) {
        uint64_t result = 0;
        for (const auto value : values)
            if (value < value_fpr_single) result |= uint64_t{1} << value;
        return result;
    };
    for (size_t i = plans.size(); i-- > 0;)
    {
        const auto &operands = plans[i].operands;
        if (!operands.transparent) continue;
        // The branch in front of a delay slot decides about what comes behind it.
        const bool is_slot = i > 0 && is_jump(plans[i - 1].opcode);
        const auto live_after = is_slot ? all_gprs : live_before[i + 1];
        live_before[i] = (live_after & ~mask(operands.writes)) | mask(operands.reads);
    }
    return live_before;
}

class Allocator
{
  public:
    explicit Allocator(Fragment &fragment) : m_fragment(fragment) {}

    void run()
    {
        const auto live_before = analyze_liveness(m_fragment);
        const auto count = m_fragment.end - m_fragment.start;
        RegisterMap state;
        for (int32_t i = 0; i < count;)
        {
            auto &plan = m_fragment.plans[static_cast<size_t>(i)];
            allocate(plan, state, i);
            if (plan.branch != BranchType::None)
            {
                state = allocate_delay_slot(i);
                i += m_fragment.plans[static_cast<size_t>(i) + 1].inline_slot ? 2 : 1;
                continue;
            }
            drop_dead_registers(plan.exit, live_before[static_cast<size_t>(i) + 1]);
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

        const auto &instruction = m_fragment.block->block[m_fragment.start + index];
        const int32_t target = index + 1 + instruction.f.i.immediate;
        const int32_t following = index + 2;
        const bool annul = branch.branch == BranchType::LocalLikely && slot.opcode != R4300::InstructionOpcode::NOP;
        slot.loop = find_loop(index, target);

        // Without the slot, the registers are the ones in front of it. That doesn't work if both paths lead behind it.
        // NOTE: Loops share the interrupt check of both paths, which can only reload the registers of one of them.
        if (annul && (slot.loop >= 0 || target == following)) return {};
        if (following < m_fragment.end - m_fragment.start) (annul ? branch.annulled_next : slot.next) = following;
        return (annul ? branch : slot).exit.cleaned();
    }

    /** Gets the target of a branch if it can jump back there without writing everything back, or -1. */
    [[nodiscard]] int32_t find_loop(int32_t branch, int32_t target) const
    {
        if (target < 0 || target >= branch) return -1;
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

bool can_link(const InstructionPlan &slot, const InstructionPlan &target)
{
    return target.entry_needed && !(target.entry_needed & ~slot.exit.matching(target.entry));
}

/** Drops the registers that don't get used again, so that entering the fragment doesn't have to load them. */
void drop_unneeded_registers(Fragment &fragment)
{
    auto &plans = fragment.plans;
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

            plan.active_needed = slots_of(plan.active, plan.operands.reads) | plan.active.dirty |
                                 (plan.active.matching(plan.exit) & plan.exit_needed & ~write_slots_of(plan));
            const auto needed = plan.entry.dirty | (plan.entry.matching(plan.active) & plan.active_needed);
            changed |= needed != plan.entry_needed;
            plan.entry_needed = needed;
        }
    }

    for (auto &plan : plans)
    {
        plan.loop_linked = plan.loop >= 0 && can_link(plan, plan_at(plan.loop));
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

bool is_inline_delay_slot(R4300::InstructionOpcode opcode)
{
    return !is_jump(opcode) && opcode != R4300::InstructionOpcode::ERET;
}

void plan_fragment(Fragment &fragment, std::span<const R4300::InstructionOpcode> opcodes)
{
    auto &block = *fragment.block;
    fragment.plans.assign(opcodes.size(), {});
    const auto describe = [&](InstructionPlan &plan, R4300::InstructionOpcode opcode, int32_t index) {
        plan.opcode = opcode;
        plan.operands = describe_operands(opcode, block.block[index]);
    };
    for (size_t i = 0; i < opcodes.size(); ++i)
    {
        auto &plan = fragment.plans[i];
        const auto index = fragment.start + static_cast<int32_t>(i);
        describe(plan, opcodes[i], index);
        if (!is_jump(opcodes[i])) continue;
        // Otherwise the interpreter runs the branch and its delay slot.
        if (can_compile_jump(block, static_cast<uint32_t>(block.block[index].addr)))
            plan.branch = get_branch_type(opcodes[i]);
        else
            plan.operands = {.flush = true};
    }
    if (!fragment.plans.empty() && fragment.plans.back().branch != BranchType::None)
    {
        auto &slot = block.block[fragment.end];
        slot.addr = block.start + fragment.end * 4;
        const auto opcode = R4300::decode_instruction(slot, static_cast<uint32_t>(fragment.source[fragment.end]));
        describe(fragment.plans.emplace_back(), opcode, fragment.end);
    }

    Allocator{fragment}.run();
    drop_unneeded_registers(fragment);
}

InstructionPlan plan_standalone(const InstructionPlan &plan)
{
    InstructionPlan result;
    result.opcode = plan.opcode;
    result.operands = plan.operands;
    Fragment empty;
    Allocator{empty}.allocate(result, {}, 0);
    return result;
}
} // namespace Core::Dynarec
