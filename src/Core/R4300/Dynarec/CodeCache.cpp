/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "CodeCache.hpp"

#include <Alloc.hpp>
#include <Core.hpp>
#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Assembler.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <format>
#include <functional>
#include <iterator>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Core::Dynarec
{
namespace
{
constexpr size_t code_alignment = 16;

// In the order of the ring, with the oldest first.
std::deque<CodeFragment> g_fragments;
unsigned char *g_cache{};
size_t g_capacity = code_cache_size;
size_t g_write_offset{};

void patch_jump(const CodeFragment &fragment, const DynarecJump &jump, const unsigned char *target)
{
    const auto rel = static_cast<int32_t>(target - (fragment.code + jump.pc_addr + sizeof(int32_t)));
    std::memcpy(fragment.code + jump.pc_addr, &rel, sizeof(rel));
}

void point_to_exit(const CodeFragment &fragment, DynarecJump &jump)
{
    patch_jump(fragment, jump, fragment.code + jump.exit);
    jump.into = nullptr;
}

// Gets the newest code for an instruction, unless it has expired.
const CodeFragment *find_newest(const R4300::precomp_block &page, int32_t index)
{
    for (const auto &range : page.ranges | std::views::reverse)
        if (index >= range.start && index < range.slot_end()) return range.fragment;
    return nullptr;
}

int32_t index_in(const R4300::precomp_block &page, uint32_t addr)
{
    return static_cast<int32_t>((addr - page.start) / 4);
}

const unsigned char *entry_point(const CodeFragment &fragment, int32_t index)
{
    return fragment.code + fragment.entry_points[static_cast<size_t>(index - fragment.start)];
}

void link_jump(const R4300::precomp_block &page, const CodeFragment &fragment, DynarecJump &jump)
{
    const auto index = index_in(page, jump.mi_addr);
    const auto *target = find_newest(page, index);
    const bool is_direct = target == &fragment && jump.direct;
    if (!target || (jump.exit_writes_back && !is_direct))
    {
        point_to_exit(fragment, jump);
        return;
    }
    patch_jump(fragment, jump, is_direct ? target->code + jump.direct : entry_point(*target, index));
    jump.into = target;
}

// Links the code of the page with one of its ranges.
void link_range(CodeFragment &fragment, const R4300::CompiledRange &linked, bool restored)
{
    auto &page = *fragment.page;
    // Code that gets restored for an outdated page has to leave it just like the code that it replaces did.
    if (restored && page.redirected)
    {
        for (auto &jump : fragment.jumps) point_to_exit(fragment, jump);
        return;
    }

    const bool relink_all = std::exchange(page.redirected, false);
    for (size_t i = 0; i < page.ranges.size(); ++i)
    {
        auto *const other = page.ranges[i].fragment;
        // Fragments can have multiple ranges.
        if (!other || other->ranges.front() != i) continue;
        for (auto &jump : other->jumps)
        {
            const auto index = index_in(page, jump.mi_addr);
            if (other == &fragment || relink_all || (index >= linked.start && index < linked.slot_end()))
                link_jump(page, *other, jump);
        }
    }
}

// Makes a fragment the newest code of a range.
void activate(CodeFragment &fragment, size_t range_index, bool restored)
{
    auto &page = *fragment.page;
    auto &range = page.ranges[range_index];
    fragment.ranges.push_back(range_index);
    range.fragment = &fragment;
    const auto end = static_cast<size_t>(range.slot_end());
    if (page.entry_points.size() < end) page.entry_points.resize(end);
    for (int32_t i = range.start; i < range.slot_end(); ++i)
    {
        const auto slot = static_cast<size_t>(i);
        page.compiled.set(slot);
        // Newer code for the same instructions can still exist when older code gets restored.
        if (restored && find_newest(page, i) != &fragment) continue;
        page.entry_points[slot] = static_cast<uint32_t>(entry_point(fragment, i) - g_cache) + 1;
    }
    link_range(fragment, range, restored);
    // Cached targets can be older code for the same instructions.
    invalidate_jump_table();
}

// Leaves the ranges of a fragment without any code.
void forget_ranges(CodeFragment &fragment)
{
    auto &page = *fragment.page;
    const auto offset = static_cast<uint32_t>(fragment.code - g_cache);
    for (const auto index : fragment.ranges)
    {
        auto &range = page.ranges[index];
        range.fragment = nullptr;
        for (auto &entry : std::span{page.entry_points}.subspan(
                 static_cast<size_t>(range.start), static_cast<size_t>(range.slot_end() - range.start)))
            if (entry > offset && entry <= offset + fragment.size) entry = 0;
    }
    fragment.ranges.clear();
}

// Removes the oldest fragments.
void expire(size_t count)
{
    if (!count) return;
    std::vector<R4300::precomp_block *> outdated_pages;
    for (auto &fragment : g_fragments | std::views::take(count))
    {
        fragment.expiring = true;
        if (fragment.page)
            forget_ranges(fragment);
        else
            outdated_pages.push_back(fragment.owner);
    }
    std::ranges::sort(outdated_pages);
    const auto duplicates = std::ranges::unique(outdated_pages);
    outdated_pages.erase(duplicates.begin(), duplicates.end());
    for (auto *page : outdated_pages)
        std::erase_if(page->outdated, [](const auto &outdated) { return outdated.fragment->expiring; });
    // Retired fragments can jump into each other as well, so this can't just look at the pages of the expired ones.
    for (auto &fragment : g_fragments | std::views::drop(count))
        for (auto &jump : fragment.jumps)
            if (jump.into && jump.into->expiring) point_to_exit(fragment, jump);
    // Unlinks all jumps between pages, and forgets the other pointers into the code.
    invalidate_jump_table();
    for (size_t i = 0; i < count; ++i) g_fragments.pop_front();
}

// Gets the offset to put new code at, and expires whatever is in the way.
size_t make_room(size_t size)
{
    if (size > g_capacity)
    {
        g_params->log_error(std::format("[Dynarec] FATAL: fragment of {} bytes doesn't fit into the cache", size));
        std::abort();
    }

    auto offset = (g_write_offset + code_alignment - 1) & ~(code_alignment - 1);
    size_t count = 0;
    const auto starts_in = [&](size_t begin, size_t end) {
        if (count >= g_fragments.size()) return false;
        const auto position = static_cast<size_t>(g_fragments[count].code - g_cache);
        return position >= begin && position < end;
    };
    if (offset + size > g_capacity)
    {
        while (starts_in(g_write_offset, g_capacity)) ++count;
        offset = 0;
    }
    if (starts_in(offset, offset + size))
    {
        // Expiring a lot at once keeps the unlinking rare.
        const auto room = std::max(size, g_capacity / 8);
        while (starts_in(offset, offset + room)) ++count;
    }
    expire(count);
    return offset;
}
} // namespace

CompileSettings CompileSettings::current()
{
    const auto &cfg = *g_params->cfg;
    // A movie can have other settings than the user.
    const auto sync = R4300::get_sync_config();
    return {
        .compiled_jumps = cfg.is_compiled_jump_enabled != 0,
        .float_exceptions = cfg.float_exception_emulation != 0,
        .c_eq_s_nan_accurate = sync.c_eq_s_nan_accurate,
        .wii_vc = sync.wii_vc_emulation,
        .fast_memory = R4300::g_state.fast_memory,
        .tracelog = g_ctx.tl_active && g_ctx.tl_active(),
        .interpcore = R4300::g_state.interpcore != 0,
    };
}

size_t CompileInputs::hash() const
{
    // The rest rarely differs, and gets compared anyway.
    const std::string_view bytes{reinterpret_cast<const char *>(words.data()), words.size() * sizeof(words[0])};
    return std::hash<std::string_view>{}(bytes) ^ static_cast<size_t>(start);
}

const CodeFragment &insert_fragment(
    CodeFragment &&fragment, size_t range, std::span<const unsigned char> code, bool restored)
{
    if (!g_cache)
    {
        g_cache = static_cast<unsigned char *>(Alloc::malloc_exec(g_capacity));
        if (!g_cache)
        {
            g_params->log_error("[Dynarec] Failed to allocate the code cache");
            std::abort();
        }
    }

    const auto offset = make_room(code.size());
    std::memcpy(g_cache + offset, code.data(), code.size());
    g_write_offset = offset + code.size();

    auto &inserted = g_fragments.emplace_back(std::move(fragment));
    inserted.code = g_cache + offset;
    inserted.size = static_cast<uint32_t>(code.size());
    inserted.owner = inserted.page;
    inserted.hash = inserted.inputs.hash();
    activate(inserted, range, restored);
    return inserted;
}

bool reuse_fragment(R4300::precomp_block &page, const CompileInputs &inputs)
{
    if (page.outdated.empty()) return false;
    const auto hash = inputs.hash();
    const auto newest_first = page.outdated | std::views::reverse;
    const auto found = std::ranges::find_if(newest_first,
        [&](const auto &outdated) { return outdated.hash == hash && outdated.fragment->inputs == inputs; });
    if (found == newest_first.end()) return false;

    auto &fragment = *found->fragment;
    page.outdated.erase(std::next(found).base());
    fragment.page = &page;
    activate(fragment, page.ranges.size() - 1, false);
    return true;
}

bool use_function_part(R4300::precomp_block &page, const int32_t *source, size_t range, bool restored)
{
    const auto &part = page.ranges[range];
    // The end of the block belongs to the code in front of it.
    if (part.ends_block) return false;
    const CompileContext context{R4300::can_leave_page(page), part.code_end, CompileSettings::current()};
    const auto matches = [&](const CodeFragment &fragment) {
        const auto end = std::ranges::find(fragment.part_ends, part.end);
        if (end == fragment.part_ends.end()) return false;
        // COMPAT: Code that enters a part in the middle can contain other loops.
        const auto start = end == fragment.part_ends.begin() ? fragment.start : *std::prev(end);
        if (start != part.start) return false;
        // Only the parts that have been entered get watched for changes, so everything has to be compared.
        const std::span current{source + part.start, source + part.end + 1};
        const auto compiled =
            std::span{fragment.inputs.words}.subspan(static_cast<size_t>(start - fragment.start), current.size());
        return fragment.inputs.context == context && std::ranges::equal(current, compiled);
    };
    for (const auto &other : page.ranges | std::views::reverse)
    {
        if (!other.fragment || !matches(*other.fragment)) continue;
        activate(*other.fragment, range, restored);
        return true;
    }
    return false;
}

const unsigned char *find_code(const R4300::precomp_block &page, uint32_t addr)
{
    const auto slot = static_cast<size_t>(index_in(page, addr));
    const uint32_t entry = slot < page.entry_points.size() ? page.entry_points[slot] : 0;
    return entry ? g_cache + entry - 1 : nullptr;
}

void retire_fragments(R4300::precomp_block &page)
{
    for (const auto &range : page.ranges)
    {
        // Fragments can have multiple ranges.
        if (!range.fragment || !range.fragment->page) continue;
        range.fragment->page = nullptr;
        range.fragment->ranges.clear();
        page.outdated.push_back({range.fragment->hash, range.fragment});
    }
    page.ranges.clear();
    page.entry_points.clear();
    page.compiled.reset();
    page.redirected = false;
    invalidate_jump_table();
}

// NOTE: This can run inside of the write fault handler, so it must not allocate.
void redirect_local_jumps(R4300::precomp_block &page)
{
    page.redirected = true;
    for (const auto &range : page.ranges)
    {
        if (!range.fragment) continue;
        for (auto &jump : range.fragment->jumps) point_to_exit(*range.fragment, jump);
    }
}

void clear_inline_caches()
{
    for (auto &fragment : g_fragments)
        for (auto &site : fragment.inline_caches) site = {};
}

const std::deque<CodeFragment> &code_fragments()
{
    return g_fragments;
}

size_t code_cache_capacity()
{
    return g_capacity;
}

void reset_code_cache(size_t size)
{
    invalidate_jump_table();
    for (auto &fragment : g_fragments)
    {
        if (fragment.page) forget_ranges(fragment);
        fragment.owner->outdated.clear();
    }
    g_fragments.clear();
    if (g_cache) Alloc::free_exec(g_cache);
    g_cache = nullptr;
    g_capacity = size;
    g_write_offset = 0;
}
} // namespace Core::Dynarec
