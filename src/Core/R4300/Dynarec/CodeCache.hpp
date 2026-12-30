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

struct CodeFragment
{
    // Null once the page has been reinitialized. The code can still be running, so it stays until it expires.
    R4300::precomp_block *page{};
    // Index into the page's compiled ranges.
    size_t range{};
    unsigned char *code{};
    uint32_t size{};
    // Index of the first instruction in the page.
    int32_t start{};
    // Offsets of the code for entering the fragment at each instruction, which first loads the guest registers that the
    // compiled instruction expects.
    std::vector<uint32_t> entry_points;
    std::vector<DynarecJump> jumps;
    // The code holds pointers to these.
    std::deque<InlineJumpCache> inline_caches;
    bool expiring{};
};

/**
 * Copies the code of a fragment into the cache, and links it with the other code of its page. `restored` is set if the
 * fragment replaces one that has expired, instead of having compiled something new.
 */
const CodeFragment &insert_fragment(CodeFragment &&fragment, std::span<const unsigned char> code, bool restored);
/**
 * Gets the newest code for an instruction of a page, or null if there is none. It can be outdated, since this doesn't
 * check whether the page is invalid.
 */
const unsigned char *find_code(const R4300::precomp_block &page, uint32_t addr);
/** Forgets the code of a page, and which of its instructions have been compiled. */
void retire_fragments(R4300::precomp_block &page);
/** Makes the jumps inside of an outdated page look up their targets again, instead of staying in the page. */
void redirect_local_jumps(R4300::precomp_block &page);
void clear_inline_caches();
/** The fragments in the cache, oldest first. */
const std::deque<CodeFragment> &code_fragments();
size_t code_cache_capacity();
/** Releases all code. The cache gets allocated again with the new size once it's used. */
void reset_code_cache(size_t size = code_cache_size);
} // namespace Core::Dynarec
