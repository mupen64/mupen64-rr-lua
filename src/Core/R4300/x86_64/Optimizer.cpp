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

bool is_memory_access(R4300::InstructionOpcode opcode)
{
    using enum R4300::InstructionOpcode;
    switch (opcode)
    {
    case LB:
    case LBU:
    case LH:
    case LHU:
    case LW:
    case LWU:
    case LD:
    case LWL:
    case LWR:
    case SB:
    case SH:
    case SW:
    case SD:
    case SWL:
    case SWR:
    case LWC1:
    case LDC1:
    case SWC1:
    case SDC1:
        return true;
    default:
        return false;
    }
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
    // Like `known`, but for the base registers of loads and stores. Those only replace their address check, which
    // leaves the registers in place, so this stays across other loads and stores.
    uint64_t known_bases = 1;
    for (size_t i = 0; i < plans.size(); ++i)
    {
        auto &plan = plans[i];
        const auto &operands = plan.operands;
        // NOTE: Coalesced runs start behind a delay slot, and fused ones with a memory access. Both can continue in the
        // interpreter from there, which therefore never happens in the middle of a folded sequence.
        const bool behind_slot = i >= 2 && is_jump(plans[i - 2].opcode);
        const bool is_access = is_memory_access(plan.opcode);
        if (!operands.transparent || behind_slot || targets[i]) known = 1;
        if ((!operands.transparent && !is_access) || behind_slot || targets[i]) known_bases = 1;
        if (is_access)
        {
            const auto base = operands.reads[0];
            if (base != 0 && base < 32 && (known_bases & (uint64_t{1} << base)))
            {
                plan.known_base = static_cast<uint32_t>(constants[base]);
                folded_reads[i] = uint64_t{1} << base;
            }
            known_bases &= ~gpr_mask(operands.writes);
        }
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
        known_bases &= ~writes;
        if (!plan.constant) continue;

        constants[operands.writes[0]] = *plan.constant;
        known |= writes;
        known_bases |= writes;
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
} // namespace Core::Dynarec
