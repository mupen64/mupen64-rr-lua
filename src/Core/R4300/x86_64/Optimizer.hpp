/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/x86_64/RegisterPlan.hpp>

/** Passes that simplify the instructions of a fragment. */
namespace Core::Dynarec
{
/**
 * Computes the results of instructions whose inputs are known.
 *
 * Constants only last until the next instruction that isn't transparent, or that can be branched to. Hot code can't be
 * left or entered in between, except for entering it from outside, which needs a separate copy of the instruction.
 */
void fold_constants(Fragment &fragment);
/** Finds out which GPRs, HI and LO can still be observed, and drops instructions that only write to other ones. */
void remove_dead_writes(Fragment &fragment);
/**
 * Finds the registers that only hold sign-extended words, so that instructions can leave out the sign extension until
 * something needs the upper half. Has to run after the registers have been allocated.
 */
void track_words(Fragment &fragment);
} // namespace Core::Dynarec
