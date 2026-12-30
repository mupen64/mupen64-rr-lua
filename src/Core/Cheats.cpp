/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Cheats.hpp"
#include "Core/API.hpp"
#include "Core/Types.hpp"

#include <Common/IOUtils.hpp>
#include <Common/StrUtils.hpp>

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <Cheats.hpp>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <iterator>
#include <mutex>
#include <stack>
#include <string_view>
#include <system_error>
#include <tuple>
#include <vector>

namespace Core::Cheats
{
static std::recursive_mutex cheats_mutex;
static std::vector<CoreCheat> host_cheats;
static std::stack<std::vector<CoreCheat>> cheat_stack;
static std::atomic_bool has_active_cheat{};
static std::atomic_bool has_cheat_override{};

static void update_active_cheat()
{
    const auto &cheats = cheat_stack.empty() ? host_cheats : cheat_stack.top();
    has_cheat_override.store(!cheat_stack.empty(), std::memory_order_relaxed);
    has_active_cheat.store(
        std::ranges::any_of(cheats, [](const auto &cheat) { return cheat.active; }), std::memory_order_relaxed);
}

bool compile(std::string_view code, CoreCheat &cheat)
{
    CoreCheat compiled_cheat{};

    bool serial = false;
    size_t serial_count = 0;
    size_t serial_offset = 0;
    size_t serial_diff = 0;

    for (auto line : StrUtils::split_string(code, "\n"))
    {
        if (line.size() < 13 || line[0] == '$' || line[0] == '-')
        {
            g_params->log_info("[GS] Line skipped");
            continue;
        }

        auto opcode = line.substr(0, 2);

        uint32_t address = 0;
        uint32_t val = 0;

        {
            std::from_chars_result result;

            result = std::from_chars(line.data() + 2, line.data() + 8, address, 16);
            if (result.ec != std::errc{}) return false;

            if (line[8] == ' ')
                result = std::from_chars(line.data() + 9, line.data() + 13, val, 16);
            else
                result = std::from_chars(line.data() + 10, line.data() + 14, val, 16);

            if (result.ec != std::errc{}) return false;
        }

        if (serial)
        {
            g_params->log_info(std::format("[GS] Compiling {} serial byte writes...", serial_count));

            for (size_t i = 0; i < serial_count; ++i)
            {
                // Madghostek: warning, assumes that serial codes are writing bytes, which seems to match pj64
                // Madghostek: if not, change WB to WW
                compiled_cheat.instructions.emplace_back(std::make_tuple(false, [=] {
                    rdram_store<uint8_t>(R4300::g_state.rdramb, address + serial_offset * i, val + serial_diff * i);
                    return true;
                }));
            }
            serial = false;
            continue;
        }

        if (opcode == "80" || opcode == "A0")
        {
            // Write byte
            compiled_cheat.instructions.emplace_back(std::make_tuple(false, [=] {
                rdram_store<uint8_t>(R4300::g_state.rdramb, address, val & 0xFF);
                return true;
            }));
        }
        else if (opcode == "81" || opcode == "A1")
        {
            // Write word
            compiled_cheat.instructions.emplace_back(std::make_tuple(false, [=] {
                rdram_store<uint16_t>(R4300::g_state.rdramb, address, val);
                return true;
            }));
        }
        else if (opcode == "88")
        {
            // Write byte if GS button pressed
            compiled_cheat.instructions.emplace_back(std::make_tuple(false, [=] {
                if (g_ctx.vr_get_gs_button())
                {
                    rdram_store<uint8_t>(R4300::g_state.rdramb, address, val & 0xFF);
                }
                return true;
            }));
        }
        else if (opcode == "89")
        {
            // Write word if GS button pressed
            compiled_cheat.instructions.emplace_back(std::make_tuple(false, [=] {
                if (g_ctx.vr_get_gs_button())
                {
                    rdram_store<uint16_t>(R4300::g_state.rdramb, address, val);
                }
                return true;
            }));
        }
        else if (opcode == "D0")
        {
            // Byte equality comparison
            compiled_cheat.instructions.emplace_back(std::make_tuple(
                true, [=] { return rdram_load<uint8_t>(R4300::g_state.rdramb, address) == (val & 0xFF); }));
        }
        else if (opcode == "D1")
        {
            // Word equality comparison
            compiled_cheat.instructions.emplace_back(
                std::make_tuple(true, [=] { return rdram_load<uint16_t>(R4300::g_state.rdramb, address) == val; }));
        }
        else if (opcode == "D2")
        {
            // Byte inequality comparison
            compiled_cheat.instructions.emplace_back(std::make_tuple(
                true, [=] { return rdram_load<uint8_t>(R4300::g_state.rdramb, address) != (val & 0xFF); }));
        }
        else if (opcode == "D3")
        {
            // Word inequality comparison
            compiled_cheat.instructions.emplace_back(
                std::make_tuple(true, [=] { return rdram_load<uint16_t>(R4300::g_state.rdramb, address) != val; }));
        }
        else if (opcode == "50")
        {
            // Enter serial mode, which writes multiple bytes for example
            serial = true;
            serial_count = (address & 0xFF00) >> 8;
            serial_offset = address & 0xFF;
            serial_diff = val;
        }
        else
        {
            g_params->log_error(std::format("[GS] Illegal instruction {}\n", opcode));
            return false;
        }
    }

    compiled_cheat.code = code;
    cheat = compiled_cheat;

    return true;
}

bool read_from_file(const std::filesystem::path &path, std::vector<CoreCheat> &cheats)
{
    std::ifstream file(path);
    if (!file.is_open())
    {
        g_params->log_error(std::format("cht_read_from_file failed to open file {}", path.string()));
        return false;
    }

    file.seekg(0, std::ios::end);
    const size_t len = file.tellg();
    file.seekg(0, std::ios::beg);

    bool reading_cheat_code = false;
    cheats.clear();

    for (auto line : IOUtils::iter_lines(file))
    {
        if (line.empty()) continue;

        if (reading_cheat_code && !cheats.empty())
        {
            std::format_to(std::back_inserter(cheats.back().code), "{}\n", line);
        }

        if (line.starts_with("--"))
        {
            reading_cheat_code = true;
            CoreCheat cheat{};
            cheat.name = line.substr(2);
            cheats.emplace_back(cheat);
        }
    }

    for (auto &cheat : cheats)
    {
        // We need to patch up the names since the cheats are reconstructed when compiling
        const auto name = cheat.name;
        compile(cheat.code, cheat);
        cheat.name = name;
    }

    return true;
}

std::string serialize(bool include_core_cheats)
{
    std::scoped_lock lock(cheats_mutex);

    const auto &cheats = include_core_cheats && !cheat_stack.empty() ? cheat_stack.top() : host_cheats;
    if (cheats.empty())
    {
        return "";
    }

    std::string str;
    for (const auto &cheat : cheats)
    {
        constexpr auto cheat_format = "--{}\n"
                                      "{}\n";
        std::format_to(std::back_inserter(str), cheat_format, cheat.name, cheat.code);
    }

    return str;
}

void get_override_stack(std::stack<std::vector<CoreCheat>> &stack)
{
    std::scoped_lock lock(cheats_mutex);

    stack = cheat_stack;
}

void get_list(std::vector<CoreCheat> &list)
{
    std::scoped_lock lock(cheats_mutex);

    list = cheat_stack.empty() ? host_cheats : cheat_stack.top();
}

bool has_active()
{
    return has_active_cheat.load(std::memory_order_relaxed);
}

bool has_override()
{
    return has_cheat_override.load(std::memory_order_relaxed);
}

void set_list(const std::vector<CoreCheat> &list)
{
    std::scoped_lock lock(cheats_mutex);

    if (!cheat_stack.empty())
    {
        g_params->log_warn(std::format("cht_set_list ignored due to cheat stack not being empty"));
        return;
    }

    host_cheats = list;
    update_active_cheat();
}

void layer_push(const std::vector<CoreCheat> &cheats)
{
    std::scoped_lock lock(cheats_mutex);

    g_params->log_info(std::format("cht_layer_push pushing {} cheats", cheats.size()));

    cheat_stack.push(cheats);
    update_active_cheat();
}

void layer_pop()
{
    std::scoped_lock lock(cheats_mutex);

    if (!cheat_stack.empty())
    {
        cheat_stack.pop();
        update_active_cheat();
    }
}

void execute()
{
    std::scoped_lock lock(cheats_mutex);

    const auto &cheats = cheat_stack.empty() ? host_cheats : cheat_stack.top();

    for (const auto &cheat : cheats)
    {
        if (!cheat.active) continue;

        bool execute = true;
        for (auto instruction : cheat.instructions)
        {
            if (execute)
            {
                execute = std::get<1>(instruction)();
            }
            else if (!std::get<0>(instruction))
            {
                execute = true;
            }
        }
    }
}
} // namespace Core::Cheats
