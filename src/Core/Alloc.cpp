/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Alloc.hpp>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <ranges>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#if defined(__unix__) || (defined(__APPLE__) && defined(__MACH__))

#include <sys/mman.h>
#include <unordered_map>

#if !defined(MAP_ANONYMOUS) && defined(MAP_ANON)
#define MAP_ANONYMOUS MAP_ANON
#endif

#endif

namespace Core::Alloc
{
#if defined(__unix__) || (defined(__APPLE__) && defined(__MACH__))
static std::mutex page_size_map_lock;
static std::unordered_map<void *, size_t> page_alloc_sizes;
#endif

// Buffers that have been superseded by realloc_exec but cannot be freed yet because
// emitted code may still contain absolute pointers into them (jump targets, call
// destinations, thunks). They are freed en masse when the emulator core shuts down.
// This is safe because:
//  - Each buffer is small (typically 80KB-128KB)
//  - The number of superseded buffers is bounded by the number of block recompilations
//  - Old code from a superseded buffer is never entered: once a block is recompiled,
//    all execution paths redirect to the new buffer
static std::vector<void *> deferred_free_list;
static std::mutex deferred_free_mutex;

namespace
{
constexpr size_t code_slab_size = 1024 * 1024;
constexpr size_t code_alignment = 16;
constexpr size_t slab_alignment = 64 * 1024;
#if defined(_M_X64) || defined(__x86_64__)
constexpr bool use_code_arena = true;
#else
constexpr bool use_code_arena = false;
#endif

using ExecutableMapping = std::unique_ptr<unsigned char, decltype([](unsigned char *ptr) { free_exec(ptr); })>;

struct CodeSlab
{
    ExecutableMapping base;
    size_t capacity;
    size_t used;
};

std::vector<CodeSlab> code_slabs;
DynarecCodeArenaStats code_stats{};

unsigned char *alloc_code_range(size_t size)
{
    if (!code_slabs.empty())
    {
        auto &slab = code_slabs.back();
        const auto start = (slab.used + code_alignment - 1) & ~(code_alignment - 1);
        if (size <= slab.capacity - start)
        {
            slab.used = start + size;
            return slab.base.get() + start;
        }
    }

    const auto capacity = std::max(code_slab_size, (size + slab_alignment - 1) & ~(slab_alignment - 1));
    ExecutableMapping base{static_cast<unsigned char *>(malloc_exec(capacity))};
    if (!base) return nullptr;
    code_slabs.push_back({std::move(base), capacity, size});
    code_stats.mapped_bytes += capacity;
    return code_slabs.back().base.get();
}
} // namespace

unsigned char *alloc_dynarec_code(size_t size)
{
    if constexpr (!use_code_arena) return static_cast<unsigned char *>(malloc_exec(size));

    auto *code = alloc_code_range(size);
    if (code)
    {
        ++code_stats.block_buffers;
        code_stats.live_bytes += size;
    }
    return code;
}

unsigned char *grow_dynarec_code(unsigned char *ptr, size_t oldsize, size_t newsize)
{
    assert(newsize > oldsize);
    const auto growth = newsize - oldsize;
    const auto address = reinterpret_cast<uintptr_t>(ptr);
    for (auto &slab : code_slabs | std::views::reverse)
    {
        const auto base = reinterpret_cast<uintptr_t>(slab.base.get());
        if (address < base || address - base >= slab.used) continue;

        if (address - base + oldsize == slab.used && growth <= slab.capacity - slab.used)
        {
            slab.used += growth;
            code_stats.live_bytes += growth;
            ++code_stats.in_place_growths;
            return ptr;
        }

        auto *code = alloc_code_range(newsize);
        if (code)
        {
            std::memcpy(code, ptr, oldsize);
            code_stats.live_bytes += growth;
            code_stats.retired_bytes += oldsize;
            ++code_stats.relocations;
        }
        return code;
    }

    return static_cast<unsigned char *>(realloc_exec(ptr, oldsize, newsize));
}

void free_dynarec_code(unsigned char *ptr)
{
    if constexpr (!use_code_arena)
        if (ptr) free_exec(ptr);
}

DynarecCodeArenaStats release_dynarec_code_arena()
{
    code_stats.slabs = code_slabs.size();
    code_slabs.clear();
    return std::exchange(code_stats, {});
}

#ifdef __linux__
static void *map_memory(size_t size, int protection)
{
    void *block = mmap(NULL, size, protection, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (block == MAP_FAILED) return NULL;

    // allocation succeeded
    {
        std::scoped_lock lock(page_size_map_lock);
        page_alloc_sizes.emplace(block, size);
    }
    return block;
}
#endif

void *malloc_exec(size_t size)
{
#ifdef _WIN32
    return VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
#elifdef __linux__
    return map_memory(size, PROT_READ | PROT_WRITE | PROT_EXEC);
#else
#error "malloc_exec not implemented for this platform"
#endif
}

void *reserve(size_t size)
{
#ifdef _WIN32
    return VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_READWRITE);
#elifdef __linux__
    // Memory only gets allocated once it's used.
    return map_memory(size, PROT_READ | PROT_WRITE);
#else
#error "reserve not implemented for this platform"
#endif
}

bool commit(void *ptr, [[maybe_unused]] size_t size)
{
#ifdef _WIN32
    return ptr && VirtualAlloc(ptr, size, MEM_COMMIT, PAGE_READWRITE);
#else
    return ptr != nullptr;
#endif
}

void release(void *ptr)
{
    free_exec(ptr);
}

void *realloc_exec(void *ptr, size_t oldsize, size_t newsize)
{
    void *block = malloc_exec(newsize);
    if (block != NULL)
    {
        size_t copysize;
        copysize = (oldsize < newsize) ? oldsize : newsize;
        memcpy(block, ptr, copysize);
    }
    // DO NOT free the old buffer here. Emitted code (thunks, wrappers, call
    // targets) may contain absolute pointers computed against the *old* base
    // address. Freeing the old buffer would decommit those pages, and subsequent
    // execution through those pointers would hit non-executable memory.
    //
    // Instead, defer the free until core shutdown.
    {
        std::scoped_lock lock(deferred_free_mutex);
        deferred_free_list.push_back(ptr);
    }
    return block;
}

void free_exec(void *ptr)
{
#ifdef _WIN32
    VirtualFree(ptr, 0, MEM_RELEASE);
#elifdef __linux__
    size_t len = 0;
    {
        std::scoped_lock lock(page_size_map_lock);

        auto map_node = page_alloc_sizes.find(ptr);
        assert(map_node != page_alloc_sizes.end());

        len = map_node->second;
        page_alloc_sizes.erase(map_node);
    }
    munmap(ptr, len);
#else
#error "free_exec not implemented for this platform"
#endif
}

void free_all_deferred_exec_buffers()
{
    std::scoped_lock lock(deferred_free_mutex);

    for (void *ptr : deferred_free_list)
    {
        free_exec(ptr);
    }
    deferred_free_list.clear();
    deferred_free_list.shrink_to_fit();
}
} // namespace Core::Alloc
