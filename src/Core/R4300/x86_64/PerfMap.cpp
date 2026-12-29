/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/x86_64/PerfMap.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace Core::Dynarec
{
namespace
{
struct TrackedEntry
{
    size_t offset;
    size_t size;
    std::string name;
};

struct PerfMapWriter
{
    std::mutex mutex;
    std::FILE *file{};
    bool enabled{};
    std::unordered_map<uintptr_t, std::vector<TrackedEntry>> tracked;

    PerfMapWriter()
    {
        const char *env = std::getenv("MUPEN64_PERF_MAP");
        if (!env || env[0] == '\0' || std::strcmp(env, "0") == 0) return;

        const auto pid = linux_host_pid();
        if (pid <= 0) return;

#ifdef _WIN32
        const auto path = std::format("Z:\\tmp\\perf-{}.map", pid);
#else
        const auto path = std::format("/tmp/perf-{}.map", pid);
#endif
        file = std::fopen(path.c_str(), "wb");
        enabled = file != nullptr;
    }

    ~PerfMapWriter()
    {
        if (file)
        {
            std::fflush(file);
            std::fclose(file);
            file = nullptr;
        }
    }

    void write_entry(uintptr_t addr, size_t size, std::string_view name)
    {
        const auto line = std::format("{:x} {:x} {}\n", addr, size, name);
        std::fwrite(line.data(), 1, line.size(), file);
    }

    static int64_t linux_host_pid()
    {
        // Prefer an explicit host PID (needed under Wine, where Z:\proc\self\stat reports wineserver's PID).
        if (const char *pid_env = std::getenv("MUPEN64_PERF_MAP_PID"); pid_env && pid_env[0] != '\0')
        {
            char *end = nullptr;
            const long long pid = std::strtoll(pid_env, &end, 10);
            if (end != pid_env && *end == '\0' && pid > 0) return static_cast<int64_t>(pid);
        }
#ifdef _WIN32
        return -1;
#else
        return static_cast<int64_t>(getpid());
#endif
    }
};

PerfMapWriter &writer()
{
    static PerfMapWriter instance;
    return instance;
}
} // namespace

bool perf_map_enabled()
{
    return writer().enabled;
}

void perf_map_record(const void *addr, size_t size, std::string_view name)
{
    auto &w = writer();
    if (!w.enabled || !addr || size == 0) return;

    const std::scoped_lock lock(w.mutex);
    w.write_entry(reinterpret_cast<uintptr_t>(addr), size, name);
}

void perf_map_record_in_buffer(const void *base, size_t offset, size_t size, std::string_view name)
{
    auto &w = writer();
    if (!w.enabled || !base || size == 0) return;

    const auto base_addr = reinterpret_cast<uintptr_t>(base);
    const std::scoped_lock lock(w.mutex);
    if (offset == 0) w.tracked[base_addr].clear();
    w.tracked[base_addr].push_back({offset, size, std::string{name}});
    w.write_entry(base_addr + offset, size, name);
}

void perf_map_relocate(const void *old_base, const void *new_base)
{
    auto &w = writer();
    if (!w.enabled || !old_base || !new_base || old_base == new_base) return;

    const auto old_addr = reinterpret_cast<uintptr_t>(old_base);
    const auto new_addr = reinterpret_cast<uintptr_t>(new_base);
    const std::scoped_lock lock(w.mutex);
    auto it = w.tracked.find(old_addr);
    if (it == w.tracked.end()) return;

    auto entries = std::move(it->second);
    w.tracked.erase(it);
    for (const auto &entry : entries) w.write_entry(new_addr + entry.offset, entry.size, entry.name);
    w.tracked[new_addr] = std::move(entries);
    std::fflush(w.file);
}

void perf_map_flush()
{
    auto &w = writer();
    if (!w.enabled) return;

    const std::scoped_lock lock(w.mutex);
    std::fflush(w.file);
}

std::string_view opcode_name(R4300::InstructionOpcode opcode)
{
    static constexpr std::string_view names[] = {
#define OP(op, ...) #op,
#define BRANCH(op, ...) #op, #op "_IDLE", #op "_OUT",
#include "R4300/InstructionTable.inc"
#undef BRANCH
#undef OP
    };
    const auto index = static_cast<size_t>(opcode);
    return index < sizeof(names) / sizeof(*names) ? names[index] : "UNKNOWN";
}
} // namespace Core::Dynarec
