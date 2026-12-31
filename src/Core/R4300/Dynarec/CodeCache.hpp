/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Dynarec/Assembler.hpp>
#include <R4300/Precomp.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <vector>

/**
 * All compiled code lives in one ring buffer, which overwrites the oldest code once it's full, like the cache of
 * mupen64plus-core's new_dynarec.
 * (cf.
 * https://github.com/mupen64plus/mupen64plus-core/blob/eb403312affbf1e17ad3338367e9a998b2dc90a0/src/device/r4300/new_dynarec/new_dynarec.c#L11980)
 *
 * Expiring code doesn't change which instructions count as compiled, since that affects the timing. It gets compiled
 * again the same way once something needs it.
 */
namespace Core::Dynarec
{
inline constexpr size_t code_cache_size = 32 * 1024 * 1024;

struct alignas(16) InlineJumpCacheEntry
{
    uint64_t key{};
    const unsigned char *target{};
};
static_assert(sizeof(InlineJumpCacheEntry) == 16);
static_assert(offsetof(InlineJumpCacheEntry, target) == 8);

struct alignas(16) InlineJumpCache
{
    std::array<InlineJumpCacheEntry, 2> ways{};
};
static_assert(sizeof(InlineJumpCache) == 32);

/** The settings that change which code gets emitted. */
struct CompileSettings
{
    bool compiled_jumps{};
    bool float_exceptions{};
    bool c_eq_s_nan_accurate{};
    bool wii_vc{};
    bool fast_memory{};
    bool tracelog{};
    bool interpcore{};

    static CompileSettings current();
    bool operator==(const CompileSettings &) const = default;
};

/** What the emitted code depends on besides the instructions. */
struct CompileContext
{
    // Whether the page could continue in the following ones.
    bool can_leave_page{};
    // The page's code_end, which decides where branches go.
    uintptr_t code_end{};
    CompileSettings settings;

    bool operator==(const CompileContext &) const = default;
};

/**
 * Everything that the code of a fragment depends on, other than its page. Compiling the same inputs again results in
 * the same code. Anything new that affects the emitted code has to be added here, or outdated code gets reused.
 */
struct CompileInputs
{
    int32_t start{};
    int32_t end{};
    bool ends_block{};
    CompileContext context;
    // The instructions, including the one behind the end, since that can be a delay slot.
    std::vector<int32_t> words;

    [[nodiscard]] size_t hash() const;
    bool operator==(const CompileInputs &) const = default;
};

struct CodeFragment
{
    // Null once the page has been reinitialized. The code can still be running, so it stays until it expires.
    R4300::precomp_block *page{};
    // The page that the code has been compiled for, even after it has been reinitialized.
    R4300::precomp_block *owner{};
    // Indices into the page's compiled ranges, which are the parts of the function that have been entered so far.
    std::vector<size_t> ranges;
    unsigned char *code{};
    uint32_t size{};
    // Index of the first instruction in the page.
    int32_t start{};
    // Offsets of the code for entering the fragment at each instruction, which first loads the guest registers that the
    // compiled instruction expects.
    std::vector<uint32_t> entry_points;
    // The end of each part of the function, see R4300::find_function_parts().
    std::vector<int32_t> part_ends;
    std::vector<DynarecJump> jumps;
    // The code holds pointers to these.
    std::deque<InlineJumpCache> inline_caches;
    CompileInputs inputs;
    size_t hash{};
    bool expiring{};
};

/**
 * Copies the code of a fragment into the cache, and uses it for one of the page's ranges. `restored` is set if the
 * fragment replaces one that has expired, instead of having compiled something new.
 */
const CodeFragment &insert_fragment(
    CodeFragment &&fragment, size_t range, std::span<const unsigned char> code, bool restored);
/**
 * Puts outdated code back into use for the page's newest range, if it has been compiled from the same inputs. Returns
 * whether there was any.
 */
bool reuse_fragment(R4300::precomp_block &page, const CompileInputs &inputs);
/**
 * Uses code that has already been compiled for one of the page's ranges, as another part of a function. Returns false
 * if there is none, or if anything it depends on is different by now.
 */
bool use_function_part(R4300::precomp_block &page, const int32_t *source, size_t range, bool restored);
/**
 * Gets the newest code for an instruction of a page, or null if there is none. It can be outdated, since this doesn't
 * check whether the page is invalid.
 */
const unsigned char *find_code(const R4300::precomp_block &page, uint32_t addr);
/**
 * Forgets which instructions of a page have been compiled. Its code is only kept for reuse_fragment(), since it could
 * be outdated.
 */
void retire_fragments(R4300::precomp_block &page);
/** Makes the jumps inside of an outdated page look up their targets again, instead of staying in the page. */
void redirect_local_jumps(R4300::precomp_block &page);
/** Gets the inputs of a fragment that starts with a range, and continues with the rest of its function until `end`. */
CompileInputs compile_inputs(
    const R4300::precomp_block &block, const int32_t *source, const R4300::CompiledRange &range, int32_t end);
void clear_inline_caches();
/** The fragments in the cache, oldest first. */
const std::deque<CodeFragment> &code_fragments();
size_t code_cache_capacity();
/** Releases all code. The cache gets allocated again with the new size once it's used. */
void reset_code_cache(size_t size = code_cache_size);
} // namespace Core::Dynarec
