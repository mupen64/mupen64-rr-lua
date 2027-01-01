/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "Core/API.hpp"
#include "Core/Plugin.hpp"
#include "Core/Types.hpp"

#include <Core/Core.hpp>
#include <Core/R4300/Interpreter/PureInterp.hpp>
#include <Core/R4300/Precomp.hpp>
#include <Core/R4300/R4300.hpp>
#include <Core/R4300/VCR.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/interfaces/catch_interfaces_test_invoker.hpp>
#include <catch2/internal/catch_unique_ptr.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace BuiltinTAS::TASRSP
{
void M64RRProcessEvent(M64RRSpec::Event);
uint32_t M64RRDoRSPCycles(uint32_t);
} // namespace BuiltinTAS::TASRSP

namespace
{
struct CoreMode
{
    const char *name;
    int32_t core_type;
};

// A setting that can affect the sync of movies.
struct SyncSetting
{
    const char *name;
    int32_t Core::CoreCfg::*value;
};

constexpr SyncSetting kSyncSettings[] = {
    // The suites run in fast forward when this is off.
    {"ultra fast forward", &Core::CoreCfg::allow_ultra_fast_forward},
    {"WiiVC", &Core::CoreCfg::wii_vc_emulation},
    {"modern accuracy", &Core::CoreCfg::accuracy_mode},
    {"float crashes", &Core::CoreCfg::float_exception_emulation},
};
constexpr uint32_t kSyncSettingCombinations = 1u << std::size(kSyncSettings);

constexpr CoreMode kCoreModes[] = {
    {"Cached Interpreter", 0},
    {"Pure Interpreter", 2},
#if defined(MUPEN64RR_ENABLE_DYNAREC)
    {"Dynarec x64", 1},
#endif
};

// One of the configurations that the test suites run with.
struct SuiteConfiguration
{
    CoreMode core;
    // Every bit enables the setting at that index of kSyncSettings.
    uint32_t enabled_settings;

    std::string name() const
    {
        std::string settings;
        for (size_t i = 0; i < std::size(kSyncSettings); ++i)
        {
            if (!(enabled_settings >> i & 1)) continue;
            if (!settings.empty()) settings += " + ";
            settings += kSyncSettings[i].name;
        }
        if (settings.empty()) settings = "all settings off";
        return std::string(core.name) + " with " + settings;
    }

    void apply_settings(Core::CoreCfg &cfg) const
    {
        for (size_t i = 0; i < std::size(kSyncSettings); ++i) cfg.*kSyncSettings[i].value = enabled_settings >> i & 1;
    }
};

// Minimal MIPS III encoders used to build the self-contained ISViewer smoke-test ROM.
constexpr uint32_t mips_r(uint8_t op, uint8_t rs, uint8_t rt, uint8_t rd, uint8_t sa, uint8_t fn)
{
    return (uint32_t(op) << 26) | (uint32_t(rs) << 21) | (uint32_t(rt) << 16) | (uint32_t(rd) << 11) |
           (uint32_t(sa) << 6) | uint32_t(fn);
}

constexpr uint32_t mips_i(uint8_t op, uint8_t rs, uint8_t rt, uint16_t imm)
{
    return (uint32_t(op) << 26) | (uint32_t(rs) << 21) | (uint32_t(rt) << 16) | uint32_t(imm);
}

constexpr uint32_t mips_j(uint8_t op, uint32_t target)
{
    return (uint32_t(op) << 26) | ((target >> 2) & 0x03FFFFFFu);
}

constexpr uint8_t kZero = 0;
constexpr uint8_t kT0 = 8;
constexpr uint8_t kT1 = 9;
constexpr uint8_t kT2 = 10;
constexpr uint8_t kT3 = 11;
constexpr uint8_t kT4 = 12;
constexpr uint8_t kT5 = 13;

constexpr uint32_t nop()
{
    return 0;
}
constexpr uint32_t lui(uint8_t rt, uint16_t imm)
{
    return mips_i(0x0F, 0, rt, imm);
}
constexpr uint32_t ori(uint8_t rt, uint8_t rs, uint16_t imm)
{
    return mips_i(0x0D, rs, rt, imm);
}
constexpr uint32_t andi(uint8_t rt, uint8_t rs, uint16_t imm)
{
    return mips_i(0x0C, rs, rt, imm);
}
constexpr uint32_t or_r(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0x00, rs, rt, rd, 0, 0x25);
}
constexpr uint32_t dsll32(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0x00, 0, rt, rd, sa, 0x3C);
}
constexpr uint32_t lw(uint8_t rt, uint16_t off, uint8_t base)
{
    return mips_i(0x23, base, rt, off);
}
constexpr uint32_t sb(uint8_t rt, uint16_t off, uint8_t base)
{
    return mips_i(0x28, base, rt, off);
}
constexpr uint32_t sh(uint8_t rt, uint16_t off, uint8_t base)
{
    return mips_i(0x29, base, rt, off);
}
constexpr uint32_t sw(uint8_t rt, uint16_t off, uint8_t base)
{
    return mips_i(0x2B, base, rt, off);
}
constexpr uint32_t sd(uint8_t rt, uint16_t off, uint8_t base)
{
    return mips_i(0x3F, base, rt, off);
}
constexpr uint32_t jr(uint8_t rs)
{
    return mips_r(0x00, rs, 0, 0, 0, 0x08);
}
constexpr uint32_t beq(uint8_t rs, uint8_t rt, int16_t off)
{
    return mips_i(0x04, rs, rt, static_cast<uint16_t>(off));
}
constexpr uint32_t bne(uint8_t rs, uint8_t rt, int16_t off)
{
    return mips_i(0x05, rs, rt, static_cast<uint16_t>(off));
}
constexpr uint32_t j_abs(uint32_t target)
{
    return mips_j(0x02, target);
}

void write_be32(std::vector<uint8_t> &buf, size_t offset, uint32_t value)
{
    buf[offset] = static_cast<uint8_t>(value >> 24);
    buf[offset + 1] = static_cast<uint8_t>(value >> 16);
    buf[offset + 2] = static_cast<uint8_t>(value >> 8);
    buf[offset + 3] = static_cast<uint8_t>(value);
}

// Physical addresses that the ROM below writes to.
constexpr uint32_t kFrameCounter = 0x200100;
constexpr uint32_t kNanEqualsItself = 0x200104;

// Generates a ROM that polls the first controller once per VI. Before every poll, it increments a counter and stores
// whether C.EQ.S says that a NaN equals itself, which only the legacy dynarec does.
std::filesystem::path create_polling_rom(const std::filesystem::path &dir)
{
    // $s7 is the counter, $f4 is a NaN, and the PIF RAM gets copied from and to 0x200000 (at $s3) with SI DMAs.
    constexpr uint32_t code[] = {
        // clang-format off
        0x3C082400, 0x40886000, 0x3C087FC0, 0x44882000, 0x3C11A480, 0x3C12A430, 0x3C13A020, 0x3C141FC0,
        0x369407C0, 0x3C16A440, 0x24083202, 0xAEC80000, 0x24080002, 0xAEC8000C, 0x2408020D, 0xAEC80018,
        0x24170000, 0x26F70001, 0xAE770100, 0x46042032, 0x00000000, 0x24090001, 0x45010002, 0x00000000,
        0x24090000, 0xAE690104, 0x3C08FF01, 0x35080401, 0xAE680000, 0x2408FFFF, 0xAE680004, 0x3C08FE00,
        0xAE680008, 0x2409000C, 0x02695021, 0xAD400000, 0x25290004, 0x240B003C, 0x152BFFFB, 0x00000000,
        0x24080001, 0xAE68003C, 0x3C080020, 0xAE280000, 0xAE340010, 0x8E480008, 0x31080002, 0x1100FFFD,
        0x00000000, 0xAE200018, 0x3C080020, 0xAE280000, 0xAE340004, 0x8E480008, 0x31080002, 0x1100FFFD,
        0x00000000, 0xAE200018, 0x8E480008, 0x31080008, 0x1100FFFD, 0x00000000, 0xAEC00010, 0x1000FFD1,
        0x00000000,
        // clang-format on
    };
    std::vector<uint8_t> rom(0x10000, 0);
    write_be32(rom, 0, 0x80371240);
    constexpr const char kName[] = "CONTROLLER POLLS";
    std::memcpy(rom.data() + 0x20, kName, sizeof(kName) - 1);
    rom[0x3E] = 'E';
    for (size_t i = 0; i < std::size(code); ++i) write_be32(rom, 0x40 + i * 4, code[i]);

    const auto path = dir / "controller_polls.z64";
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(rom.data()), rom.size());
    return path;
}

// Generates a minimal big-endian .z64 ROM whose code runs directly from SP_DMEM at 0xA4000040.
// It verifies ISViewer 32-bit readback, exercises SB/SH/SW/SD writes, flushes output, and spins.
std::filesystem::path create_isviewer_smoke_rom(const std::filesystem::path &dir)
{
    std::vector<uint8_t> rom(0x10000, 0);
    // Standard big-endian .z64 PI header.
    rom[0] = 0x80;
    rom[1] = 0x37;
    rom[2] = 0x12;
    rom[3] = 0x40;
    constexpr const char kName[] = "ISVIEWER SMOKE";
    std::memcpy(rom.data() + 0x20, kName, sizeof(kName) - 1);
    rom[0x3E] = 'E';

    std::vector<uint32_t> code;
    constexpr uint32_t kBasePC = 0xA4000040u;

    code.push_back(lui(kT0, 0xB3FF));

    // Write magic "IS64" to 0xB3FF0000 and read it back via LW.
    code.push_back(lui(kT1, 0x4953));
    code.push_back(ori(kT1, kT1, 0x3634));
    code.push_back(sw(kT1, 0x00, kT0));
    code.push_back(lw(kT2, 0x00, kT0));

    const size_t bne_idx = code.size();
    code.push_back(0); // Patched to jump to fail label on mismatch.
    code.push_back(nop());

    // SB: "OK" at +0x20, +0x21
    code.push_back(ori(kT3, kZero, 'O'));
    code.push_back(sb(kT3, 0x20, kT0));
    code.push_back(ori(kT3, kZero, 'K'));
    code.push_back(sb(kT3, 0x21, kT0));

    // SH: "SH" at +0x22
    code.push_back(ori(kT3, kZero, 0x5348));
    code.push_back(sh(kT3, 0x22, kT0));

    // SW: "SW34" at +0x24
    code.push_back(lui(kT3, 0x5357));
    code.push_back(ori(kT3, kT3, 0x3334));
    code.push_back(sw(kT3, 0x24, kT0));

    // SD: "SD5678!\n" at +0x28
    code.push_back(lui(kT4, 0x5344));
    code.push_back(ori(kT4, kT4, 0x3536));
    code.push_back(dsll32(kT4, kT4, 0));
    code.push_back(lui(kT5, 0x3738));
    code.push_back(ori(kT5, kT5, 0x210A));
    code.push_back(or_r(kT4, kT4, kT5));
    code.push_back(sd(kT4, 0x28, kT0));

    // Flush 16 bytes from 0xB3FF0020..0xB3FF002F.
    code.push_back(ori(kT3, kZero, 16));
    code.push_back(sw(kT3, 0x14, kT0));

    const size_t spin_idx = code.size();
    code.push_back(j_abs(kBasePC + static_cast<uint32_t>(spin_idx * 4)));
    code.push_back(nop());

    const size_t fail_idx = code.size();
    code[bne_idx] = bne(kT1, kT2, static_cast<int16_t>(fail_idx - (bne_idx + 1)));

    // Fail path: write "FAIL\n" and flush.
    code.push_back(lui(kT3, 0x4641));
    code.push_back(ori(kT3, kT3, 0x494C));
    code.push_back(sw(kT3, 0x20, kT0));
    code.push_back(ori(kT3, kZero, '\n'));
    code.push_back(sb(kT3, 0x24, kT0));
    code.push_back(ori(kT3, kZero, 5));
    code.push_back(sw(kT3, 0x14, kT0));
    code.push_back(j_abs(kBasePC + static_cast<uint32_t>(spin_idx * 4)));
    code.push_back(nop());

    for (size_t i = 0; i < code.size(); ++i)
    {
        write_be32(rom, 0x40 + i * 4, code[i]);
    }

    const auto rom_path = dir / "isviewer_smoke.z64";
    std::ofstream out(rom_path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(rom.data()), static_cast<std::streamsize>(rom.size()));
    return rom_path;
}

// Generates a ROM whose boot code prints a character, overwrites the instruction that loads it and jumps back.
std::filesystem::path create_self_modifying_rom(const std::filesystem::path &dir)
{
    constexpr uint32_t boot_pc = 0xA4000040u;
    constexpr size_t loop_index = 5;
    constexpr uint32_t loop_pc = boot_pc + loop_index * 4;
    const std::vector<uint32_t> code = {
        lui(kT0, 0xB3FF),
        lui(kT1, loop_pc >> 16),
        ori(kT1, kT1, loop_pc & 0xFFFF),
        lui(kT2, ori(kT3, kZero, 'B') >> 16),
        ori(kT5, kZero, 1),
        // loop:
        ori(kT3, kZero, 'A'),
        sb(kT3, 0x20, kT0),
        sw(kT5, 0x14, kT0),
        ori(kT4, kT2, 'B'),
        sw(kT4, 0, kT1),
        jr(kT1),
        nop(),
    };

    std::vector<uint8_t> rom(0x10000, 0);
    write_be32(rom, 0, 0x80371240);
    rom[0x3E] = 'E';
    for (size_t i = 0; i < code.size(); ++i) write_be32(rom, 0x40 + i * 4, code[i]);

    const auto rom_path = dir / "self_modifying.z64";
    std::ofstream out(rom_path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(rom.data()), static_cast<std::streamsize>(rom.size()));
    return rom_path;
}

// Generates a ROM that loads data from an odd address and prints it between the cart address register's lowest bytes
// before and after the DMA.
std::filesystem::path create_odd_dma_rom(const std::filesystem::path &dir, bool doubleword_write)
{
    constexpr uint16_t data_offset = 0x1031;
    constexpr std::string_view data = "MIO0DATA";

    std::vector<uint32_t> code = {
        lui(kT0, 0xB3FF),
        lui(kT1, 0xA460),
        lui(kT2, 0x0010),
        lui(kT3, 0x1000),
        ori(kT3, kT3, data_offset),
    };
    if (doubleword_write)
    {
        code.insert(code.end(), {dsll32(kT2, kT2, 0), or_r(kT3, kT2, kT3), sd(kT3, 0x0, kT1)});
    }
    else
    {
        code.insert(code.end(), {sw(kT2, 0x0, kT1), sw(kT3, 0x4, kT1)});
    }
    const std::vector<uint32_t> load_and_print = {
        lw(kT4, 0x4, kT1),
        sb(kT4, 0x20, kT0),
        ori(kT4, kZero, 0xF),
        sw(kT4, 0xC, kT1),
        // Wait until the DMA has finished.
        lw(kT4, 0x10, kT1),
        andi(kT4, kT4, 3),
        bne(kT4, kZero, -3),
        nop(),
        lui(kT2, 0xA010),
        lw(kT4, 0x0, kT2),
        sw(kT4, 0x24, kT0),
        lw(kT4, 0x4, kT2),
        sw(kT4, 0x28, kT0),
        lw(kT4, 0x4, kT1),
        sb(kT4, 0x2C, kT0),
        ori(kT4, kZero, 13),
        sw(kT4, 0x14, kT0),
        beq(kZero, kZero, -1),
        nop(),
    };
    code.insert(code.end(), load_and_print.begin(), load_and_print.end());

    std::vector<uint8_t> rom(0x10000, 0);
    write_be32(rom, 0, 0x80371240);
    rom[0x3E] = 'E';
    for (size_t i = 0; i < code.size(); ++i) write_be32(rom, 0x40 + i * 4, code[i]);
    std::ranges::copy(data, rom.begin() + data_offset);

    const auto rom_path = dir / "odd_dma.z64";
    std::ofstream out(rom_path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(rom.data()), static_cast<std::streamsize>(rom.size()));
    return rom_path;
}

std::optional<std::string> get_env_var(const char *name)
{
#if defined(_WIN32)
    char *value = nullptr;
    size_t len = 0;
    if (_dupenv_s(&value, &len, name) != 0 || value == nullptr)
    {
        return std::nullopt;
    }
    std::string result(value);
    std::free(value);
    return result;
#else
    if (const char *value = std::getenv(name); value != nullptr)
    {
        return std::string(value);
    }
    return std::nullopt;
#endif
}

constexpr std::string_view nemu64_end_marker = "Finished in ";

std::optional<std::pair<int64_t, int64_t>> parse_nemu64_summary(std::string_view output)
{
    // Failed <failed> of <total> tests (<rate>% success rate)
    size_t pos = output.rfind(nemu64_end_marker);
    if (pos == std::string_view::npos)
    {
        return std::nullopt;
    }
    const auto parse_after = [output, &pos](std::string_view key) -> std::optional<int64_t> {
        pos = output.find(key, pos);
        if (pos == std::string_view::npos)
        {
            return std::nullopt;
        }
        int64_t value = 0;
        const char *begin = output.data() + pos + key.size();
        const auto [ptr, ec] = std::from_chars(begin, output.data() + output.size(), value);
        return ec == std::errc{} ? std::optional(value) : std::nullopt;
    };

    const auto failed = parse_after("Failed ");
    const auto tests = parse_after(" of ");
    if (!tests || !failed)
    {
        return std::nullopt;
    }
    return std::make_pair(*tests, *failed);
}

constexpr std::string_view accu64_end_marker = "ACCU64/1 END ";

struct Accu64Summary
{
    int64_t passed{};
    int64_t failed{};
    int64_t skipped{};
};

// Whether Accu64 expects a test to be skipped for this reason, e.g. because it has to be started manually. It counts
// all other skipped tests as failed (cf.
// https://github.com/rcombs/Accu64/blob/e2cf56c515656a7aaecc8fea3cf9676f2fbed110/src/report.c#L280-L305).
bool is_accu64_skip_expected(uint32_t reason)
{
    switch (reason)
    {
    case 0x00020000: // Fast mode
    case 0x00040000: // Cold restart
    case 0x00080000: // Targeted
    case 0x00100000: // On demand
    case 0x00200000: // Expansion
    case 0x01000000: // Boot fixture
    case 0x02000000: // No EEPROM
    case 0x08000000: // Runtime config
    case 0x10000000: // TV region
        return true;
    default:
        reason &= ~0xFu;
        return reason == 0x400 || reason == 0x800; // Controller
    }
}

// Counts the results like Accu64 does in its own summary, which it only shows on the screen.
std::optional<Accu64Summary> parse_accu64_results(std::string_view output)
{
    // ACCU64/1 BEGIN <run> <number of tests>
    // ACCU64/1 <id> <result> <value> <lower> <upper> [<offset> <outside>] <name>
    // ACCU64/1 END <run>
    const size_t begin = output.rfind("ACCU64/1 BEGIN ");
    if (begin == std::string_view::npos) return std::nullopt;

    std::istringstream lines{std::string(output.substr(begin))};
    std::string line;
    std::string word;
    int64_t test_count = 0;
    std::getline(lines, line);
    std::istringstream(line) >> word >> word >> word >> test_count;

    Accu64Summary summary;
    while (std::getline(lines, line))
    {
        std::istringstream fields(line);
        std::string id;
        std::string kind;
        std::string value;
        fields >> word >> id >> kind >> value;
        if (word != "ACCU64/1" || id.empty() || !std::ranges::all_of(id, [](char c) { return c >= '0' && c <= '9'; }))
            continue;

        if (kind == "SKIPPED")
        {
            uint32_t reason = 0;
            std::from_chars(value.data(), value.data() + value.size(), reason, 16);
            ++(is_accu64_skip_expected(reason) ? summary.skipped : summary.failed);
        }
        else if (kind.starts_with("TIMING"))
        {
            std::string outside;
            fields >> word >> word >> word >> outside;
            ++(outside == "0" || outside == "+0" ? summary.passed : summary.failed);
        }
        else
        {
            const bool passed = kind == "MATCH" || kind == "MATCH_EXPECTED" || kind == "EXPECTED" || kind == "OBSERVED";
            ++(passed ? summary.passed : summary.failed);
        }
    }
    if (test_count <= 0 || summary.passed + summary.failed + summary.skipped != test_count) return std::nullopt;
    return summary;
}

struct RunResult
{
    Core::CoreResult start_result{};
    bool matched{};
    std::string output;
};

static std::string describe_text(const Core::LocalizedText &text)
{
    std::string result = text.key;
    if (text.args.empty()) return result;

    result += '(';
    for (size_t i = 0; i < text.args.size(); ++i)
    {
        const auto &arg = text.args[i];
        if (i > 0) result += ", ";
        result += arg.nested ? describe_text(*arg.nested) : arg.value;
    }
    result += ')';
    return result;
}

struct HeadlessCoreFixture
{
    static inline HeadlessCoreFixture *s_active_fixture{};

    std::filesystem::path temp_dir;
    std::string config_dir_utf8;
    Core::CoreCfg cfg{};
    Core::CoreParams params{};
    M64RRSpec::PluginInit rsp_init{};
    bool rsp_rom_opened{};
    Core::CoreCtx *ctx{};
    Core::CoreParams *prev_core{};

    std::atomic<bool> critical_error{false};
    std::mutex output_mutex;
    std::condition_variable output_cv;
    std::string output;
    std::string logs;

    void append_log(std::string_view prefix, std::string_view msg)
    {
        constexpr size_t kMaxLogBytes = 16 * 1024;
        std::lock_guard lock(output_mutex);
        if (logs.size() >= kMaxLogBytes)
        {
            return;
        }
        logs.append(prefix).append(msg).append("\n");
    }

    static void rsp_log_trace(const char *) {}

    static void rsp_log_info(const char *msg)
    {
        if (s_active_fixture && msg) s_active_fixture->append_log("[RSP  ] ", msg);
    }

    static void rsp_log_warn(const char *msg)
    {
        if (s_active_fixture && msg) s_active_fixture->append_log("[RSPW ] ", msg);
    }

    static void rsp_log_error(const char *msg)
    {
        if (s_active_fixture && msg) s_active_fixture->append_log("[RSPE ] ", msg);
    }

    static Core::CoreSpeedMode rsp_get_effective_speed_mode()
    {
        return s_active_fixture && s_active_fixture->ctx ? s_active_fixture->ctx->vr_get_effective_speed_mode()
                                                         : Core::CoreSpeedMode::Normal;
    }

    static size_t rsp_config_path(char *data, size_t len)
    {
        if (!s_active_fixture) return 0;
        const auto &dir = s_active_fixture->config_dir_utf8;
        const size_t required = dir.size() + 1;
        if (!data) return required;
        if (len < required) return 0;
        std::memcpy(data, dir.c_str(), required);
        return required;
    }

    void close_rsp_rom()
    {
        if (!rsp_rom_opened) return;
        BuiltinTAS::TASRSP::M64RRProcessEvent(M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomClosed});
        rsp_rom_opened = false;
    }

    HeadlessCoreFixture()
    {
        // Several test processes can run at the same time, so the directory has to be unique across all of them.
        std::random_device random;
        const uint64_t id = (static_cast<uint64_t>(random()) << 32) | random();
        temp_dir = std::filesystem::temp_directory_path() / ("mupen64rr_systest_" + std::to_string(id));
        std::filesystem::create_directories(temp_dir);
        config_dir_utf8 = temp_dir.string();
        s_active_fixture = this;

        // Tests that don't run a ROM can leave these behind, which would affect the ROM.
        Core::VCR::g_state = {};
        Core::R4300::g_state.frame_advance_outstanding = 0;

        cfg = {};
        cfg.cpu_cf = 1;
        cfg.rom_cache_size = 0;
        cfg.allow_ultra_fast_forward = 1;

        params = {};
        params.cfg = &cfg;
        params.load_plugins = [] { return true; };
        params.initiate_plugins = [this] {
            rsp_init.rom = Core::R4300::g_state.rom.data;
            BuiltinTAS::TASRSP::M64RRProcessEvent(M64RRSpec::Event{.type = M64RRSpec::Event::Type::RomOpened});
            rsp_rom_opened = true;
        };
        params.log_info = [this](std::string_view msg) { append_log("[INFO] ", msg); };
        params.log_warn = [this](std::string_view msg) { append_log("[WARN] ", msg); };
        params.log_error = [this](std::string_view msg) { append_log("[ERR ] ", msg); };
        params.show_dialog = [this](const Core::LocalizedText &str, const Core::LocalizedText &title,
                                 Core::CoreMessageTone tone) {
            append_log("[DLG ] ", describe_text(title) + ": " + describe_text(str));
            if (tone == Core::CoreMessageTone::Error)
            {
                critical_error.store(true);
                output_cv.notify_all();
            }
        };
        // Continuing passes the floating point exception on to the game.
        params.show_multiple_choice_dialog = [](std::string_view, const std::vector<Core::LocalizedText> &choices,
                                                 const Core::LocalizedText &, const Core::LocalizedText &,
                                                 Core::CoreMessageTone) -> size_t { return choices.size() - 1; };
        params.get_saves_directory = [this] { return temp_dir; };
        params.get_backups_directory = [this] { return temp_dir; };
        params.get_summercart_directory = [this] { return temp_dir; };
        params.get_summercart_path = [this] { return temp_dir / "sc.vhd"; };
        params.submit_task = [](const std::function<void()> &) {};
        params.video_process_rdp_list = [] {};
        params.video_show_cfb = [] {};
        params.video_vi_status_changed = [] {};
        params.video_vi_width_changed = [] {};
        params.video_get_video_size = [](int32_t *w, int32_t *h) {
            if (w) *w = 320;
            if (h) *h = 240;
        };
        params.audio_ai_dacrate_changed = [](Core::CoreSystemType) {};
        params.audio_ai_len_changed = [] {};
        params.audio_ai_read_length = []() -> uint32_t { return 0; };
        params.audio_process_alist = [] {};
        params.input_controller_command = [](int32_t, unsigned char *) {};
        params.input_get_keys = [](int32_t, Core::CoreButtons *keys) {
            if (keys) keys->value = 0;
        };
        params.input_set_keys = [](int32_t, Core::CoreButtons) {};
        params.input_read_controller = [](int32_t, unsigned char *) {};
        params.rsp_do_rsp_cycles = BuiltinTAS::TASRSP::M64RRDoRSPCycles;

        params.callbacks = {};
        params.callbacks.isviewer_output = [this](std::string_view text) {
            std::lock_guard lock(output_mutex);
            output.append(text);
            output_cv.notify_all();
        };

        prev_core = Core::g_params;
        REQUIRE(Core::create(&params, &ctx) == Core::CoreResult::Res_Ok);

        rsp_init.rom = Core::R4300::g_state.rom.data;
        rsp_init.rdram = reinterpret_cast<uint8_t *>(ctx->rdram);
        rsp_init.dmem = reinterpret_cast<uint8_t *>(ctx->sp_dmem);
        rsp_init.imem = reinterpret_cast<uint8_t *>(ctx->sp_imem);
        rsp_init.rdram_register = ctx->rdram_register;
        rsp_init.mi_register = ctx->mi_register;
        rsp_init.pi_register = ctx->pi_register;
        rsp_init.sp_register = ctx->sp_register;
        rsp_init.rsp_register = ctx->rsp_register;
        rsp_init.si_register = ctx->si_register;
        rsp_init.vi_register = ctx->vi_register;
        rsp_init.ri_register = ctx->ri_register;
        rsp_init.ai_register = ctx->ai_register;
        rsp_init.dpc_register = ctx->dpc_register;
        rsp_init.dps_register = ctx->dps_register;
        rsp_init.rcp_counter = ctx->rcp_counter;
        rsp_init.log_trace = rsp_log_trace;
        rsp_init.log_info = rsp_log_info;
        rsp_init.log_warn = rsp_log_warn;
        rsp_init.log_error = rsp_log_error;
        rsp_init.get_effective_speed_mode = rsp_get_effective_speed_mode;
        rsp_init.config_path = rsp_config_path;
        rsp_init.apply_input = [](uint8_t, Core::CoreButtons) {};

        BuiltinTAS::TASRSP::M64RRProcessEvent(M64RRSpec::Event{
            .initiate =
                {
                    .type = M64RRSpec::Event::Type::Initiate,
                    .init = &rsp_init,
                },
        });
    }

    ~HeadlessCoreFixture()
    {
        if (ctx && Core::R4300::g_state.emu_launched)
        {
            (void)ctx->vr_close_rom(true);
        }
        close_rsp_rom();
        s_active_fixture = nullptr;
        Core::g_params = prev_core;
        std::error_code ec;
        std::filesystem::remove_all(temp_dir, ec);
    }

    RunResult run_rom_until(const std::filesystem::path &rom_path, int32_t core_type, Core::CoreSpeedMode speed_mode,
        std::string_view end_marker, bool wait_for_newline, std::chrono::milliseconds timeout,
        std::string_view progress_tag = {})
    {
        cfg.core_type = core_type;
        ctx->vr_set_speed_mode(speed_mode);
        critical_error.store(false);
        {
            std::lock_guard lock(output_mutex);
            output.clear();
            logs.clear();
        }

        // Work around core_start() not clearing tlb_lut_w between runs.
        std::memset(Core::R4300::g_state.tlb_lut_w, 0, sizeof(Core::R4300::g_state.tlb_lut_w));

        RunResult result{};
        result.start_result = ctx->vr_start_rom(rom_path);
        if (result.start_result != Core::CoreResult::Res_Ok)
        {
            return result;
        }

        {
            std::unique_lock lock(output_mutex);
            const auto finished = [this, end_marker, wait_for_newline] {
                if (critical_error.load())
                {
                    return true;
                }
                const size_t pos = output.find(end_marker);
                if (pos == std::string::npos)
                {
                    return false;
                }
                return !wait_for_newline || output.find('\n', pos) != std::string::npos;
            };
            const auto start = std::chrono::steady_clock::now();
            const auto deadline = start + timeout;
            constexpr auto report_interval = std::chrono::seconds(10);
            auto next_check = !progress_tag.empty() ? std::min(start + report_interval, deadline) : deadline;
            for (;;)
            {
                result.matched = output_cv.wait_until(lock, next_check, finished);
                if (result.matched || next_check == deadline)
                {
                    break;
                }
                const auto now = std::chrono::steady_clock::now();
                const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - start).count();
                lock.unlock();
                std::fprintf(stderr, "[%.*s] Still running after %lld seconds\n", static_cast<int>(progress_tag.size()),
                    progress_tag.data(), static_cast<long long>(elapsed));
                std::fflush(stderr);
                lock.lock();
                next_check = std::min(now + report_interval, deadline);
            }
            if (critical_error.load())
            {
                result.matched = false;
            }
            result.output = output;
        }

        if (!result.matched)
        {
            const uint32_t pc = Core::R4300::g_state.interpcore
                                    ? Core::PureInterp::g_state.address
                                    : (Core::R4300::g_state.PC ? Core::R4300::g_state.PC->addr : 0u);
            std::lock_guard lock(output_mutex);
            logs.append("[TIMEOUT] pc=").append(std::to_string(pc)).append(" (hex ");
            char buf[256];
            std::snprintf(buf, sizeof(buf), "0x%08X", pc);
            logs.append(buf);
            std::snprintf(buf, sizeof(buf),
                "), count=0x%08X, next_int=0x%08X, pi_status=0x%08X, pi_dram=0x%08X, pi_cart=0x%08X, pi_wr=0x%08X, "
                "ri_sel=0x%08X, executing=%d\n",
                Core::R4300::g_state.reg_cop0[9], Core::R4300::g_state.next_interrupt,
                Core::R4300::g_state.pi_register.read_pi_status_reg, Core::R4300::g_state.pi_register.pi_dram_addr_reg,
                Core::R4300::g_state.pi_register.pi_cart_addr_reg, Core::R4300::g_state.pi_register.pi_wr_len_reg,
                Core::R4300::g_state.ri_register.ri_select, int(Core::R4300::g_state.core_executing));
            logs.append(buf);
            std::snprintf(buf, sizeof(buf), "  cop0 status=0x%08X cause=0x%08X epc=0x%08X\n",
                Core::R4300::g_state.reg_cop0[12], Core::R4300::g_state.reg_cop0[13],
                Core::R4300::g_state.reg_cop0[14]);
            logs.append(buf);
            logs.append("  isv[0x20..0x40]: ");
            for (size_t i = 0x20; i < 0x40; ++i)
            {
                std::snprintf(buf, sizeof(buf), "%02X", Core::R4300::g_state.isviewer.memory[i]);
                logs.append(buf);
            }
            logs.append("\n");
            for (const auto *ev = Core::R4300::g_state.interrupts.queue; ev != nullptr; ev = ev->next)
            {
                std::snprintf(buf, sizeof(buf), "  ev type=%u count=0x%08X\n", ev->type, ev->count);
                logs.append(buf);
            }
        }

        (void)ctx->vr_close_rom(true);
        close_rsp_rom();
        return result;
    }
};
} // namespace

TEST_CASE_METHOD(HeadlessCoreFixture, "ISViewer smoke test across all CPU cores", "[system][isviewer]")
{
    const auto rom_path = create_isviewer_smoke_rom(temp_dir);

    for (const auto &mode : kCoreModes)
    {
        SECTION(mode.name)
        {
            const auto result = run_rom_until(
                rom_path, mode.core_type, Core::CoreSpeedMode::Normal, "\n", false, std::chrono::seconds(5));
            INFO("Core: " << mode.name);
            INFO("Output: [" << result.output << "]");
            REQUIRE(result.start_result == Core::CoreResult::Res_Ok);
            REQUIRE(result.matched);
            REQUIRE(result.output == "OKSHSW34SD5678!\n");
        }
    }
}

// Plays and records movies in a running ROM.
struct MovieFixture : HeadlessCoreFixture
{
    std::mutex tasks_mutex;
    std::vector<std::thread> tasks;
    std::atomic_int starts{};
    std::atomic_bool continue_during_poll{};
    std::filesystem::path rom_path = create_polling_rom(temp_dir);

    MovieFixture()
    {
        params.controls[0].present = 1;
        params.submit_task = [this](const std::function<void()> &task) {
            std::lock_guard lock(tasks_mutex);
            tasks.emplace_back(task);
        };
        params.callbacks.reset = [this] { ++starts; };
        // Slow enough for the movie not to end during the test.
        params.callbacks.input = [this](Core::CoreButtons *, int32_t) {
            if (continue_during_poll.exchange(false)) (void)ctx->vcr_continue_recording();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        };
        cfg.vcr_backups = 0;
        cfg.seek_savestate_interval = 0;
        ctx->vr_set_speed_mode(Core::CoreSpeedMode::UltraFastForward);
    }

    ~MovieFixture()
    {
        (void)ctx->vr_close_rom(true);
        while (true)
        {
            std::vector<std::thread> running;
            {
                std::lock_guard lock(tasks_mutex);
                running.swap(tasks);
            }
            if (running.empty()) break;
            for (auto &task : running) task.join();
        }
    }

    static bool wait_for(const std::function<bool()> &condition)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!condition())
        {
            if (std::chrono::steady_clock::now() > deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    static uint32_t read(uint32_t address) { return Core::R4300::g_state.rdram[address / 4]; }

    bool wait_for_task(Core::CoreVCRTask task, uint32_t samples)
    {
        return wait_for([&] {
            std::lock_guard lock(Core::VCR::g_mutex);
            const auto &state = Core::VCR::g_state;
            return state.task == task && !state.sync_restarting &&
                   std::cmp_greater_equal(state.current_sample, samples);
        });
    }

    bool wait_for_frames(uint32_t count)
    {
        const auto start = read(kFrameCounter);
        return wait_for([&] { return read(kFrameCounter) >= start + count; });
    }

    void set_mode(bool modern) { cfg.accuracy_mode = modern; }

    // Checks which mode the ROM is using, including its compiled code.
    void check_mode(bool modern)
    {
        CHECK(Core::R4300::get_sync_config().accurate_rdp_completion == modern);
        CHECK(Core::R4300::get_sync_config().c_eq_s_nan_accurate == modern);
        REQUIRE(wait_for_frames(2));
        CHECK(read(kNanEqualsItself) == (modern ? 0 : 1));
    }

    // Records a movie with some input, and pads it so that it doesn't end during the test.
    std::filesystem::path record(const char *name, bool modern)
    {
        set_mode(modern);
        const auto path = temp_dir / name;
        REQUIRE(ctx->vr_start_rom(rom_path) == Core::CoreResult::Res_Ok);
        REQUIRE(wait_for_frames(20));
        REQUIRE(ctx->vcr_start_record(path, Core::MOVIE_START_FROM_SNAPSHOT, "author", "description") ==
                Core::CoreResult::Res_Ok);
        REQUIRE(wait_for_task(Core::CoreVCRTask::Recording, 20));
        check_mode(modern);
        REQUIRE(ctx->vr_close_rom(true) == Core::CoreResult::Res_Ok);

        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        Core::CoreVCRMovieHeader header;
        file.read(reinterpret_cast<char *>(&header), sizeof(header));
        header.length_samples = 5000;
        file.seekp(0);
        file.write(reinterpret_cast<const char *>(&header), sizeof(header));
        file.close();
        REQUIRE(file.good());
        std::filesystem::resize_file(path, sizeof(header) + header.length_samples * sizeof(Core::CoreButtons));

        starts = 0;
        return path;
    }
};

TEST_CASE_METHOD(MovieFixture, "Movies restart the ROM if they need other sync settings", "[system][vcr]")
{
    const auto &mode = GENERATE(from_range(std::begin(kCoreModes), std::end(kCoreModes)));
    CAPTURE(mode.name);
    cfg.core_type = mode.core_type;
    const auto legacy_movie = record("legacy.m64", false);

    set_mode(true);
    REQUIRE(ctx->vr_start_rom(rom_path) == Core::CoreResult::Res_Ok);
    check_mode(true);
    REQUIRE(starts == 1);

    REQUIRE(ctx->vcr_start_playback(legacy_movie) == Core::CoreResult::Res_Ok);
    REQUIRE(wait_for_task(Core::CoreVCRTask::Playback, 5));
    CHECK(starts == 2);
    check_mode(false);

    SECTION("Stopping keeps the movie's settings, and recording from there goes back to the user's")
    {
        const auto frame = read(kFrameCounter);
        REQUIRE(ctx->vcr_stop_all() == Core::CoreResult::Res_Ok);
        check_mode(false);
        CHECK(ctx->vcr_has_sync_override());
        CHECK(starts == 2);

        REQUIRE(ctx->vcr_start_record(temp_dir / "modern.m64", Core::MOVIE_START_FROM_SNAPSHOT, "author", "") ==
                Core::CoreResult::Res_Ok);
        REQUIRE(wait_for_task(Core::CoreVCRTask::Recording, 5));
        CHECK(starts == 3);
        check_mode(true);
        CHECK(read(kFrameCounter) > frame);
        CHECK_FALSE(ctx->vcr_has_sync_override());
        CHECK(Core::VCR::g_state.hdr.extended_flags.modern);
        CHECK(Core::VCR::g_state.hdr.rerecord_count == 0);
    }

    SECTION("Resetting after stopping goes back to the user's settings")
    {
        REQUIRE(ctx->vcr_stop_all() == Core::CoreResult::Res_Ok);
        REQUIRE(ctx->vr_reset_rom(false, true) == Core::CoreResult::Res_Ok);
        check_mode(true);
        CHECK_FALSE(ctx->vcr_has_sync_override());
    }

    SECTION("Playing the same movie again doesn't restart")
    {
        REQUIRE(ctx->vcr_start_playback(legacy_movie) == Core::CoreResult::Res_Ok);
        REQUIRE(wait_for_task(Core::CoreVCRTask::Playback, 5));
        CHECK(starts == 2);
        check_mode(false);
    }

    SECTION("Continuing recording or branching restarts and stays at the same frame")
    {
        const bool branch = GENERATE(false, true);
        CAPTURE(branch);
        ctx->vr_pause_emu();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const auto sample = Core::VCR::g_state.current_sample;
        const auto frame = read(kFrameCounter);
        REQUIRE((branch ? ctx->vcr_branch_movie() : ctx->vcr_continue_recording()) == Core::CoreResult::Res_Ok);
        REQUIRE(wait_for([&] { return starts == 3; }));
        REQUIRE(wait_for_task(Core::CoreVCRTask::Recording, 0));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(ctx->vr_get_paused());
        CHECK(Core::VCR::g_state.current_sample == sample);
        CHECK(Core::VCR::g_state.inputs.size() == static_cast<size_t>(sample));
        CHECK(Core::VCR::g_state.hdr.rerecord_count == 0);
        CHECK(read(kFrameCounter) == frame);

        ctx->vr_resume_emu();
        REQUIRE(wait_for_task(Core::CoreVCRTask::Recording, sample + 5));
        check_mode(true);
        CHECK(starts == 3);
        CHECK(Core::VCR::g_state.inputs.size() == static_cast<size_t>(Core::VCR::g_state.hdr.length_samples));
    }

    SECTION("Continuing recording during a poll keeps its input")
    {
        continue_during_poll = true;
        REQUIRE(wait_for([&] { return starts == 3; }));
        REQUIRE(wait_for_task(Core::CoreVCRTask::Recording, 10));
        check_mode(true);
        std::lock_guard lock(Core::VCR::g_mutex);
        CHECK(Core::VCR::g_state.inputs.size() == static_cast<size_t>(Core::VCR::g_state.current_sample));
        CHECK(Core::VCR::g_state.hdr.length_samples == Core::VCR::g_state.inputs.size());
    }

    SECTION("Loading a savestate in read-write mode restarts once")
    {
        std::mutex state_mutex;
        std::vector<uint8_t> state;
        ctx->st_do_memory(
            {}, Core::CoreSTJob::Save,
            [&](const Core::CoreSTCallbackInfo &, const std::vector<uint8_t> &buffer) {
                std::lock_guard lock(state_mutex);
                state = buffer;
            },
            true);
        REQUIRE(wait_for([&] {
            std::lock_guard lock(state_mutex);
            return !state.empty();
        }));
        cfg.vcr_readonly = 0;
        for (int i = 0; i < 2; ++i)
        {
            ctx->st_do_memory(state, Core::CoreSTJob::Load, {}, true);
            REQUIRE(wait_for([&] { return starts == 3; }));
            REQUIRE(wait_for_task(Core::CoreVCRTask::Recording, 5));
            check_mode(true);
        }
        CHECK(starts == 3);
        CHECK(Core::VCR::g_state.hdr.rerecord_count == 2);
    }

    SECTION("Closing the ROM during a restart doesn't affect the next one")
    {
        // Continuing to record replaces the movie.
        const auto copy = temp_dir / "copy";
        std::filesystem::copy_file(legacy_movie, copy);
        REQUIRE(ctx->vcr_continue_recording() == Core::CoreResult::Res_Ok);
        wait_for([&] { return Core::VCR::g_state.sync_restarting || starts == 3; });
        (void)ctx->vr_close_rom(true);
        REQUIRE(wait_for([&] { return !Core::R4300::g_state.emu_launched; }));
        CHECK(Core::VCR::get_task() == Core::CoreVCRTask::Idle);
        REQUIRE(ctx->vr_start_rom(rom_path) == Core::CoreResult::Res_Ok);
        check_mode(true);
        std::filesystem::copy_file(copy, legacy_movie, std::filesystem::copy_options::overwrite_existing);
        REQUIRE(ctx->vcr_start_playback(legacy_movie) == Core::CoreResult::Res_Ok);
        REQUIRE(wait_for_task(Core::CoreVCRTask::Playback, 5));
        check_mode(false);
    }

    CHECK_FALSE(critical_error);
}

TEST_CASE_METHOD(HeadlessCoreFixture, "Boot code can overwrite itself", "[system]")
{
    const auto rom_path = create_self_modifying_rom(temp_dir);

    for (const auto &mode : kCoreModes)
    {
        SECTION(mode.name)
        {
            const auto result = run_rom_until(
                rom_path, mode.core_type, Core::CoreSpeedMode::Normal, "AB", false, std::chrono::seconds(5));
            REQUIRE(result.start_result == Core::CoreResult::Res_Ok);
            CHECK(result.matched);
        }
    }
}

TEST_CASE_METHOD(HeadlessCoreFixture, "PI DMAs load data from odd ROM addresses", "[system][dma]")
{
    const bool doubleword_write = GENERATE(false, true);
    const auto rom_path = create_odd_dma_rom(temp_dir, doubleword_write);

    for (const auto &mode : kCoreModes)
    {
        DYNAMIC_SECTION(mode.name << (doubleword_write ? " with SD" : " with SW"))
        {
            const auto result = run_rom_until(
                rom_path, mode.core_type, Core::CoreSpeedMode::Normal, "@", false, std::chrono::seconds(5));
            REQUIRE(result.start_result == Core::CoreResult::Res_Ok);
            // The register itself never shows the lowest bit: 0x30 before the DMA, and 0x40 after it.
            CHECK(result.output == std::string("0\0\0\0MIO0DATA@", 13));
        }
    }
}

static std::chrono::seconds get_timeout(const char *env_name, std::chrono::seconds default_timeout)
{
    const auto value = get_env_var(env_name);
    if (!value) return default_timeout;

    int64_t seconds = 0;
    const auto [ptr, ec] = std::from_chars(value->data(), value->data() + value->size(), seconds);
    return ec == std::errc{} && seconds > 0 ? std::chrono::seconds(seconds) : default_timeout;
}

static void run_nemu64_suite(HeadlessCoreFixture &fixture, const SuiteConfiguration &configuration)
{
    std::string rom_path_str = get_env_var("MUPEN64RR_NEMU64_TEST_ROM").value_or("");
#if defined(MUPEN64RR_NEMU64_TEST_ROM)
    if (rom_path_str.empty()) rom_path_str = MUPEN64RR_NEMU64_TEST_ROM;
#endif
    if (rom_path_str.empty())
    {
        SKIP("Set MUPEN64RR_NEMU64_TEST_ROM (CMake option or env var) to run nemu64-test");
    }

    const std::filesystem::path rom_path(rom_path_str);
    REQUIRE(std::filesystem::exists(rom_path));

    const auto timeout = get_timeout("MUPEN64RR_NEMU64_TEST_TIMEOUT_SECONDS", std::chrono::seconds(60));
    configuration.apply_settings(fixture.cfg);

    const auto name = configuration.name();
    std::fprintf(stderr, "[nemu64-test] Running %s\n", name.c_str());
    std::fflush(stderr);
    const auto result = fixture.run_rom_until(rom_path, configuration.core.core_type,
        Core::CoreSpeedMode::UltraFastForward, nemu64_end_marker, true, timeout, "nemu64-test");
    INFO("Configuration: " << name);
    INFO("Output:\n" << result.output);
    INFO("Logs:\n" << fixture.logs);
    REQUIRE(result.start_result == Core::CoreResult::Res_Ok);
    REQUIRE(result.matched);

    const auto summary = parse_nemu64_summary(result.output);
    REQUIRE(summary.has_value());
    std::fprintf(stderr, "[nemu64-test] %s finished with %lld tests and %lld failures\n", name.c_str(),
        static_cast<long long>(summary->first), static_cast<long long>(summary->second));
    std::fflush(stderr);
    CHECK(summary->first > 0);
    CHECK(summary->second == 0);
}

static void run_accu64_suite(HeadlessCoreFixture &fixture, const SuiteConfiguration &configuration)
{
    std::string rom_path_str = get_env_var("MUPEN64RR_ACCU64_TEST_ROM").value_or("");
#if defined(MUPEN64RR_ACCU64_TEST_ROM)
    if (rom_path_str.empty()) rom_path_str = MUPEN64RR_ACCU64_TEST_ROM;
#endif
    if (rom_path_str.empty())
    {
        SKIP("Set MUPEN64RR_ACCU64_TEST_ROM (CMake option or env var) to run Accu64");
    }

    const std::filesystem::path rom_path(rom_path_str);
    REQUIRE(std::filesystem::exists(rom_path));

    const auto timeout = get_timeout("MUPEN64RR_ACCU64_TEST_TIMEOUT_SECONDS", std::chrono::seconds(180));
    configuration.apply_settings(fixture.cfg);

    const auto name = configuration.name();
    std::fprintf(stderr, "[accu64] Running %s\n", name.c_str());
    std::fflush(stderr);
    const auto result = fixture.run_rom_until(rom_path, configuration.core.core_type,
        Core::CoreSpeedMode::UltraFastForward, accu64_end_marker, true, timeout, "accu64");
    INFO("Configuration: " << name);
    INFO("Output:\n" << result.output);
    INFO("Logs:\n" << fixture.logs);
    REQUIRE(result.start_result == Core::CoreResult::Res_Ok);
    REQUIRE(result.matched);

    const auto summary = parse_accu64_results(result.output);
    REQUIRE(summary.has_value());
    std::fprintf(stderr, "[accu64] %s finished with %lld passed, %lld failed and %lld skipped tests\n", name.c_str(),
        static_cast<long long>(summary->passed), static_cast<long long>(summary->failed),
        static_cast<long long>(summary->skipped));
    std::fflush(stderr);
    CHECK(summary->passed > 0);
    CHECK(summary->failed == 0);
}

namespace
{
using SuiteFunction = void (*)(HeadlessCoreFixture &, const SuiteConfiguration &);

class SuiteInvoker : public Catch::ITestInvoker
{
  public:
    SuiteInvoker(SuiteFunction function, const SuiteConfiguration &configuration)
        : m_function(function), m_configuration(configuration)
    {
    }

    void invoke() const override
    {
        HeadlessCoreFixture fixture;
        m_function(fixture, m_configuration);
    }

  private:
    SuiteFunction m_function;
    SuiteConfiguration m_configuration;
};

// Registers a test case for every configuration, so that they can run in parallel processes.
bool register_suite(const std::string &name, const std::string &tags, SuiteFunction function)
{
    for (const auto &core : kCoreModes)
    {
        for (uint32_t settings = 0; settings < kSyncSettingCombinations; ++settings)
        {
            const SuiteConfiguration configuration{core, settings};
            const auto test_name = name + " suite: " + configuration.name();
            REGISTER_TEST_CASE(Catch::Detail::make_unique<SuiteInvoker>(function, configuration), test_name, tags);
        }
    }
    return true;
}

[[maybe_unused]] const bool nemu64_registered =
    register_suite("nemu64-test", "[system][nemu64-test]", run_nemu64_suite);
[[maybe_unused]] const bool accu64_registered = register_suite("accu64", "[system][accu64]", run_accu64_suite);
} // namespace
