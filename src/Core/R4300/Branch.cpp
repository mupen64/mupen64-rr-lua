/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// The jumps and branches of the cached interpreter. Each one has a handler for targets in the same block, one for
// targets in other blocks (*_OUT), and one for jumping to itself with a NOP in the delay slot (*_IDLE).

#include "Cop1Helpers.hpp"
#include "Interrupt.hpp"
#include "Macros.hpp"
#include "Ops.hpp"
#include "R4300.hpp"
#include <R4300/Precomp.hpp>
#include <cstdint>
#include <functional>

namespace Core::R4300
{
namespace
{
// The delay slot only runs if the branch is taken.
constexpr uint32_t LIKELY = 1 << 0;
// $ra gets the address after the delay slot, whether the branch is taken or not.
constexpr uint32_t LINK = 1 << 1;
// A likely branch that doesn't update Count when it skips its delay slot.
constexpr uint32_t UNCOUNTED = 1 << 2;
// Requires COP1 to be usable.
constexpr uint32_t COP1 = 1 << 3;
// Not taken while beq_ignore_jmp is set.
constexpr uint32_t IGNORABLE = 1 << 4;

/**
 * Branch conditions. Branches that aren't likely capture their operands before running the delay slot and evaluate
 * captured() afterwards. current() evaluates the condition right away, and idle() does so for idle loops.
 */
template <typename Compare> struct RsRtCondition
{
    static void capture()
    {
        g_state.local_rs = irs();
        g_state.local_rt = irt();
    }
    static bool captured() { return Compare{}(g_state.local_rs, g_state.local_rt); }
    static bool current() { return Compare{}(irs(), irt()); }
    static bool idle() { return current(); }
};

// IdleUsesRt: BLEZ and BGTZ compare with $rt instead of 0 in idle loops. Its field is 0 in valid encodings.
template <typename Compare, bool IdleUsesRt = false> struct RsZeroCondition
{
    static void capture() { g_state.local_rs = irs(); }
    static bool captured() { return Compare{}(g_state.local_rs, int64_t{0}); }
    static bool current() { return Compare{}(irs(), int64_t{0}); }
    static bool idle()
    {
        if constexpr (IdleUsesRt)
            return Compare{}(irs(), irt());
        else
            return current();
    }
};

template <bool Expected> struct Cop1Condition
{
    static void capture() {}
    static bool captured() { return ((g_state.FCR31 & cop1_condition) != 0) == Expected; }
    static bool current() { return captured(); }
    static bool idle() { return captured(); }
};

using Equal = RsRtCondition<std::equal_to<>>;
using NotEqual = RsRtCondition<std::not_equal_to<>>;
using NotPositive = RsZeroCondition<std::less_equal<>, true>;
using Positive = RsZeroCondition<std::greater<>, true>;
using Negative = RsZeroCondition<std::less<>>;
using NotNegative = RsZeroCondition<std::greater_equal<>>;
using Cop1False = Cop1Condition<false>;
using Cop1True = Cop1Condition<true>;

void set_link_register()
{
    g_state.reg[31] = static_cast<int32_t>(g_state.PC->addr + 8);
}

void run_branch_delay_slot()
{
    g_state.PC++;
    run_delay_slot();
    update_count();
    g_state.delay_slot = 0;
}

// Takes the target from the current instruction, so it has to be called before running the delay slot.
void set_branch_target()
{
    g_state.jump_target = static_cast<int32_t>(g_state.PC->f.i.immediate);
}

void jump_to_branch_target()
{
    if (!g_state.skip_jump) jump_to(g_state.PC->addr + ((g_state.jump_target - 1) << 2));
}

template <uint32_t Flags> void skip_delay_slot()
{
    g_state.PC += 2;
    if constexpr (!(Flags & UNCOUNTED)) update_count();
}

void finish_branch()
{
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

// Skips to the next interrupt, if it's far enough away.
bool skip_idle_loop()
{
    update_count();
    const int32_t skip = g_state.next_interrupt - Count();
    if (skip <= 3) return false;
    Count() += (skip & 0xFFFFFFFC);
    return true;
}

// Does everything that happens before a branch gets decided. Returns false if it raised an exception.
template <typename Condition, uint32_t Flags> bool start_branch()
{
    if constexpr (Flags & COP1)
        if (check_cop1_unusable()) return false;
    if constexpr (!(Flags & LIKELY) || (Flags & LINK)) Condition::capture();
    if constexpr (Flags & LINK) set_link_register();
    return true;
}

// Whether a likely branch gets taken. Linking ones have captured their operand, as $rs may be $ra.
template <typename Condition, uint32_t Flags> bool likely_taken()
{
    if constexpr (Flags & LINK)
        return Condition::captured();
    else
        return Condition::current();
}

template <typename Condition, uint32_t Flags = 0> void branch()
{
    if (!start_branch<Condition, Flags>()) return;
    if constexpr (Flags & LIKELY)
    {
        if (likely_taken<Condition, Flags>())
        {
            run_branch_delay_slot();
            if (!g_state.skip_jump) branch_in_block();
        }
        else
            skip_delay_slot<Flags>();
    }
    else
    {
        run_branch_delay_slot();
        bool taken = Condition::captured() && !g_state.skip_jump;
        if constexpr (Flags & IGNORABLE) taken = taken && !g_state.beq_ignore_jmp;
        if (taken) branch_in_block();
    }
    finish_branch();
}

template <typename Condition, uint32_t Flags = 0> void branch_out()
{
    if (!start_branch<Condition, Flags>()) return;
    if constexpr (Flags & LIKELY)
    {
        if (likely_taken<Condition, Flags>())
        {
            set_branch_target();
            run_branch_delay_slot();
            jump_to_branch_target();
        }
        else
            skip_delay_slot<Flags>();
    }
    else
    {
        set_branch_target();
        run_branch_delay_slot();
        if (Condition::captured()) jump_to_branch_target();
    }
    finish_branch();
}

// Fallback is the handler to run when not skipping to the next interrupt.
template <typename Condition, void (*Fallback)()> void branch_idle()
{
    if (Condition::idle() && skip_idle_loop()) return;
    Fallback();
}

template <bool Link> void jump()
{
    // The delay slot already sees the new link register.
    if constexpr (Link) set_link_register();
    run_branch_delay_slot();
    if (!g_state.skip_jump)
        jump_in_block(((g_state.PC - 2)->f.j.inst_index << 2) | ((g_state.PC - 1)->addr & 0xF0000000));
    finish_branch();
}

template <bool Link> void jump_out()
{
    if constexpr (Link) set_link_register();
    g_state.jump_target = (g_state.PC->addr & 0xF0000000) | (g_state.PC->f.j.inst_index << 2);
    run_branch_delay_slot();
    if (!g_state.skip_jump) jump_to(g_state.jump_target);
    finish_branch();
}

template <bool Link> void jump_idle()
{
    if (skip_idle_loop()) return;
    jump<Link>();
}
} // namespace

#define JUMP(name, link)                                                                                               \
    void name()                                                                                                        \
    {                                                                                                                  \
        jump<link>();                                                                                                  \
    }                                                                                                                  \
    void name##_OUT()                                                                                                  \
    {                                                                                                                  \
        jump_out<link>();                                                                                              \
    }                                                                                                                  \
    void name##_IDLE()                                                                                                 \
    {                                                                                                                  \
        jump_idle<link>();                                                                                             \
    }

#define BRANCH(name, condition, flags)                                                                                 \
    void name()                                                                                                        \
    {                                                                                                                  \
        branch<condition, flags>();                                                                                    \
    }                                                                                                                  \
    void name##_OUT()                                                                                                  \
    {                                                                                                                  \
        branch_out<condition, flags>();                                                                                \
    }                                                                                                                  \
    void name##_IDLE()                                                                                                 \
    {                                                                                                                  \
        branch_idle<condition, name>();                                                                                \
    }

JUMP(J, false)
JUMP(JAL, true)

BRANCH(BEQ, Equal, IGNORABLE)
BRANCH(BNE, NotEqual, 0)
BRANCH(BLEZ, NotPositive, 0)
BRANCH(BGTZ, Positive, 0)
BRANCH(BEQL, Equal, LIKELY)
BRANCH(BNEL, NotEqual, LIKELY)
BRANCH(BLEZL, NotPositive, LIKELY)
BRANCH(BGTZL, Positive, LIKELY)

BRANCH(BLTZ, Negative, 0)
BRANCH(BGEZ, NotNegative, 0)
BRANCH(BLTZL, Negative, LIKELY | UNCOUNTED)
BRANCH(BGEZL, NotNegative, LIKELY | UNCOUNTED)
BRANCH(BLTZAL, Negative, LINK)
BRANCH(BGEZAL, NotNegative, LINK)
BRANCH(BLTZALL, Negative, LIKELY | LINK | UNCOUNTED)
BRANCH(BGEZALL, NotNegative, LIKELY | LINK | UNCOUNTED)

BRANCH(BC1F, Cop1False, COP1)
BRANCH(BC1T, Cop1True, COP1)
BRANCH(BC1FL, Cop1False, COP1 | LIKELY | UNCOUNTED)
BRANCH(BC1TL, Cop1True, COP1 | LIKELY | UNCOUNTED)

#undef JUMP
#undef BRANCH
} // namespace Core::R4300
