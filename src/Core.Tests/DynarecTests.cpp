/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifdef MUPEN64RR_ENABLE_DYNAREC

#include "Common.hpp"
#include "Core/API.hpp"
#include "Core/Types.hpp"

#include <Core/Core.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Memory/TLB.hpp>
#include <Core/R4300/BlockCache.hpp>
#include <Core/R4300/Dynarec.hpp>
#include <Core/R4300/Dynarec/CodeCache.hpp>
#include <Core/R4300/Dynarec/Codegen.hpp>
#include <Core/R4300/Interrupt.hpp>
#include <Core/R4300/Interpreter/PureInterp.hpp>
#include <Core/R4300/Macros.hpp>
#include <Core/R4300/Precomp.hpp>
#include <Core/R4300/R4300.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <functional>
#include <random>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
// Minimal MIPS R4300 instruction encoders for isolated dynarec verification.
constexpr uint32_t mips_r(uint8_t op, uint8_t rs, uint8_t rt, uint8_t rd, uint8_t sa, uint8_t fn)
{
    return (uint32_t(op) << 26) | (uint32_t(rs) << 21) | (uint32_t(rt) << 16) | (uint32_t(rd) << 11) |
           (uint32_t(sa) << 6) | uint32_t(fn);
}

constexpr uint32_t mips_i(uint8_t op, uint8_t rs, uint8_t rt, int16_t imm)
{
    return (uint32_t(op) << 26) | (uint32_t(rs) << 21) | (uint32_t(rt) << 16) | uint16_t(imm);
}

constexpr uint32_t mips_j(uint8_t op, uint32_t target)
{
    return (uint32_t(op) << 26) | ((target >> 2) & 0x03FFFFFFu);
}

constexpr uint32_t mips_fp(uint8_t fmt, uint8_t ft, uint8_t fs, uint8_t fd, uint8_t fn)
{
    return (17u << 26) | (uint32_t(fmt) << 21) | (uint32_t(ft) << 16) | (uint32_t(fs) << 11) | (uint32_t(fd) << 6) |
           uint32_t(fn);
}

constexpr uint32_t NOP()
{
    return 0;
}
constexpr uint32_t SLL(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x00);
}
constexpr uint32_t SRL(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x02);
}
constexpr uint32_t SRA(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x03);
}
constexpr uint32_t SLLV(uint8_t rd, uint8_t rt, uint8_t rs)
{
    return mips_r(0, rs, rt, rd, 0, 0x04);
}
constexpr uint32_t JR(uint8_t rs)
{
    return mips_r(0, rs, 0, 0, 0, 0x08);
}
constexpr uint32_t J(uint32_t target)
{
    return (0x02u << 26) | ((target >> 2) & 0x03FFFFFF);
}
constexpr uint32_t JALR(uint8_t rd, uint8_t rs)
{
    return mips_r(0, rs, 0, rd, 0, 0x09);
}
constexpr uint32_t MFHI(uint8_t rd)
{
    return mips_r(0, 0, 0, rd, 0, 0x10);
}
constexpr uint32_t MFLO(uint8_t rd)
{
    return mips_r(0, 0, 0, rd, 0, 0x12);
}
constexpr uint32_t MTHI(uint8_t rs)
{
    return mips_r(0, rs, 0, 0, 0, 0x11);
}
constexpr uint32_t MTLO(uint8_t rs)
{
    return mips_r(0, rs, 0, 0, 0, 0x13);
}
constexpr uint32_t MULT(uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, 0, 0, 0x18);
}
constexpr uint32_t ADD(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x20);
}
constexpr uint32_t ADDU(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x21);
}
constexpr uint32_t SUBU(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x23);
}
constexpr uint32_t AND(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x24);
}
constexpr uint32_t OR(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x25);
}
constexpr uint32_t XOR(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x26);
}
constexpr uint32_t NOR(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x27);
}
constexpr uint32_t SLT(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x2A);
}
constexpr uint32_t SLTU(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x2B);
}
constexpr uint32_t DADDU(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x2D);
}
constexpr uint32_t DSUBU(uint8_t rd, uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, rd, 0, 0x2F);
}
constexpr uint32_t DSLL(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x38);
}
constexpr uint32_t DSRL(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x3A);
}
constexpr uint32_t DSRA(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x3B);
}
constexpr uint32_t DSLL32(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x3C);
}
constexpr uint32_t DSRL32(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x3E);
}
constexpr uint32_t DSRA32(uint8_t rd, uint8_t rt, uint8_t sa)
{
    return mips_r(0, 0, rt, rd, sa, 0x3F);
}

constexpr uint32_t BLTZ(uint8_t rs, int16_t off)
{
    return mips_i(0x01, rs, 0x00, off);
}
constexpr uint32_t BGEZ(uint8_t rs, int16_t off)
{
    return mips_i(0x01, rs, 0x01, off);
}
constexpr uint32_t BLTZL(uint8_t rs, int16_t off)
{
    return mips_i(0x01, rs, 0x02, off);
}
constexpr uint32_t BGEZL(uint8_t rs, int16_t off)
{
    return mips_i(0x01, rs, 0x03, off);
}
constexpr uint32_t BLTZAL(uint8_t rs, int16_t off)
{
    return mips_i(0x01, rs, 0x10, off);
}
constexpr uint32_t BGEZAL(uint8_t rs, int16_t off)
{
    return mips_i(0x01, rs, 0x11, off);
}

constexpr uint32_t J_OP(uint32_t target)
{
    return mips_j(0x02, target);
}
constexpr uint32_t JAL_OP(uint32_t target)
{
    return mips_j(0x03, target);
}
constexpr uint32_t BEQ(uint8_t rs, uint8_t rt, int16_t off)
{
    return mips_i(0x04, rs, rt, off);
}
constexpr uint32_t BNE(uint8_t rs, uint8_t rt, int16_t off)
{
    return mips_i(0x05, rs, rt, off);
}
constexpr uint32_t BLEZ(uint8_t rs, int16_t off)
{
    return mips_i(0x06, rs, 0, off);
}
constexpr uint32_t BGTZ(uint8_t rs, int16_t off)
{
    return mips_i(0x07, rs, 0, off);
}
constexpr uint32_t ADDIU(uint8_t rt, uint8_t rs, int16_t imm)
{
    return mips_i(0x09, rs, rt, imm);
}
constexpr uint32_t SLTI(uint8_t rt, uint8_t rs, int16_t imm)
{
    return mips_i(0x0A, rs, rt, imm);
}
constexpr uint32_t SLTIU(uint8_t rt, uint8_t rs, int16_t imm)
{
    return mips_i(0x0B, rs, rt, imm);
}
constexpr uint32_t ANDI(uint8_t rt, uint8_t rs, uint16_t imm)
{
    return mips_i(0x0C, rs, rt, int16_t(imm));
}
constexpr uint32_t ORI(uint8_t rt, uint8_t rs, uint16_t imm)
{
    return mips_i(0x0D, rs, rt, int16_t(imm));
}
constexpr uint32_t XORI(uint8_t rt, uint8_t rs, uint16_t imm)
{
    return mips_i(0x0E, rs, rt, int16_t(imm));
}
constexpr uint32_t LUI(uint8_t rt, uint16_t imm)
{
    return mips_i(0x0F, 0, rt, int16_t(imm));
}
constexpr uint32_t BEQL(uint8_t rs, uint8_t rt, int16_t off)
{
    return mips_i(0x14, rs, rt, off);
}
constexpr uint32_t BNEL(uint8_t rs, uint8_t rt, int16_t off)
{
    return mips_i(0x15, rs, rt, off);
}
constexpr uint32_t DADDIU(uint8_t rt, uint8_t rs, int16_t imm)
{
    return mips_i(0x19, rs, rt, imm);
}

constexpr uint32_t LB(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x20, base, rt, off);
}
constexpr uint32_t LH(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x21, base, rt, off);
}
constexpr uint32_t LW(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x23, base, rt, off);
}
constexpr uint32_t LBU(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x24, base, rt, off);
}
constexpr uint32_t LHU(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x25, base, rt, off);
}
constexpr uint32_t LWU(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x27, base, rt, off);
}
constexpr uint32_t SB(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x28, base, rt, off);
}
constexpr uint32_t SH(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x29, base, rt, off);
}
constexpr uint32_t SW(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x2B, base, rt, off);
}
constexpr uint32_t LWC1(uint8_t ft, int16_t off, uint8_t base)
{
    return mips_i(0x31, base, ft, off);
}
constexpr uint32_t LDC1(uint8_t ft, int16_t off, uint8_t base)
{
    return mips_i(0x35, base, ft, off);
}
constexpr uint32_t LD(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x37, base, rt, off);
}
constexpr uint32_t SWC1(uint8_t ft, int16_t off, uint8_t base)
{
    return mips_i(0x39, base, ft, off);
}
constexpr uint32_t SDC1(uint8_t ft, int16_t off, uint8_t base)
{
    return mips_i(0x3D, base, ft, off);
}
constexpr uint32_t SD(uint8_t rt, int16_t off, uint8_t base)
{
    return mips_i(0x3F, base, rt, off);
}

// COP1 instructions
constexpr uint32_t MFC1(uint8_t rt, uint8_t fs)
{
    return mips_fp(0x00, rt, fs, 0, 0x00);
}
constexpr uint32_t DMFC1(uint8_t rt, uint8_t fs)
{
    return mips_fp(0x01, rt, fs, 0, 0x00);
}
constexpr uint32_t CFC1(uint8_t rt, uint8_t fs)
{
    return mips_fp(0x02, rt, fs, 0, 0x00);
}
constexpr uint32_t MTC1(uint8_t rt, uint8_t fs)
{
    return mips_fp(0x04, rt, fs, 0, 0x00);
}
constexpr uint32_t DMTC1(uint8_t rt, uint8_t fs)
{
    return mips_fp(0x05, rt, fs, 0, 0x00);
}
constexpr uint32_t CTC1(uint8_t rt, uint8_t fs)
{
    return mips_fp(0x06, rt, fs, 0, 0x00);
}
constexpr uint32_t BC1F(int16_t off)
{
    return mips_i(0x11, 0x08, 0x00, off);
}
constexpr uint32_t BC1T(int16_t off)
{
    return mips_i(0x11, 0x08, 0x01, off);
}
constexpr uint32_t BC1FL(int16_t off)
{
    return mips_i(0x11, 0x08, 0x02, off);
}
constexpr uint32_t BC1TL(int16_t off)
{
    return mips_i(0x11, 0x08, 0x03, off);
}

constexpr uint8_t FMT_S = 16;
constexpr uint8_t FMT_D = 17;
constexpr uint8_t FMT_W = 20;
constexpr uint8_t FMT_L = 21;

constexpr uint32_t FP_ADD(uint8_t fmt, uint8_t fd, uint8_t fs, uint8_t ft)
{
    return mips_fp(fmt, ft, fs, fd, 0x00);
}
constexpr uint32_t FP_SUB(uint8_t fmt, uint8_t fd, uint8_t fs, uint8_t ft)
{
    return mips_fp(fmt, ft, fs, fd, 0x01);
}
constexpr uint32_t FP_MUL(uint8_t fmt, uint8_t fd, uint8_t fs, uint8_t ft)
{
    return mips_fp(fmt, ft, fs, fd, 0x02);
}
constexpr uint32_t FP_DIV(uint8_t fmt, uint8_t fd, uint8_t fs, uint8_t ft)
{
    return mips_fp(fmt, ft, fs, fd, 0x03);
}
constexpr uint32_t FP_SQRT(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x04);
}
constexpr uint32_t FP_ABS(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x05);
}
constexpr uint32_t FP_MOV(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x06);
}
constexpr uint32_t FP_NEG(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x07);
}
constexpr uint32_t FP_ROUND_L(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x08);
}
constexpr uint32_t FP_TRUNC_L(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x09);
}
constexpr uint32_t FP_CEIL_L(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x0A);
}
constexpr uint32_t FP_FLOOR_L(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x0B);
}
constexpr uint32_t FP_ROUND_W(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x0C);
}
constexpr uint32_t FP_TRUNC_W(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x0D);
}
constexpr uint32_t FP_CEIL_W(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x0E);
}
constexpr uint32_t FP_FLOOR_W(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x0F);
}
constexpr uint32_t FP_CVT_S(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x20);
}
constexpr uint32_t FP_CVT_D(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x21);
}
constexpr uint32_t FP_CVT_W(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x24);
}
constexpr uint32_t FP_CVT_L(uint8_t fmt, uint8_t fd, uint8_t fs)
{
    return mips_fp(fmt, 0, fs, fd, 0x25);
}
constexpr uint32_t FP_CMP(uint8_t fmt, uint8_t fs, uint8_t ft, uint8_t cond)
{
    return mips_fp(fmt, ft, fs, 0, uint8_t(0x30 | cond));
}

constexpr uint32_t kEntryAddr = 0x80001000u;
constexpr uint32_t kHaltPage = 0xBF00u;

struct CpuSnapshot
{
    std::array<int64_t, 32> reg{};
    int64_t hi{};
    int64_t lo{};
    std::array<int64_t, 32> fpr64{};
    int32_t fcr31{};
    uint32_t count{};
    std::vector<uint32_t> rdram_slice;
    std::vector<unsigned char> code_from_capture{};
    int32_t wrapper_body_offset{};
};

struct ProgramPlacement
{
    uint32_t addr;
    std::vector<uint32_t> words;
};

enum class ExecEngine
{
    PureInterp,
    CachedInterp,
    Dynarec,
};

// Gets the newest code that has been compiled for an instruction.
const Core::Dynarec::CodeFragment &fragment_at(const Core::R4300::precomp_block &block, uint32_t index)
{
    for (auto it = block.ranges.rbegin(); it != block.ranges.rend(); ++it)
    {
        if (static_cast<int32_t>(index) < it->start || static_cast<int32_t>(index) >= it->slot_end()) continue;
        REQUIRE(it->fragment);
        return *it->fragment;
    }
    FAIL("No code for instruction " << index);
    std::abort();
}

uint32_t entry_offset(const Core::Dynarec::CodeFragment &fragment, uint32_t index)
{
    return fragment.entry_points.at(index - static_cast<uint32_t>(fragment.start));
}

// Finds the code of an instruction, skipping the wrapper that loads its registers if there's one. Wrappers end with a
// jump back to that code, and are followed by either the next one or the end of the code.
uint32_t find_body(const Core::Dynarec::CodeFragment &fragment, uint32_t index)
{
    constexpr uint32_t jump_size = 5;
    const uint32_t entry = entry_offset(fragment, index);
    uint32_t end = fragment.size;
    for (const uint32_t other : fragment.entry_points)
        if (other > entry) end = std::min(end, other);
    if (end < entry + jump_size || fragment.code[end - jump_size] != 0xE9) return entry;
    int32_t displacement;
    std::memcpy(&displacement, fragment.code + end - sizeof(displacement), sizeof(displacement));
    const auto target = end + static_cast<uint32_t>(displacement);
    return target < entry ? target : entry;
}

// Shrinks the code cache, so that code keeps expiring.
struct ScopedCodeCache
{
    explicit ScopedCodeCache(size_t size) { Core::Dynarec::reset_code_cache(size); }
    ~ScopedCodeCache() { Core::Dynarec::reset_code_cache(); }

    ScopedCodeCache(const ScopedCodeCache &) = delete;
    ScopedCodeCache &operator=(const ScopedCodeCache &) = delete;
};

struct DynarecTestConfig
{
    // Leaves the blocks and their code behind for inspecting them.
    bool keep_blocks = false;
    uint32_t inspect_wrapper_at{};
    uint32_t capture_code_at{};
    bool fast_memory = true;
    bool float_exception_emulation = false;
    bool c_eq_s_nan_accurate = true;
    bool wii_vc_emulation = false;
    bool check_pure_interp = true;
    bool check_count_vs_interp = true;
    uint32_t rdram_check_base = 0x00010000u;
    uint32_t rdram_check_words = 256;
    std::array<int64_t, 32> initial_reg{};
    std::vector<ProgramPlacement> initial_data{};
    // Runs after the state has been reset.
    std::function<void()> prepare{};
};

void halt_mmio_write()
{
    Core::R4300::g_state.stop = true;
    Core::R4300::g_state.next_interrupt = 0;
    if (Core::R4300::g_state.dynacore) Core::Dynarec::stop();
}

void append_halt(std::vector<uint32_t> &code, uint32_t /*base_addr*/)
{
    code.push_back(LUI(26, kHaltPage)); // $k0 = 0xBF000000
    code.push_back(SW(0, 0, 26));       // triggers halt_mmio_write
    code.push_back(NOP());
}

struct CoreTestEnv
{
    Core::CoreParams *previous_core = Core::g_params;
    Core::CoreCfg cfg{};
    Core::CoreParams params{};
    Core::CoreCtx *ctx = nullptr;

    CoreTestEnv()
    {
        cfg = {};
        cfg.is_compiled_jump_enabled = 1;
        cfg.float_exception_emulation = 0;
        params = {};
        params.cfg = &cfg;
        params.log_trace = [](std::string_view) {};
        params.log_info = [](std::string_view) {};
        params.log_warn = [](std::string_view) {};
        params.log_error = [](std::string_view) {};
        params.input_get_keys = [](int32_t, Core::CoreButtons *) {};
        params.input_set_keys = [](int32_t, Core::CoreButtons) {};
        params.show_multiple_choice_dialog = [](std::string_view, const std::vector<std::string> &, const char *,
                                                 const char *, Core::CoreMessageTone) -> size_t { return 1; };
        params.callbacks.core_executing_changed = [](bool) {};
        Core::create(&params, &ctx);
    }

    ~CoreTestEnv()
    {
        // core_create installs a pointer to our stack-owned callbacks.
        Core::g_params = previous_core;
    }

    CpuSnapshot run_once(
        const std::vector<ProgramPlacement> &sections, const DynarecTestConfig &tcfg, ExecEngine engine)
    {
        cfg.float_exception_emulation = tcfg.float_exception_emulation ? 1 : 0;
        cfg.c_eq_s_nan_accurate = tcfg.c_eq_s_nan_accurate ? 1 : 0;
        cfg.wii_vc_emulation = tcfg.wii_vc_emulation ? 1 : 0;
        cfg.is_compiled_jump_enabled = 1;

        Core::R4300::free_blocks();
        Core::Memory::init();
        Core::R4300::g_state.writemem[kHaltPage] = halt_mmio_write;

        std::memset(Core::R4300::g_state.rdram, 0, 0x40000);
        std::memset(Core::R4300::g_state.SP_DMEM, 0, sizeof(Core::R4300::g_state.SP_DMEM));

        // Reset CPU state identically for all engines.
        for (uint32_t i = 0; i < 32; ++i)
        {
            Core::R4300::g_state.reg[i] = tcfg.initial_reg[i];
            Core::R4300::g_state.reg_cop0[i] = 0;
            Core::R4300::g_state.reg_cop1_fgr_32[i] = 0;
            Core::R4300::g_state.reg_cop1_fgr_64[i] = 0;
            Core::R4300::g_state.reg_cop1_double[i] =
                reinterpret_cast<double *>(&Core::R4300::g_state.reg_cop1_fgr_64[i]);
            Core::R4300::g_state.reg_cop1_simple[i] =
                reinterpret_cast<float *>(&Core::R4300::g_state.reg_cop1_fgr_64[i]);
        }
        Core::R4300::g_state.reg[0] = 0;
        Core::R4300::g_state.hi = 0;
        Core::R4300::g_state.lo = 0;
        Core::R4300::g_state.FCR0 = 0x511;
        Core::R4300::g_state.FCR31 = 0;
        Core::R4300::g_state.rounding_mode = Core::R4300::MUP_ROUND_NEAREST;
        Core::R4300::set_rounding(Core::R4300::MUP_ROUND_NEAREST);
        Core::R4300::Status() = 0x34000000; // CU1 enabled, FR=1 (64-bit FPRs)
        Core::R4300::Count() = 0x1000;
        Core::R4300::g_state.delay_slot = 0;
        Core::R4300::g_state.skip_jump = 0;
        Core::R4300::g_state.dynarec_interp = false;
        Core::R4300::g_state.beq_ignore_jmp = false;
        Core::R4300::g_state.stop = false;
        Core::R4300::g_state.fast_memory = tcfg.fast_memory;
        Core::R4300::g_state.interpcore = (engine == ExecEngine::PureInterp);
        Core::R4300::g_state.dynacore = (engine == ExecEngine::Dynarec) ? 1 : 0;

        // Keep interrupts far in the future so only our explicit halt fires.
        Core::Interrupt::init();
        Core::R4300::g_state.next_interrupt = 0x70000000u;

        // Boot stub at 0xA4000040 jumps to kEntryAddr without clobbering test registers.
        const std::array<uint32_t, 4> boot = {
            LUI(26, static_cast<uint16_t>(kEntryAddr >> 16)),
            ORI(26, 26, static_cast<uint16_t>(kEntryAddr & 0xFFFFu)),
            JR(26),
            XOR(26, 26, 26),
        };
        for (size_t i = 0; i < boot.size(); ++i) Core::R4300::g_state.SP_DMEM[(0x40 / 4) + i] = boot[i];

        for (const auto &data : tcfg.initial_data)
        {
            const uint32_t word_base = (data.addr & 0x7FFFFFu) >> 2;
            for (size_t i = 0; i < data.words.size(); ++i) Core::R4300::g_state.rdram[word_base + i] = data.words[i];
        }
        for (const auto &sec : sections)
        {
            const uint32_t word_base = (sec.addr & 0x7FFFFFu) >> 2;
            for (size_t i = 0; i < sec.words.size(); ++i) Core::R4300::g_state.rdram[word_base + i] = sec.words[i];
        }

        std::ranges::fill(Core::R4300::g_state.tlb_e, Core::TLB::Entry{});
        std::ranges::fill(Core::R4300::g_state.tlb_lut_r, 0);
        std::ranges::fill(Core::R4300::g_state.tlb_lut_w, 0);
        if (tcfg.prepare) tcfg.prepare();

        CpuSnapshot snap;
        if (engine == ExecEngine::Dynarec)
        {
            Core::R4300::init_blocks();
            Core::R4300::g_state.last_addr = 0xa4000040;
            Core::Dynarec::start();
            for (const auto &sec : sections)
            {
                // Decoded instructions only exist while compiling or interpreting them.
                const auto *block = Core::R4300::g_state.blocks[sec.addr >> 12];
                REQUIRE((!block || !block->block));
            }
            if (tcfg.inspect_wrapper_at)
            {
                auto *block = Core::R4300::g_state.blocks[tcfg.inspect_wrapper_at >> 12];
                REQUIRE(block);
                const auto index = (tcfg.inspect_wrapper_at & 0xFFF) / 4;
                const auto &fragment = fragment_at(*block, index);
                REQUIRE(find_body(fragment, index) != entry_offset(fragment, index));
            }
            if (tcfg.capture_code_at)
            {
                auto *block = Core::R4300::g_state.blocks[tcfg.capture_code_at >> 12];
                REQUIRE(block);
                const auto index = (tcfg.capture_code_at & 0xFFF) / 4;
                const auto &fragment = fragment_at(*block, index);
                const auto offset = find_body(fragment, index);
                const auto end = find_body(fragment, index + 2);
                if (tcfg.inspect_wrapper_at)
                {
                    const auto body = find_body(fragment, (tcfg.inspect_wrapper_at & 0xFFF) / 4);
                    snap.wrapper_body_offset = static_cast<int32_t>(body) - static_cast<int32_t>(offset);
                }
                REQUIRE(offset < end);
                REQUIRE(end <= fragment.size);
                snap.code_from_capture.assign(fragment.code + offset, fragment.code + end);
            }
            if (!tcfg.keep_blocks) Core::R4300::free_blocks();
        }
        else if (engine == ExecEngine::CachedInterp)
        {
            Core::R4300::init_blocks();
            Core::R4300::g_state.last_addr = 0xa4000040;
            while (!Core::R4300::g_state.stop) Core::R4300::g_state.PC->ops();
            Core::R4300::free_blocks();
        }
        else
        {
            Core::PureInterp::run();
        }

        std::memcpy(snap.reg.data(), Core::R4300::g_state.reg, sizeof(snap.reg));
        snap.hi = Core::R4300::g_state.hi;
        snap.lo = Core::R4300::g_state.lo;
        std::memcpy(snap.fpr64.data(), Core::R4300::g_state.reg_cop1_fgr_64, sizeof(snap.fpr64));
        snap.fcr31 = Core::R4300::g_state.FCR31;
        snap.count = Core::R4300::Count();
        const uint32_t word_base = (tcfg.rdram_check_base & 0x7FFFFFu) >> 2;
        snap.rdram_slice.assign(
            Core::R4300::g_state.rdram + word_base, Core::R4300::g_state.rdram + word_base + tcfg.rdram_check_words);
        return snap;
    }

    static void check_snapshots(const CpuSnapshot &dyna, const CpuSnapshot &ref, bool check_count)
    {
        for (size_t i = 0; i < 32; ++i)
        {
            INFO("GPR $" << i);
            CHECK(dyna.reg[i] == ref.reg[i]);
        }
        CHECK(dyna.hi == ref.hi);
        CHECK(dyna.lo == ref.lo);
        for (size_t i = 0; i < 32; ++i)
        {
            INFO("FPR $f" << i);
            CHECK(dyna.fpr64[i] == ref.fpr64[i]);
        }
        CHECK(dyna.fcr31 == ref.fcr31);
        if (check_count) CHECK(dyna.count == ref.count);
        REQUIRE(dyna.rdram_slice.size() == ref.rdram_slice.size());
        for (size_t i = 0; i < ref.rdram_slice.size(); ++i)
        {
            if (dyna.rdram_slice[i] != ref.rdram_slice[i])
            {
                INFO("RDRAM word offset " << i);
                CHECK(dyna.rdram_slice[i] == ref.rdram_slice[i]);
                break;
            }
        }
    }

    void verify_equivalent(const std::vector<ProgramPlacement> &sections, const DynarecTestConfig &tcfg = {})
    {
        const auto cached = run_once(sections, tcfg, ExecEngine::CachedInterp);
        const auto dyna = run_once(sections, tcfg, ExecEngine::Dynarec);
        {
            INFO("vs CachedInterp");
            check_snapshots(dyna, cached, tcfg.check_count_vs_interp);
        }
        if (tcfg.check_pure_interp)
        {
            const auto pure = run_once(sections, tcfg, ExecEngine::PureInterp);
            INFO("vs PureInterp");
            check_snapshots(dyna, pure, false);
        }
    }
};
} // namespace

TEST_CASE("x64 dynarec restores nine full GPRs on a loop back edge", "[dynarec][gpr]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    std::vector<uint32_t> code;
    constexpr uint8_t count = 9;
    for (uint8_t r = 1; r <= count; ++r)
    {
        cfg.initial_reg[r] = (int64_t{r} << 48) | 0xFFFF'FFF0;
        code.push_back(DADDIU(r, r, 1));
    }
    cfg.initial_reg[count] = -3;
    cfg.inspect_wrapper_at = kEntryAddr + count * 4;
    // All slots are dirty on entry. The second iteration must reload the upper
    // words too, including the values assigned to R13 and R14.
    for (uint8_t r = 1; r <= count; ++r) code.push_back(DADDIU(r, r, r == count ? 1 : 0x100));
    code.push_back(BNE(count, 0, -count - 1));
    code.push_back(NOP());
    append_halt(code, kEntryAddr);

    const auto ref = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::CachedInterp);
    const auto dyna = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::Dynarec);
    CoreTestEnv::check_snapshots(dyna, ref, true);
}

TEST_CASE("x64 dynarec preserves compatible GPR values across a hot loop edge", "[dynarec][gpr][loop]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    cfg.initial_reg[8] = 0x1234567880000000;
    cfg.initial_reg[9] = 6;
    cfg.initial_reg[10] = 0x76543210ABCDEF01;
    cfg.inspect_wrapper_at = kEntryAddr + 3 * 4;
    cfg.capture_code_at = kEntryAddr + 5 * 4;

    std::vector<uint32_t> code = {
        DADDIU(8, 8, 1),   // $t0 is live and dirty at the loop header.
        DADDIU(10, 10, 1), // $t2 is live after the loop but unchanged in its body.
        NOP(),
        DADDIU(8, 8, 3), // loop header: both live values have compatible mappings.
        ADDIU(9, 9, -1),
        BNE(9, 0, -3),
        NOP(),
        DADDIU(10, 10, 7),
    };
    append_halt(code, kEntryAddr);

    for (bool likely : {false, true})
    {
        CAPTURE(likely);
        code[5] = likely ? BNEL(9, 0, -3) : BNE(9, 0, -3);
        code[6] = likely ? DADDIU(8, 8, 1) : NOP();
        const auto ref = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::CachedInterp);
        const auto dyna = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::Dynarec);
        CoreTestEnv::check_snapshots(dyna, ref, !likely);
        // Existing dynarec timing ends an annulled likely branch at the branch PC, not PC + 8.
        if (likely) CHECK(dyna.count + 4 == ref.count);

        // A direct JE/JMP must reach the mapped body, bypassing its external reload stub.
        const auto &bytes = dyna.code_from_capture;
        bool direct = false;
        for (size_t i = 0; i + 5 <= bytes.size(); ++i)
        {
            if (i + 6 <= bytes.size() && bytes[i] == 0x0F && bytes[i + 1] == 0x84)
            {
                int32_t rel;
                std::memcpy(&rel, bytes.data() + i + 2, sizeof(rel));
                direct |= static_cast<int64_t>(i + 6) + rel == dyna.wrapper_body_offset;
            }
            // JE/JMP rel8
            if (bytes[i] == 0x74 || bytes[i] == 0xEB)
                direct |= static_cast<int64_t>(i + 2) + static_cast<int8_t>(bytes[i + 1]) == dyna.wrapper_body_offset;
            if (bytes[i] == 0xE9)
            {
                int32_t rel;
                std::memcpy(&rel, bytes.data() + i + 1, sizeof(rel));
                direct |= static_cast<int64_t>(i + 5) + rel == dyna.wrapper_body_offset;
            }
        }
        CHECK(direct);
    }
}

TEST_CASE("x64 dynarec keeps LD and SD values intact across memory helpers", "[dynarec][gpr]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    cfg.initial_data = {{0x80010000, {0x89ABCDEF, 0x01234567, 0x76543210, 0xFEDCBA98}}};
    cfg.initial_reg[16] = 0x1234567880010000;
    cfg.initial_reg[17] = 0x11223344A4000100; // SP DMEM always calls the memory handlers.
    std::vector<uint32_t> code = {
        LD(1, 0, 16),
        LD(2, 8, 16),
        SD(1, 0, 17),
        SD(2, 8, 17),
        DADDIU(3, 1, -1),
        LD(3, 8, 17),
        SD(3, 16, 16),
        LB(4, 0, 17),
        LH(5, 0, 17),
        LW(6, 0, 17),
        LWU(7, 0, 17),
        LD(17, 0, 17),
        SD(17, 24, 16),
        XOR(8, 16, 17),
        SD(1, 32, 16),
        SD(2, 40, 16),
    };
    append_halt(code, kEntryAddr);
    for (bool fast : {true, false})
    {
        CAPTURE(fast);
        cfg.fast_memory = fast;
        env.verify_equivalent({{kEntryAddr, code}}, cfg);
    }
}

TEST_CASE("x64 dynarec reports misaligned RDRAM and MMIO delay-slot accesses", "[dynarec][gpr]")
{
    CoreTestEnv env;
    constexpr uint32_t exception_vector = 0x80000180;
    std::vector<uint32_t> handler = {
        mips_r(16, 0, 3, 13, 0, 0), // MFC0 $3, Cause
        mips_r(16, 0, 4, 14, 0, 0), // MFC0 $4, EPC
        mips_r(16, 0, 5, 8, 0, 0),  // MFC0 $5, BadVAddr
    };
    append_halt(handler, exception_vector);
    for (bool fast : {true, false})
    {
        for (bool store : {true, false})
        {
            CAPTURE(fast, store);
            DynarecTestConfig cfg;
            cfg.fast_memory = fast;
            cfg.initial_reg[16] = store ? 0xA4000100 : 0xA0010000;
            std::vector<uint32_t> code = {
                DADDIU(1, 0, 42),
                BNE(1, 0, 2),
                store ? SWC1(2, 2, 16) : LD(1, 4, 16),
                DADDIU(1, 0, 99),
            };
            append_halt(code, kEntryAddr);
            const auto dyna = env.run_once({{kEntryAddr, code}, {exception_vector, handler}}, cfg, ExecEngine::Dynarec);
            CHECK(dyna.reg[1] == 42);
            CHECK((static_cast<uint32_t>(dyna.reg[3]) & 0x8000007Cu) == (store ? 0x80000014u : 0x80000010u));
            CHECK(dyna.reg[4] == static_cast<int32_t>(kEntryAddr + 4));
            CHECK(dyna.reg[5] == static_cast<int32_t>(cfg.initial_reg[16] + (store ? 2 : 4)));
        }
    }
}

TEST_CASE("x64 dynarec handles uncached non-RDRAM stores and self-aliasing loads", "[dynarec][gpr]")
{
    CoreTestEnv env;
    for (bool fast : {true, false})
    {
        CAPTURE(fast);
        DynarecTestConfig cfg;
        cfg.fast_memory = fast;
        cfg.initial_reg[16] = 0xA4000200; // SP_DMEM (non-RDRAM slow path)
        cfg.initial_reg[17] = 0x80010000; // RDRAM fast path
        cfg.initial_reg[18] = 0x1122334455667788LL;
        cfg.initial_reg[19] = 0x00000000A4000200LL;
        std::vector<uint32_t> code = {
            // Store an uncached register directly to non-RDRAM, then reload into same base reg.
            SW(18, 0, 16),
            LW(1, 0, 16),
            SW(19, 0, 17),
            LW(17, 0, 17),
            LW(2, 0, 17),
            // Self-aliasing RDRAM load into register that already holds its address.
            SW(18, 8, 16),
            LW(16, 8, 16),
        };
        append_halt(code, kEntryAddr);
        env.verify_equivalent({{kEntryAddr, code}}, cfg);
    }
}

TEST_CASE("x64 dynarec handles aliased shift counts and mixed word widths", "[dynarec][gpr]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    cfg.initial_reg[1] = -0x1234567776543211LL;
    cfg.initial_reg[2] = 0x0000000080000001;
    cfg.initial_reg[3] = 0x0000000100000021;
    std::vector<uint32_t> code = {
        DSLL(4, 1, 0),
        DSRL(5, 1, 1),
        DSRA(6, 1, 31),
        DSLL32(7, 1, 0),
        DSRL32(8, 1, 31),
        DSRA32(9, 1, 31),
        mips_r(0, 3, 1, 10, 0, 0x14), // DSLLV
        mips_r(0, 3, 1, 11, 0, 0x16), // DSRLV
        mips_r(0, 3, 1, 3, 0, 0x17),  // DSRAV, rd == rs
        DADDIU(12, 0, 32),
        SLLV(12, 2, 12),
        DSUBU(13, 0, 1),
        DSUBU(13, 2, 13),
        ADDIU(14, 2, 0),
        DADDIU(15, 2, 0),
        ADDU(16, 1, 0),
        SUBU(16, 0, 16),
        ANDI(17, 1, 0xFFFF),
        DADDU(18, 1, 2),
        NOR(18, 0, 18),
        XOR(19, 18, 14),
        mips_r(16, 4, 2, 14, 0, 0),  // MTC0 EPC
        mips_r(16, 0, 20, 14, 0, 0), // MFC0 EPC
        MTC1(2, 4),
        MFC1(21, 4),
        DMTC1(1, 6),
        DMFC1(22, 6),
    };
    append_halt(code, kEntryAddr);
    env.verify_equivalent({{kEntryAddr, code}}, cfg);
}

TEST_CASE("x64 dynarec preserves full HI and LO across fixed register operations", "[dynarec][gpr]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    cfg.initial_reg[1] = 0x1234567880000001;
    cfg.initial_reg[2] = -0x1234567800000001LL;
    cfg.initial_reg[3] = 0x1234000000000000;
    std::vector<uint32_t> code = {
        mips_r(0, 1, 0, 0, 0, 0x11), // MTHI
        mips_r(0, 2, 0, 0, 0, 0x13), // MTLO
        mips_r(0, 2, 3, 0, 0, 0x1A), // DIV by zero leaves HI and LO unchanged in the interpreters.
        MFHI(4),
        MFLO(5),
        mips_r(0, 1, 2, 0, 0, 0x1D), // DMULTU
        MFHI(6),
        MFLO(7),
        mips_r(0, 1, 3, 0, 0, 0x1B), // DIVU by zero
        MFHI(8),
        MFLO(9),
        ADDIU(10, 0, -7),
        ADDIU(11, 0, 3),
        mips_r(0, 10, 11, 0, 0, 0x1A),
        MFHI(12),
        MFLO(13),
        mips_r(0, 2, 2, 0, 0, 0x19),
        MFHI(14),
        MFLO(15), // MULTU
        mips_r(0, 1, 11, 0, 0, 0x1B),
        MFHI(16),
        MFLO(17),
    };
    append_halt(code, kEntryAddr);
    env.verify_equivalent({{kEntryAddr, code}}, cfg);
}

TEST_CASE("x64 dynarec sign extends the wrapping word quotient on DIV overflow", "[dynarec][gpr]")
{
    CoreTestEnv env;
    std::vector<uint32_t> code = {
        LUI(1, 0x8000),
        ADDIU(2, 0, -1),
        mips_r(0, 1, 2, 0, 0, 0x1A),
        MFLO(3),
        MFHI(4),
    };
    append_halt(code, kEntryAddr);
    const auto result = env.run_once({{kEntryAddr, code}}, {}, ExecEngine::Dynarec);
    CHECK(result.reg[3] == INT32_MIN);
    CHECK(result.reg[4] == 0);
}

TEST_CASE("x64 dynarec discards writes to the zero register", "[dynarec][gpr]")
{
    CoreTestEnv env;
    std::vector<uint32_t> code = {
        ADDIU(1, 0, 7),
        ADDIU(2, 0, 2),
        mips_r(0, 1, 2, 0, 0, 0x22), // SUB
        SLLV(3, 1, 0),
        NOR(0, 1, 2),
        SLLV(4, 2, 0),
    };
    append_halt(code, kEntryAddr);
    const auto result = env.run_once({{kEntryAddr, code}}, {}, ExecEngine::Dynarec);
    CHECK(result.reg[0] == 0);
    CHECK(result.reg[3] == 7);
    CHECK(result.reg[4] == 2);
}

TEST_CASE("x64 dynarec discards zero register writes in cloned countdown loops", "[dynarec][gpr][loop]")
{
    struct Variant
    {
        const char *name;
        uint32_t body;
        uint32_t branch;
        uint32_t delay_slot;
    };
    const Variant variants[] = {
        {"NOP in body", NOP(), BNE(9, 0, -6), DADDIU(12, 12, 1)},
        {"register write in body", ADDU(0, 8, 9), BNE(9, 0, -6), DADDIU(12, 12, 1)},
        {"immediate write in body", ADDIU(0, 0, 77), BNE(9, 0, -6), DADDIU(12, 12, 1)},
        {"write in delay slot", NOP(), BNE(9, 0, -6), ADDU(0, 8, 9)},
        {"write in likely delay slot", NOP(), BNEL(9, 0, -6), ADDU(0, 8, 9)},
    };

    CoreTestEnv env;
    DynarecTestConfig cfg;
    cfg.initial_reg[8] = 5;
    cfg.initial_reg[9] = 6;

    for (const auto &variant : variants)
    {
        CAPTURE(variant.name);
        std::vector<uint32_t> code = {
            DADDIU(8, 8, 1), // $t0 must be live and dirty at the loop header for the loop to be cloned.
            DADDIU(8, 8, 3), // loop header
            variant.body,
            ADDU(10, 10, 0),
            OR(11, 11, 0),
            ADDIU(9, 9, -1),
            variant.branch,
            variant.delay_slot,
            ADDU(13, 0, 0),
        };
        append_halt(code, kEntryAddr);
        const auto ref = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::CachedInterp);
        const auto dyna = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::Dynarec);
        for (int32_t reg = 0; reg < 32; ++reg)
        {
            CAPTURE(reg);
            CHECK(dyna.reg[reg] == ref.reg[reg]);
        }
    }
}

TEST_CASE("x64 dynarec preserves registers when leaving cloned countdown loops", "[dynarec][gpr][loop]")
{
    struct Variant
    {
        const char *name;
        uint32_t setup;
        std::array<uint32_t, 2> body;
        uint32_t delay_slot;
    };
    const Variant variants[] = {
        {"register layout changes in the clone", ADDIU(11, 12, 16), {ADDIU(9, 1, 4), OR(4, 3, 6)}, DADDU(15, 2, 13)},
        {"operand is evicted in the clone", SLLV(8, 12, 5), {DADDU(4, 9, 13), DADDU(7, 11, 2)}, ADDU(6, 8, 3)},
    };

    CoreTestEnv env;
    DynarecTestConfig cfg;
    for (int32_t reg = 1; reg < 28; ++reg) cfg.initial_reg[reg] = reg;
    cfg.initial_reg[28] = 4; // loop counter

    for (const auto &variant : variants)
    {
        CAPTURE(variant.name);
        std::vector<uint32_t> code = {
            variant.setup,
            variant.body[0], // loop header
            variant.body[1],
            ADDIU(28, 28, -1),
            BNE(28, 0, -4),
            variant.delay_slot,
        };
        append_halt(code, kEntryAddr);
        const auto ref = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::CachedInterp);
        const auto dyna = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::Dynarec);
        for (int32_t reg = 0; reg < 32; ++reg)
        {
            CAPTURE(reg);
            CHECK(dyna.reg[reg] == ref.reg[reg]);
        }
    }
}

TEST_CASE("x64 dynarec matches interpreter on loads, stores, and clean 64-bit base registers", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    // Place non-sign-extended 64-bit addresses in $s0/$s1 to verify using the low word
    // for addressing never truncates 64-bit branch or ALU comparisons.
    tcfg.initial_reg[16] = static_cast<int64_t>(0x0000000180010000ULL); // $s0 (upper 32 != 0xFFFFFFFF)
    tcfg.initial_reg[17] = static_cast<int64_t>(0x0000000280010100ULL); // $s1
    tcfg.initial_reg[18] = static_cast<int64_t>(0x0000000100000000ULL); // $s2 (low 32 == 0, full 64 != 0)
    tcfg.initial_reg[19] = static_cast<int64_t>(0xFFFFFFFF80010000ULL); // $s3 (same low 32 as $s0, diff high)
    tcfg.initial_data = {{0x80010000u, {0x12345678u, 0x89ABCDEFu, 0x8001000Cu, 0xCAFEBABEu}}};

    std::vector<uint32_t> code = {
        // Consecutive loads off $s0 (exercises cached clean base register)
        LW(8, 0, 16),   // $t0 = 0x12345678
        LWU(9, 4, 16),  // $t1 = 0x0000000089ABCDEF (zero-extended 64-bit)
        LB(10, 0, 16),  // $t2 = 0x12
        LB(11, 4, 16),  // $t3 = 0xFFFFFFFFFFFFFF89 (sign-extended)
        LBU(12, 4, 16), // $t4 = 0x89
        LH(13, 6, 16),  // $t5 = 0xFFFFFFFFFFFFCDEF
        LHU(14, 6, 16), // $t6 = 0xCDEF
        LD(15, 0, 16),  // $t7 = 0x1234567889ABCDEF

        // Overlapping base == target load
        LW(20, 8, 16), // $s4 = 0x8001000C
        LW(20, 0, 20), // $s4 = 0xCAFEBABE

        // Consecutive stores off $s1
        SW(8, 0, 17),
        SD(15, 8, 17),
        SB(12, 16, 17),
        SB(10, 17, 17),
        SH(14, 18, 17),
        SW(20, 20, 17),

        // 64-bit comparisons on $s0/$s3/$s2 right after memory ops (clean in regcache)
        ADDIU(21, 0, 0), // $s5 = bitmask of branch outcomes
        BEQ(16, 19, 2),  // $s0 != $s3 in 64-bit! Must NOT take!
        NOP(),
        ORI(21, 21, 0x001), // must execute
        BEQ(18, 0, 2),      // $s2 != 0 in 64-bit! Must NOT take!
        NOP(),
        ORI(21, 21, 0x002), // must execute
        BNE(18, 0, 2),      // $s2 != 0 in 64-bit! MUST take!
        NOP(),
        ORI(21, 21, 0x004), // must be skipped
        BLTZ(16, 2),        // $s0 > 0 in 64-bit (high=1)! Must NOT take!
        NOP(),
        ORI(21, 21, 0x008), // must execute
        BGEZ(19, 2),        // $s3 < 0 in 64-bit (high=-1)! Must NOT take!
        NOP(),
        ORI(21, 21, 0x010), // must execute
        BLEZ(16, 2),        // $s0 > 0! Must NOT take!
        NOP(),
        ORI(21, 21, 0x020), // must execute
        BGTZ(18, 2),        // $s2 > 0! MUST take!
        NOP(),
        ORI(21, 21, 0x040), // must be skipped
        DADDU(22, 16, 18),  // $s6 = 0x0000000280010000
    };
    append_halt(code, kEntryAddr);

    SECTION("fast_memory = true")
    {
        tcfg.fast_memory = true;
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }
    SECTION("fast_memory = false")
    {
        tcfg.fast_memory = false;
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }
}

TEST_CASE("x64 dynarec matches interpreter on cross-page jumps, calls, returns, and SMC", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.check_pure_interp = false; // executes from KSEG1 (0xA0006000) which PureInterp::prefetch doesn't map
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 64;

    // 4 helper functions on 4 different 4KB pages to stress JumpCache & cross-page JAL_OUT / JR / B*_OUT.
    constexpr uint32_t kFnA = 0x80002000u;
    constexpr uint32_t kFnB = 0x80003040u;
    constexpr uint32_t kFnC = 0x80004080u;
    constexpr uint32_t kFnD = 0x800050C0u;
    constexpr uint32_t kSmcPage = 0x80006000u;

    // FnA: leaf adding $a0 * 3 + 1, returns via JR $ra
    std::vector<uint32_t> fn_a = {
        SLL(2, 4, 1),
        ADDU(2, 2, 4),
        JR(31),
        ADDIU(2, 2, 1),
    };

    // FnB: calls FnA twice across pages and branches across page to FnC when $a0 is even
    std::vector<uint32_t> fn_b = {
        ADDIU(29, 29, -16),
        SW(31, 0, 29),
        SW(4, 4, 29),
        JAL_OP(kFnA),
        ADDIU(4, 4, 2),
        SW(2, 8, 29),
        LW(4, 4, 29),
        ANDI(8, 4, 1),
        BEQ(8, 0, static_cast<int16_t>((kFnC - (kFnB + 9 * 4)) >> 2)), // cross-page BEQ_OUT!
        ADDIU(4, 2, 5),
        JAL_OP(kFnD),
        NOP(),
        LW(8, 8, 29),
        ADDU(2, 2, 8),
        LW(31, 0, 29),
        JR(31),
        ADDIU(29, 29, 16),
    };

    // FnC: tail-jumps back into FnB's epilogue via J_OUT
    std::vector<uint32_t> fn_c = {
        ADDIU(2, 4, 17),
        J_OP(kFnB + 12 * 4),
        XOR(2, 2, 4),
    };

    // FnD: tests JALR and same-page JR
    std::vector<uint32_t> fn_d = {
        LUI(9, static_cast<uint16_t>((kFnD + 4 * 4) >> 16)),
        ORI(9, 9, static_cast<uint16_t>((kFnD + 4 * 4) & 0xFFFFu)),
        JR(9), // same-page JR
        ADDIU(2, 4, 3),
        JR(31),
        ADDIU(2, 2, 7),
    };

    // SMC page: initially computes $v0 = $a0 + 10; later patched to $v0 = $a0 + 99
    std::vector<uint32_t> smc_fn = {
        ADDIU(2, 4, 10),
        JR(31),
        NOP(),
    };

    // Main loop at kEntryAddr: invokes FnB 30 times, tests SMC via KSEG0 and KSEG1 alias,
    // and tests BLTZAL/BGEZAL with clean $ra in cache.
    std::vector<uint32_t> main_code = {
        LUI(29, 0x8001),
        ORI(29, 29, 0x4000), // $sp = 0x80014000
        LUI(16, 0x8001),     // $s0 = output buffer 0x80010000
        ADDIU(17, 0, 0),     // $s1 = i = 0
        ADDIU(18, 0, 30),    // $s2 = limit = 30
        ADDIU(19, 0, 0),     // $s3 = accumulator
        // loop (idx 6):
        JAL_OP(kFnB),
        OR(4, 17, 0),
        ADDU(19, 19, 2),
        SLL(8, 17, 2),
        ADDU(8, 8, 16),
        SW(2, 0, 8),
        ADDIU(17, 17, 1),
        BNE(17, 18, -8), // back to idx 6
        NOP(),

        // Execute SMC function before patching
        JAL_OP(kSmcPage),
        ADDIU(4, 0, 5),
        SW(2, 128, 16), // expect 15

        // Patch kSmcPage[0] via KSEG0 to ADDIU $v0, $a0, 99
        LUI(8, static_cast<uint16_t>(kSmcPage >> 16)),
        ORI(8, 8, static_cast<uint16_t>(kSmcPage & 0xFFFFu)),
        LUI(9, static_cast<uint16_t>(ADDIU(2, 4, 99) >> 16)),
        ORI(9, 9, static_cast<uint16_t>(ADDIU(2, 4, 99) & 0xFFFFu)),
        SW(9, 0, 8),
        JAL_OP(kSmcPage),
        ADDIU(4, 0, 5),
        SW(2, 132, 16), // expect 104

        // Execute via KSEG1 alias (0xA0006000) so the alias page is also compiled,
        // then patch via KSEG1 and call via KSEG0 to test cross-alias invalidation!
        LUI(8, static_cast<uint16_t>((kSmcPage | 0x20000000u) >> 16)),
        ORI(8, 8, static_cast<uint16_t>(kSmcPage & 0xFFFFu)),
        JALR(31, 8),
        ADDIU(4, 0, 5),
        SW(2, 136, 16), // expect 104

        LUI(8, static_cast<uint16_t>((kSmcPage | 0x20000000u) >> 16)),
        ORI(8, 8, static_cast<uint16_t>(kSmcPage & 0xFFFFu)),
        LUI(9, static_cast<uint16_t>(ADDIU(2, 4, 200) >> 16)),
        ORI(9, 9, static_cast<uint16_t>(ADDIU(2, 4, 200) & 0xFFFFu)),
        SW(9, 0, 8),
        JAL_OP(kSmcPage),
        ADDIU(4, 0, 5),
        SW(2, 140, 16), // expect 205

        // Read $ra as clean register via ADDU, then BGEZAL reading updated $ra in delay slot
        ADDU(20, 31, 0),
        BGEZAL(0, 2),
        ADDU(21, 31, 0), // delay slot MUST see the new link address!
        ADDIU(22, 0, 123),
        SW(21, 144, 16),
        // Normalize $ra to 32-bit sign-extended (PureInterp doesn't sign-extend $ra on BGEZAL)
        ADDU(31, 31, 0),
    };
    append_halt(main_code, kEntryAddr);

    env.verify_equivalent(
        {
            {kEntryAddr, main_code},
            {kFnA, fn_a},
            {kFnB, fn_b},
            {kFnC, fn_c},
            {kFnD, fn_d},
            {kSmcPage, smc_fn},
        },
        tcfg);
}

TEST_CASE("x64 dynarec matches interpreter on ALU, shifts, 32/64-bit bitwise, SLT, and likely branches", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    // Not-taken likely branches intentionally advance Count by 1 fewer instruction in dynarec.
    tcfg.check_count_vs_interp = false;
    // Include tricky 64-bit values alongside 32-bit sign-extended values.
    tcfg.initial_reg[4] = static_cast<int64_t>(0x0000000080000000ULL); // $a0: positive 64-bit, bit 31 = 1
    tcfg.initial_reg[5] = static_cast<int64_t>(0xFFFFFFFF80000000ULL); // $a1: INT32_MIN sign-extended
    tcfg.initial_reg[6] = static_cast<int64_t>(0x0000000100000001ULL); // $a2: high=1, low=1
    tcfg.initial_reg[7] = static_cast<int64_t>(0x0000000180000000ULL); // $a3: high=1, low=0x80000000

    std::vector<uint32_t> code = {
        // LUI + ORI + XORI + OR-as-move on 32-bit values
        LUI(8, 0x8033),
        ORI(8, 8, 0xB170),
        XORI(9, 8, 0x5A5A),
        ORI(10, 0, 0x1234),
        XORI(11, 0, 0xABCD),
        OR(12, 8, 0),  // move
        AND(13, 8, 9), // 32-bit & 32-bit
        OR(14, 8, 10),
        XOR(15, 9, 11),
        NOR(16, 8, 10),
        NOR(17, 0, 0),

        // Same ops on true 64-bit registers ($a0..$a3)
        ORI(18, 4, 0x00FF),  // must preserve high=0!
        XORI(19, 6, 0x00FF), // must preserve high=1!
        AND(20, 6, 7),
        OR(21, 4, 5),
        XOR(22, 4, 7),
        NOR(23, 6, 7),

        // Shifts including sa=0 and rt=$zero
        SLL(24, 4, 0), // sign-extends low 32 bits of $a0 -> 0xFFFFFFFF80000000!
        SRL(25, 8, 0),
        SRA(25, 8, 4),
        SLL(27, 0, 5),

        // SLT / SLTU / SLTI / SLTIU on 32-bit sign-extended values
        LUI(28, 0x8001),
        SLT(2, 8, 9),
        SW(2, 0, 28),
        SLTU(2, 8, 9),
        SW(2, 4, 28),
        SLTI(2, 8, -1),
        SW(2, 8, 28),
        SLTIU(2, 8, -1),
        SW(2, 12, 28),
        SLTI(2, 10, 0x1235),
        SW(2, 16, 28),
        SLTIU(2, 10, -1),
        SW(2, 20, 28),

        // SLT / SLTU / SLTI / SLTIU on true 64-bit values (including same-high, opposite bit-31!)
        SLT(2, 6, 7),
        SW(2, 24, 28),
        SLT(2, 7, 6),
        SW(2, 28, 28),
        SLTU(2, 6, 7),
        SW(2, 32, 28),
        SLTU(2, 7, 6),
        SW(2, 36, 28),
        SLTIU(2, 4, -1),
        SW(2, 40, 28),
        SLTIU(2, 5, -1),
        SW(2, 44, 28),
        SLT(2, 5, 4),
        SW(2, 48, 28),
        SLT(2, 4, 5),
        SW(2, 52, 28),
        // $zero operand edge cases for SLT/SLTU/SLTI/SLTIU
        SLT(2, 0, 8),
        SW(2, 56, 28),
        SLT(2, 8, 0),
        SW(2, 60, 28),
        SLTU(2, 0, 8),
        SW(2, 64, 28),
        SLTU(2, 8, 0),
        SW(2, 68, 28),
        SLTI(2, 0, -5),
        SW(2, 72, 28),
        SLTI(2, 0, 5),
        SW(2, 76, 28),
        SLTIU(2, 0, -5),
        SW(2, 80, 28),
        SLTIU(2, 0, 0),
        SW(2, 84, 28),

        // Branch likely (BEQL / BNEL) both taken and not-taken (delay slot annulment)
        ADDIU(3, 0, 100),
        BEQL(10, 10, 2), // taken: executes delay slot (+10)
        ADDIU(3, 3, 10),
        ADDIU(3, 3, 1000), // skipped
        BNEL(10, 10, 2),   // NOT taken: annuls delay slot!
        ADDIU(3, 3, 2000), // annulled!
        ADDIU(3, 3, 5),    // executed -> $v1 = 115
        SW(3, 88, 28),
    };
    append_halt(code, kEntryAddr);

    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("x64 dynarec matches interpreter on COP1 arithmetic, converts, compares, and live GPRs", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;

    auto f32_bits = [](float f) { return std::bit_cast<uint32_t>(f); };
    auto d64_hi = [](double d) { return static_cast<uint32_t>(std::bit_cast<uint64_t>(d) >> 32); };
    auto d64_lo = [](double d) { return static_cast<uint32_t>(std::bit_cast<uint64_t>(d) & 0xFFFFFFFFu); };

    // N64 big-endian double in uint32_t rdram[]: high word at +0, low word at +4.
    const double d0 = 3.75;
    const double d1 = -1.5;
    const double d2 = 9.0;
    const double d_nan = std::bit_cast<double>(0x7FF8000000000001ULL);
    const float f_nan = std::bit_cast<float>(0x7FC00001u);

    tcfg.initial_data = {{
        0x80010000u,
        {
            f32_bits(2.5f),
            f32_bits(-4.25f),
            f32_bits(16.0f),
            f32_bits(f_nan),
            d64_hi(d0),
            d64_lo(d0),
            d64_hi(d1),
            d64_lo(d1),
            d64_hi(d2),
            d64_lo(d2),
            d64_hi(d_nan),
            d64_lo(d_nan),
            0xFFFFFFF9u, // -7 (int32)
            0x00000000u,
            0x00000000u,
            0x0000002Au, // +42 (int64)
        },
    }};

    std::vector<uint32_t> code = {
        // Keep $s0 (input base), $s1 (output base), $s2/$s3/$s4 (live dirty GPRs) across ALL COP1 ops!
        LUI(16, 0x8001),
        ORI(17, 16, 0x0100),
        ADDIU(18, 0, 111),
        ADDIU(19, 0, 222),
        ADDIU(20, 0, 333),

        // Single-precision loads, arithmetic, sign ops, sqrt, mov, stores
        LWC1(0, 0, 16),          // $f0 = 2.5f
        LWC1(2, 4, 16),          // $f2 = -4.25f
        LWC1(4, 8, 16),          // $f4 = 16.0f
        LWC1(6, 12, 16),         // $f6 = NaN
        FP_ADD(FMT_S, 8, 0, 2),  // $f8 = -1.75f
        FP_SUB(FMT_S, 10, 0, 2), // $f10 = 6.75f
        FP_MUL(FMT_S, 12, 0, 2), // $f12 = -10.625f
        FP_DIV(FMT_S, 14, 4, 0), // $f14 = 6.4f
        FP_SQRT(FMT_S, 16, 4),   // $f16 = 4.0f
        FP_ABS(FMT_S, 18, 2),    // $f18 = 4.25f
        FP_NEG(FMT_S, 20, 0),    // $f20 = -2.5f
        FP_MOV(FMT_S, 22, 12),   // $f22 = -10.625f
        SWC1(8, 0, 17),
        SWC1(10, 4, 17),
        SWC1(12, 8, 17),
        SWC1(14, 12, 17),
        SWC1(16, 16, 17),
        SWC1(18, 20, 17),
        SWC1(20, 24, 17),
        SWC1(22, 28, 17),

        // Double-precision loads, arithmetic, sign ops, sqrt, mov, stores
        LDC1(1, 16, 16),         // $f1 = 3.75
        LDC1(3, 24, 16),         // $f3 = -1.5
        LDC1(5, 32, 16),         // $f5 = 9.0
        LDC1(7, 40, 16),         // $f7 = NaN
        FP_ADD(FMT_D, 9, 1, 3),  // 2.25
        FP_SUB(FMT_D, 11, 1, 3), // 5.25
        FP_MUL(FMT_D, 13, 1, 3), // -5.625
        FP_DIV(FMT_D, 15, 5, 1), // 2.4
        FP_SQRT(FMT_D, 17, 5),   // 3.0
        FP_ABS(FMT_D, 19, 3),    // 1.5
        FP_NEG(FMT_D, 21, 1),    // -3.75
        FP_MOV(FMT_D, 23, 13),   // -5.625
        SDC1(9, 32, 17),
        SDC1(11, 40, 17),
        SDC1(13, 48, 17),
        SDC1(15, 56, 17),
        SDC1(17, 64, 17),
        SDC1(19, 72, 17),
        SDC1(21, 80, 17),
        SDC1(23, 88, 17),

        // Conversions (.S <-> .D <-> .W <-> .L and ROUND/TRUNC/CEIL/FLOOR)
        FP_CVT_D(FMT_S, 24, 2),    // double(-4.25f)
        FP_CVT_S(FMT_D, 25, 11),   // float(5.25)
        FP_ROUND_W(FMT_S, 26, 8),  // round(-1.75f) = -2
        FP_TRUNC_W(FMT_S, 27, 8),  // trunc(-1.75f) = -1
        FP_CEIL_W(FMT_S, 28, 8),   // ceil(-1.75f) = -1
        FP_FLOOR_W(FMT_S, 29, 8),  // floor(-1.75f) = -2
        FP_ROUND_W(FMT_D, 30, 13), // round(-5.625) = -6
        FP_FLOOR_L(FMT_D, 31, 13), // floor(-5.625) = -6 (int64)
        LWC1(24, 48, 16),          // -7
        FP_CVT_S(FMT_W, 24, 24),   // -7.0f
        LDC1(25, 56, 16),          // +42 (int64)
        FP_CVT_D(FMT_L, 25, 25),   // 42.0
        SWC1(24, 96, 17),
        SDC1(25, 104, 17),

        // Transfers MFC1 / MTC1 / DMFC1 / DMTC1 / CFC1 / CTC1 while GPRs remain live
        MFC1(8, 26),
        MTC1(18, 26),
        MFC1(9, 26),
        DMFC1(10, 31),
        DMTC1(10, 27),
        CFC1(11, 31),
        ADDIU(12, 0, 2), // RM = ceil
        CTC1(12, 31),
        FP_CVT_W(FMT_S, 28, 8), // ceil(-1.75f) = -1 using FCR31 rounding
        CTC1(0, 31),            // restore RM = nearest
        MFC1(13, 28),

        // FP comparisons (.S and .D, ordered and unordered/NaN) + BC1T/BC1F/BC1TL/BC1FL
        ADDIU(14, 0, 0), // bitmask of compare outcomes
        // C.LT.S (2.5 < -4.25 -> false)
        FP_CMP(FMT_S, 0, 2, 0x0C),
        BC1F(2),
        NOP(),
        ORI(14, 14, 0x001),
        // C.LT.S (-4.25 < 2.5 -> true)
        FP_CMP(FMT_S, 2, 0, 0x0C),
        BC1T(2),
        NOP(),
        ORI(14, 14, 0x002),
        // C.EQ.S (NaN == NaN -> false!)
        FP_CMP(FMT_S, 6, 6, 0x02),
        BC1F(2),
        NOP(),
        ORI(14, 14, 0x004),
        // C.UEQ.S (NaN ueq 2.5 -> true!)
        FP_CMP(FMT_S, 6, 0, 0x03),
        BC1T(2),
        NOP(),
        ORI(14, 14, 0x008),
        // C.OLT.S (NaN olt 2.5 -> false!)
        FP_CMP(FMT_S, 6, 0, 0x04),
        BC1F(2),
        NOP(),
        ORI(14, 14, 0x010),
        // C.ULT.S (NaN ult 2.5 -> true!)
        FP_CMP(FMT_S, 6, 0, 0x05),
        BC1T(2),
        NOP(),
        ORI(14, 14, 0x020),
        // C.OLE.D (3.75 <= 3.75 -> true!)
        FP_CMP(FMT_D, 1, 1, 0x06),
        BC1T(2),
        NOP(),
        ORI(14, 14, 0x040),
        // C.OLE.D (NaN <= 3.75 -> false!)
        FP_CMP(FMT_D, 7, 1, 0x06),
        BC1F(2),
        NOP(),
        ORI(14, 14, 0x080),
        // C.ULE.D (NaN <= 3.75 -> true!)
        FP_CMP(FMT_D, 7, 1, 0x07),
        BC1TL(2),
        ORI(14, 14, 0x100), // executes in BC1TL delay slot!
        ORI(14, 14, 0x200), // skipped!
        // C.UN.D (3.75 un -1.5 -> false!)
        FP_CMP(FMT_D, 1, 3, 0x01),
        BC1FL(2),
        ORI(14, 14, 0x400), // executes in BC1FL delay slot!
        ORI(14, 14, 0x800), // skipped!

        // Verify live GPRs survived all COP1 ops intact!
        ADDU(15, 18, 19),
        ADDU(15, 15, 20), // 111 + 222 + 333 = 666
        SW(15, 112, 17),
        SW(14, 116, 17),
    };
    append_halt(code, kEntryAddr);

    SECTION("fast_memory = true")
    {
        tcfg.fast_memory = true;
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }
    SECTION("fast_memory = false")
    {
        tcfg.fast_memory = false;
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }
}

TEST_CASE("TLB miss in a delay slot ignores an earlier pure interpreter session", "[dynarec][tlb]")
{
    constexpr uint32_t stale_addr = 0x80002000u;
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    std::vector<uint32_t> code = {
        ADDIU(8, 0, 1),
        BEQ(0, 0, 2),
        LW(9, 0x4000, 0), // not mapped
        NOP(),
    };
    append_halt(code, kEntryAddr);
    std::vector<uint32_t> refill_handler = {ADDIU(10, 0, 2)};
    append_halt(refill_handler, 0x80000000u);
    std::vector<uint32_t> stale_code = {ADDIU(11, 0, 3)};
    append_halt(stale_code, stale_addr);

    const auto engine = GENERATE(ExecEngine::CachedInterp, ExecEngine::Dynarec);
    CAPTURE(static_cast<int>(engine));
    Core::PureInterp::g_state.address = stale_addr;
    const auto result =
        env.run_once({{kEntryAddr, code}, {0x80000000u, refill_handler}, {stale_addr, stale_code}}, tcfg, engine);
    CHECK(result.reg[8] == 1);
    CHECK(result.reg[10] == 2);
    CHECK(result.reg[11] == 0);
}

TEST_CASE("TLB miss in a delay slot on the page after the branch", "[dynarec][tlb]")
{
    constexpr auto MTC0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 4, rt, rd, 0, 0); };
    constexpr uint32_t TLBWI = 0x42000002;
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    // Maps 0x10000-0x11FFF to 0x80020000-0x80021FFF.
    std::vector<uint32_t> code = {
        ADDIU(8, 0, 5),
        MTC0(8, 0), // Index
        ADDIU(8, 0, (0x20 << 6) | 7),
        MTC0(8, 2), // EntryLo0
        ADDIU(8, 0, (0x21 << 6) | 7),
        MTC0(8, 3), // EntryLo1
        MTC0(0, 5), // PageMask
        LUI(8, 0x0001),
        MTC0(8, 10), // EntryHi
        TLBWI,
        ORI(8, 8, 0x0FFC),
        JR(8),
        NOP(),
    };
    const std::vector<uint32_t> branch = {
        BEQ(0, 0, 4),
        LW(9, 0x4000, 0), // not mapped
        ADDIU(11, 0, 3),
        NOP(),
    };
    std::vector<uint32_t> refill_handler = {ADDIU(10, 0, 2)};
    append_halt(refill_handler, 0x80000000u);

    const auto engine = GENERATE(ExecEngine::CachedInterp, ExecEngine::PureInterp, ExecEngine::Dynarec);
    CAPTURE(static_cast<int>(engine));
    const auto result =
        env.run_once({{kEntryAddr, code}, {0x80020FFCu, branch}, {0x80000000u, refill_handler}}, tcfg, engine);
    CHECK(result.reg[10] == 2);
    CHECK(result.reg[11] == 0);
}

TEST_CASE("Uncached stores overwrite code that already ran from cached addresses", "[dynarec]")
{
    constexpr uint32_t function_addr = 0x80002000u;
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    const std::vector<uint32_t> function = {
        JR(31),
        ADDIU(9, 9, 1),
    };
    const uint32_t replacement = ADDIU(9, 9, 0x100);
    std::vector<uint32_t> code = {
        LUI(16, function_addr >> 16),
        ORI(16, 16, function_addr & 0xFFFF),
        LUI(17, (function_addr | 0x20000000u) >> 16),
        ORI(17, 17, function_addr & 0xFFFF),
        LUI(8, replacement >> 16),
        ORI(8, 8, replacement & 0xFFFF),
        JALR(31, 16),
        NOP(),
        SW(8, 4, 17),
        JALR(31, 16),
        NOP(),
    };
    append_halt(code, kEntryAddr);

    const auto engine = GENERATE(ExecEngine::CachedInterp, ExecEngine::PureInterp, ExecEngine::Dynarec);
    CAPTURE(static_cast<int>(engine));
    const auto result = env.run_once({{kEntryAddr, code}, {function_addr, function}}, tcfg, engine);
    CHECK(result.reg[9] == 0x101);
}

TEST_CASE("ERET in a delay slot takes precedence over the branch", "[dynarec]")
{
    constexpr auto MTC0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 4, rt, rd, 0, 0); };
    constexpr uint32_t ERET = 0x42000018;
    constexpr uint32_t return_addr = 0x80002000u;
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    const bool likely = GENERATE(false, true);
    std::vector<uint32_t> code = {
        LUI(8, return_addr >> 16),
        ORI(8, 8, return_addr & 0xFFFF),
        MTC0(8, 14), // EPC
        likely ? BEQL(0, 0, 2) : BEQ(0, 0, 2),
        ERET,
        NOP(),
        ADDIU(9, 0, 1),
    };
    append_halt(code, kEntryAddr);
    std::vector<uint32_t> returned = {ADDIU(10, 10, 2)};
    append_halt(returned, return_addr);

    const auto engine = GENERATE(ExecEngine::CachedInterp, ExecEngine::PureInterp, ExecEngine::Dynarec);
    CAPTURE(static_cast<int>(engine), likely);
    const auto result = env.run_once({{kEntryAddr, code}, {return_addr, returned}}, tcfg, engine);
    CHECK(result.reg[9] == 0);
    CHECK(result.reg[10] == 2);
}

TEST_CASE("Cached interpreter follows a jump in the delay slot of another jump", "[dynarec]")
{
    constexpr uint32_t outer_target = kEntryAddr + 0x400;
    constexpr uint32_t inner_target = 0x80002800u;
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    const uint32_t outer = GENERATE(J(outer_target), JR(8));
    const std::vector<uint32_t> code = {
        LUI(8, outer_target >> 16),
        ORI(8, 8, outer_target & 0xFFFF),
        outer,
        J(inner_target),
        NOP(),
    };
    std::vector<uint32_t> wrong = {ADDIU(9, 9, 0x100)};
    append_halt(wrong, outer_target);
    std::vector<uint32_t> right = {ADDIU(9, 9, 1)};
    append_halt(right, inner_target);

    CAPTURE(outer);
    const auto result = env.run_once(
        {{kEntryAddr, code}, {outer_target, wrong}, {inner_target, right}}, tcfg, ExecEngine::CachedInterp);
    CHECK(result.reg[9] == 1);
}

TEST_CASE("signaling float comparisons with a NaN jump to the exception handler", "[dynarec][fpu]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.float_exception_emulation = true;
    tcfg.initial_data = {{0x80010000u, {0x7FBFFFFFu, 0, 0x7FF7FFFFu, 0xFFFFFFFFu}}}; // float NaN, double NaN

    const auto engine = GENERATE(ExecEngine::CachedInterp, ExecEngine::PureInterp, ExecEngine::Dynarec);
    const uint8_t fmt = GENERATE(uint8_t{FMT_S}, uint8_t{FMT_D});
    const uint8_t condition = GENERATE(range(uint8_t{8}, uint8_t{16}));
    CAPTURE(static_cast<int>(engine), fmt, condition);

    std::vector<uint32_t> code = {
        LUI(16, 0x8001),
        fmt == FMT_S ? LWC1(2, 0, 16) : LDC1(2, 8, 16),
        FP_CMP(fmt, 2, 2, condition),
        ADDIU(8, 0, 1),
    };
    append_halt(code, kEntryAddr);
    // The first instruction of the handler must not be skipped.
    std::vector<uint32_t> handler = {ADDIU(9, 0, 2), ADDIU(10, 0, 3)};
    append_halt(handler, 0x80000180u);

    const auto result = env.run_once({{kEntryAddr, code}, {0x80000180u, handler}}, tcfg, engine);
    CHECK(result.reg[8] == 0);
    CHECK(result.reg[9] == 2);
    CHECK(result.reg[10] == 3);
}

TEST_CASE("x64 dynarec follows the C.EQ.S NaN accuracy option", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.c_eq_s_nan_accurate = GENERATE(true, false);
    CAPTURE(tcfg.c_eq_s_nan_accurate);
    tcfg.initial_data = {{0x80010000u, {0x7FBFFFFFu, 0x3F800000u, 0x40000000u}}}; // NaN, 1.0, 2.0

    std::vector<uint32_t> code = {
        LUI(16, 0x8001),
        LWC1(0, 0, 16),
        LWC1(2, 4, 16),
        LWC1(4, 8, 16),
    };
    // Stores the condition bit of each comparison in its own register. Every comparison runs with the condition bit
    // both set and clear beforehand, so that a result left over from the previous comparison is noticed.
    const auto compare = [&code](uint8_t fs, uint8_t ft, uint8_t result_reg) {
        code.push_back(FP_CMP(FMT_S, fs, ft, 0x02)); // C.EQ.S
        code.push_back(CFC1(result_reg, 31));
    };
    compare(2, 2, 8); // 1.0 == 1.0, sets the condition bit
    compare(0, 0, 9); // NaN == NaN
    compare(2, 2, 24);
    compare(0, 2, 10); // NaN == 1.0
    compare(2, 4, 11); // 1.0 == 2.0, clears the condition bit
    compare(0, 0, 12);
    compare(2, 4, 25);
    compare(2, 0, 13); // 1.0 == NaN
    append_halt(code, kEntryAddr);

    const auto dyna = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::Dynarec);
    const auto condition = [&dyna](size_t reg) { return (dyna.reg[reg] & 0x800000) != 0; };
    CHECK(condition(8));
    CHECK(condition(24));
    CHECK_FALSE(condition(11));
    CHECK_FALSE(condition(25));
    for (const size_t reg : {9, 10, 12, 13})
    {
        INFO("GPR $" << reg);
        CHECK(condition(reg) == !tcfg.c_eq_s_nan_accurate);
    }

    // The interpreters are always accurate.
    if (tcfg.c_eq_s_nan_accurate) env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("CVT.S.D truncates with Wii VC emulation and keeps the rounding mode", "[dynarec][fpu]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.wii_vc_emulation = GENERATE(true, false);
    tcfg.float_exception_emulation = GENERATE(false, true);
    const uint16_t rounding_mode = GENERATE(0, 1, 2, 3);
    CAPTURE(tcfg.wii_vc_emulation, tcfg.float_exception_emulation, rounding_mode);
    // 1/3 and -1/3 as doubles, then 1.0f and a value that's too small to be added to it exactly.
    tcfg.initial_data = {{0x80010000u, {0x3FD55555u, 0x55555555u, 0xBFD55555u, 0x55555555u, 0x3F800000u, 0x33C00000u}}};

    std::vector<uint32_t> code = {
        LUI(16, 0x8001),
        ORI(17, 0, rounding_mode),
        CTC1(17, 31),
        LDC1(0, 0, 16),
        LDC1(2, 8, 16),
        LWC1(4, 16, 16),
        LWC1(5, 20, 16),
        FP_CVT_S(FMT_D, 6, 0),
        FP_CVT_S(FMT_D, 2, 2), // Overwrites its own input.
        FP_ADD(FMT_S, 7, 4, 5),
        MFC1(8, 6),
        MFC1(9, 2),
        MFC1(10, 7),
    };
    append_halt(code, kEntryAddr);
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);

    const auto result = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::Dynarec);
    const bool rounds_up = !tcfg.wii_vc_emulation && (rounding_mode == 0 || rounding_mode == 2);
    const bool rounds_down = !tcfg.wii_vc_emulation && (rounding_mode == 0 || rounding_mode == 3);
    CHECK(static_cast<uint32_t>(result.reg[8]) == (rounds_up ? 0x3EAAAAABu : 0x3EAAAAAAu));
    CHECK(static_cast<uint32_t>(result.reg[9]) == (rounds_down ? 0xBEAAAAABu : 0xBEAAAAAAu));
    // Other instructions still use the rounding mode of the game.
    const bool add_rounds_up = rounding_mode == 0 || rounding_mode == 2;
    CHECK(static_cast<uint32_t>(result.reg[10]) == (add_rounds_up ? 0x3F800001u : 0x3F800000u));
}

TEST_CASE("x64 dynarec matches interpreter on FP exception emulation normal and denormal paths", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.float_exception_emulation = true;

    auto f32_bits = [](float f) { return std::bit_cast<uint32_t>(f); };
    tcfg.initial_data = {{
        0x80010000u,
        {
            f32_bits(1.0e-20f),
            f32_bits(-1.0e-20f), // product = -1e-40 -> denormal -> flushed to -0.0f!
            f32_bits(3.5f),
            f32_bits(-2.0f),
        },
    }};

    std::vector<uint32_t> code = {
        LUI(16, 0x8001),
        ADDIU(17, 0, 777),
        LWC1(0, 0, 16),
        LWC1(2, 4, 16),
        LWC1(4, 8, 16),
        LWC1(6, 12, 16),
        FP_MUL(FMT_S, 8, 0, 2),  // denormal result -> flushed to -0.0f
        FP_ADD(FMT_S, 10, 4, 6), // 1.5f
        FP_ABS(FMT_S, 12, 6),    // 2.0f
        FP_NEG(FMT_S, 14, 4),    // -3.5f
        SWC1(8, 16, 16),
        SWC1(10, 20, 16),
        SWC1(12, 24, 16),
        SWC1(14, 28, 16),
        SW(17, 32, 16),
    };
    append_halt(code, kEntryAddr);

    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("x64 dynarec matches interpreter on multi-page FP matrix-vector kernel and vr_recompile", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 128;

    auto f32_bits = [](float f) { return std::bit_cast<uint32_t>(f); };

    // 4x4 matrix at 0x80010000 and 4-element vector at 0x80010040; output vector at 0x80010080.
    std::vector<uint32_t> data(32, 0);
    for (int i = 0; i < 16; ++i) data[i] = f32_bits(static_cast<float>((i % 5) - 2) * 0.5f + 0.25f);
    for (int i = 0; i < 4; ++i) data[16 + i] = f32_bits(static_cast<float>(i + 1) * 1.25f);
    tcfg.initial_data = {{0x80010000u, data}};

    // Place dot4 on page 0x80002000 and scale_accum on page 0x80003000 to exercise
    // hot cross-page calls, returns, live GPRs across COP1 ops, and branchless FP compares.
    constexpr uint32_t kDot4 = 0x80002000u;
    constexpr uint32_t kScaleAccum = 0x80003000u;

    // dot4($a0 = row_ptr, $a1 = vec_ptr) -> $f0 = dot product, preserves live loop GPRs
    std::vector<uint32_t> dot4 = {
        MTC1(0, 0),     // $f0 = 0.0f
        ADDIU(8, 0, 4), // $t0 = 4
        // loop (idx 2):
        LWC1(2, 0, 4), // $f2 = *row_ptr
        LWC1(4, 0, 5), // $f4 = *vec_ptr
        FP_MUL(FMT_S, 6, 2, 4),
        FP_ADD(FMT_S, 0, 0, 6),
        ADDIU(4, 4, 4),
        ADDIU(5, 5, 4),
        ADDIU(8, 8, -1),
        BNE(8, 0, -8), // back to idx 2
        NOP(),
        JR(31),
        NOP(),
    };

    // scale_accum($a0 = mat, $a1 = vec, $a2 = out, $a3 = iters):
    // loops across pages, clamps negative dot products to 0 via C.LT.S + BC1F
    std::vector<uint32_t> scale_accum = {
        ADDIU(29, 29, -32),
        SW(31, 0, 29),
        SW(16, 4, 29),
        SW(17, 8, 29),
        SW(18, 12, 29),
        SW(19, 16, 29),
        OR(16, 4, 0), // $s0 = mat
        OR(17, 5, 0), // $s1 = vec
        OR(18, 6, 0), // $s2 = out
        OR(19, 7, 0), // $s3 = iters
        MTC1(0, 12),  // $f12 = 0.0f
        // outer_loop (idx 11):
        ADDIU(20, 0, 0), // $s4 = row = 0
        ADDIU(21, 0, 4), // $s5 = 4
        // row_loop (idx 13):
        SLL(8, 20, 4),
        ADDU(4, 16, 8),
        OR(5, 17, 0),
        JAL_OP(kDot4),
        NOP(),
        FP_CMP(FMT_S, 0, 12, 0x0C), // C.LT.S $f0, 0.0f
        BC1F(2),
        NOP(),
        FP_ABS(FMT_S, 0, 0),
        SLL(9, 20, 2),
        ADDU(9, 18, 9),
        SWC1(0, 0, 9),
        ADDIU(20, 20, 1),
        BNE(20, 21, -14), // back to idx 13
        NOP(),
        ADDIU(19, 19, -1),
        BNE(19, 0, -19), // back to idx 11
        NOP(),
        LW(19, 16, 29),
        LW(18, 12, 29),
        LW(17, 8, 29),
        LW(16, 4, 29),
        LW(31, 0, 29),
        JR(31),
        ADDIU(29, 29, 32),
    };

    std::vector<uint32_t> main_code = {
        LUI(29, 0x8001),
        ORI(29, 29, 0x4000),
        LUI(4, 0x8001),
        ORI(5, 4, 0x0040),
        ORI(6, 4, 0x0080),
        ADDIU(7, 0, 50), // 50 iterations * 4 rows = 200 cross-page calls & returns
        JAL_OP(kScaleAccum),
        NOP(),
        // Also exercise integer checksum over the output words
        LUI(8, 0x8001),
        ORI(8, 8, 0x0080),
        LW(9, 0, 8),
        LW(10, 4, 8),
        LW(11, 8, 8),
        LW(12, 12, 8),
        XOR(13, 9, 10),
        XOR(13, 13, 11),
        XOR(13, 13, 12),
        SW(13, 16, 8),
    };
    append_halt(main_code, kEntryAddr);

    env.verify_equivalent(
        {
            {kEntryAddr, main_code},
            {kDot4, dot4},
            {kScaleAccum, scale_accum},
        },
        tcfg);
}

TEST_CASE("x64 dynarec handles COP1 unusable exception and interrupt delivery across branches", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 16;

    // General exception vector at 0x80000180: records Cause/EPC and dirty GPRs ($s0/$s1)
    // that were live across the faulting COP1 instruction, then halts cleanly.
    constexpr uint32_t kExcVector = 0x80000180u;
    std::vector<uint32_t> exc_handler = {
        LUI(8, 0x8001),
        SW(16, 0, 8), // $s0 must have been written back by raise_cop1_unusable slow path!
        SW(17, 4, 8), // $s1 must have been written back!
    };
    append_halt(exc_handler, kExcVector);

    // Disable CU1 via MTC0 Status = 0, leave dirty GPRs $s0/$s1 live in cache, then run ADD.S.
    constexpr uint32_t MTC0_STATUS = mips_r(16, 4, 9, 12, 0, 0); // mtc0 $t1, Status
    std::vector<uint32_t> main_code = {
        ADDIU(9, 0, 0),
        MTC0_STATUS,
        ADDIU(16, 0, 1234),     // dirty in regcache!
        ADDIU(17, 0, 5678),     // dirty in regcache!
        FP_ADD(FMT_S, 0, 0, 2), // must trap to 0x80000180 with $s0=1234, $s1=5678 visible!
        ADDIU(16, 0, 9999),     // must NOT execute
    };
    append_halt(main_code, kEntryAddr);

    env.verify_equivalent({{kEntryAddr, main_code}, {kExcVector, exc_handler}}, tcfg);
}

TEST_CASE("x64 dynarec J_IDLE preserves dirty cached GPRs before flushing", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 8;

    // Schedule a halt on an MMIO write that sets stop=true and next_interrupt=Count()+32
    // (without calling dynarec_stop immediately), then execute a dirty ADDIU right before J_IDLE.
    // The idle jump advances Count and triggers gen_interrupt -> dynarec_stop; the dirty GPR
    // cached in EAX must survive intact rather than being clobbered with next_interrupt - Count.
    constexpr uint32_t kArmStopPage = 0xBF01u;
    const uint32_t idle_addr = kEntryAddr + 4u * 4u;
    std::vector<uint32_t> code = {
        LUI(26, kArmStopPage),
        SW(0, 0, 26),        // arms stop + sets next_interrupt = Count() + 32
        ADDIU(8, 0, 0x1234), // dirty $t0 allocated in EAX right before J_IDLE
        ADDIU(9, 0, 0x5678), // dirty $t1
        J_OP(idle_addr),     // compiles as J_IDLE (self-loop with NOP delay slot)
        NOP(),
    };

    // Run dynarec directly with custom MMIO handler to verify $t0/$t1 aren't clobbered.
    env.cfg.float_exception_emulation = 0;
    env.cfg.is_compiled_jump_enabled = 1;
    Core::R4300::free_blocks();
    Core::Memory::init();
    Core::R4300::g_state.writemem[kArmStopPage] = []() {
        Core::R4300::g_state.stop = true;
        Core::R4300::g_state.next_interrupt = Core::R4300::Count() + 32;
    };
    std::memset(Core::R4300::g_state.rdram, 0, 0x40000);
    std::memset(Core::R4300::g_state.SP_DMEM, 0, sizeof(Core::R4300::g_state.SP_DMEM));
    for (uint32_t i = 0; i < 32; ++i)
    {
        Core::R4300::g_state.reg[i] = 0;
        Core::R4300::g_state.reg_cop0[i] = 0;
    }
    Core::R4300::Status() = 0x34000000;
    Core::R4300::Count() = 0x1000;
    Core::R4300::g_state.delay_slot = 0;
    Core::R4300::g_state.skip_jump = 0;
    Core::R4300::g_state.dynarec_interp = false;
    Core::R4300::g_state.stop = false;
    Core::R4300::g_state.fast_memory = true;
    Core::R4300::g_state.interpcore = false;
    Core::R4300::g_state.dynacore = 1;
    Core::Interrupt::init();
    Core::R4300::g_state.next_interrupt = 0x70000000u;

    const std::array<uint32_t, 4> boot = {
        LUI(26, static_cast<uint16_t>(kEntryAddr >> 16)),
        ORI(26, 26, static_cast<uint16_t>(kEntryAddr & 0xFFFFu)),
        JR(26),
        XOR(26, 26, 26),
    };
    for (size_t i = 0; i < boot.size(); ++i) Core::R4300::g_state.SP_DMEM[(0x40 / 4) + i] = boot[i];
    const uint32_t word_base = (kEntryAddr & 0x7FFFFFu) >> 2;
    for (size_t i = 0; i < code.size(); ++i) Core::R4300::g_state.rdram[word_base + i] = code[i];

    Core::R4300::init_blocks();
    Core::R4300::g_state.last_addr = 0xa4000040;
    Core::Dynarec::start();
    Core::R4300::free_blocks();

    CHECK(Core::R4300::g_state.reg[8] == 0x1234);
    CHECK(Core::R4300::g_state.reg[9] == 0x5678);
}

TEST_CASE("x64 dynarec direct cross-page *_OUT linking handles loops, wrapped entries, SMC, and subblocks", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 32;

    constexpr uint32_t kPage1 = kEntryAddr;         // 0x80001000 (caller)
    constexpr uint32_t kPage1Sub = 0x80001800u;     // second subblock in caller page
    constexpr uint32_t kPage1EndLoop = 0x80001FF0u; // ends with branch at 0x80001FFC
    constexpr uint32_t kPage2 = 0x80002000u;        // target page with wrapped mid-block entry
    constexpr uint32_t kPage2Entry = 0x80002010u;   // mid-block entry (after live reg defs)
    constexpr uint32_t kPage2Sub = 0x80002800u;     // second subblock in target page
    constexpr uint32_t kPage3Smc = 0x80003000u;     // SMC target page (KSEG0 + KSEG1 alias)
    constexpr uint32_t kPage4Branch = 0x80004000u;  // cross-page conditional branch target

    auto branch_off = [](uint32_t from_addr, uint32_t to_addr) -> int16_t {
        return static_cast<int16_t>(static_cast<int32_t>(to_addr - (from_addr + 4u)) >> 2);
    };

    // Page 2: starts at 0x80002000 (also serves as delay slot for branch at 0x80001FFC!).
    // 0x80002000: ADDIU $s3, $s3, 1     (harmless delay slot + live $s3)
    // 0x80002004: ADDIU $t4, $s0, 3     (caches $s0 and $t4)
    // 0x80002008: ADDIU $t5, $t4, 5
    // 0x8000200C: ADDIU $s1, $s1, 10
    // 0x80002010: ADDIU $s1, $s1, 7     <-- kPage2Entry: jumping here tests the wrapper
    // 0x80002014: ADDU  $s1, $s1, $t4   (uses $t4 from regcache if entered from 0x80002000!)
    // 0x80002018: JR    $ra
    // 0x8000201C: ADDIU $s2, $s2, 1
    std::vector<uint32_t> page2 = {
        ADDIU(19, 19, 1),
        ADDIU(12, 16, 3),
        ADDIU(13, 12, 5),
        ADDIU(17, 17, 10),
        ADDIU(17, 17, 7),
        ADDU(17, 17, 12),
        JR(31),
        ADDIU(18, 18, 1),
    };

    // Second subblock in Page 2 (at 0x80002800): triggers dynarec_begin_block on Page 2
    // while links into Page 2 are active.
    std::vector<uint32_t> page2_sub = {
        ADDIU(17, 17, 100),
        JR(31),
        ADDIU(18, 18, 2),
    };

    // Page 3 (0x80003000): self-modified via KSEG0 and later via KSEG1 alias (0xA0003000).
    std::vector<uint32_t> page3_smc = {
        ADDIU(20, 20, 1), // patched to ADDIU $s4, $s4, 17 (KSEG0), then ADDIU $s4, $s4, 257 (KSEG1)
        JR(31),
        ADDIU(20, 20, 2),
    };

    // Page 4 (0x80004000): cross-page branch target, jumps back to caller continuation via J_OUT.
    std::vector<uint32_t> page4_branch;
    // Filled after we know main's return label.

    // Second subblock in Page 1 (at 0x80001800): triggers dynarec_begin_block on Page 1
    // while links originating from Page 1 are active.
    std::vector<uint32_t> page1_sub = {
        ADDIU(21, 21, 55),
        JR(31),
        ADDIU(21, 21, 5),
    };

    // Page 1 end (0x80001FF0..0x80001FFC): loop ending with BNE_OUT at 0x80001FFC (page end - 4)
    // whose delay slot is 0x80002000 (ADDIU $s3, $s3, 1) and whose target is 0x80001FF0 (same page!).
    std::vector<uint32_t> page1_end = {
        ADDIU(22, 22, -1),                                  // 0x80001FF0: $s6--
        ADDIU(23, 23, 3),                                   // 0x80001FF4: $s7 += 3
        NOP(),                                              // 0x80001FF8
        BNE(22, 0, branch_off(0x80001FFCu, kPage1EndLoop)), // 0x80001FFC: BNE_OUT to 0x80001FF0
    };

    // Main code on Page 1 (0x80001000):
    // $s0 (16) = loop counter, $s1 (17)..$s7 (23) = accumulators, $t0 (8) = result base 0x80010000.
    std::vector<uint32_t> main_code;
    auto cur_addr = [&]() -> uint32_t { return kPage1 + static_cast<uint32_t>(main_code.size()) * 4u; };

    main_code.push_back(LUI(8, 0x8001));
    main_code.push_back(ADDIU(16, 0, 12)); // $s0 = 12 iterations
    main_code.push_back(ADDIU(12, 0, 9));  // $t4 = 9 (known value for mid-block entry)

    // Set FCR31 condition bit true (1.0 == 1.0) so BC1T_OUT is taken.
    main_code.push_back(LUI(9, 0x3F80));
    main_code.push_back(MTC1(9, 0));
    main_code.push_back(FP_CMP(FMT_S, 0, 0, 2)); // C.EQ.S $f0, $f0 -> true

    const uint32_t loop_top = cur_addr();
    // 1. JAL_OUT to Page 2 start (compiles Page 2 on iter 1, links on iter 2, direct E9 on iters 3..12)
    main_code.push_back(JAL_OP(kPage2));
    main_code.push_back(ADDIU(17, 17, 1));
    // 2. JAL_OUT to mid-block entry kPage2Entry (needs a wrapper)
    main_code.push_back(JAL_OP(kPage2Entry));
    main_code.push_back(NOP());
    // 3. JAL_OUT to Page 3 SMC target
    main_code.push_back(JAL_OP(kPage3Smc));
    main_code.push_back(NOP());

    // 4. Cross-page BC1T_OUT to Page 4 (which J_OUTs right back to after_bc1t)
    const uint32_t bc1t_addr = cur_addr();
    main_code.push_back(BC1T(branch_off(bc1t_addr, kPage4Branch)));
    main_code.push_back(ADDIU(21, 21, 1));
    const uint32_t after_bc1t = cur_addr();

    // 5. On iteration 8: trigger subblock compilation in Page 1 and Page 2 (unlinks active links!)
    main_code.push_back(ADDIU(9, 0, 8));
    main_code.push_back(BNE(16, 9, 5));
    main_code.push_back(NOP());
    main_code.push_back(JAL_OP(kPage1Sub)); // same-page subblock in caller page
    main_code.push_back(NOP());
    main_code.push_back(JAL_OP(kPage2Sub)); // cross-page subblock in target page
    main_code.push_back(NOP());

    // 6. On iteration 6: KSEG0 SMC on Page 3 while JAL_OUT kPage3Smc is directly linked!
    const uint32_t smc_word1 = ADDIU(20, 20, 17);
    main_code.push_back(ADDIU(9, 0, 6));
    main_code.push_back(BNE(16, 9, 5));
    main_code.push_back(NOP());
    main_code.push_back(LUI(10, 0x8000));
    main_code.push_back(LUI(11, static_cast<uint16_t>(smc_word1 >> 16)));
    main_code.push_back(ORI(11, 11, static_cast<uint16_t>(smc_word1 & 0xFFFFu)));
    main_code.push_back(SW(11, 0x3000, 10));

    // 7. On iteration 3: second KSEG0 SMC on Page 3 after re-linking to verify repeated invalidation/re-link.
    const uint32_t smc_word2 = ADDIU(20, 20, 257);
    main_code.push_back(ADDIU(9, 0, 3));
    main_code.push_back(BNE(16, 9, 5));
    main_code.push_back(NOP());
    main_code.push_back(LUI(10, 0x8000));
    main_code.push_back(LUI(11, static_cast<uint16_t>(smc_word2 >> 16)));
    main_code.push_back(ORI(11, 11, static_cast<uint16_t>(smc_word2 & 0xFFFFu)));
    main_code.push_back(SW(11, 0x3000, 10));

    // Loop decrement + repeat
    main_code.push_back(ADDIU(16, 16, -1));
    const uint32_t loop_bne = cur_addr();
    main_code.push_back(BNE(16, 0, branch_off(loop_bne, loop_top)));
    main_code.push_back(NOP());

    // 8. Exercise page-end branch at 0x80001FFC (4 iterations via BNE_OUT, then falls into kPage2 which JRs to $ra).
    main_code.push_back(ADDIU(22, 0, 4));
    main_code.push_back(JAL_OP(kPage1EndLoop));
    main_code.push_back(NOP());

    // Store all accumulators to RDRAM for verification.
    main_code.push_back(SW(17, 0, 8));
    main_code.push_back(SW(18, 4, 8));
    main_code.push_back(SW(19, 8, 8));
    main_code.push_back(SW(20, 12, 8));
    main_code.push_back(SW(21, 16, 8));
    main_code.push_back(SW(22, 20, 8));
    main_code.push_back(SW(23, 24, 8));
    append_halt(main_code, kPage1);

    page4_branch = {
        ADDIU(21, 21, 11),
        J_OP(after_bc1t),
        ADDIU(21, 21, 2),
    };

    env.verify_equivalent(
        {
            {kPage1, main_code},
            {kPage1Sub, page1_sub},
            {kPage1EndLoop, page1_end},
            {kPage2, page2},
            {kPage2Sub, page2_sub},
            {kPage3Smc, page3_smc},
            {kPage4Branch, page4_branch},
        },
        tcfg);

    // Separate KSEG1-alias SMC check (vs CachedInterp; PureInterp does not fetch KSEG1):
    // Compile both 0xA0003000 and 0x80003000, link JAL_OUT 0x80003000, then overwrite via 0xA0003000
    // so only invalid_code[0xA0003] is set; the linked 0x80003000 site must detect the alias invalidation.
    {
        DynarecTestConfig alias_cfg;
        alias_cfg.check_pure_interp = false;
        alias_cfg.rdram_check_base = 0x00010000u;
        alias_cfg.rdram_check_words = 8;

        constexpr uint32_t kKseg0Fn = 0x80003000u;
        const uint32_t patched_add = ADDIU(17, 17, 77);

        std::vector<uint32_t> fn = {
            ADDIU(17, 17, 5),
            JR(31),
            NOP(),
        };

        std::vector<uint32_t> driver = {
            LUI(8, 0x8001),
            // Compile KSEG1 alias page first (via JR) so that is_compiled_from(0xA0003000) is true.
            LUI(9, 0xA000),
            ORI(9, 9, 0x3000),
            JALR(31, 9),
            NOP(),
            // Call KSEG0 target in a 6-iteration loop via JAL_OUT so the direct E9 link is hot,
            // then on iter 3 write new code to KSEG1 0xA0003000.
            ADDIU(16, 0, 6),
        };
        const uint32_t alias_loop = kEntryAddr + static_cast<uint32_t>(driver.size()) * 4u;
        driver.push_back(JAL_OP(kKseg0Fn));
        driver.push_back(NOP());
        driver.push_back(ADDIU(9, 0, 3));
        driver.push_back(BNE(16, 9, 5));
        driver.push_back(NOP());
        driver.push_back(LUI(10, 0xA000));
        driver.push_back(LUI(11, static_cast<uint16_t>(patched_add >> 16)));
        driver.push_back(ORI(11, 11, static_cast<uint16_t>(patched_add & 0xFFFFu)));
        driver.push_back(SW(11, 0x3000, 10));
        driver.push_back(ADDIU(16, 16, -1));
        const uint32_t alias_bne = kEntryAddr + static_cast<uint32_t>(driver.size()) * 4u;
        driver.push_back(BNE(16, 0, branch_off(alias_bne, alias_loop)));
        driver.push_back(NOP());
        driver.push_back(SW(17, 0, 8));
        append_halt(driver, kEntryAddr);

        env.verify_equivalent({{kEntryAddr, driver}, {kKseg0Fn, fn}}, alias_cfg);
    }
}

TEST_CASE("x64 dynarec deduplicates COP1 checks and enforces CU1 via entry wrappers", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 32;

    // Seed input floats at 0x80010000: [2.0f, 3.0f, 5.0f, 7.0f].
    tcfg.initial_data = {
        {0x80010000u, {0x40000000u, 0x40400000u, 0x40A00000u, 0x40E00000u}},
    };

    constexpr uint32_t kExcVector = 0x80000180u;
    constexpr uint32_t kFpBlock = 0x80002000u;
    constexpr uint32_t MFC0_CAUSE = mips_r(16, 0, 27, 13, 0, 0);  // mfc0 $k1, Cause
    constexpr uint32_t MFC0_EPC = mips_r(16, 0, 26, 14, 0, 0);    // mfc0 $k0, EPC
    constexpr uint32_t MTC0_STATUS = mips_r(16, 4, 27, 12, 0, 0); // mtc0 $k1, Status
    constexpr uint32_t ERET_OP = mips_r(16, 16, 0, 0, 0, 0x18);

    // Exception handler: logs (EPC, Cause) to 0x80010040 + $s7*8, increments $s7,
    // re-enables CU1 (Status = 0x34000000, clearing EXL), and resumes faulting instruction via ERET.
    std::vector<uint32_t> exc_handler = {
        LUI(26, 0x8001),
        ORI(26, 26, 0x0040),
        SLL(27, 23, 3), // $k1 = $s7 * 8
        ADDU(25, 26, 27),
        MFC0_EPC,
        SW(26, 0, 25),
        MFC0_CAUSE,
        SW(27, 4, 25),
        ADDIU(23, 23, 1),
        LUI(27, 0x3400),
        MTC0_STATUS, // re-enable CU1 + FR=1, clear EXL
        ERET_OP,
        NOP(),
    };

    // Target FP block at 0x80002000:
    // +0x00: LWC1  $f0, 0($s0)     (inline CU1 check)
    // +0x04: LWC1  $f2, 4($s0)     (deduplicated -> checked by the wrapper)
    // +0x08: ADD.S $f4, $f0, $f2   (deduplicated -> checked by the wrapper) <-- mid-run jump target!
    // +0x0C: MUL.S $f4, $f4, $f2   (deduplicated -> checked by the wrapper)
    // +0x10: C.EQ.S $f4, $f4       (deduplicated -> checked by the wrapper)
    // +0x14: BC1T  +2              (deduplicated -> jumps to +0x20)
    // +0x18:   ADD.S $f4, $f4, $f0 (delay slot of BC1T, deduplicated!)
    // +0x1C: ADDIU $s5, $s5, 999   (skipped by BC1T)
    // +0x20: SWC1  $f4, 16($s0)    (after branch: inline CU1 check)
    // +0x24: ADDIU $s5, $s5, 13    (non-COP1 -> resets cop1_checked!) <-- jump target with CU1=0!
    // +0x28: MUL.S $f6, $f4, $f0   (must emit inline CU1 check, so ADDIU runs BEFORE MUL.S traps!)
    // +0x2C: SWC1  $f6, 20($s0)    (deduplicated)
    // +0x30: JR    $ra
    // +0x34: NOP
    std::vector<uint32_t> fp_block = {
        LWC1(0, 0, 16),
        LWC1(2, 4, 16),
        FP_ADD(FMT_S, 4, 0, 2),
        FP_MUL(FMT_S, 4, 4, 2),
        FP_CMP(FMT_S, 4, 4, 2), // C.EQ.S -> true
        BC1T(2),
        FP_ADD(FMT_S, 4, 4, 0),
        ADDIU(21, 21, 999),
        SWC1(4, 16, 16),
        ADDIU(21, 21, 13),
        FP_MUL(FMT_S, 6, 4, 0),
        SWC1(6, 20, 16),
        JR(31),
        NOP(),
    };

    constexpr uint32_t MTC0_STATUS_T1 = mips_r(16, 4, 9, 12, 0, 0); // mtc0 $t1, Status
    std::vector<uint32_t> main_code = {
        LUI(16, 0x8001), // $s0 = 0x80010000
        // 1. Call full FP block with CU1=1 so all deduplicated sites & wrappers are compiled.
        JAL_OP(kFpBlock),
        NOP(),
        // 2. Disable CU1 and jump directly into deduplicated ADD.S at kFpBlock + 0x08 via JAL_OUT.
        //    The wrapper must catch CU1=0 with EPC == kFpBlock + 0x08, handler re-enables CU1 + ERET.
        ADDIU(9, 0, 0),
        MTC0_STATUS_T1,
        JAL_OP(kFpBlock + 0x08u),
        NOP(),
        // 3. Disable CU1 and jump via JALR directly into deduplicated MUL.S at kFpBlock + 0x0C.
        ADDIU(9, 0, 0),
        MTC0_STATUS_T1,
        LUI(10, static_cast<uint16_t>(kFpBlock >> 16)),
        ORI(10, 10, 0x000Cu),
        JALR(31, 10),
        NOP(),
        // 4. Disable CU1 and jump to non-COP1 ADDIU at kFpBlock + 0x24:
        //    ADDIU must execute ($s5 += 13) without trapping, then MUL.S at +0x28 must trap!
        ADDIU(9, 0, 0),
        MTC0_STATUS_T1,
        JAL_OP(kFpBlock + 0x24u),
        NOP(),
        // Save $s5 (ADDIU counter) and $s7 (exception count) to RDRAM.
        SW(21, 24, 16),
        SW(23, 28, 16),
    };
    append_halt(main_code, kEntryAddr);

    env.verify_equivalent({{kEntryAddr, main_code}, {kFpBlock, fp_block}, {kExcVector, exc_handler}}, tcfg);
}

TEST_CASE("x64 dynarec intra-block liveness and clean-first eviction preserve all live values", "[dynarec]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 32;

    // Seed clean read-only inputs $s0..$s7 (regs 16..23) with full 64-bit patterns.
    tcfg.initial_reg[16] = 0x0000000112345678LL;
    tcfg.initial_reg[17] = -0x0000000287654321LL;
    tcfg.initial_reg[18] = 0x000000000FEDCBA9LL;
    tcfg.initial_reg[19] = 0x7FFFFFFF80000001LL;
    tcfg.initial_reg[20] = 0x0000000500000007LL;
    tcfg.initial_reg[21] = 0x0000000000000005LL; // shift amount
    tcfg.initial_reg[22] = 0x123456789ABCDEF0LL;
    tcfg.initial_reg[23] = 0x0000000013579BDFLL;

    // Straight-line high-register-pressure block mixing >14 distinct GPRs (exceeding the 9 host GPRs),
    // clean read-only inputs, dead dirty 32-bit and 64-bit temps overwritten later, fixed-register ops
    // (SLLV/MULT), mid-block jump entry, and branch delay-slot overwrite.
    std::vector<uint32_t> code;
    auto cur_addr = [&]() -> uint32_t { return kEntryAddr + static_cast<uint32_t>(code.size()) * 4u; };

    // Loop twice so both full straight-line entry and mid-block jump entry are exercised.
    code.push_back(ADDIU(4, 0, 2)); // $a0 = 2 iterations
    const uint32_t loop_start = cur_addr();

    // Create dirty temps $at(1), $v0(2), $v1(3), $t0(8)..$t7(15) that die before being overwritten.
    code.push_back(ADDIU(1, 16, 11)); // $at = $s0 + 11 (dirty)
    code.push_back(ADDU(2, 17, 1));   // $v0 = $s1 + $at ($at is read as 2nd op, then DEAD!)
    code.push_back(DADDU(8, 16, 22)); // $t0 = dirty 64-bit value (will be DEAD after next use)
    code.push_back(DADDU(9, 8, 17));  // $t1 = dirty 64-bit value ($t0 DEAD after this!)
    code.push_back(SLLV(10, 2, 21));  // $t2 = $v0 << $s5 (uses ECX; forces eviction!)
    code.push_back(XOR(11, 10, 18));  // $t3 = $t2 ^ $s2 ($t2 DEAD after this!)
    code.push_back(ADDU(12, 11, 19)); // $t4 = $t3 + $s3 ($t3 DEAD after this!)
    code.push_back(SUBU(13, 12, 20)); // $t5 = $t4 - $s4 ($t4 DEAD after this!)
    code.push_back(OR(14, 13, 23));   // $t6 = $t5 | $s7 ($t5 DEAD after this!)
    code.push_back(MULT(14, 18));     // forces EAX/EDX eviction while $at,$t0,$t2,$t3,$t4,$t5 are dead!
    code.push_back(MFLO(15));         // $t7 = lo
    code.push_back(MFHI(3));          // $v1 = hi

    // Mid-block jump target (for iter 2 test below): overwrites all the dead temps!
    const uint32_t mid_overwrite = cur_addr();
    code.push_back(ADDIU(1, 15, 3));  // overwrites $at
    code.push_back(ADDU(8, 1, 3));    // overwrites $t0 (old 64-bit value is dead)
    code.push_back(ADDU(10, 8, 14));  // overwrites $t2
    code.push_back(ADDU(11, 10, 9));  // overwrites $t3 (reads $t1 low half, proving $t1 survived!)
    code.push_back(ADDU(12, 11, 16)); // overwrites $t4
    code.push_back(ADDU(13, 12, 17)); // overwrites $t5

    // Accumulate into $a1(5) and 64-bit $a2(6) so every surviving reg is observable.
    code.push_back(ADDU(5, 5, 13));
    code.push_back(DADDU(6, 6, 9));

    // Branch with delay slot overwriting $t3(11), followed by another overwrite of $t3 on fallthrough.
    // On taken branch, delay-slot $t3 MUST survive (delay-slot live_after = ALL_REGS)!
    code.push_back(ADDIU(4, 4, -1));
    const uint32_t bne_addr = cur_addr();
    code.push_back(BNE(4, 0, static_cast<int16_t>(static_cast<int32_t>(loop_start - (bne_addr + 4u)) >> 2)));
    code.push_back(ADDIU(11, 5, 77)); // delay slot writes $t3 = $a1 + 77

    // Fallthrough: save delay-slot $t3 FIRST before overwriting, proving it wasn't dropped!
    code.push_back(ADDU(7, 11, 0));   // $a3 = $t3 from delay slot
    code.push_back(ADDIU(11, 0, 99)); // overwrites $t3 on fallthrough

    // Jump once into mid_overwrite (using $t4/$t5/$t6/$t7/$v1/$t1 already in memory) to verify the wrapper!
    // Put $a0 = 1 in the delay slot so the loop decrements $a0 to 0 and exits immediately.
    code.push_back(BNE(24, 0, 3)); // $t8 != 0 -> done
    code.push_back(NOP());
    code.push_back(ADDIU(24, 0, 1)); // $t8 = 1
    code.push_back(J_OP(mid_overwrite));
    code.push_back(ADDIU(4, 0, 1));

    code.push_back(LUI(25, 0x8001));
    code.push_back(SW(5, 0, 25));
    code.push_back(SD(6, 8, 25));
    code.push_back(SW(7, 16, 25));
    code.push_back(SW(11, 20, 25));
    code.push_back(SW(13, 24, 25));
    append_halt(code, kEntryAddr);

    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("x64 dynarec XMM FPR caching handles pressure, FR=0/1 aliasing, and wrapper reloads", "[dynarec]")
{
    CoreTestEnv env;

    // 1. High XMM register pressure (>16 live/evicted FPRs across xmm4..xmm15),
    //    mixing .S/.D, LWC1/SWC1/LDC1/SDC1, MFC1/MTC1/DMFC1/DMTC1, CVT, and mid-block wrapper reload.
    {
        DynarecTestConfig tcfg;
        tcfg.rdram_check_base = 0x00010000u;
        tcfg.rdram_check_words = 64;

        std::vector<uint32_t> seed_floats;
        for (int i = 0; i < 16; ++i)
        {
            float v = 1.25f * static_cast<float>(i + 1) - 4.5f;
            seed_floats.push_back(std::bit_cast<uint32_t>(v));
        }
        tcfg.initial_data = {{0x80010000u, seed_floats}};

        std::vector<uint32_t> code;
        auto cur_addr = [&]() -> uint32_t { return kEntryAddr + static_cast<uint32_t>(code.size()) * 4u; };

        code.push_back(LUI(16, 0x8001)); // $s0 = 0x80010000
        // Load 16 distinct single-precision FPRs ($f0..$f15) into the 12-slot XMM cache (forces eviction!).
        for (uint8_t f = 0; f < 16; ++f) code.push_back(LWC1(f, static_cast<int16_t>(f * 4), 16));

        // Perform chains touching all 16 FPRs (including $f0 direct slot, fd==fs in-place, fd==ft, and evictions).
        code.push_back(FP_ADD(FMT_S, 0, 0, 1)); // $f0 += $f1 (in-place $f0)
        code.push_back(FP_MUL(FMT_S, 2, 2, 3)); // $f2 *= $f3
        code.push_back(FP_SUB(FMT_S, 4, 5, 4)); // $f4 = $f5 - $f4 (fd == ft)
        code.push_back(FP_ADD(FMT_S, 6, 6, 7)); // $f6 += $f7
        code.push_back(FP_MUL(FMT_S, 8, 8, 9)); // $f8 *= $f9
        code.push_back(FP_ADD(FMT_S, 10, 10, 11));
        code.push_back(FP_SUB(FMT_S, 12, 12, 13));
        code.push_back(FP_MUL(FMT_S, 14, 14, 15));

        // Mid-block jump target where $f0,$f2,$f4,$f6,$f8,$f10,$f12,$f14 are live in XMM cache!
        const uint32_t mid_fp = cur_addr();
        code.push_back(FP_ADD(FMT_S, 0, 0, 2));
        code.push_back(FP_ADD(FMT_S, 4, 4, 6));
        code.push_back(FP_ADD(FMT_S, 8, 8, 10));
        code.push_back(FP_ADD(FMT_S, 12, 12, 14));
        code.push_back(FP_ADD(FMT_S, 0, 0, 4));
        code.push_back(FP_ADD(FMT_S, 8, 8, 12));
        code.push_back(FP_ADD(FMT_S, 0, 0, 8));
        code.push_back(FP_ABS(FMT_S, 1, 0));
        code.push_back(FP_NEG(FMT_S, 3, 1));
        code.push_back(FP_MOV(FMT_S, 5, 3));
        code.push_back(FP_SQRT(FMT_S, 7, 1));
        code.push_back(FP_CVT_D(FMT_S, 16, 7)); // float -> double $f16
        code.push_back(FP_CVT_D(FMT_S, 18, 0)); // float -> double $f18
        code.push_back(FP_ADD(FMT_D, 16, 16, 18));
        code.push_back(FP_MUL(FMT_D, 20, 16, 18));
        code.push_back(FP_CVT_S(FMT_D, 9, 20));   // double -> float $f9
        code.push_back(FP_TRUNC_W(FMT_S, 11, 9)); // float -> int32 in $f11
        code.push_back(MFC1(17, 11));             // XMM -> GPR
        code.push_back(ADDIU(17, 17, 19));
        code.push_back(MTC1(17, 13));            // GPR -> XMM
        code.push_back(FP_CVT_S(FMT_W, 13, 13)); // int32 -> float in-place
        code.push_back(DMFC1(18, 20));           // 64-bit XMM -> GPR
        code.push_back(DMTC1(18, 22));           // 64-bit GPR -> XMM
        code.push_back(SDC1(22, 64, 16));
        code.push_back(LDC1(24, 64, 16));
        code.push_back(FP_ADD(FMT_D, 24, 24, 16));
        code.push_back(SDC1(24, 72, 16));
        code.push_back(SWC1(0, 80, 16));
        code.push_back(SWC1(5, 84, 16));
        code.push_back(SWC1(9, 88, 16));
        code.push_back(SWC1(13, 92, 16));

        // Loop once into mid_fp via J to verify that the wrapper reloads cached XMM registers!
        code.push_back(BNE(19, 0, 3));
        code.push_back(NOP());
        code.push_back(ADDIU(19, 0, 1));
        code.push_back(J_OP(mid_fp));
        code.push_back(NOP());

        append_halt(code, kEntryAddr);
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }

    // 2. Status.FR=0 <-> FR=1 odd/even slot aliasing (LDC1/MFC1/MTC1/ADD.D/LWC1/SDC1).
    {
        DynarecTestConfig tcfg;
        tcfg.rdram_check_base = 0x00010000u;
        tcfg.rdram_check_words = 32;

        const double d1 = 3.141592653589793;
        const double d2 = -2.718281828459045;
        const uint64_t b1 = std::bit_cast<uint64_t>(d1);
        const uint64_t b2 = std::bit_cast<uint64_t>(d2);
        // N64 big-endian word order for LDC1: high word at +0, low word at +4.
        tcfg.initial_data = {
            {0x80010000u, {static_cast<uint32_t>(b1 >> 32), static_cast<uint32_t>(b1), static_cast<uint32_t>(b2 >> 32),
                              static_cast<uint32_t>(b2), 0x3F800000u, 0x40400000u}}};

        constexpr uint32_t MTC0_STATUS_T0 = mips_r(16, 4, 8, 12, 0, 0); // mtc0 $t0, Status
        std::vector<uint32_t> code = {
            LUI(16, 0x8001),
            // Switch to FR=0 (CU1=1, FR=0 -> 0x30000000).
            LUI(8, 0x3000),
            MTC0_STATUS_T0,
            // Load double $f0 (fgr_64[0]), then immediately read its low ($f0) and high ($f1) words via MFC1!
            LDC1(0, 0, 16),
            MFC1(17, 0), // must flush double $f0 and read low 32 bits
            MFC1(18, 1), // must read high 32 bits of fgr_64[0]
            // Flip sign bit in $f1 (upper 32 bits of double $f0 in FR=0!) via MTC1, then use double $f0!
            LUI(9, 0x8000),
            XOR(19, 18, 9),
            MTC1(19, 1),
            LDC1(2, 8, 16),
            FP_ADD(FMT_D, 4, 0, 2), // must see negated $f0 from MTC1 $f1!
            SDC1(4, 32, 16),
            // Write two singles ($f6, $f7) and store as double $f6 (aliases both in FR=0!).
            LWC1(6, 16, 16),
            LWC1(7, 20, 16),
            SDC1(6, 40, 16),
            // Switch back to FR=1 (0x34000000): $f0 and $f1 are now independent 64-bit slots.
            LUI(8, 0x3400),
            MTC0_STATUS_T0,
            LDC1(0, 0, 16),
            MTC1(19, 1), // must NOT clobber double $f0 in FR=1!
            FP_ADD(FMT_D, 2, 0, 0),
            SDC1(2, 48, 16),
            SW(17, 56, 16),
            SW(18, 60, 16),
        };
        append_halt(code, kEntryAddr);
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }

    // 3. float_exception_emulation raw-store visibility on NaN output (0.0f / 0.0f) + prior dirty FPR write-back.
    {
        DynarecTestConfig tcfg;
        tcfg.float_exception_emulation = true;
        tcfg.rdram_check_base = 0x00010000u;
        tcfg.rdram_check_words = 16;
        tcfg.initial_data = {{0x80010000u, {0x00000000u, 0x3FC00000u, 0x40200000u}}}; // 0.0f, 1.5f, 2.5f

        constexpr uint32_t kExcVector = 0x80000180u;
        std::vector<uint32_t> exc_handler = {
            LUI(8, 0x8001),
            SWC1(4, 16, 8), // raw NaN result in $f4 must be visible!
            SWC1(6, 20, 8), // prior dirty $f6 must have been written back!
        };
        append_halt(exc_handler, kExcVector);

        std::vector<uint32_t> main_code = {
            LUI(16, 0x8001),
            LWC1(0, 0, 16),         // $f0 = 0.0f
            LWC1(2, 4, 16),         // $f2 = 1.5f
            LWC1(8, 8, 16),         // $f8 = 2.5f
            FP_ADD(FMT_S, 6, 2, 8), // dirty $f6 = 4.0f in XMM cache
            FP_DIV(FMT_S, 4, 0, 0), // 0.0f / 0.0f -> NaN -> fail_float_output (must expose raw NaN in $f4 & $f6!)
            SWC1(6, 24, 16),        // must NOT execute
        };
        append_halt(main_code, kEntryAddr);
        env.verify_equivalent({{kEntryAddr, main_code}, {kExcVector, exc_handler}}, tcfg);
    }
}

TEST_CASE("x64 dynarec matches interpreter across all setcc branch and SLT conditions", "[dynarec][asmjit]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 16;

    // Cover negative, zero, positive, and 64-bit sign/unsigned boundary inputs.
    tcfg.initial_reg[1] = 0;
    tcfg.initial_reg[2] = -1;
    tcfg.initial_reg[3] = 1;
    tcfg.initial_reg[4] = INT64_MIN;
    tcfg.initial_reg[5] = INT64_MAX;
    tcfg.initial_reg[6] = 0x00000000'FFFFFFFFLL;

    std::vector<uint32_t> code = {
        LUI(16, 0x8001),
        // Exercise set_reg32_cc (set_reg8_cc + movzx) with signed and unsigned extremes.
        SLT(8, 4, 5),   // INT64_MIN < INT64_MAX -> 1
        SLT(9, 5, 4),   // INT64_MAX < INT64_MIN -> 0
        SLTU(10, 5, 4), // INT64_MAX <u 0x8000... -> 1
        SLTU(11, 2, 1), // -1 <u 0 -> 0
        SLT(12, 2, 6),  // -1 < 0xFFFFFFFF -> 1
        SLTU(13, 2, 6), // 0xFFFF... <u 0x0000FFFF... -> 0
        SLTI(14, 2, 0), // -1 < 0 -> 1
        SLTIU(15, 6, -1),

        // Accumulate a bitmask using BLTZ/BGEZ/BLEZ/BGTZ/BEQ/BNE (exercises set_reg8_cc on branch_result_reg).
        ADDIU(17, 0, 0),
        BLTZ(4, 2),
        NOP(),
        ORI(17, 17, 0x01), // skipped if taken
        ORI(17, 17, 0x02),
        BGEZ(1, 2),
        NOP(),
        ORI(17, 17, 0x04), // skipped if taken
        ORI(17, 17, 0x08),
        BLEZ(1, 2),
        NOP(),
        ORI(17, 17, 0x10), // skipped if taken
        ORI(17, 17, 0x20),
        BGTZ(3, 2),
        NOP(),
        ORI(17, 17, 0x40), // skipped if taken
        ORI(17, 17, 0x80),
        BEQ(1, 0, 2),
        NOP(),
        ORI(17, 17, 0x100), // skipped if taken
        ORI(17, 17, 0x200),
        BNE(2, 3, 2),
        NOP(),
        ORI(17, 17, 0x400), // skipped if taken
        ORI(17, 17, 0x800),

        SW(8, 0, 16),
        SW(9, 4, 16),
        SW(10, 8, 16),
        SW(11, 12, 16),
        SW(12, 16, 16),
        SW(13, 20, 16),
        SW(14, 24, 16),
        SW(15, 28, 16),
        SW(17, 32, 16),
    };
    append_halt(code, kEntryAddr);
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE(
    "x64 dynarec keeps reused AsmJitCode clean across multiple blocks, slow paths, and wrappers", "[dynarec][asmjit]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.float_exception_emulation = true;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 16;
    tcfg.initial_data = {{0x80010000u, {0x40000000u, 0x40400000u, 0x00000000u}}}; // 2.0f, 3.0f, 0.0f

    constexpr uint32_t kBlockA = 0x80001000u;
    constexpr uint32_t kBlockB = 0x80002000u;

    // Block A: emits a .slow path (FP exception emulation enabled) and jumps to Block B.
    std::vector<uint32_t> block_a = {
        LUI(16, 0x8001),
        LWC1(0, 0, 16),         // 2.0f
        LWC1(2, 4, 16),         // 3.0f
        FP_MUL(FMT_S, 4, 0, 2), // 6.0f (triggers SlowPath emission in Block A)
        SWC1(4, 16, 16),
        J_OP(kBlockB),
        ADDIU(18, 0, 7),
    };

    // Block B: loops with dirty GPRs (exercises entry wrappers) with no .slow path of its own.
    std::vector<uint32_t> block_b = {
        ADDIU(19, 0, 0),
        ADDIU(20, 0, 4),
        // loop target:
        DADDIU(19, 19, 10),
        ADDIU(20, 20, -1),
        BNE(20, 0, -3),
        NOP(),
        SW(19, 20, 16),
        SW(18, 24, 16),
    };
    append_halt(block_b, kBlockB);

    env.verify_equivalent({{kBlockA, block_a}, {kBlockB, block_b}}, tcfg);
}

TEST_CASE("x64 dynarec resolves intra-block and cross-fragment interrupts and guest jumps", "[dynarec][asmjit]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 16;

    // Exercise:
    // 1. Forward + backward intra-fragment branches (both unwrapped direct Label jumps and wrapped loop back-edge).
    // 2. Interrupt delivery emitted in the first fragment (Label) and reused by a later fragment (patch_rel32).
    std::vector<uint32_t> code = {
        LUI(16, 0x8001),
        ADDIU(8, 0, 0),  // accumulator
        ADDIU(9, 0, 3),  // outer count
        ADDIU(10, 0, 0), // skip flag
        // Branch forward inside the same fragment (unwrapped target).
        BEQ(10, 0, 2),
        NOP(),
        ADDIU(8, 8, 99), // skipped
        // Target of forward branch & loop header (wrapped target with live dirty GPRs).
        DADDIU(8, 8, 5),
        ADDIU(9, 9, -1),
        BNE(9, 0, -3),
        NOP(),
        // Conditional branch to a later fragment in the same page.
        ADDIU(11, 0, 1),
        BNE(11, 0, 2),
        NOP(),
        ADDIU(8, 8, 77), // skipped
        SW(8, 0, 16),
        SW(9, 4, 16),
    };
    append_halt(code, kEntryAddr);
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("x64 dynarec sign-extension tracking preserves 64-bit values and mid-block entries", "[dynarec][asmjit]")
{
    CoreTestEnv env;

    // 1. Chained 32-bit sign-extended producers + 64-bit non-sign-extended inputs.
    {
        DynarecTestConfig tcfg;
        tcfg.rdram_check_base = 0x00010000u;
        tcfg.rdram_check_words = 16;
        tcfg.initial_reg[1] = static_cast<int64_t>(0x12345678'9ABCDEF0ULL);
        tcfg.initial_reg[2] = static_cast<int64_t>(0x00000000'FFFFFFFFULL);
        tcfg.initial_reg[3] = static_cast<int64_t>(0xFFFFFFFF'7FFFFFFFULL);

        std::vector<uint32_t> code = {
            LUI(16, 0x8001),
            // Negative sign-extended chain (safe to elide movsxd).
            LUI(8, 0x8000),
            ADDIU(8, 8, 0x1234),
            SLL(9, 8, 0),
            ADDU(10, 9, 0),
            SUBU(11, 10, 0),
            ADDIU(12, 11, 0),
            // Non-sign-extended 64-bit inputs (must still emit movsxd!).
            SLL(13, 1, 0),
            ADDIU(14, 2, 0),
            ADDU(15, 3, 0),
            SUBU(17, 1, 0),
            SRA(18, 2, 0),
            // Store full 64-bit results.
            SD(8, 0, 16),
            SD(12, 8, 16),
            SD(13, 16, 16),
            SD(14, 24, 16),
            SD(15, 32, 16),
            SD(17, 40, 16),
            SD(18, 48, 16),
        };
        append_halt(code, kEntryAddr);
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }

    // 2. Mid-block jump (jr) landing right on an instruction that elided movsxd,
    //    with a non-sign-extended 64-bit value loaded into the register.
    {
        DynarecTestConfig tcfg;
        tcfg.rdram_check_base = 0x00010000u;
        tcfg.rdram_check_words = 8;
        tcfg.initial_reg[1] = 1; // take jump on entry
        tcfg.initial_reg[2] = static_cast<int64_t>(0x00000000'80000001ULL);
        constexpr uint32_t kMidBlockTarget = kEntryAddr + 4 * 6; // SLL(8, 8, 0)

        std::vector<uint32_t> code = {
            LUI(16, 0x8001),
            LUI(8, 0x8000), // sign-extends $t0
            BNE(1, 0, 2),   // jump over ADDIU to target? No, enter via JR below:
            NOP(),
            // Reachable path that skips the JR:
            SLL(8, 8, 0),
            ADDIU(8, 8, 0),
            // kMidBlockTarget:
            SLL(8, 8, 0),
            SD(8, 0, 16),
        };
        append_halt(code, kEntryAddr);

        // Indirect entry stub that sets non-sign-extended $t0 and jumps to kMidBlockTarget.
        constexpr uint32_t kEntryStub = 0x80001000u;
        std::vector<uint32_t> stub = {
            DADDU(8, 2, 0), // $t0 = 0x00000000'80000001 (NOT sign-extended!)
            LUI(17, static_cast<uint16_t>(kMidBlockTarget >> 16)),
            ORI(17, 17, static_cast<uint16_t>(kMidBlockTarget & 0xFFFF)),
            JR(17),
            LUI(16, 0x8001),
        };
        env.verify_equivalent({{kEntryAddr, code}, {kEntryStub, stub}}, tcfg);
    }
}

TEST_CASE("x64 dynarec JumpCache invalidates on SMC and handles JR/JALR interrupt SlowPath", "[dynarec][asmjit]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 16;

    // Target page (Block B) returns via JR $ra.
    constexpr uint32_t kBlockB = 0x80002000u;
    std::vector<uint32_t> block_b = {
        ADDIU(8, 8, 1), // patched to ADDIU(8, 8, 42) via SW between calls
        JR(31),
        NOP(),
    };

    // Main block (Block A):
    // 1. JALR to Block B (populates JumpCache for kBlockB).
    // 2. Patch Block B's first instruction using SW (triggers dynarec_mem_invalidate -> epoch bump).
    // 3. JALR to Block B again (must NOT hit stale JumpCache entry!).
    std::vector<uint32_t> block_a = {
        LUI(16, 0x8001),
        ADDIU(8, 0, 0),
        LUI(17, static_cast<uint16_t>(kBlockB >> 16)),
        ORI(17, 17, static_cast<uint16_t>(kBlockB & 0xFFFF)),
        // Call 1: warms JumpCache for kBlockB (adds 1).
        JALR(31, 17),
        NOP(),
        SW(8, 0, 16), // expect 1
        // Patch first instruction of Block B to ADDIU(8, 8, 42).
        LUI(18, static_cast<uint16_t>(ADDIU(8, 8, 42) >> 16)),
        ORI(18, 18, static_cast<uint16_t>(ADDIU(8, 8, 42) & 0xFFFF)),
        SW(18, 0, 17),
        // Call 2: must see patched instruction (adds 42 -> 43).
        JALR(31, 17),
        NOP(),
        SW(8, 4, 16), // expect 43
    };
    append_halt(block_a, kEntryAddr);

    env.verify_equivalent({{kEntryAddr, block_a}, {kBlockB, block_b}}, tcfg);
}

TEST_CASE("x64 dynarec JR inline cache handles polymorphic returns and direct loop reload stubs", "[dynarec][asmjit]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 16;
    tcfg.initial_data = {{0x80010000u, {0x3F800000u, 0x40000000u}}}; // 1.0f, 2.0f

    // Shared callee on a separate page: returns via JR $ra (exercises monomorphic + polymorphic IC).
    constexpr uint32_t kCallee = 0x80002000u;
    std::vector<uint32_t> callee = {
        ADDIU(8, 8, 1),
        JR(31),
        NOP(),
    };

    // Alternate between two call sites twice to exercise both IC ways on hits.
    // Then loop with dirty GPRs + dirty XMM FPR across a wrapped loop header.
    std::vector<uint32_t> main_code = {
        LUI(16, 0x8001),
        ADDIU(8, 0, 0),
        LUI(17, static_cast<uint16_t>(kCallee >> 16)),
        ORI(17, 17, static_cast<uint16_t>(kCallee & 0xFFFF)),
        ADDIU(4, 0, 2),
        // Call site 1:
        JALR(31, 17),
        NOP(),
        // Call site 2:
        JALR(31, 17),
        NOP(),
        ADDIU(4, 4, -1),
        BNE(4, 0, -6),
        NOP(),
        SW(8, 8, 16), // expect 4
        // Loop with live dirty GPR ($s3) and live dirty FPR ($f2):
        LWC1(2, 0, 16), // $f2 = 1.0f
        LWC1(4, 4, 16), // $f4 = 2.0f
        ADDIU(19, 0, 4),
        // Loop header (wrapped, with both GPR and XMM):
        FP_ADD(FMT_S, 2, 2, 4), // $f2 += 2.0f
        DADDIU(8, 8, 3),
        ADDIU(19, 19, -1),
        BNE(19, 0, -4),
        NOP(),
        SWC1(2, 16, 16), // expect 9.0f
        SW(8, 20, 16),   // expect 14
    };
    append_halt(main_code, kEntryAddr);

    env.verify_equivalent({{kEntryAddr, main_code}, {kCallee, callee}}, tcfg);
}

TEST_CASE("x64 dynarec handles nested JAL returns and a rewritten return address", "[dynarec][return]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    constexpr uint32_t outer = 0x80002000;
    constexpr uint32_t inner = outer + 0x100;
    std::vector<uint32_t> main = {
        ADDIU(4, 0, 4),
        JAL_OP(outer),
        NOP(),
        ADDIU(8, 8, 1),
        ADDIU(9, 9, 1),
        ADDIU(4, 4, -1),
        BNE(4, 0, -6),
        NOP(),
    };
    append_halt(main, kEntryAddr);

    // On the last iteration, the outer callee returns one instruction past its link.
    const std::vector<ProgramPlacement> programs = {
        {kEntryAddr, main},
        {outer, {DADDIU(16, 31, 0), JAL_OP(inner), NOP(), DADDIU(31, 16, 0), ADDIU(17, 4, -1), BNE(17, 0, 2), NOP(),
                    ADDIU(31, 31, 4), JR(31), NOP()}},
        {inner, {ADDIU(10, 10, 1), JR(31), ADDIU(31, 0, 0)}},
    };

    env.verify_equivalent(programs, cfg);
    const auto result = env.run_once(programs, cfg, ExecEngine::Dynarec);
    CHECK(result.reg[8] == 3);
    CHECK(result.reg[9] == 4);
    CHECK(result.reg[10] == 4);
}

TEST_CASE("x64 dynarec JAL returns see changes to the caller's code", "[dynarec][return][smc]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    constexpr uint32_t callee = 0x80002000;
    constexpr uint32_t replacement = ADDIU(8, 8, 10);
    std::vector<uint32_t> main = {
        ADDIU(4, 0, 3),
        JAL_OP(callee),
        NOP(),
        ADDIU(8, 8, 1),
        ADDIU(4, 4, -1),
        BNE(4, 0, -5),
        NOP(),
    };
    append_halt(main, kEntryAddr);

    cfg.initial_reg[16] = static_cast<int32_t>(kEntryAddr + 12);
    cfg.initial_reg[17] = replacement;
    const std::vector<ProgramPlacement> programs = {
        {kEntryAddr, main},
        {callee, {ADDIU(9, 4, -1), BNE(9, 0, 2), NOP(), SW(17, 0, 16), JR(31), NOP()}},
    };
    env.verify_equivalent(programs, cfg);
    const auto result = env.run_once(programs, cfg, ExecEngine::Dynarec);
    CHECK(result.reg[8] == 12);
}

TEST_CASE("x64 dynarec register jumps capture targets before delay slots", "[dynarec][asmjit]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 4;

    constexpr uint32_t kCallee = 0x80002000u;
    std::vector<uint32_t> callee = {
        ADDIU(8, 8, 1),
        JR(31),
        ADDIU(31, 0, 0), // The jump target must already be captured.
    };

    std::vector<uint32_t> main_code = {
        LUI(16, 0x8001),
        ADDIU(8, 0, 0),
        LUI(17, static_cast<uint16_t>(kCallee >> 16)),
        ORI(17, 17, static_cast<uint16_t>(kCallee & 0xFFFF)),
        JALR(31, 17),
        ADDIU(17, 0, 0), // The JALR target must already be captured too.
        SW(8, 0, 16),
    };
    append_halt(main_code, kEntryAddr);

    env.verify_equivalent({{kEntryAddr, main_code}, {kCallee, callee}}, tcfg);
}

TEST_CASE("x64 dynarec write-protected RDRAM catches SMC across store sizes and KSEG1 aliases", "[dynarec][smc]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 16;

    // Code page at KSEG0 0x80002000; we will patch it through KSEG1 alias 0xA0002000 and KSEG0.
    constexpr uint32_t kTarget = 0x80002000u;
    constexpr uint32_t kTargetAlias = 0xA0002000u;
    std::vector<uint32_t> target_code = {
        ADDIU(8, 8, 1), // slot 0: patched by SW via KSEG1 alias
        ADDIU(9, 9, 1), // slot 1: patched by SB/SH via KSEG0
        JR(31),
        NOP(),
    };

    constexpr uint32_t kPatched0 = ADDIU(8, 8, 10);
    constexpr uint32_t kPatched1 = ADDIU(9, 9, 25);

    std::vector<uint32_t> main_code = {
        LUI(16, 0x8001),
        ADDIU(8, 0, 0),
        ADDIU(9, 0, 0),
        LUI(17, static_cast<uint16_t>(kTarget >> 16)),
        ORI(17, 17, static_cast<uint16_t>(kTarget & 0xFFFF)),
        LUI(18, static_cast<uint16_t>(kTargetAlias >> 16)),
        ORI(18, 18, static_cast<uint16_t>(kTargetAlias & 0xFFFF)),

        // Call 1: execute original target_code (r8=1, r9=1).
        JALR(31, 17),
        NOP(),
        SW(8, 0, 16),
        SW(9, 4, 16),

        // Patch slot 0 via KSEG1 alias SW (must fault + invalidate KSEG0 & KSEG1!).
        LUI(19, static_cast<uint16_t>(kPatched0 >> 16)),
        ORI(19, 19, static_cast<uint16_t>(kPatched0 & 0xFFFF)),
        SW(19, 0, 18),

        // Call 2: must see patched slot 0 (r8=11, r9=2).
        JALR(31, 17),
        NOP(),
        SW(8, 8, 16),
        SW(9, 12, 16),

        // Patch slot 1 via KSEG0 SH + SB (tests sub-word write-fault retries).
        LUI(20, static_cast<uint16_t>(kPatched1 >> 16)),
        ORI(20, 20, static_cast<uint16_t>(kPatched1 & 0xFFFF)),
        SH(20, 6, 17), // low halfword (N64 big-endian offset +2 from slot 1 at +4)
        SRL(21, 20, 16),
        SB(21, 5, 17),
        SRL(21, 20, 24),
        SB(21, 4, 17),

        // Call 3: must see patched slot 0 AND slot 1 (r8=21, r9=27).
        JALR(31, 17),
        NOP(),
        SW(8, 16, 16),
        SW(9, 20, 16),

        // Patch slot 0 via SWC1 (FP store write-fault retry).
        LUI(22, static_cast<uint16_t>(ADDIU(8, 8, 7) >> 16)),
        ORI(22, 22, static_cast<uint16_t>(ADDIU(8, 8, 7) & 0xFFFF)),
        MTC1(22, 0),
        SWC1(0, 0, 17),

        // Call 4: must see SWC1-patched slot 0 (r8=28, r9=52).
        JALR(31, 17),
        NOP(),
        SW(8, 24, 16),
        SW(9, 28, 16),
    };
    append_halt(main_code, kEntryAddr);

    // Compare against PureInterp (CachedInterp does not invalidate the KSEG0 alias on a KSEG1 write).
    const auto pure = env.run_once({{kEntryAddr, main_code}, {kTarget, target_code}}, tcfg, ExecEngine::PureInterp);
    const auto dyna = env.run_once({{kEntryAddr, main_code}, {kTarget, target_code}}, tcfg, ExecEngine::Dynarec);
    CoreTestEnv::check_snapshots(dyna, pure, false);
    CHECK(dyna.reg[8] == 28);
    CHECK(dyna.reg[9] == 52);
}

TEST_CASE("x64 dynarec vr_recompile and per-page invalidation preserve page protection", "[dynarec][smc]")
{
    CoreTestEnv env;
    constexpr uint32_t kPageA = 0x80002000u;
    constexpr uint32_t kPageB = 0x80003000u;
    constexpr uint32_t kAliasMask = 0x20000000u;

    // 1. Mark both pages valid and write-protected.
    Core::R4300::g_state.invalid_code[kPageA >> 12] = 0;
    Core::R4300::g_state.invalid_code[(kPageA ^ kAliasMask) >> 12] = 0;
    Core::R4300::g_state.invalid_code[kPageB >> 12] = 0;
    Core::R4300::g_state.invalid_code[(kPageB ^ kAliasMask) >> 12] = 0;
    Core::Dynarec::protect_rdram_page(kPageA);
    Core::Dynarec::protect_rdram_page(kPageB);

    // 2. Per-page invalidation on kPageA invalidates both KSEG0 and KSEG1 aliases of kPageA
    //    WITHOUT unprotecting or invalidating kPageB.
    Core::Dynarec::invalidate_rdram_page(kPageA);
    CHECK(Core::R4300::g_state.invalid_code[kPageA >> 12] == 1);
    CHECK(Core::R4300::g_state.invalid_code[(kPageA ^ kAliasMask) >> 12] == 1);
    CHECK(Core::R4300::g_state.invalid_code[kPageB >> 12] == 0);
    CHECK(Core::R4300::g_state.invalid_code[(kPageB ^ kAliasMask) >> 12] == 0);

    // Writing to kPageB must still fault via VEH and invalidate both aliases of kPageB.
    Core::R4300::g_state.rdram[(kPageB & 0x7FFFFFu) >> 2] = 0x12345678u;
    CHECK(Core::R4300::g_state.invalid_code[kPageB >> 12] == 1);
    CHECK(Core::R4300::g_state.invalid_code[(kPageB ^ kAliasMask) >> 12] == 1);

    // 3. Re-protect both pages, then verify vr_recompile(UINT32_MAX) invalidates and unprotects all pages.
    Core::R4300::g_state.invalid_code[kPageA >> 12] = 0;
    Core::R4300::g_state.invalid_code[kPageB >> 12] = 0;
    Core::Dynarec::protect_rdram_page(kPageA);
    Core::Dynarec::protect_rdram_page(kPageB);

    Core::R4300::recompile(UINT32_MAX);
    CHECK(Core::R4300::g_state.invalid_code[kPageA >> 12] == 1);
    CHECK(Core::R4300::g_state.invalid_code[kPageB >> 12] == 1);

    // Resetting kPageB's flag to 0 and writing proves RDRAM was genuinely unprotected by vr_recompile(UINT32_MAX).
    Core::R4300::g_state.invalid_code[kPageB >> 12] = 0;
    Core::R4300::g_state.rdram[(kPageB & 0x7FFFFFu) >> 2] = 0x89ABCDEFu;
    CHECK(Core::R4300::g_state.invalid_code[kPageB >> 12] == 0);
    Core::Dynarec::unprotect_all_rdram();
}

TEST_CASE("x64 dynarec coalesced update_count matches Count across exits and mid-run JR", "[dynarec][count]")
{
    CoreTestEnv env;

    // Loop twice so iteration 2 jumps directly to run_start (0x8000100C) and executes the
    // coalesced fast path. (On iteration 1, NOTCOMPILED interprets instruction 0 and jumps to 1.)
    auto make_multi_branch = []() {
        std::vector<uint32_t> code = {
            LUI(16, 0x8001), // 0
            BNE(10, 0, 17),  // 1: never taken ($r10==0); delay slot SW breaks run & sets at_leader at 3
            SW(0, 0, 16),    // 2
            // Coalesced run [3..11): 3 conditional branches with stateful delay slots.
            LUI(16, 0x8001),           // 3 (run_start)
            ADDIU(8, 0, 0),            // 4
            BNE(1, 0, 11),             // 5 -> 17 (taken exit)
            ADDIU(8, 8, 1),            // 6 (delay slot 1)
            BNE(2, 0, 8),              // 7 -> 16 (taken exit)
            ADDIU(8, 8, 2),            // 8 (delay slot 2)
            BNE(3, 0, 5),              // 9 -> 15 (taken exit)
            ADDIU(8, 8, 4),            // 10 (delay slot 3)
            SW(8, 0, 16),              // 11 (breaks run after 10)
            ADDIU(9, 9, -1),           // 12
            BNE(9, 0, -11),            // 13 -> back to 3 (run_start)
            NOP(),                     // 14
            J_OP(kEntryAddr + 4 * 19), // 15 -> halt
            NOP(),                     // 16
            ADDIU(8, 8, 100),          // 17 (taken exit)
            SW(8, 0, 16),              // 18
        };
        append_halt(code, kEntryAddr); // 19..
        return code;
    };

    const auto code = make_multi_branch();
    for (int mask = 0; mask < 8; ++mask)
    {
        DynarecTestConfig tcfg;
        tcfg.rdram_check_base = 0x00010000u;
        tcfg.rdram_check_words = 4;
        tcfg.initial_reg[1] = (mask & 1) ? 1 : 0;
        tcfg.initial_reg[2] = (mask & 2) ? 1 : 0;
        tcfg.initial_reg[3] = (mask & 4) ? 1 : 0;
        tcfg.initial_reg[9] = 2;
        CAPTURE(mask);
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }

    // Indirect JR landing directly on branch 2 inside the multi-branch run.
    // Place the stub on a separate page so it does not overwrite kEntryAddr.
    {
        DynarecTestConfig tcfg;
        tcfg.rdram_check_base = 0x00010000u;
        tcfg.rdram_check_words = 4;
        tcfg.initial_reg[9] = 2;
        constexpr uint32_t kBranch2 = kEntryAddr + 4 * 7;
        constexpr uint32_t kStub = 0x80002000u;
        std::vector<uint32_t> stub = {
            LUI(17, static_cast<uint16_t>(kBranch2 >> 16)),
            ORI(17, 17, static_cast<uint16_t>(kBranch2 & 0xFFFF)),
            ADDIU(8, 0, 50),
            JR(17),
            LUI(16, 0x8001),
        };
        std::vector<uint32_t> jr_code = {
            LUI(16, 0x8001),           // 0
            BNE(10, 0, 17),            // 1: never taken; SW breaks run & sets at_leader at 3
            SW(0, 0, 16),              // 2
            LUI(16, 0x8001),           // 3 (run_start)
            ADDIU(8, 0, 0),            // 4
            BNE(1, 0, 11),             // 5
            ADDIU(8, 8, 1),            // 6
            BNE(2, 0, 8),              // 7 (kBranch2)
            ADDIU(8, 8, 2),            // 8
            BNE(3, 0, 5),              // 9
            ADDIU(8, 8, 4),            // 10
            SW(8, 0, 16),              // 11
            ADDIU(9, 9, -1),           // 12
            BGTZ(9, 3),                // 13 -> if $r9 > 0, go to kStub (17)
            NOP(),                     // 14
            J_OP(kEntryAddr + 4 * 19), // 15 -> halt
            NOP(),                     // 16
            J_OP(kStub),               // 17 -> jumps to stub, which JRs into branch 2 (7)
            NOP(),                     // 18
        };
        append_halt(jr_code, kEntryAddr);
        env.verify_equivalent({{kEntryAddr, jr_code}, {kStub, stub}}, tcfg);
    }
}

TEST_CASE("x64 dynarec coalesced update_count skips block-end _OUT branches", "[dynarec][count]")
{
    CoreTestEnv env;

    // Place a 2-branch sequence whose second branch sits at block.end - 4 (0x80001FFC),
    // which prepare_block turns into BNE_OUT even though its target is inside [0x80001000, 0x80002000).
    constexpr uint32_t kPage1 = 0x80001000u;
    constexpr uint32_t kPage2 = 0x80002000u;
    std::vector<uint32_t> tail = {
        LUI(16, 0x8001), // 0x1FE8 (1018)
        BNE(10, 0, 4),   // 0x1FEC (1019): sets at_leader at 0x1FF4
        SW(0, 0, 16),    // 0x1FF0 (1020)
        BNE(1, 0, -5),   // 0x1FF4 (1021): safe branch targeting 0x1FE4 (inside page 1)
        ADDIU(8, 8, 1),  // 0x1FF8 (1022): delay slot
        BNE(2, 0, -7),   // 0x1FFC (1023): block.end - 4 -> compiled as BNE_OUT!
    };
    std::vector<uint32_t> page2 = {
        ADDIU(8, 8, 2),       // 0x2000: delay slot of 0x1FFC
        SW(8, 0, 16),         // 0x2004
        ADDIU(9, 9, -1),      // 0x2008
        BNE(9, 0, 3),         // 0x200C -> jump back to 0x1FF4 via trampoline at 0x201C
        NOP(),                // 0x2010
        J_OP(kPage2 + 4 * 9), // 0x2014 -> halt
        NOP(),                // 0x2018
        J_OP(0x80001FF4u),    // 0x201C
        NOP(),                // 0x2020
    };
    append_halt(page2, kPage2);

    std::vector<uint32_t> entry = {
        J_OP(0x80001FE8u),
        NOP(),
    };
    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 4;
    tcfg.initial_reg[9] = 2;
    env.verify_equivalent({{kPage1, entry}, {0x80001FE8u, tail}, {kPage2, page2}}, tcfg);
}

TEST_CASE("x64 dynarec coalesced update_count preserves last_addr across FIN_BLOCK fallthrough", "[dynarec][count]")
{
    CoreTestEnv env;

    constexpr uint32_t kPage1 = 0x80001000u;
    constexpr uint32_t kPage2 = 0x80002000u;

    // Straight-line ALU ops at end of page 1 fall through FIN_BLOCK into page 2 without updating last_addr.
    std::vector<uint32_t> entry = {
        LUI(16, 0x8001),
        J_OP(0x80001FF8u),
        NOP(),
    };
    std::vector<uint32_t> page1_tail = {
        ADDIU(8, 8, 1), // 0x1FF8
        ADDIU(8, 8, 2), // 0x1FFC -> FIN_BLOCK fallthrough to 0x2000
    };
    // Multi-branch run starting right at block.start (0x80002000).
    std::vector<uint32_t> page2 = {
        ADDIU(8, 8, 4),        // 0x2000
        BNE(1, 0, 7),          // 0x2004
        ADDIU(8, 8, 8),        // 0x2008
        BNE(2, 0, 5),          // 0x200C
        ADDIU(8, 8, 16),       // 0x2010
        SW(8, 0, 16),          // 0x2014
        ADDIU(9, 9, -1),       // 0x2018
        BNE(9, 0, 3),          // 0x201C -> loop back to 0x1FF8 via trampoline at 0x202C
        NOP(),                 // 0x2020
        J_OP(kPage2 + 4 * 13), // 0x2024 -> halt
        NOP(),                 // 0x2028
        J_OP(0x80001FF8u),     // 0x202C
        NOP(),                 // 0x2030
    };
    append_halt(page2, kPage2);

    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 4;
    tcfg.initial_reg[9] = 2;
    env.verify_equivalent({{kPage1, entry}, {0x80001FF8u, page1_tail}, {kPage2, page2}}, tcfg);
}

TEST_CASE("x64 dynarec coalesced entry guard handles uint32_t Count wraparound", "[dynarec][count]")
{
    CoreTestEnv env;

    // Compile a block containing a coalesced run [3..10), then enter the compiled run's entry stub
    // directly with Count() = 0xFFFFFFE0 and next_interrupt = 0x100 (unsigned Count() > next_interrupt,
    // while signed (next_interrupt - Count()) == 0x120 > total_delta).
    std::vector<uint32_t> code = {
        LUI(16, 0x8001),           // 0
        BNE(10, 0, 11),            // 1: sets at_leader at 3
        SW(0, 0, 16),              // 2
        ADDIU(8, 0, 0),            // 3 (run_start)
        BNE(1, 0, 7),              // 4
        ADDIU(8, 8, 1),            // 5
        BNE(2, 0, 5),              // 6
        ADDIU(8, 8, 2),            // 7
        SW(8, 0, 16),              // 8
        J_OP(kEntryAddr + 4 * 11), // 9 -> halt
        NOP(),                     // 10
    };
    append_halt(code, kEntryAddr);

    // First verify the test block compiles a coalesced run, then inspect the entry guard bytes.
    // On wraparound (Count()=0xFFFFFFE0, next_interrupt=0x100), the guard must reject the fast path
    // with an unsigned comparison (`cmp r9d, r8d; jbe slow`) rather than a signed subtraction alone.
    env.cfg.is_compiled_jump_enabled = 1;
    Core::R4300::free_blocks();
    Core::Memory::init();
    Core::R4300::g_state.writemem[kHaltPage] = halt_mmio_write;
    std::memset(Core::R4300::g_state.rdram, 0, 0x40000);
    std::memset(Core::R4300::g_state.SP_DMEM, 0, sizeof(Core::R4300::g_state.SP_DMEM));
    for (uint32_t i = 0; i < 32; ++i) Core::R4300::g_state.reg[i] = 0;
    Core::R4300::Status() = 0x34000000;
    Core::R4300::Count() = 0x1000;
    Core::R4300::g_state.delay_slot = 0;
    Core::R4300::g_state.skip_jump = 0;
    Core::R4300::g_state.dynarec_interp = false;
    Core::R4300::g_state.beq_ignore_jmp = false;
    Core::R4300::g_state.stop = false;
    Core::R4300::g_state.interpcore = false;
    Core::R4300::g_state.dynacore = 1;
    Core::Interrupt::init();
    Core::R4300::g_state.next_interrupt = 0x70000000u;
    const std::array<uint32_t, 4> boot = {
        LUI(26, static_cast<uint16_t>(kEntryAddr >> 16)),
        ORI(26, 26, static_cast<uint16_t>(kEntryAddr & 0xFFFFu)),
        JR(26),
        XOR(26, 26, 26),
    };
    for (size_t i = 0; i < boot.size(); ++i) Core::R4300::g_state.SP_DMEM[(0x40 / 4) + i] = boot[i];
    const uint32_t word_base = (kEntryAddr & 0x7FFFFFu) >> 2;
    for (size_t i = 0; i < code.size(); ++i) Core::R4300::g_state.rdram[word_base + i] = code[i];
    Core::R4300::init_blocks();
    Core::R4300::g_state.last_addr = 0xa4000040;
    Core::Dynarec::start();

    auto *blk = Core::R4300::g_state.blocks[kEntryAddr >> 12];
    REQUIRE(blk != nullptr);
    const auto &fragment = fragment_at(*blk, 3);
    const auto entry_off = find_body(fragment, 3);
    // Expect:
    //   45 8b 87 ... (mov r8d, [Count()])
    //   45 8b 8f ... (mov r9d, [next_interrupt])
    //   45 39 c1     (cmp r9d, r8d)
    //   0f 86 ...    (jbe slow)
    const unsigned char *p = fragment.code + entry_off;
    REQUIRE(entry_off + 24 <= fragment.size);
    CHECK(p[0] == 0x45);
    CHECK(p[1] == 0x8b);
    CHECK(p[14] == 0x45);
    CHECK(p[15] == 0x39);
    CHECK(p[16] == 0xc1);
    CHECK(p[17] == 0x0f);
    CHECK(p[18] == 0x86);
    Core::R4300::free_blocks();
}

TEST_CASE("x64 dynarec fuses narrow accesses for every alignment of the base", "[dynarec][memory]")
{
    CoreTestEnv env;
    const bool halves = GENERATE(false, true);
    const int32_t offset = GENERATE(0, 1, 2, 3);
    if (halves && (offset & 1)) return; // Raises an address error.
    CAPTURE(halves, offset);

    std::vector<uint32_t> code;
    if (halves)
        code = {LH(8, 0, 4), LHU(10, 2, 4), LH(11, 4, 4), LB(12, 7, 4), LHU(13, -2, 4), NOP(), SH(8, 34, 4),
            SH(10, 32, 4), SB(11, 37, 4), SH(12, 38, 4)};
    else
        code = {LB(8, 0, 4), LBU(10, 1, 4), LB(11, 2, 4), LBU(12, 3, 4), LB(13, -1, 4), NOP(), SB(8, 35, 4),
            SB(10, 34, 4), SB(11, 33, 4), SB(12, 32, 4)};
    append_halt(code, kEntryAddr);

    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = 0x00010000u;
    tcfg.rdram_check_words = 32;
    tcfg.initial_reg[4] = static_cast<int32_t>(0x80010010u + offset);
    tcfg.initial_data = {{0x80010008u, {0x81A2C3E4u, 0x05F6978Au, 0x9BACBDCEu, 0xDF102132u, 0x43D4E5F6u}}};
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("x64 dynarec enters delay slots on their own", "[dynarec][branch][count]")
{
    CoreTestEnv env;
    // The first round goes through the branch, and the second one jumps straight into its delay slot.
    const bool taken = GENERATE(false, true);
    const bool run_after_slot = GENERATE(false, true);
    const auto [branch, slot] = GENERATE(table<uint32_t, uint32_t>({
        {BNE(1, 0, 9), ADDIU(8, 8, 1)},
        {BNE(1, 0, 9), LW(8, 0, 16)},
        {BNE(1, 0, 9), SW(9, 4, 16)},
        {BNEL(1, 0, 9), ADDIU(8, 8, 1)},
        {BGEZAL(1, 9), SW(31, 8, 16)},
        {JAL_OP(kEntryAddr + 4 * 13), ADDIU(8, 8, 1)},
        {JAL_OP(0x80002000u), SW(8, 12, 16)},
    }));
    CAPTURE(taken, run_after_slot, branch, slot);

    std::vector<uint32_t> code = {
        NOP(),                                             // 0
        LUI(16, 0x8001),                                   // 1
        ORI(17, 0, 0x1010),                                // 2
        branch,                                            // 3
        slot,                                              // 4
        run_after_slot ? ADDIU(10, 10, 1) : LW(10, 0, 16), // 5
        BNE(2, 0, 6),                                      // 6 -> 13
        ADDIU(11, 11, 1),                                  // 7
        BNE(3, 0, 4),                                      // 8 -> 13
        ADDIU(12, 12, 1),                                  // 9
        SW(12, 16, 16),                                    // 10
        J_OP(kEntryAddr + 4 * 14),                         // 11
        NOP(),                                             // 12
        ADDIU(13, 13, 1),                                  // 13
        LUI(18, 0x8000),                                   // 14
        OR(17, 17, 18),                                    // 15
        ADDIU(9, 9, -1),                                   // 16
        BLTZ(9, 3),                                        // 17 -> 21
        NOP(),                                             // 18
        JR(17),                                            // 19 -> 4
        NOP(),                                             // 20
    };
    append_halt(code, kEntryAddr);
    std::vector<uint32_t> callee = {ADDIU(14, 14, 1), JR(31), SW(14, 20, 16)};

    DynarecTestConfig tcfg;
    tcfg.rdram_check_words = 16;
    tcfg.initial_reg[9] = 3;
    for (int exit = 0; exit < 3; ++exit)
    {
        CAPTURE(exit);
        tcfg.initial_reg[1] = taken ? 1 : 0;
        tcfg.initial_reg[2] = exit == 1 ? 1 : 0;
        tcfg.initial_reg[3] = exit == 2 ? 1 : 0;
        // The dynarec doesn't count the annulled delay slot of a likely branch.
        tcfg.check_count_vs_interp = taken || branch >> 26 != 0x15;
        env.verify_equivalent({{kEntryAddr, code}, {0x80002000u, callee}}, tcfg);
    }
}

TEST_CASE("x64 dynarec reports exceptions in delay slots of every kind of branch", "[dynarec][branch]")
{
    CoreTestEnv env;
    constexpr uint32_t vector = 0x80000180u;
    const auto mfc0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 0, rt, rd, 0, 0); };
    const uint32_t slot = GENERATE(as<uint32_t>{}, ADD(10, 1, 1), LW(10, 2, 16), SH(1, 1, 16), LWC1(2, 0, 16),
        FP_ADD(FMT_S, 0, 2, 4), mips_r(0, 0, 0, 0, 0, 0x0C));
    const uint32_t branch = GENERATE(as<uint32_t>{}, BEQ(0, 0, 4), BNE(0, 0, 4), BNEL(1, 0, 4),
        JAL_OP(kEntryAddr + 4 * 10), JAL_OP(0x80002000u), JR(17));
    CAPTURE(slot, branch);

    std::vector<uint32_t> code = {
        LUI(1, 0x7FFF),             // 0
        LUI(16, 0x8001),            // 1
        LUI(17, 0x8000),            // 2
        ORI(17, 17, 0x1028),        // 3
        mips_r(16, 4, 0, 12, 0, 0), // 4: disables COP1
        branch,                     // 5
        slot,                       // 6
        ADDIU(12, 0, 1),            // 7
        NOP(),                      // 8
        NOP(),                      // 9
        ADDIU(13, 0, 1),            // 10
    };
    append_halt(code, kEntryAddr);
    std::vector<uint32_t> callee = {ADDIU(14, 0, 1)};
    append_halt(callee, 0x80002000u);
    std::vector<uint32_t> handler = {mfc0(20, 13), mfc0(21, 14), SW(20, 0, 16), SW(21, 4, 16)};
    append_halt(handler, vector);

    DynarecTestConfig tcfg;
    tcfg.rdram_check_words = 8;
    env.verify_equivalent({{kEntryAddr, code}, {0x80002000u, callee}, {vector, handler}}, tcfg);
    // The branch delay bit and the address of the branch.
    const auto dyna =
        env.run_once({{kEntryAddr, code}, {0x80002000u, callee}, {vector, handler}}, tcfg, ExecEngine::Dynarec);
    CHECK((dyna.rdram_slice[0] & 0x80000000u) != 0);
    CHECK(dyna.rdram_slice[1] == kEntryAddr + 4 * 5);
    CHECK(Core::R4300::g_state.delay_slot == 0);
}

TEST_CASE("x64 dynarec checks CU1 on local branches into COP1 code", "[dynarec][branch][fpu]")
{
    CoreTestEnv env;
    constexpr uint32_t vector = 0x80000180u;
    const auto mfc0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 0, rt, rd, 0, 0); };
    const auto mtc0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 4, rt, rd, 0, 0); };

    // The second round enters the addition with COP1 disabled, and the handler enables it again.
    std::vector<uint32_t> code = {
        LUI(16, 0x8001),        // 0
        ORI(19, 0, 2),          // 1
        LWC1(0, 0, 16),         // 2
        LWC1(2, 4, 16),         // 3
        BEQ(0, 0, 2),           // 4 -> 7
        NOP(),                  // 5
        FP_ADD(FMT_S, 0, 0, 2), // 6
        FP_ADD(FMT_S, 2, 0, 2), // 7
        SWC1(2, 8, 16),         // 8
        ADDIU(19, 19, -1),      // 9
        mtc0(0, 12),            // 10
        BNE(19, 0, -8),         // 11 -> 4
        NOP(),                  // 12
    };
    append_halt(code, kEntryAddr);
    const std::vector<uint32_t> handler = {
        ADDIU(23, 23, 1),
        mfc0(20, 13),
        mfc0(21, 14),
        SW(20, 16, 16),
        SW(21, 20, 16),
        LUI(27, 0x3400),
        mtc0(27, 12),
        mips_r(16, 16, 0, 0, 0, 0x18), // ERET
        NOP(),
    };

    DynarecTestConfig tcfg;
    tcfg.rdram_check_words = 8;
    tcfg.initial_data = {{0x80010000u, {0x40000000u, 0x40400000u}}};
    const std::vector<ProgramPlacement> program = {{kEntryAddr, code}, {vector, handler}};
    env.verify_equivalent(program, tcfg);
    const auto dyna = env.run_once(program, tcfg, ExecEngine::Dynarec);
    CHECK(dyna.reg[23] == 1);
    CHECK(dyna.rdram_slice[2] == 0x40E00000u); // 2 + (2 + 3)
    CHECK(dyna.rdram_slice[5] == kEntryAddr + 4 * 7);
}

TEST_CASE("x64 dynarec matches the interpreters for random branchy code", "[dynarec][branch][random]")
{
    CoreTestEnv env;
    constexpr uint32_t vector = 0x80000180u;
    constexpr uint32_t callee_addr = 0x80006000u;
    const auto mfc0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 0, rt, rd, 0, 0); };
    const auto mtc0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 4, rt, rd, 0, 0); };
    constexpr uint8_t count = 9, compare = 11, status = 12;

    for (uint32_t seed = 1; seed <= 600u; ++seed)
    {
        std::minstd_rand random{seed};
        // Every other program runs across the end of a page.
        const uint32_t base = seed <= 300u ? kEntryAddr : 0x80003000u - 4 * (16 + seed % 64);
        const auto below = [&](uint32_t limit) { return static_cast<uint32_t>(random() >> 4) % limit; };
        const bool likely = seed % 2 != 0;     // Whether to include likely branches.
        const bool interrupts = seed % 3 != 0; // Whether to handle timer interrupts, instead of ignoring them.

        // $1-$12 and $f0-$f10 hold data, $f12-$f18 constants, $16 the data address, and $20 the remaining iterations.
        const auto gpr = [&] { return static_cast<uint8_t>(1 + below(12)); };
        const auto fpr = [&] { return static_cast<uint8_t>(2 * below(6)); };
        const auto constant = [&] { return static_cast<uint8_t>(12 + 2 * below(4)); };
        const auto offset = [&](int32_t align) { return static_cast<int16_t>(below(64 / align) * align); };
        const auto plain = [&]() -> uint32_t {
            switch (below(26))
            {
            case 0:
                return NOP();
            case 1:
                return ADDU(gpr(), gpr(), gpr());
            case 2:
                return SUBU(gpr(), gpr(), gpr());
            case 3:
                return XOR(gpr(), gpr(), gpr());
            case 4:
                return SLT(gpr(), gpr(), gpr());
            case 5:
                return DADDU(gpr(), gpr(), gpr());
            case 6:
            case 7:
                return ADDIU(gpr(), gpr(), static_cast<int16_t>(below(65536)));
            case 8:
                return ORI(gpr(), gpr(), static_cast<uint16_t>(below(65536)));
            case 9:
                return SLL(gpr(), gpr(), static_cast<uint8_t>(below(32)));
            case 10:
                return LUI(gpr(), static_cast<uint16_t>(below(65536)));
            case 11:
                return MULT(gpr(), gpr());
            case 12:
                return MFLO(gpr());
            case 13:
            case 14:
                return LW(gpr(), offset(4), 16);
            case 15:
                return SW(gpr(), offset(4), 16);
            case 16:
                return LHU(gpr(), offset(2), 16);
            case 17:
                return SB(gpr(), offset(1), 16);
            case 18:
                return LWC1(fpr(), static_cast<int16_t>(64 + 4 * below(4)), 16);
            case 19:
                return SWC1(fpr(), offset(4), 16);
            case 20:
                return FP_ADD(FMT_S, fpr(), constant(), constant());
            case 21:
                return FP_MOV(FMT_S, fpr(), fpr());
            case 22:
                return FP_NEG(FMT_S, fpr(), constant());
            case 23:
                return FP_CMP(FMT_S, fpr(), constant(), below(2) ? 12 : 14);
            case 24:
                return MFC1(gpr(), fpr());
            default:
                return SDC1(fpr(), offset(8), 16);
            }
        };

        std::vector<uint32_t> code = {
            LUI(16, 0x8001),
            LWC1(12, 64, 16),
            LWC1(14, 68, 16),
            LWC1(16, 72, 16),
            LWC1(18, 76, 16),
        };
        for (uint8_t reg = 0; reg <= 10; reg += 2) code.push_back(FP_MOV(FMT_S, reg, constant()));
        if (interrupts)
        {
            code.push_back(LUI(21, 0x3400));
            code.push_back(ORI(21, 21, 0x8001));
            code.push_back(mtc0(21, status));
        }

        const auto first = static_cast<int32_t>(code.size());
        const int32_t last = first + 40 + static_cast<int32_t>(below(40));
        while (static_cast<int32_t>(code.size()) < last)
        {
            const auto index = static_cast<int32_t>(code.size());
            const auto kind = below(12);
            if (kind < 6)
            {
                code.push_back(plain());
            }
            else if (kind < 9)
            {
                const auto distance = static_cast<int16_t>(below(last - index) + 1);
                switch (below(likely ? 9 : 6))
                {
                case 0:
                    code.push_back(BEQ(gpr(), gpr(), distance));
                    break;
                case 1:
                    code.push_back(BNE(gpr(), gpr(), distance));
                    break;
                case 2:
                    code.push_back(BLTZ(gpr(), distance));
                    break;
                case 3:
                    code.push_back(BGEZ(gpr(), distance));
                    break;
                case 4:
                    code.push_back(BLEZ(gpr(), distance));
                    break;
                case 5:
                    code.push_back(BGTZ(gpr(), distance));
                    break;
                case 6:
                    code.push_back(BEQL(gpr(), gpr(), distance));
                    break;
                case 7:
                    code.push_back(BNEL(gpr(), gpr(), distance));
                    break;
                default:
                    code.push_back(BGEZL(gpr(), distance));
                    break;
                }
                code.push_back(plain());
            }
            else if (kind == 9)
            {
                const auto distance = static_cast<int16_t>(below(last - index) + 1);
                code.push_back(FP_CMP(FMT_S, fpr(), constant(), below(2) ? 12 : 14));
                for (auto nops = below(3); nops; --nops) code.push_back(NOP());
                if (likely && below(2))
                    code.push_back(below(2) ? BC1TL(distance) : BC1FL(distance));
                else
                    code.push_back(below(2) ? BC1T(distance) : BC1F(distance));
                // NOTE: The interpreters execute the slot before they read the condition, unlike the dynarec.
                auto slot = plain();
                while (slot >> 26 == 0x11 && (slot & 0x3F) >= 0x30) slot = plain();
                code.push_back(slot);
            }
            else if (kind == 10 && index > first)
            {
                // Every way back uses up an iteration in its delay slot.
                code.push_back(BGTZ(20, static_cast<int16_t>(-1 - static_cast<int32_t>(1 + below(index - first)))));
                code.push_back(ADDIU(20, 20, -1));
            }
            else if (below(2))
            {
                code.push_back(JAL_OP(callee_addr));
                code.push_back(plain());
            }
            else
            {
                // Makes the timer expire at one of the next branches.
                code.push_back(mfc0(21, count));
                code.push_back(ADDIU(21, 21, static_cast<int16_t>(1 + below(40))));
                code.push_back(mtc0(21, compare));
            }
        }
        // Forward branches can skip up to here.
        for (int32_t i = 0; i < 6; ++i) code.push_back(plain());
        code.push_back(SWC1(0, 0, 16));
        code.push_back(SWC1(2, 4, 16));
        code.push_back(SWC1(4, 8, 16));
        // These contain Count, which only has to match in one of the interpreters.
        code.push_back(ADDU(21, 0, 0));
        code.push_back(ADDU(27, 0, 0));
        append_halt(code, base);

        const std::vector<uint32_t> callee = {plain(), BEQ(gpr(), gpr(), 2), plain(), plain(), JR(31), plain()};
        const std::vector<uint32_t> handler = {
            mfc0(27, count), ADDIU(27, 27, 0x4000), mtc0(27, compare), mips_r(16, 16, 0, 0, 0, 0x18), NOP()};

        DynarecTestConfig tcfg;
        tcfg.rdram_check_words = 32;
        // The dynarec doesn't count the annulled delay slot of a likely branch.
        tcfg.check_count_vs_interp = !likely;
        for (uint8_t reg = 1; reg <= 12; ++reg) tcfg.initial_reg[reg] = static_cast<int32_t>(random() * 7);
        tcfg.initial_reg[20] = 12;
        tcfg.initial_data = {{0x80010000u, std::vector<uint32_t>(16)}};
        for (auto &word : tcfg.initial_data[0].words) word = static_cast<uint32_t>(random()) * 5;
        for (uint32_t word : {0x3F800000u, 0x40000000u, 0xC0400000u, 0x3F000000u})
            tcfg.initial_data[0].words.push_back(word);

        CAPTURE(seed);
        std::vector<ProgramPlacement> programs = {{base, code}, {callee_addr, callee}, {vector, handler}};
        if (base != kEntryAddr) programs.push_back({kEntryAddr, {J_OP(base), NOP()}});
        env.verify_equivalent(programs, tcfg);
    }
}

TEST_CASE("x64 dynarec loads the registers of a loop when entering it behind their last use", "[dynarec][branch][loop]")
{
    CoreTestEnv env;
    const bool enter_at_header = GENERATE(false, true);
    const bool header_is_slot = GENERATE(false, true);
    // Longer loops don't get a copy with a countdown.
    const int32_t padding = GENERATE(0, 24);
    CAPTURE(enter_at_header, header_is_slot, padding);

    const auto back_edge = static_cast<int16_t>(9 + padding);
    std::vector<uint32_t> code = {
        LUI(16, 0x8001),                                // 0
        LWC1(2, 8, 16),                                 // 1
        BNE(9, 0, static_cast<int16_t>(back_edge - 3)), // 2 -> back edge
        NOP(),                                          // 3
        LW(8, 0, 16),                                   // 4: stays cached for the loop
        header_is_slot ? BNE(0, 0, 4) : NOP(),          // 5
        DADDU(10, 10, 8),                               // 6: loop header
        SW(12, 4, 16),                                  // 7
        FP_ADD(FMT_S, 4, 4, 2),                         // 8
    };
    code.insert(code.end(), static_cast<size_t>(padding), NOP());
    code.push_back(BGTZ(20, static_cast<int16_t>(6 - back_edge - 1)));
    code.push_back(ADDIU(20, 20, -1));
    code.push_back(SWC1(4, 12, 16));
    append_halt(code, kEntryAddr);

    DynarecTestConfig tcfg;
    tcfg.rdram_check_words = 8;
    tcfg.initial_data = {{0x80010000u, {0x12345678u, 0u, 0x40400000u, 0u}}};
    // Unlike a jump to the back edge, falling into the loop doesn't depend on the wrappers.
    tcfg.initial_reg[9] = enter_at_header ? 0 : 1;
    tcfg.initial_reg[8] = 0x1122334455667788LL;
    tcfg.initial_reg[12] = 0x0BADF00D;
    tcfg.initial_reg[20] = 5;
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("Code that runs into the next page sees changes to that page", "[dynarec][page][smc]")
{
    CoreTestEnv env;
    const ScopedCodeCache cache{GENERATE(Core::Dynarec::code_cache_size, size_t{56} * 1024)};
    constexpr uint32_t function = 0x80001FF8u;
    constexpr uint32_t patched = 0x80002004u;

    // The last page only gets entered by running into it, so nothing else compiles or protects it.
    std::vector<uint32_t> entry = {
        LUI(16, 0x8001),
        LUI(17, static_cast<uint16_t>(patched >> 16)),
        ORI(17, 17, static_cast<uint16_t>(patched & 0xFFFFu)),
        LW(18, 0, 16),
        ADDIU(20, 0, 3),
        // loop:
        JAL_OP(function),
        NOP(),
        SW(18, 0, 17), // Replaces the instruction in the next page.
        ADDIU(20, 20, -1),
        BNE(20, 0, -5),
        NOP(),
    };
    append_halt(entry, kEntryAddr);
    const std::vector<uint32_t> code = {
        ADDIU(8, 8, 1),
        ADDIU(8, 8, 2),
        ADDIU(8, 8, 4),
        ADDIU(8, 8, 8), // Patched
        JR(31),
        NOP(),
    };

    DynarecTestConfig tcfg;
    tcfg.initial_data = {{0x80010000u, {ADDIU(8, 8, 256)}}};
    env.verify_equivalent({{kEntryAddr, entry}, {function, code}}, tcfg);
}

TEST_CASE("Interpreted code sees changes to the page that it runs into", "[dynarec][page][smc]")
{
    CoreTestEnv env;
    constexpr uint32_t next_page = 0x80003000u;
    constexpr uint32_t function = next_page - 4;
    const uint32_t replacement = ADDIU(8, 8, 0x100);
    std::vector<uint32_t> code = {
        LUI(16, static_cast<uint16_t>(next_page >> 16)),
        ORI(16, 16, static_cast<uint16_t>(next_page & 0xFFFF)),
        LUI(17, static_cast<uint16_t>(replacement >> 16)),
        ORI(17, 17, static_cast<uint16_t>(replacement & 0xFFFF)),
        JAL_OP(next_page),
        NOP(),
        JAL_OP(function),
        NOP(),
        SW(17, 0, 16),
        // The first instruction gets interpreted, since the page has been invalidated as well.
        JAL_OP(function),
        NOP(),
    };
    append_halt(code, kEntryAddr);
    env.verify_equivalent({{kEntryAddr, code}, {function, {ADDIU(9, 9, 1), ADDIU(8, 8, 1), JR(31), NOP()}}});
}

TEST_CASE("x64 dynarec runs loops and functions across multiple pages", "[dynarec][page][count]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80001FE0u;
    constexpr uint32_t last_page = 0x80004000u;
    constexpr size_t far_code = (last_page - function) / 4 + 5;

    std::vector<uint32_t> entry = {
        LUI(16, 0x8001),
        ADDIU(20, 0, 9),
        // loop:
        JAL_OP(function),
        ANDI(4, 20, 3),
        ADDIU(20, 20, -1),
        BNE(20, 0, -4),
        SW(8, 0, 16),
    };
    append_halt(entry, kEntryAddr);

    std::vector<uint32_t> code = {
        ADDIU(9, 0, 6),
        // This loop starts in the first page, and ends in the second one.
        ADDIU(8, 8, 1),
        LW(10, 4, 16),
        ADDU(10, 10, 8),
        SW(10, 4, 16),
        BEQ(9, 4, 2), // 0x1FF4
        NOP(),
        ADDIU(8, 8, 16), // 0x1FFC
        ADDIU(9, 9, -1), // 0x2000
        BGTZ(9, -9),
        ADDIU(8, 8, 256),
        BNE(4, 0, static_cast<int16_t>(far_code - 12)), // Leads to code behind the return.
        ADDIU(8, 8, 3),
        JR(31),
        ADDIU(8, 8, 5),
    };
    code.resize(far_code);
    code.insert(code.end(), {
                                ADDIU(8, 8, 7),
                                BEQ(8, 0, static_cast<int16_t>(-static_cast<int32_t>(far_code) - 2)),
                                ADDIU(8, 8, 9),
                                JR(31),
                                ADDIU(8, 8, 11),
                            });
    for (const bool fast_memory : {true, false})
    {
        DynarecTestConfig tcfg;
        tcfg.fast_memory = fast_memory;
        env.verify_equivalent({{kEntryAddr, entry}, {function, code}}, tcfg);
    }
}

TEST_CASE("x64 dynarec leaves outdated code when it branches into another page", "[dynarec][page][smc]")
{
    CoreTestEnv env;
    const ScopedCodeCache cache{GENERATE(Core::Dynarec::code_cache_size, size_t{56} * 1024)};
    // The code replaces an instruction in a later page of its own function, and then branches to it.
    constexpr uint32_t function = 0x80002FE0u;
    const uint32_t target = GENERATE(0x80003010u, 0x80004010u);
    std::vector<uint32_t> entry = {
        LUI(16, 0x8001),
        LUI(17, static_cast<uint16_t>(target >> 16)),
        ORI(17, 17, static_cast<uint16_t>(target & 0xFFFFu)),
        ADDIU(20, 0, 4),
        LW(18, 0, 16),
        // loop:
        JAL_OP(function),
        ADDU(18, 18, 21),
        ADDIU(20, 20, -1),
        BNE(20, 0, -4),
        ADDIU(21, 0, 1), // Changes the immediate of the next replacement.
    };
    append_halt(entry, kEntryAddr);
    std::vector<uint32_t> code = {
        ADDIU(8, 8, 1),
        SW(18, 0, 17),
        BEQ(0, 0, static_cast<int16_t>((target - (function + 12)) / 4)),
        NOP(),
        JR(31),
        NOP(),
    };
    code.resize((target - function) / 4);
    code.insert(code.end(), {ADDIU(8, 8, 2), JR(31), NOP()});

    DynarecTestConfig tcfg;
    tcfg.initial_data = {{0x80010000u, {ADDIU(8, 8, 256)}}};
    env.verify_equivalent({{kEntryAddr, entry}, {function, code}}, tcfg);
}

TEST_CASE("Code at the end of RDRAM stays in its page", "[dynarec][page]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x807FFFE8u;
    std::vector<uint32_t> entry = {ADDIU(20, 0, 3), JAL_OP(function), NOP(), ADDIU(20, 20, -1), BNE(20, 0, -4), NOP()};
    append_halt(entry, kEntryAddr);
    env.verify_equivalent({
        {kEntryAddr, entry},
        {function, {ADDIU(8, 0, 3), ADDIU(8, 8, -1), BNE(8, 0, -2), ADDIU(9, 9, 1), JR(31), ADDIU(9, 9, 16)}},
    });
}

TEST_CASE("x64 dynarec compiles jumps behind direct links into another page", "[dynarec][page]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80003000u;
    constexpr uint32_t lwl = mips_i(0x22, 16, 9, 0);

    std::vector<uint32_t> entry = {
        ADDIU(20, 0, 5),
        LUI(16, 0x8001),
        // loop:
        SLTI(10, 20, 2),  // Only set in the last iteration, when the call is linked.
        lwl,              // Interpreted, which makes this page the current one.
        JAL_OP(function), // Doesn't change the current page once it's linked.
        NOP(),
        ADDIU(20, 20, -1),
        BNE(20, 0, -6),
        NOP(),
    };
    append_halt(entry, kEntryAddr);
    const std::vector<uint32_t> code = {
        BNE(10, 0, 3),
        NOP(),
        JR(31),
        ADDIU(8, 8, 1),
        J_OP(function + 4 * 7), // Gets compiled when the branch is taken for the first time.
        ADDIU(8, 8, 16),
        ADDIU(8, 8, 256),
        JR(31),
        ADDIU(8, 8, 4096),
    };
    env.verify_equivalent({{kEntryAddr, entry}, {function, code}});
}

TEST_CASE("x64 dynarec equality branches use flags directly for NOP delay slots", "[dynarec][asmjit][branch]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    cfg.capture_code_at = kEntryAddr;
    cfg.initial_reg[1] = 7;
    cfg.initial_reg[2] = 7;
    for (auto op : {BEQ, BNE, BEQL, BNEL})
    {
        const auto branch = op(1, 2, 2);
        CAPTURE(branch);
        std::vector<uint32_t> code = {branch, NOP(), ADDIU(3, 0, 1), ADDIU(4, 0, 2)};
        append_halt(code, kEntryAddr);
        const auto ref = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::CachedInterp);
        const auto dyna = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::Dynarec);
        CoreTestEnv::check_snapshots(dyna, ref, true);
        const auto &bytes = dyna.code_from_capture;
        for (const unsigned char cc : {0x94, 0x95})
        {
            const std::array<unsigned char, 4> setcc{0x41, 0x0F, cc, 0xC4};
            CHECK(std::search(bytes.begin(), bytes.end(), setcc.begin(), setcc.end()) == bytes.end());
        }
    }
}

TEST_CASE("x64 dynarec folds constants and drops the instructions that only lead up to them", "[dynarec][optimizer]")
{
    CoreTestEnv env;
    DynarecTestConfig cfg;
    cfg.capture_code_at = kEntryAddr + 8;
    std::vector<uint32_t> code = {
        BNE(0, 0, 1),
        NOP(),
        LUI(8, 0x1234),
        ORI(8, 8, 0x5678),
        SW(8, 0, 9),
    };
    append_halt(code, kEntryAddr);
    cfg.initial_reg[9] = static_cast<int32_t>(0x80010000u);

    const auto ref = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::CachedInterp);
    const auto dyna = env.run_once({{kEntryAddr, code}}, cfg, ExecEngine::Dynarec);
    CoreTestEnv::check_snapshots(dyna, ref, true);
    // Both instructions together are a single MOV r32, imm32.
    const auto &bytes = dyna.code_from_capture;
    const std::array<unsigned char, 4> immediate{0x78, 0x56, 0x34, 0x12};
    CHECK(std::search(bytes.begin(), bytes.end(), immediate.begin(), immediate.end()) != bytes.end());
    CHECK(bytes.size() <= 6);
}

TEST_CASE("x64 dynarec can enter optimized code at any instruction", "[dynarec][optimizer]")
{
    CoreTestEnv env;
    const auto seed = GENERATE(range(0u, 24u));
    CAPTURE(seed);
    std::mt19937 rng(seed);
    const auto pick = [&](uint32_t count) { return static_cast<uint32_t>(rng() % count); };
    // $zero to $a3
    const auto reg = [&] { return static_cast<uint8_t>(pick(8)); };
    const auto imm = [&] { return static_cast<uint16_t>(rng()); };

    constexpr uint8_t target = 20;
    constexpr uint8_t end = 21;
    constexpr uint8_t output = 23;
    constexpr uint32_t length = 40;
    constexpr uint32_t output_addr = 0x80010000u;

    // Likely branches that aren't taken intentionally advance Count differently in the dynarec.
    const bool likely = seed % 2 != 0;

    const auto alu = [&]() -> uint32_t {
        const auto simm = static_cast<int16_t>(imm());
        const auto sa = static_cast<uint8_t>(pick(32));
        switch (pick(20))
        {
        case 0:
        case 1:
        case 2:
        case 3:
            return LUI(reg(), imm());
        case 4:
        case 5:
            return ADDIU(reg(), reg(), simm);
        case 6:
            return DADDIU(reg(), reg(), simm);
        case 7:
        case 8:
            return ORI(reg(), reg(), imm());
        case 9:
            return ANDI(reg(), reg(), imm());
        case 10:
            return XORI(reg(), reg(), imm());
        case 11:
            return SLTI(reg(), reg(), simm);
        case 12:
            return SLTIU(reg(), reg(), simm);
        case 13:
            // SLL to DSRA32
            {
                constexpr std::array<uint8_t, 9> shifts{0x00, 0x02, 0x03, 0x38, 0x3A, 0x3B, 0x3C, 0x3E, 0x3F};
                return mips_r(0, 0, reg(), reg(), sa, shifts[pick(shifts.size())]);
            }
        case 14:
            // SLLV to DSRAV, which don't get folded.
            {
                constexpr std::array<uint8_t, 6> shifts{0x04, 0x06, 0x07, 0x14, 0x16, 0x17};
                return mips_r(0, reg(), reg(), reg(), 0, shifts[pick(shifts.size())]);
            }
        case 15:
            // MULT, MULTU, DIV, DIVU
            return mips_r(0, reg(), reg(), 0, 0, static_cast<uint8_t>(0x18 + pick(4)));
        case 16:
            // MFHI, MFLO
            return mips_r(0, 0, 0, reg(), 0, pick(2) ? 0x10 : 0x12);
        default: {
            // ADDU, SUBU, AND, OR, XOR, NOR, SLT, SLTU, DADDU, DSUBU
            constexpr std::array<uint8_t, 10> ops{0x21, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B, 0x2D, 0x2F};
            return mips_r(0, reg(), reg(), reg(), 0, ops[pick(ops.size())]);
        }
        }
    };

    std::vector<uint32_t> code = {JR(target), NOP()};
    const auto first = static_cast<uint32_t>(code.size());
    while (code.size() < first + length)
    {
        const auto left = first + length - static_cast<uint32_t>(code.size());
        const auto kind = pick(12);
        if (kind == 0 && left >= 6)
        {
            constexpr std::array branches{BEQ, BNE, BEQL, BNEL};
            code.push_back(branches[pick(2) + (likely ? 2 : 0)](reg(), reg(), static_cast<int16_t>(1 + pick(4))));
            code.push_back(alu());
        }
        else if (kind == 1)
            code.push_back(LW(reg(), 0, output));
        else
            code.push_back(alu());
    }
    // Store the results, and then enter the code at the next instruction with what's left in the registers.
    for (uint8_t r = 1; r < 8; ++r) code.push_back(SD(r, static_cast<int16_t>(r * 8), output));
    code.push_back(ADDIU(output, output, 64));
    code.push_back(ADDIU(target, target, 4));
    code.push_back(BNE(target, end, static_cast<int16_t>(-static_cast<int32_t>(code.size()) - 1)));
    code.push_back(NOP());
    append_halt(code, kEntryAddr);

    DynarecTestConfig cfg;
    for (uint8_t r = 1; r < 8; ++r)
        cfg.initial_reg[r] = static_cast<int64_t>((static_cast<uint64_t>(rng()) << 32) | rng());
    cfg.initial_reg[target] = static_cast<int32_t>(kEntryAddr + first * 4);
    cfg.initial_reg[end] = static_cast<int32_t>(kEntryAddr + (first + length) * 4);
    cfg.initial_reg[output] = static_cast<int32_t>(output_addr);
    cfg.rdram_check_words = (length + 1) * 16;
    cfg.check_count_vs_interp = !likely;
    env.verify_equivalent({{kEntryAddr, code}}, cfg);
}

TEST_CASE("x64 dynarec interprets runs like it has compiled them", "[dynarec][branch]")
{
    CoreTestEnv env;
    const uint32_t patched = ADDIU(10, 10, 64);
    std::vector<uint32_t> code = {
        LUI(9, static_cast<uint16_t>(patched >> 16)),
        ORI(9, 9, static_cast<uint16_t>(patched & 0xFFFF)),
        LUI(8, static_cast<uint16_t>(kEntryAddr >> 16)),
        ORI(8, 8, static_cast<uint16_t>(kEntryAddr & 0xFFFF)),
        BNE(0, 0, 9),     // 4: A run can only start behind a branch.
        NOP(),            // 5
        ADDIU(10, 10, 1), // 6: The run starts here.
        BNE(0, 0, 6),     // 7
        ADDIU(10, 10, 2), // 8: Gets changed, but the current block keeps running the old code.
        BNE(0, 0, 4),     // 9
        ADDIU(10, 10, 4), // 10
        BNE(11, 0, 2),    // 11: Leaves after the second time.
        ADDIU(11, 11, 1), // 12
        BEQ(0, 0, -7),    // 13: Enters the middle of the run, which gets interpreted.
        SW(9, 8 * 4, 8),  // 14
    };
    append_halt(code, kEntryAddr);
    // Keeps the block from continuing in the next page, which would make it notice the change.
    code.insert(code.end(), {JR(31), NOP()});
    const auto ref = env.run_once({{kEntryAddr, code}}, {}, ExecEngine::CachedInterp);
    const auto dyna = env.run_once({{kEntryAddr, code}}, {}, ExecEngine::Dynarec);
    CoreTestEnv::check_snapshots(dyna, ref, true);
    CHECK(dyna.reg[10] == 1 + 2 + 4 + 2 + 4);
}

TEST_CASE("x64 dynarec runs branches whose delay slot is in the next page", "[dynarec][branch]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80005FF8;
    std::vector<uint32_t> code = {
        ADDIU(20, 0, 3),
        JAL_OP(function),
        NOP(),
        ADDIU(20, 20, -1),
        BNE(20, 0, -4),
        NOP(),
    };
    append_halt(code, kEntryAddr);
    for (const auto branch : {JR(31), BEQ(0, 0, 2), BNEL(0, 0, 2), BEQL(0, 0, 2)})
    {
        CAPTURE(branch);
        const std::vector<uint32_t> callee = {
            ADDIU(8, 8, 1), branch, ADDIU(8, 8, 16), ADDIU(8, 8, 256), JR(31), ADDIU(8, 8, 4096)};
        DynarecTestConfig cfg;
        const auto ref = env.run_once({{kEntryAddr, code}, {function, callee}}, cfg, ExecEngine::CachedInterp);
        const auto dyna = env.run_once({{kEntryAddr, code}, {function, callee}}, cfg, ExecEngine::Dynarec);
        CoreTestEnv::check_snapshots(dyna, ref, false);
    }
}

namespace
{
uint32_t g_compiled_fragments{};
uint32_t g_restored_fragments{};

void count_compiled_fragments(std::string_view message)
{
    if (!message.starts_with("[Dynarec] compiled")) return;
    ++g_compiled_fragments;
    if (message.ends_with("restored=true")) ++g_restored_fragments;
}

// Gets the target of the rel32 of a jump.
const unsigned char *jump_target(const unsigned char *displacement)
{
    int32_t rel;
    std::memcpy(&rel, displacement, sizeof(rel));
    return displacement + sizeof(rel) + rel;
}
} // namespace

TEST_CASE("x64 dynarec behaves the same while its code keeps expiring", "[dynarec][code-cache]")
{
    CoreTestEnv env;
    env.params.log_trace = count_compiled_fragments;

    constexpr uint32_t function_count = 6;
    constexpr auto function_addr = [](uint32_t index) { return 0x80002000u + index * 0x1000u; };
    constexpr uint32_t leaf = 0x80008100u;
    // Its loop and its return are in the next page.
    constexpr uint32_t spanning = 0x80009FE0u;

    std::vector<ProgramPlacement> sections;
    for (uint32_t i = 0; i < function_count; ++i)
    {
        std::vector<uint32_t> code = {
            // Annulled likely branches count differently when they're interpreted, so entering this one tells apart
            // whether it counts as compiled.
            BNEL(0, 0, 2),
            ADDIU(8, 8, 1000),
            ADDIU(8, 8, static_cast<int16_t>(i + 1)),
            OR(25, 31, 0),
        };
        for (uint8_t j = 0; j < 40; ++j) code.push_back(ADDU(10 + j % 6, 10 + (j + 1) % 6, 8));
        code.insert(code.end(), {
                                    ADDIU(16, 0, 3),
                                    // loop:
                                    ADDIU(16, 16, -1),
                                    BEQL(16, 8, 1),
                                    ADDIU(9, 9, 100),
                                    BNE(16, 0, -4),
                                    ADDU(9, 9, 16),
                                    JAL_OP(leaf),
                                    NOP(),
                                    JAL_OP(i % 2 ? spanning : leaf + 8),
                                    NOP(),
                                    JR(25),
                                    XOR(10, 10, 9),
                                });
        sections.push_back({function_addr(i), code});
    }
    sections.push_back({leaf, {BNEL(0, 0, 2), ADDIU(11, 11, 1000), ADDIU(11, 11, 1), BEQL(0, 8, 1), ADDIU(11, 11, 2000),
                                  JR(31), ADDIU(12, 12, 1)}});
    std::vector<uint32_t> spanning_code = {
        ADDIU(17, 0, 3),
        // loop:
        ADDIU(17, 17, -1),
    };
    for (int j = 0; j < 12; ++j) spanning_code.push_back(ADDIU(13, 13, 1));
    spanning_code.insert(spanning_code.end(), {BNE(17, 0, -14), NOP(), JR(31), ADDIU(14, 14, 1)});
    sections.push_back({spanning, spanning_code});

    std::vector<uint32_t> entry = {ADDIU(20, 0, 40)};
    const auto loop = entry.size();
    for (uint32_t i = 0; i < function_count; ++i) entry.insert(entry.end(), {JAL_OP(function_addr(i)), NOP()});
    for (uint32_t i = 0; i < function_count; i += 2)
    {
        // Calls through registers, and into the middle of functions.
        const uint32_t target = function_addr(i);
        entry.insert(entry.end(), {LUI(21, static_cast<uint16_t>(target >> 16)),
                                      ORI(21, 21, static_cast<uint16_t>(target & 0xFFFF)), JALR(31, 21), NOP()});
    }
    entry.push_back(ADDIU(20, 20, -1));
    entry.push_back(
        BNE(20, 0, static_cast<int16_t>(static_cast<int32_t>(loop) - static_cast<int32_t>(entry.size()) - 1)));
    entry.push_back(NOP());
    append_halt(entry, kEntryAddr);
    // Ends the fragment, which would cover the rest of the page otherwise.
    entry.insert(entry.end(), {JR(31), NOP()});
    sections.push_back({kEntryAddr, entry});

    const DynarecTestConfig tcfg;
    const auto cached = env.run_once(sections, tcfg, ExecEngine::CachedInterp);
    g_compiled_fragments = 0;
    const auto full = env.run_once(sections, tcfg, ExecEngine::Dynarec);
    const auto full_compiled = g_compiled_fragments;
    // Compiled code counts annulled branches differently than the interpreter, so only the registers match it.
    CoreTestEnv::check_snapshots(full, cached, false);

    for (const size_t size : {size_t{12} * 1024, size_t{16} * 1024, size_t{24} * 1024})
    {
        CAPTURE(size);
        const ScopedCodeCache cache{size};
        g_compiled_fragments = 0;
        g_restored_fragments = 0;
        const auto tiny = env.run_once(sections, tcfg, ExecEngine::Dynarec);
        CoreTestEnv::check_snapshots(tiny, full, true);
        CHECK(g_restored_fragments > 0);
        CHECK(g_compiled_fragments == full_compiled + g_restored_fragments);
    }
}

TEST_CASE("x64 dynarec unlinks the jumps into expired code", "[dynarec][code-cache]")
{
    using Core::Dynarec::CodeFragment;
    CoreTestEnv env;
    const ScopedCodeCache cache{144 * 1024};

    constexpr uint32_t callee = 0x80002000u;
    constexpr uint32_t big = 0x80003000u;
    constexpr uint32_t caller = 0x80004000u;
    constexpr uint32_t local_target = 0x80005100u;
    constexpr uint32_t local_jump = 0x80005000u;
    constexpr uint32_t filler = 0x80006000u;

    std::vector<uint32_t> entry = {JAL_OP(callee), NOP(), JAL_OP(big), NOP(), JAL_OP(local_target), NOP(),
        JAL_OP(filler), NOP(), J_OP(caller), NOP()};
    std::vector<uint32_t> big_code;
    for (int i = 0; i < 600; ++i) big_code.push_back(ADDU(10, 10, 11));
    big_code.insert(big_code.end(), {JR(31), NOP()});
    std::vector<uint32_t> caller_code = {
        ADDIU(20, 0, 3), JAL_OP(callee), NOP(), ADDIU(20, 20, -1), BNE(20, 0, -4), NOP()};
    append_halt(caller_code, caller);
    std::vector<uint32_t> filler_code(200, ADDU(12, 12, 11));
    filler_code.insert(filler_code.end(), {JR(31), NOP()});

    DynarecTestConfig tcfg;
    tcfg.keep_blocks = true;
    env.run_once({{kEntryAddr, entry}, {callee, {ADDIU(8, 8, 1), ADDIU(8, 8, 2), JR(31), NOP()}}, {big, big_code},
                     {caller, caller_code}, {local_target, {ADDIU(9, 9, 1), ADDIU(9, 9, 2), JR(31), NOP()}},
                     {local_jump, {J_OP(local_target + 4), NOP()}}, {filler, filler_code}},
        tcfg, ExecEngine::Dynarec);

    const auto block = [](uint32_t addr) -> auto & { return *Core::R4300::g_state.blocks[addr >> 12]; };
    const auto code = [&](uint32_t addr) { return Core::Dynarec::find_code(block(addr), addr); };
    int32_t next_filler = 0;
    const auto compile_filler = [&] {
        // Code that is still the same would get used again.
        auto &delay_slot = Core::R4300::g_state.rdram[(filler & 0x7FFFFF) / 4 + filler_code.size() - 1];
        delay_slot = ADDIU(12, 12, static_cast<int16_t>(++next_filler));
        Core::R4300::recompile(filler);
    };

    SECTION("direct links into other pages")
    {
        const auto &fragment = fragment_at(block(caller), 1);
        const auto *const target = code(callee);
        REQUIRE(target);
        const unsigned char *site = nullptr;
        for (uint32_t i = 0; i + 5 <= fragment.size; ++i)
            if (fragment.code[i] == 0xE9 && jump_target(fragment.code + i + 1) == target) site = fragment.code + i;
        REQUIRE(site);

        for (int i = 0; i < 100 && code(callee); ++i) compile_filler();
        REQUIRE_FALSE(code(callee));
        // The caller is newer, so it's still there.
        REQUIRE(code(caller + 4));
        CHECK(site[0] == 0xE8);
    }

    SECTION("local jumps of newer code")
    {
        auto &page = block(local_jump);
        REQUIRE(code(local_target + 4));
        // Puts some distance between the target and the jump, so that only the former expires at first.
        for (int i = 0; i < 6; ++i) compile_filler();
        Core::R4300::recompile(local_jump);
        const auto &fragment = fragment_at(page, 0);
        const auto found = std::ranges::find(fragment.jumps, local_target + 4, &Core::Dynarec::DynarecJump::mi_addr);
        REQUIRE(found != fragment.jumps.end());
        const auto &jump = *found;
        REQUIRE(jump.into);
        CHECK(jump_target(fragment.code + jump.pc_addr) == code(local_target + 4));

        // The entry of the function got interpreted, so only the rest of it has code.
        for (int i = 0; i < 100 && code(local_target + 4); ++i) compile_filler();
        REQUIRE_FALSE(code(local_target + 4));
        REQUIRE(code(local_jump));
        CHECK_FALSE(jump.into);
        CHECK(jump_target(fragment.code + jump.pc_addr) == fragment.code + jump.exit);
        // Expiring the code doesn't make its instructions count as never compiled.
        CHECK(page.compiled[(local_target + 4 - local_jump) / 4]);
    }

    // Whatever is left in the cache only jumps to code that still exists.
    for (const CodeFragment &fragment : Core::Dynarec::code_fragments())
    {
        for (const auto &jump : fragment.jumps)
        {
            const auto *const target = jump_target(fragment.code + jump.pc_addr);
            if (!jump.into)
                CHECK(target == fragment.code + jump.exit);
            else
                CHECK((target >= jump.into->code && target < jump.into->code + jump.into->size));
        }
    }
    Core::R4300::free_blocks();
}

namespace
{
uint32_t g_reused_fragments{};

void count_reused_fragments(std::string_view message)
{
    if (message.starts_with("[Dynarec] reused")) ++g_reused_fragments;
}

uint32_t &rdram_word(uint32_t addr)
{
    return Core::R4300::g_state.rdram[(addr & 0x7FFFFF) / 4];
}

// Compiles the code at an address again after everything has been invalidated, like when loading a savestate.
const Core::Dynarec::CodeFragment &recompile_outdated(uint32_t addr)
{
    Core::R4300::recompile(UINT32_MAX);
    auto &block = Core::R4300::get_or_create_block(addr);
    Core::R4300::init_block(block);
    // Outdated code must not be reachable until it has been compared.
    REQUIRE(block.ranges.empty());
    REQUIRE(block.compiled.none());
    REQUIRE_FALSE(Core::Dynarec::find_code(block, addr));
    Core::R4300::recompile(addr);
    return fragment_at(block, (addr & 0xFFF) / 4);
}
} // namespace

TEST_CASE("x64 dynarec compares every instruction before reusing code", "[dynarec][reuse]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.keep_blocks = true;
    std::vector<uint32_t> entry;
    append_halt(entry, kEntryAddr);

    // The second one continues in the next page.
    const uint32_t function = GENERATE(0x80002010u, 0x80002FF0u);
    CAPTURE(function);
    const std::vector<uint32_t> code = {
        ADDIU(8, 8, 1),
        LUI(9, 0x1234),
        ORI(9, 9, 0x5678),
        BNE(8, 0, 2),
        ADDIU(10, 10, 1),
        LW(11, 4, 29),
        SW(11, 8, 29),
        JR(31),
        ADDIU(12, 12, 1),
    };
    env.run_once({{kEntryAddr, entry}, {function, code}}, tcfg, ExecEngine::Dynarec);
    const auto &original = recompile_outdated(function);
    REQUIRE(&recompile_outdated(function) == &original);

    // Changing a valid page would also keep the code in front of it from continuing there.
    const auto change = [](uint32_t addr, uint32_t word) {
        Core::R4300::recompile(UINT32_MAX);
        rdram_word(addr) = word;
    };
    for (uint32_t i = 0; i < code.size(); ++i)
    {
        for (uint32_t bit = 0; bit < 32; ++bit)
        {
            CAPTURE(i, bit);
            const uint32_t addr = function + i * 4;
            change(addr, code[i] ^ (1u << bit));
            REQUIRE(&recompile_outdated(function) != &original);
            change(addr, code[i]);
            REQUIRE(&recompile_outdated(function) == &original);
        }
    }

    SECTION("the delay slot behind a fragment that gets cut off")
    {
        constexpr uint32_t uncached_dmem = 0xA4000000u;
        auto *const dmem = Core::R4300::g_state.SP_DMEM;
        // Code in DMEM always ends with the page, so its last delay slot is the first word of IMEM.
        dmem[0xFFC / 4] = BEQ(0, 0, -2);
        dmem[0x1000 / 4] = ADDIU(8, 8, 1);
        const auto &cut_off = recompile_outdated(uncached_dmem + 0xFF8);
        REQUIRE(&recompile_outdated(uncached_dmem + 0xFF8) == &cut_off);
        dmem[0x1000 / 4] = ADDIU(8, 8, 2);
        CHECK(&recompile_outdated(uncached_dmem + 0xFF8) != &cut_off);
    }

    SECTION("settings")
    {
        const auto check = [&](auto &setting, auto value) {
            const auto previous = std::exchange(setting, value);
            REQUIRE(previous != setting);
            CHECK(&recompile_outdated(function) != &original);
            setting = previous;
            CHECK(&recompile_outdated(function) == &original);
        };
        check(env.cfg.is_compiled_jump_enabled, 0);
        check(env.cfg.float_exception_emulation, 1);
        check(env.cfg.c_eq_s_nan_accurate, 0);
        check(env.cfg.wii_vc_emulation, 1);
        check(Core::R4300::g_state.fast_memory, false);
        const auto tl_active = std::exchange(Core::g_ctx.tl_active, [] { return true; });
        CHECK(&recompile_outdated(function) != &original);
        Core::g_ctx.tl_active = tl_active;
        CHECK(&recompile_outdated(function) == &original);
    }

    SECTION("where the page's code ends")
    {
        auto &block = Core::R4300::get_or_create_block(function);
        block.stays_in_page = !block.stays_in_page;
        CHECK(&recompile_outdated(function) != &original);
        block.stays_in_page = !block.stays_in_page;
        CHECK(&recompile_outdated(function) == &original);
    }

    SECTION("whether a jump stays in the page's code")
    {
        constexpr uint32_t jump = 0x80005000u;
        constexpr uint32_t target = 0x80006010u;
        // Continues in the next page, up to the target of the jump.
        constexpr uint32_t spanning = 0x80005FF0u;
        change(jump, J_OP(target));
        change(jump + 4, NOP());
        for (uint32_t addr = spanning; addr < target; addr += 4) change(addr, ADDIU(8, 8, 1));
        change(target, JR(31));

        const auto &leaves = recompile_outdated(jump);
        const auto has_jump = [&](const auto &fragment) {
            return std::ranges::contains(fragment.jumps, target, &Core::Dynarec::DynarecJump::mi_addr);
        };
        CHECK_FALSE(has_jump(leaves));
        recompile_outdated(spanning);
        Core::R4300::recompile(jump);
        const auto &stays = fragment_at(Core::R4300::get_or_create_block(jump), 0);
        CHECK(&stays != &leaves);
        CHECK(has_jump(stays));
        CHECK(&recompile_outdated(jump) == &leaves);
    }

    SECTION("expired code")
    {
        const auto &block = Core::R4300::get_or_create_block(function);
        Core::R4300::recompile(UINT32_MAX);
        Core::R4300::init_block(Core::R4300::get_or_create_block(function));
        REQUIRE_FALSE(block.outdated.empty());
        Core::Dynarec::reset_code_cache();
        CHECK(block.outdated.empty());
        Core::R4300::recompile(function);
        CHECK(Core::Dynarec::find_code(block, function));
    }
    Core::R4300::free_blocks();
}

TEST_CASE("x64 dynarec doesn't keep pointers to expired outdated code", "[dynarec][reuse][code-cache]")
{
    CoreTestEnv env;
    const ScopedCodeCache cache{16 * 1024};
    DynarecTestConfig tcfg;
    tcfg.keep_blocks = true;
    std::vector<uint32_t> entry;
    append_halt(entry, kEntryAddr);
    constexpr std::array<uint32_t, 3> functions{0x80002000u, 0x80002100u, 0x80004000u};
    std::vector<ProgramPlacement> sections{{kEntryAddr, entry}};
    for (const auto function : functions) sections.push_back({function, {ADDIU(8, 8, 1), JR(31), NOP()}});
    env.run_once(sections, tcfg, ExecEngine::Dynarec);

    size_t most_outdated = 0;
    for (uint32_t i = 0; i < 600; ++i)
    {
        const uint32_t function = functions[i % functions.size()];
        // Some of the versions come back after their code has expired, and some before that.
        rdram_word(function) = ADDIU(8, 8, static_cast<int16_t>(i % 7 ? i % 100 : 1));
        recompile_outdated(function);
        size_t outdated = 0;
        for (const auto addr : {functions[0], functions[2]})
        {
            const auto &block = Core::R4300::get_or_create_block(addr);
            outdated += block.outdated.size();
            for (const auto &[hash, fragment] : block.outdated)
            {
                const auto &all = Core::Dynarec::code_fragments();
                REQUIRE(std::ranges::any_of(all, [&](const auto &other) { return &other == fragment; }));
                REQUIRE_FALSE(fragment->page);
                REQUIRE(fragment->owner == &block);
                REQUIRE(fragment->hash == hash);
            }
        }
        most_outdated = std::max(most_outdated, outdated);
    }
    CHECK(most_outdated > 3);
    Core::R4300::free_blocks();
}

TEST_CASE("x64 dynarec notices when a mapped page moves to other code", "[dynarec][reuse][tlb]")
{
    constexpr auto MTC0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 4, rt, rd, 0, 0); };
    constexpr uint32_t TLBWI = 0x42000002;
    CoreTestEnv env;
    env.params.log_trace = count_reused_fragments;
    DynarecTestConfig tcfg;
    std::vector<uint32_t> code = {
        MTC0(0, 0), // Index
        MTC0(0, 5), // PageMask
        LUI(16, 0x0001),
        MTC0(16, 10), // EntryHi
        ADDIU(8, 0, (0x30 << 6) | 7),
        MTC0(8, 3), // EntryLo1
    };
    // Switches between two pages that only differ by one instruction, and changes one of them while it isn't mapped.
    constexpr std::array<uint32_t, 8> pages{0x20, 0x22, 0x20, 0x20, 0x22, 0x20, 0x22, 0x20};
    for (size_t i = 0; i < pages.size(); ++i)
    {
        if (i == 5)
        {
            const uint32_t replacement = ADDIU(9, 9, 0x1000);
            code.insert(code.end(), {LUI(17, 0x8002), LUI(10, static_cast<uint16_t>(replacement >> 16)),
                                        ORI(10, 10, static_cast<uint16_t>(replacement & 0xFFFF)), SW(10, 4, 17)});
        }
        code.insert(code.end(), {ADDIU(8, 0, static_cast<int16_t>((pages[i] << 6) | 7)), MTC0(8, 2), TLBWI,
                                    JALR(31, 16), NOP(), JALR(31, 16), NOP(), SLL(9, 9, 1)});
    }
    append_halt(code, kEntryAddr);
    const std::vector<ProgramPlacement> sections = {
        {kEntryAddr, code},
        {0x80020000u, {ADDIU(8, 8, 1), ADDIU(9, 9, 1), JR(31), NOP()}},
        {0x80022000u, {ADDIU(8, 8, 1), ADDIU(9, 9, 0x100), JR(31), NOP()}},
    };
    g_reused_fragments = 0;
    env.verify_equivalent(sections, tcfg);
    CHECK(g_reused_fragments > 0);
}

TEST_CASE("x64 dynarec never runs outdated code after random changes", "[dynarec][reuse][smc]")
{
    CoreTestEnv env;
    env.params.log_trace = count_reused_fragments;
    const auto seed = GENERATE(range(0u, 100u));
    const ScopedCodeCache cache{seed % 3 == 2 ? size_t{160} * 1024 : Core::Dynarec::code_cache_size};
    CAPTURE(seed);
    std::mt19937 rng(seed);
    const auto pick = [&](uint32_t count) { return static_cast<uint32_t>(rng() % count); };
    // $at to $a3
    const auto reg = [&] { return static_cast<uint8_t>(1 + pick(7)); };
    const auto imm = [&] { return static_cast<int16_t>(rng()); };

    constexpr uint8_t output = 23;
    constexpr uint8_t uncached = 24;
    constexpr uint8_t data = 25;
    constexpr uint8_t value = 26;
    constexpr uint8_t pointer = 27;
    constexpr uint8_t pi = 28;
    constexpr uint32_t length = 24;
    constexpr uint32_t steps = 40;
    constexpr uint32_t versions = 3;
    // The first two share a page, and the last one continues in the next page.
    constexpr std::array<uint32_t, 3> functions{0x80008100u, 0x80008800u, 0x80008FD0u};

    const auto alu = [&]() -> uint32_t {
        switch (pick(8))
        {
        case 0:
            return LUI(reg(), static_cast<uint16_t>(imm()));
        case 1:
            return XORI(reg(), reg(), static_cast<uint16_t>(imm()));
        case 2:
            return ADDU(reg(), reg(), reg());
        case 3:
            return SUBU(reg(), reg(), reg());
        case 4:
            return LW(reg(), static_cast<int16_t>(pick(16) * 4), data);
        case 5:
            return SW(reg(), static_cast<int16_t>(pick(16) * 4), data);
        case 6:
            return DADDU(reg(), reg(), reg());
        default:
            return ADDIU(reg(), reg(), imm());
        }
    };
    // Annulled likely branches count differently in compiled code, so there aren't any.
    const auto instruction = [&](uint32_t index, bool delay_slot) -> uint32_t {
        if (index == length - 2) return JR(31);
        // Function calls would overwrite $ra, so only branches forward.
        if (delay_slot || index + 4 >= length || pick(5)) return alu();
        const auto offset = static_cast<int16_t>(1 + pick(length - 3 - index));
        return pick(2) ? BNE(reg(), reg(), offset) : BEQ(reg(), reg(), offset);
    };
    const auto is_branch = [](uint32_t word) { return word >> 26 == 4 || word >> 26 == 5; };

    // What each word of the functions can be. Most of them only change by a few bits.
    using Words = std::array<std::array<uint32_t, versions>, length>;
    std::array<Words, functions.size()> words{};
    for (auto &function : words)
    {
        bool delay_slot = false;
        for (uint32_t i = 0; i < length; ++i)
        {
            const auto first = instruction(i, delay_slot);
            const bool jump = is_branch(first) || i == length - 2;
            for (auto &word : function[i]) word = jump || pick(2) ? first : alu();
            // Branches just change their condition, so that instructions never turn into delay slots of each other.
            if (is_branch(first)) function[i][1] = first ^ 0x04000000u;
            delay_slot = jump;
        }
    }

    // Contains the first version of each function, for copying it back with DMA.
    std::vector<uint32_t> rom(functions.size() * length);
    std::vector<ProgramPlacement> sections;
    for (size_t f = 0; f < functions.size(); ++f)
    {
        ProgramPlacement section{functions[f], {}};
        for (uint32_t i = 0; i < length; ++i)
        {
            rom[f * length + i] = words[f][i][0];
            section.words.push_back(words[f][i][0]);
        }
        sections.push_back(section);
    }

    const auto load = [](std::vector<uint32_t> &code, uint8_t rt, uint32_t constant) {
        code.push_back(LUI(rt, static_cast<uint16_t>(constant >> 16)));
        code.push_back(ORI(rt, rt, static_cast<uint16_t>(constant & 0xFFFF)));
    };
    std::vector<uint32_t> code;
    load(code, output, 0x80010000u);
    load(code, data, 0x80030000u);
    load(code, uncached, 0x20000000u);
    load(code, pi, 0xA4600000u);
    for (uint32_t step = 0; step < steps; ++step)
    {
        const auto f = pick(functions.size());
        for (uint32_t changes = pick(3); changes; --changes)
        {
            const auto i = pick(length);
            const uint32_t word = words[f][i][pick(versions)];
            load(code, pointer, functions[f] + i * 4);
            if (pick(2)) code.push_back(ADDU(pointer, pointer, uncached));
            load(code, value, word);
            switch (pick(4))
            {
            case 0:
                code.insert(code.end(), {SH(value, 2, pointer), SRL(value, value, 16), SH(value, 0, pointer)});
                break;
            case 1:
                for (int16_t byte = 3; byte >= 0; --byte)
                    code.insert(code.end(), {SB(value, byte, pointer), SRL(value, value, 8)});
                break;
            default:
                code.push_back(SW(value, 0, pointer));
            }
        }
        if (pick(6) == 0)
        {
            // Restores the function with DMA.
            load(code, value, functions[f] & 0x7FFFFF);
            code.push_back(SW(value, 0, pi));
            load(code, value, 0x10000000u + f * length * 4);
            code.push_back(SW(value, 4, pi));
            code.insert(code.end(), {ORI(value, 0, length * 4 - 1), SW(value, 12, pi)});
        }
        // Enters the code anywhere, except for between a branch and its delay slot.
        const auto called = pick(functions.size());
        auto index = pick(2) ? 0 : pick(length - 1);
        if (index && is_branch(words[called][index - 1][0])) --index;
        load(code, value, functions[called] + index * 4);
        if (pick(4) == 0) code.push_back(ADDU(value, value, uncached));
        code.insert(code.end(), {JALR(31, value), NOP()});
        for (uint8_t r = 1; r < 8; ++r) code.push_back(SD(r, static_cast<int16_t>(r * 8), output));
        code.push_back(ADDIU(output, output, 64));
    }
    append_halt(code, kEntryAddr);
    REQUIRE(kEntryAddr + code.size() * 4 < functions[0] - 0x1000);
    sections.push_back({kEntryAddr, code});

    DynarecTestConfig tcfg;
    for (uint8_t r = 1; r < 8; ++r)
        tcfg.initial_reg[r] = static_cast<int64_t>((static_cast<uint64_t>(rng()) << 32) | rng());
    tcfg.rdram_check_words = (steps + 1) * 16;

    auto &state = Core::R4300::g_state;
    const auto previous_rom = state.rom;
    state.rom.data = reinterpret_cast<decltype(state.rom.data)>(rom.data());
    state.rom.size = rom.size() * 4;
    g_reused_fragments = 0;
    env.verify_equivalent(sections, tcfg);
    state.rom = previous_rom;
    // Otherwise this doesn't test anything.
    CHECK(g_reused_fragments > 0);
}

TEST_CASE("x64 dynarec leaves annulled branches out of Count", "[dynarec][branch][count][keep]")
{
    CoreTestEnv env;
    const int32_t iterations = GENERATE(2, 5);
    const bool forward = GENERATE(false, true);
    CAPTURE(iterations, forward);
    std::vector<uint32_t> code = {
        LUI(16, 0x8001), // 0
        ADDIU(8, 8, 3),  // 1: loop, too long for a countdown and with a branch inside
        ADDIU(9, 9, 5),  // 2
        BNEL(0, 0, static_cast<int16_t>(forward ? 3 : -3)), // 3: never taken
        ADDIU(9, 9, 1000),                                  // 4
        XOR(10, 8, 9),                                      // 5
        SW(10, 0, 16),                                      // 6
        ADDIU(20, 20, -1),                                  // 7
        BGTZ(20, -8),                                       // 8
        ADDU(11, 11, 10),                                   // 9
    };
    append_halt(code, kEntryAddr);
    DynarecTestConfig tcfg;
    tcfg.rdram_check_words = 2;
    tcfg.initial_reg[20] = iterations;
    const auto ref = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::CachedInterp);
    const auto dyna = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::Dynarec);
    CoreTestEnv::check_snapshots(dyna, ref, false);
    // The delay slot and the branch itself don't get counted if the branch isn't taken.
    CHECK(dyna.count + 4 * iterations == ref.count);
}

TEST_CASE(
    "x64 dynarec checks for words behind branches that have a jump in their delay slot", "[dynarec][branch][words]")
{
    CoreTestEnv env;
    std::vector<uint32_t> code = {
        LUI(16, 0x8001),
        BNE(8, 0, 2),
        J_OP(0x80007000u), // The dynarec ignores jumps in delay slots.
        SLL(8, 9, 4),      // The only instruction that leads to the next one as far as the register plan knows.
        SLTI(10, 8, 1),
        SD(8, 0, 16),
    };
    append_halt(code, kEntryAddr);
    DynarecTestConfig tcfg;
    tcfg.initial_reg[8] = int64_t{1} << 32;
    const auto dyna = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::Dynarec);
    CHECK(dyna.reg[8] == int64_t{1} << 32);
    CHECK(dyna.reg[10] == 0);
    CHECK(dyna.rdram_slice[0] == 1);
    CHECK(dyna.rdram_slice[1] == 0);
}

TEST_CASE("x64 dynarec writes registers back before skipping a jump in a delay slot", "[dynarec][branch][keep]")
{
    CoreTestEnv env;
    const auto branch = GENERATE(BNE(0, 0, 4), BNEL(0, 0, 4));
    std::vector<uint32_t> code = {
        LUI(16, 0x8001),
        ADDIU(8, 0, 5),
        ADDIU(9, 0, 7),
        branch,
        J_OP(0x80007000u), // The dynarec ignores jumps in delay slots.
        ADDU(10, 8, 9),
        SW(8, 0, 16),
    };
    append_halt(code, kEntryAddr);
    const auto dyna = env.run_once({{kEntryAddr, code}}, {}, ExecEngine::Dynarec);
    CHECK(dyna.reg[8] == 5);
    CHECK(dyna.reg[9] == 7);
    CHECK(dyna.reg[10] == 12);
    CHECK(dyna.rdram_slice[0] == 5);
}

TEST_CASE(
    "x64 dynarec loops that can't keep all registers see changes to their own code", "[dynarec][branch][smc][keep]")
{
    CoreTestEnv env;
    const int32_t iterations = GENERATE(1, 2, 7);
    constexpr int32_t loop = 4;
    std::vector<uint32_t> code = {
        LUI(16, static_cast<uint16_t>(kEntryAddr >> 16)),
        ORI(16, 16, static_cast<uint16_t>((kEntryAddr + 4 * loop) & 0xFFFF)),
        LUI(13, static_cast<uint16_t>(ADDIU(14, 14, 0) >> 16)),
        ADDIU(17, 17, 1), // The loop doesn't have a register for this, even though it has been modified.
        // loop:
        ADDIU(14, 14, 0), // Outdated code keeps running until the next branch, so this has to be in front of the store.
    };
    for (uint8_t reg = 1; reg <= 11; ++reg) code.push_back(DADDIU(reg, reg, 1));
    code.push_back(ADDIU(13, 13, 1));
    code.push_back(SW(13, 0, 16)); // Increases the immediate at the start.
    code.push_back(ADDIU(20, 20, -1));
    code.push_back(BGTZ(20, static_cast<int16_t>(loop - static_cast<int32_t>(code.size()) - 1)));
    code.push_back(XOR(15, 15, 14));
    append_halt(code, kEntryAddr);

    DynarecTestConfig tcfg;
    for (uint8_t reg = 1; reg <= 11; ++reg) tcfg.initial_reg[reg] = 0x100000001LL * reg;
    tcfg.initial_reg[20] = iterations;
    // The cached interpreter never notices such changes.
    const auto ref = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::PureInterp);
    const auto dyna = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::Dynarec);
    CoreTestEnv::check_snapshots(dyna, ref, false);
    CHECK(dyna.reg[14] == iterations * (iterations - 1) / 2);
}

TEST_CASE(
    "x64 dynarec branches only keep registers for code of the same fragment", "[dynarec][branch][code-cache][keep]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80005000u;
    const std::vector<uint32_t> code = {
        ADDIU(8, 8, 1),
        ADDIU(9, 9, 2),
        // later:
        ADDU(10, 8, 9),
        BEQ(10, 11, 4),
        ADDIU(12, 10, 1),
        BNE(12, 9, -4),
        ADDU(9, 12, 8),
        NOP(),
        ADDU(8, 10, 12),
        BNE(8, 9, -8),
        XOR(9, 9, 8),
        JR(31),
        NOP(),
    };
    DynarecTestConfig tcfg;
    tcfg.keep_blocks = true;
    std::vector<uint32_t> entry;
    append_halt(entry, kEntryAddr);
    env.run_once({{kEntryAddr, entry}, {function, code}}, tcfg, ExecEngine::Dynarec);

    auto &page = Core::R4300::get_or_create_block(function);
    Core::R4300::init_block(page);
    Core::R4300::recompile(function + 4 * 2);
    const auto &later = fragment_at(page, 2);
    const auto check_jumps = [&](const Core::Dynarec::CodeFragment &fragment) {
        int32_t direct = 0;
        for (const auto &jump : fragment.jumps)
        {
            const auto *const target = jump_target(fragment.code + jump.pc_addr);
            if (!jump.into)
            {
                CHECK(target == fragment.code + jump.exit);
                continue;
            }
            const auto index = static_cast<int32_t>((jump.mi_addr - page.start) / 4) - jump.into->start;
            const bool is_direct = jump.into == &fragment && jump.direct;
            const auto offset = is_direct ? jump.direct : jump.into->entry_points[static_cast<size_t>(index)];
            CHECK(target == jump.into->code + offset);
            // Other fragments load the registers from memory.
            if (jump.exit_writes_back) CHECK(is_direct);
            direct += is_direct;
        }
        return direct;
    };
    CHECK(check_jumps(later) > 0);

    // This contains the same instructions, so the older code has to continue there.
    Core::R4300::recompile(function);
    const auto &whole = fragment_at(page, 0);
    REQUIRE(&fragment_at(page, 2) == &whole);
    CHECK(check_jumps(whole) > 0);
    CHECK(check_jumps(later) == 0);

    Core::Dynarec::redirect_local_jumps(page);
    for (const auto &jump : whole.jumps) CHECK(jump_target(whole.code + jump.pc_addr) == whole.code + jump.exit);
    Core::R4300::free_blocks();
}

TEST_CASE("x64 dynarec moves registers between branches and targets that hold them differently",
    "[dynarec][branch][random][keep]")
{
    CoreTestEnv env;
    for (uint32_t seed = 1; seed <= 400; ++seed)
    {
        std::minstd_rand random{seed};
        const auto below = [&](uint32_t limit) { return static_cast<uint32_t>(random() >> 4) % limit; };
        const auto gpr = [&] { return static_cast<uint8_t>(1 + below(15)); };
        const auto fpr = [&] { return static_cast<uint8_t>(below(seed % 2 ? 32 : 16)); };
        // Moves can neither round nor canonicalize anything, so that every bit of the registers gets compared.
        const auto plain = [&]() -> uint32_t {
            switch (below(12))
            {
            case 0:
            case 1:
                return DADDU(gpr(), gpr(), gpr());
            case 2:
                return DADDIU(gpr(), gpr(), static_cast<int16_t>(below(65536)));
            case 3:
                return XOR(gpr(), gpr(), gpr());
            case 4:
                return ADDU(gpr(), gpr(), gpr());
            case 5:
                return SD(gpr(), static_cast<int16_t>(8 * below(8)), 16);
            case 6:
                return LD(gpr(), static_cast<int16_t>(8 * below(8)), 16);
            case 7:
                return LWC1(fpr(), static_cast<int16_t>(4 * below(16)), 16);
            case 8:
                return SWC1(fpr(), static_cast<int16_t>(4 * below(16)), 16);
            case 9:
                return LDC1(fpr(), static_cast<int16_t>(8 * below(8)), 16);
            case 10:
                return SDC1(fpr(), static_cast<int16_t>(8 * below(8)), 16);
            default:
                return MFC1(gpr(), fpr());
            }
        };
        std::vector<uint32_t> code = {LUI(16, 0x8001)};
        constexpr int32_t first = 1;
        const int32_t last = 60;
        while (static_cast<int32_t>(code.size()) < last)
        {
            const auto index = static_cast<int32_t>(code.size());
            switch (below(5))
            {
            case 0: {
                const auto distance = static_cast<int16_t>(1 + below(12));
                code.push_back(below(2) ? BNE(gpr(), gpr(), distance) : BGEZ(gpr(), distance));
                code.push_back(plain());
                break;
            }
            case 1:
                // Every way back uses up an iteration in its delay slot.
                code.push_back(BGTZ(20, static_cast<int16_t>(-1 - static_cast<int32_t>(below(index - first + 1)))));
                code.push_back(ADDIU(20, 20, -1));
                break;
            default:
                code.push_back(plain());
                break;
            }
        }
        for (int32_t i = 0; i < 12; ++i) code.push_back(plain());
        append_halt(code, kEntryAddr);

        DynarecTestConfig tcfg;
        tcfg.rdram_check_words = 16;
        for (uint8_t reg = 1; reg <= 15; ++reg)
            tcfg.initial_reg[reg] = static_cast<int64_t>(static_cast<uint64_t>(random()) * 0x9E3779B97F4A7C15ULL);
        tcfg.initial_reg[20] = 10;
        tcfg.initial_data = {{0x80010000u, std::vector<uint32_t>(16)}};
        for (auto &word : tcfg.initial_data[0].words) word = static_cast<uint32_t>(random()) * 5;
        CAPTURE(seed);
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }
}

namespace
{
constexpr uint32_t BLEZL(uint8_t rs, int16_t off)
{
    return mips_i(0x16, rs, 0, off);
}
constexpr uint32_t BGTZL(uint8_t rs, int16_t off)
{
    return mips_i(0x17, rs, 0, off);
}
constexpr uint32_t BLTZALL(uint8_t rs, int16_t off)
{
    return mips_i(0x01, rs, 0x12, off);
}
constexpr uint32_t BGEZALL(uint8_t rs, int16_t off)
{
    return mips_i(0x01, rs, 0x13, off);
}
constexpr uint32_t MFC0(uint8_t rt, uint8_t rd)
{
    return mips_r(16, 0, rt, rd, 0, 0);
}
constexpr uint32_t MTC0(uint8_t rt, uint8_t rd)
{
    return mips_r(16, 4, rt, rd, 0, 0);
}
constexpr uint32_t kERET = 0x42000018;
constexpr uint32_t kExceptionVector = 0x80000180u;

// Values that behave differently if only one of their halves gets used.
int64_t random_wide(std::mt19937 &rng)
{
    const auto low = static_cast<uint32_t>(rng());
    uint64_t value = 0;
    switch (rng() % 10)
    {
    case 0:
        value = (static_cast<uint64_t>(rng()) << 32) | low;
        break;
    case 1:
        value = static_cast<uint64_t>(static_cast<int32_t>(low));
        break;
    case 2:
        value = 0x80000000u | low;
        break;
    case 3:
        value = 0xFFFFFFFFu;
        break;
    case 4:
        value = 0x80000000u;
        break;
    case 5:
        value = 0xFFFFFFFF80000000u;
        break;
    case 6:
        value = 0;
        break;
    case 7:
        value = UINT64_MAX;
        break;
    case 8:
        value = static_cast<uint64_t>(rng() % 3) << 32;
        break;
    default:
        value = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(rng() % 5) - 2));
        break;
    }
    return static_cast<int64_t>(value);
}

void load_constant(std::vector<uint32_t> &code, uint8_t rt, uint32_t value)
{
    code.push_back(LUI(rt, static_cast<uint16_t>(value >> 16)));
    code.push_back(ORI(rt, rt, static_cast<uint16_t>(value & 0xFFFF)));
}

void push_doubleword(std::vector<uint32_t> &words, int64_t value)
{
    words.push_back(static_cast<uint32_t>(static_cast<uint64_t>(value) >> 32));
    words.push_back(static_cast<uint32_t>(value));
}
} // namespace

TEST_CASE("x64 dynarec keeps all 64 bits of random mixed-width code", "[dynarec][words][random]")
{
    CoreTestEnv env;
    // Whether the programs do something: results of both kinds, and no program that leaves everything alone.
    uint32_t words = 0, wide = 0, changed = 0;
    constexpr uint32_t seeds = 600;
    for (uint32_t seed = 1; seed <= seeds; ++seed)
    {
        std::mt19937 rng(seed);
        const auto below = [&](uint32_t limit) { return static_cast<uint32_t>(rng() % limit); };
        // Some programs need more registers than the host has.
        const uint8_t registers = seed % 4 == 0 ? 20 : seed % 4 == 1 ? 5 : 9;
        const bool likely = seed % 2 != 0;
        constexpr uint8_t pointer = 22, address = 27, data = 28, counter = 29;

        const auto dest = [&] { return static_cast<uint8_t>(1 + below(registers)); };
        const auto source = [&]() -> uint8_t {
            if (below(12) == 0) return 0;
            if (below(30) == 0) return data;
            return dest();
        };
        const auto shift = [&] { return static_cast<uint8_t>(below(4) == 0 ? 0 : below(32)); };
        const auto imm = [&] { return static_cast<int16_t>(below(3) == 0 ? below(5) - 2 : rng()); };
        const auto offset = [&](uint32_t size) { return static_cast<int16_t>(below(256 / size) * size); };
        const auto plain = [&]() -> uint32_t {
            const uint8_t rd = dest();
            const uint8_t rs = below(4) == 0 ? rd : source();
            const uint8_t rt = below(4) == 0 ? rd : source();
            const auto special = [&](uint8_t fn) { return mips_r(0, rs, rt, rd, 0, fn); };
            const auto shifted = [&](uint8_t fn) { return mips_r(0, 0, rt, rd, shift(), fn); };
            switch (below(20))
            {
            case 0:
            case 1:
            case 2: {
                const std::array ops{ADDU(rd, rs, rt), SUBU(rd, rs, rt), ADDIU(rd, rs, imm())};
                return ops[below(ops.size())];
            }
            case 3:
            case 4: {
                const std::array ops{
                    shifted(0x00), shifted(0x02), shifted(0x03), special(0x04), special(0x06), special(0x07)};
                return ops[below(ops.size())];
            }
            case 5:
            case 6: {
                // Moves.
                const std::array ops{ADDU(rd, rs, 0), ADDU(rd, 0, rt), SUBU(rd, rs, 0), SUBU(rd, 0, rt), OR(rd, rs, 0),
                    OR(rd, 0, rt), SLL(rd, rt, 0)};
                return ops[below(ops.size())];
            }
            case 7:
            case 8: {
                const std::array ops{DADDU(rd, rs, rt), DADDIU(rd, rs, imm()), DSUBU(rd, rs, rt), shifted(0x38),
                    shifted(0x3A), shifted(0x3B), shifted(0x3C), shifted(0x3E), shifted(0x3F), special(0x14),
                    special(0x16), special(0x17)};
                return ops[below(ops.size())];
            }
            case 9:
            case 10: {
                const auto uimm = static_cast<uint16_t>(imm());
                const std::array ops{AND(rd, rs, rt), OR(rd, rs, rt), XOR(rd, rs, rt), NOR(rd, rs, rt),
                    ANDI(rd, rs, uimm), ORI(rd, rs, uimm), XORI(rd, rs, uimm)};
                return ops[below(ops.size())];
            }
            case 11:
            case 12: {
                const std::array ops{SLT(rd, rs, rt), SLTU(rd, rs, rt), SLTI(rd, rs, imm()), SLTIU(rd, rs, imm())};
                return ops[below(ops.size())];
            }
            case 13:
                return LUI(rd, static_cast<uint16_t>(rng()));
            case 14:
                // MULT, MULTU, DIV, DIVU, DMULTU
                {
                    constexpr std::array<uint8_t, 5> ops{0x18, 0x19, 0x1A, 0x1B, 0x1D};
                    return mips_r(0, rs, rt, 0, 0, ops[below(ops.size())]);
                }
            case 15: {
                // MFHI, MFLO, MTHI, MTLO
                const std::array ops{MFHI(rd), MFLO(rd), mips_r(0, rs, 0, 0, 0, 0x11), mips_r(0, rs, 0, 0, 0, 0x13)};
                return ops[below(ops.size())];
            }
            case 16:
            case 17: {
                const std::array ops{LB(rd, offset(1), data), LBU(rd, offset(1), data), LH(rd, offset(2), data),
                    LHU(rd, offset(2), data), LW(rd, offset(4), data), LWU(rd, offset(4), data),
                    LD(rd, offset(8), data)};
                return ops[below(ops.size())];
            }
            case 18: {
                const std::array ops{
                    SB(rt, offset(1), data), SH(rt, offset(2), data), SW(rt, offset(4), data), SD(rt, offset(8), data)};
                return ops[below(ops.size())];
            }
            default: {
                const auto fpr = static_cast<uint8_t>(below(6));
                const std::array ops{MTC1(rt, fpr), MFC1(rd, fpr), DMTC1(rt, fpr), DMFC1(rd, fpr)};
                return ops[below(ops.size())];
            }
            }
        };
        const auto branch = [&](int16_t distance) -> uint32_t {
            const uint8_t rs = source();
            const uint8_t rt = below(4) == 0 ? 0 : source();
            const std::array ops{BEQ(rs, rt, distance), BNE(rs, rt, distance), BLEZ(rs, distance), BGTZ(rs, distance),
                BLTZ(rs, distance), BGEZ(rs, distance), BEQL(rs, rt, distance), BNEL(rs, rt, distance),
                BLEZL(rs, distance), BGTZL(rs, distance), BLTZL(rs, distance), BGEZL(rs, distance)};
            return ops[below(likely ? ops.size() : ops.size() / 2)];
        };

        // Every other program runs across the end of a page.
        const uint32_t base = seed % 8 < 4 ? kEntryAddr : 0x80003000u - 4 * (16 + seed % 48);
        std::vector<uint32_t> code = {LUI(data, 0x8001), ADDIU(pointer, data, 0x400)};
        const auto first = static_cast<uint32_t>(code.size());
        const auto item = [&] {
            if (below(5) == 0)
            {
                code.push_back(branch(static_cast<int16_t>(1 + below(7))));
                code.push_back(plain());
            }
            else
                code.push_back(plain());
        };
        while (code.size() < first + 60)
        {
            if (below(6) != 0)
            {
                item();
                continue;
            }
            // Every way back uses up an iteration in its delay slot.
            code.push_back(ADDIU(counter, 0, static_cast<int16_t>(1 + below(4))));
            const auto start = static_cast<int32_t>(code.size());
            for (auto left = 3 + below(10); left; --left) item();
            code.push_back(BGTZ(counter, static_cast<int16_t>(start - static_cast<int32_t>(code.size()) - 1)));
            code.push_back(ADDIU(counter, counter, -1));
        }
        // Forward branches can skip up to here.
        for (int i = 0; i < 8; ++i) code.push_back(plain());
        const auto end = static_cast<uint32_t>(code.size());

        // Enters the code again in several places, with registers that aren't words.
        std::vector<uint32_t> entries;
        for (int i = 0; i < 6; ++i) entries.push_back(base + 4 * (first + below(end - first)));
        entries.push_back(0);
        code.push_back(LW(address, 0, pointer));
        const auto leave = code.size();
        code.push_back(NOP());
        code.push_back(ADDIU(pointer, pointer, 4));
        for (int i = 0; i < 3; ++i) code.push_back(LD(dest(), static_cast<int16_t>(0x500 + 8 * below(16)), data));
        code.push_back(ADDIU(counter, 0, 2));
        code.push_back(JR(address));
        code.push_back(NOP());
        code[leave] = BEQ(address, 0, static_cast<int16_t>(code.size() - leave - 1));
        // Half of the programs leave writing the registers back to the end of the code.
        if (seed % 4 < 2)
        {
            for (uint8_t reg = 1; reg <= registers; ++reg)
                code.push_back(SD(reg, static_cast<int16_t>(0x100 + 8 * reg), data));
            code.push_back(MFHI(1));
            code.push_back(SD(1, 0x100, data));
        }
        append_halt(code, base);

        DynarecTestConfig tcfg;
        tcfg.rdram_check_words = 128;
        // The dynarec doesn't count the annulled delay slot of a likely branch.
        tcfg.check_count_vs_interp = !likely;
        for (uint8_t reg = 1; reg <= registers; ++reg) tcfg.initial_reg[reg] = random_wide(rng);
        tcfg.initial_data = {{0x80010000u, {}}, {0x80010400u, entries}, {0x80010500u, {}}};
        for (int i = 0; i < 32; ++i) push_doubleword(tcfg.initial_data[0].words, random_wide(rng));
        for (int i = 0; i < 16; ++i) push_doubleword(tcfg.initial_data[2].words, random_wide(rng));

        CAPTURE(seed);
        std::vector<ProgramPlacement> programs = {{base, code}};
        if (base != kEntryAddr) programs.push_back({kEntryAddr, {J_OP(base), NOP()}});
        env.verify_equivalent(programs, tcfg);

        const auto result = env.run_once(programs, tcfg, ExecEngine::Dynarec);
        bool differs = false;
        for (uint8_t reg = 1; reg <= registers; ++reg)
        {
            const int64_t value = result.reg[reg];
            (value == static_cast<int32_t>(value) ? words : wide)++;
            differs |= value != tcfg.initial_reg[reg];
        }
        changed += differs;
        // Every entry has been used.
        CHECK(result.reg[pointer] == static_cast<int32_t>(0x80010400u + 4 * 7));
    }
    CHECK(words > seeds);
    CHECK(wide > seeds);
    CHECK(changed == seeds);
}

TEST_CASE("x64 dynarec checks the registers when entering code that relies on words", "[dynarec][words][branch]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80020000u;
    constexpr uint32_t set_table = 0x80010000u;
    constexpr uint32_t output = 0x80030000u;
    // 0: ordinary branches, 1: likely branches, 2: branches that link
    const int variant = GENERATE(0, 1, 2);
    CAPTURE(variant);

    // $1-$3 get compared, $4-$6 are the arguments, and $10-$17 and $31 are the results.
    using Branch = uint32_t (*)(int16_t);
    std::vector<Branch> branches;
    if (variant == 0)
        branches = {[](int16_t o) { return BEQ(1, 2, o); }, [](int16_t o) { return BNE(1, 2, o); },
            [](int16_t o) { return BEQ(2, 3, o); }, [](int16_t o) { return BNE(1, 0, o); },
            [](int16_t o) { return BEQ(0, 3, o); }, [](int16_t o) { return BLEZ(1, o); },
            [](int16_t o) { return BGTZ(1, o); }, [](int16_t o) { return BLTZ(1, o); },
            [](int16_t o) { return BGEZ(1, o); }, [](int16_t o) { return BLTZ(2, o); },
            [](int16_t o) { return BGTZ(3, o); }, [](int16_t o) { return BLEZ(2, o); },
            [](int16_t o) { return BGEZ(3, o); }};
    else if (variant == 1)
        branches = {[](int16_t o) { return BEQL(1, 2, o); }, [](int16_t o) { return BNEL(1, 2, o); },
            [](int16_t o) { return BEQL(2, 3, o); }, [](int16_t o) { return BNEL(3, 0, o); },
            [](int16_t o) { return BLEZL(1, o); }, [](int16_t o) { return BGTZL(1, o); },
            [](int16_t o) { return BLTZL(1, o); }, [](int16_t o) { return BGEZL(1, o); },
            [](int16_t o) { return BLTZL(2, o); }, [](int16_t o) { return BGTZL(2, o); },
            [](int16_t o) { return BLEZL(3, o); }, [](int16_t o) { return BGEZL(3, o); }};
    else
        branches = {[](int16_t o) { return BLTZAL(1, o); }, [](int16_t o) { return BGEZAL(1, o); },
            [](int16_t o) { return BLTZALL(2, o); }, [](int16_t o) { return BGEZALL(2, o); },
            [](int16_t o) { return BLTZAL(3, o); }, [](int16_t o) { return BGEZAL(3, o); }};

    const auto make_words = std::array{ADDU(1, 4, 0), ADDU(2, 0, 5), ADDIU(3, 6, 0)};
    std::vector<uint32_t> callee(make_words.begin(), make_words.end());
    const std::array compares{SLT(13, 1, 2), SLTU(13, 2, 1), SLTI(13, 1, 0), SLTIU(13, 3, 1), SLT(13, 3, 0),
        AND(13, 1, 2), OR(13, 1, 3), XOR(13, 2, 3), NOR(13, 1, 2), ANDI(13, 1, 0xFFFF), ORI(13, 2, 0), XORI(13, 3, 1),
        SLTU(13, 0, 1), XOR(13, 1, 2)};
    for (size_t i = 0; i < compares.size(); ++i)
    {
        // Results of earlier comparisons stay visible.
        callee.insert(callee.end(), {compares[i], DADDU(12, 12, 12), DADDU(12, 12, 13)});
    }
    for (size_t i = 0; i < branches.size(); ++i)
    {
        const auto bit = static_cast<uint16_t>(1u << i);
        if (i == branches.size() / 2) callee.insert(callee.end(), make_words.begin(), make_words.end());
        // Skips one instruction if taken. Likely branches skip their delay slot otherwise.
        callee.insert(callee.end(), {branches[i](2), ORI(10, 10, bit), ORI(11, 11, bit)});
        if (variant == 2) callee.push_back(DADDU(17, 17, 31));
    }
    // Entering at the delay slot of the first one falls through to the second one.
    callee.insert(callee.end(), {JR(30), NOP(), JR(30), NOP()});
    const auto indices = static_cast<uint16_t>(callee.size() - 1);

    // What gets compared has the same low halves in some sets, but compares differently.
    using Set = std::array<uint64_t, 3>;
    const std::vector<Set> sets = {
        {0x100000000u, 0, 0x100000001u},
        {0x80000000u, 0xFFFFFFFF80000000u, 0xFFFFFFFFu},
        {0xFFFFFFFF00000001u, 1, 0x8000000000000000u},
        {0x7FFFFFFFFFFFFFFFu, UINT64_MAX, 0x8000000000000005u},
        {0x180000000u, 0x280000000u, 0x100000000u},
        {0, 0, UINT64_MAX},
        {5, 5, 0},
    };
    // Words that every branch decides the same way, as their order around zero is the same. Making words of the
    // arguments doesn't change anything about them.
    const auto equivalent = [](const Set &set) {
        std::vector<int64_t> values = {0};
        for (const auto value : set) values.push_back(static_cast<int64_t>(value));
        std::sort(values.begin(), values.end());
        values.erase(std::unique(values.begin(), values.end()), values.end());
        const auto rank = [&](int64_t value) {
            return std::find(values.begin(), values.end(), value) - values.begin();
        };
        Set result{};
        for (size_t i = 0; i < set.size(); ++i)
            result[i] = static_cast<uint64_t>(rank(static_cast<int64_t>(set[i])) - rank(0));
        return result;
    };
    const auto make_table = [&](bool words) {
        ProgramPlacement table{set_table, {}};
        for (size_t s = 0; s < sets.size(); ++s)
        {
            for (const auto value : words ? equivalent(sets[s]) : sets[s])
                push_doubleword(table.words, static_cast<int64_t>(value));
            // The arguments belong to another set.
            for (const auto value : sets[(s + 3) % sets.size()])
                push_doubleword(table.words,
                    words ? static_cast<int64_t>(static_cast<int32_t>(value)) : static_cast<int64_t>(value));
        }
        return table;
    };

    // $7: set, $8: remaining sets, $9: entry, $22: remaining entries, $24: hash, $25: output
    std::vector<uint32_t> code = {LUI(25, 0x8003)};
    for (int round = 0; round < 3; ++round)
    {
        load_constant(code, 7, set_table);
        code.push_back(ADDIU(8, 0, static_cast<int16_t>(sets.size())));
        const auto set_loop = code.size();
        load_constant(code, 9, function);
        code.push_back(ADDIU(22, 0, static_cast<int16_t>(indices)));
        const auto entry_loop = code.size();
        const auto prepare = [&] {
            for (uint8_t reg = 1; reg <= 6; ++reg) code.push_back(LD(reg, static_cast<int16_t>(8 * (reg - 1)), 7));
            for (uint8_t reg = 10; reg <= 17; ++reg) code.push_back(ADDU(reg, 0, 0));
            code.push_back(ADDU(31, 0, 0));
        };
        const auto hash = [&] {
            for (uint8_t reg : {1, 2, 3, 10, 11, 12, 13, 17, 31})
                code.insert(code.end(), {DADDU(24, 24, 24), DADDU(24, 24, reg)});
        };
        // From the start.
        prepare();
        load_constant(code, 27, function);
        code.insert(code.end(), {JALR(30, 27), NOP()});
        hash();
        // From the entry, with JR in the second round.
        prepare();
        if (round == 1)
        {
            load_constant(code, 30, kEntryAddr + 4 * static_cast<uint32_t>(code.size() + 4));
            code.insert(code.end(), {JR(9), NOP()});
        }
        else
            code.insert(code.end(), {JALR(30, 9), NOP()});
        hash();
        code.insert(code.end(), {SD(24, 0, 25), ADDIU(25, 25, 8), ADDIU(9, 9, 4), ADDIU(22, 22, -1)});
        code.push_back(BGTZ(22, static_cast<int16_t>(entry_loop - code.size() - 1)));
        code.push_back(NOP());
        code.insert(code.end(), {ADDIU(7, 7, 48), ADDIU(8, 8, -1)});
        code.push_back(BGTZ(8, static_cast<int16_t>(set_loop - code.size() - 1)));
        code.push_back(NOP());
    }
    append_halt(code, kEntryAddr);

    DynarecTestConfig tcfg;
    tcfg.rdram_check_base = output;
    tcfg.rdram_check_words = static_cast<uint32_t>(3 * sets.size() * indices * 2);
    REQUIRE(output + 4 * tcfg.rdram_check_words <= 0x80040000u);
    // Annulled likely branches count differently in compiled code.
    const bool likely = variant != 0;
    tcfg.check_count_vs_interp = !likely;

    const std::vector<ProgramPlacement> programs = {{kEntryAddr, code}, {function, callee}, make_table(false)};
    env.verify_equivalent(programs, tcfg);
    if (!likely) return;

    // Count only depends on the decisions, so compiled code has to count the same with words.
    const std::vector<ProgramPlacement> word_programs = {{kEntryAddr, code}, {function, callee}, make_table(true)};
    env.verify_equivalent(word_programs, tcfg);
    const auto ref = env.run_once(programs, tcfg, ExecEngine::CachedInterp);
    const auto word_ref = env.run_once(word_programs, tcfg, ExecEngine::CachedInterp);
    REQUIRE(ref.count == word_ref.count);
    const auto dyna = env.run_once(programs, tcfg, ExecEngine::Dynarec);
    const auto word_dyna = env.run_once(word_programs, tcfg, ExecEngine::Dynarec);
    CHECK(dyna.count == word_dyna.count);
}

TEST_CASE("x64 dynarec uses all bits of memory addresses and jump targets", "[dynarec][words][random]")
{
    CoreTestEnv env;
    constexpr uint32_t callee_addr = 0x80005000u;
    constexpr uint32_t area = 0x80010000u;
    for (uint32_t seed = 1; seed <= 200; ++seed)
    {
        std::mt19937 rng(seed);
        const auto below = [&](uint32_t limit) { return static_cast<uint32_t>(rng() % limit); };
        const bool unaligned = seed % 3 == 0;
        // $1-$6: data, $8: base or target, $9-$11: parts of them, $20: iterations, $25: log of exceptions
        const auto gpr = [&] { return static_cast<uint8_t>(1 + below(6)); };

        std::vector<uint32_t> code;
        const auto constant = [&](uint8_t rt, uint32_t value) {
            const auto low = static_cast<int16_t>(value);
            code.push_back(LUI(rt, static_cast<uint16_t>((value - static_cast<uint32_t>(low)) >> 16)));
            code.push_back(below(2) ? ADDIU(rt, rt, low) : DADDIU(rt, rt, low));
        };
        // Gets an address into a register, with all kinds of upper halves.
        const auto compute = [&](uint8_t rt, uint32_t value) {
            const uint32_t part = below(2) ? below(0x20000) : static_cast<uint32_t>(rng());
            switch (below(7))
            {
            case 0:
                constant(rt, value);
                break;
            case 1:
                constant(9, value - part);
                constant(10, part);
                code.push_back(ADDU(rt, 9, 10));
                break;
            case 2:
                constant(9, value + part);
                constant(10, part);
                code.push_back(SUBU(rt, 9, 10));
                break;
            case 3:
                // A 64-bit addition leaves something else in the upper half.
                constant(rt, value);
                code.insert(
                    code.end(), {ORI(11, 0, static_cast<uint16_t>(rng())), DSLL32(11, 11, 0), DADDU(rt, rt, 11)});
                break;
            case 4:
                // Zero-extended.
                constant(rt, value);
                code.insert(code.end(), {DSLL32(rt, rt, 0), DSRL32(rt, rt, 0)});
                break;
            case 5:
                constant(rt, value);
                code.insert(code.end(), {DSLL32(rt, rt, 0), DSRL32(rt, rt, 0), ADDU(rt, rt, 0)});
                break;
            default:
                code.insert(code.end(),
                    {LUI(9, static_cast<uint16_t>(value >> 16)), ORI(rt, 9, static_cast<uint16_t>(value & 0xFFFF))});
                break;
            }
        };
        // Loads and stores of every size, with their alignments.
        const auto access = [&](uint8_t base, int16_t offset, uint32_t &size) -> uint32_t {
            const uint8_t reg = gpr();
            const auto fpr = static_cast<uint8_t>(below(8));
            const std::array<std::pair<uint32_t, uint32_t>, 15> ops{
                {{LB(reg, offset, base), 1}, {LBU(reg, offset, base), 1}, {LH(reg, offset, base), 2},
                    {LHU(reg, offset, base), 2}, {LW(reg, offset, base), 4}, {LWU(reg, offset, base), 4},
                    {LD(reg, offset, base), 8}, {SB(reg, offset, base), 1}, {SH(reg, offset, base), 2},
                    {SW(reg, offset, base), 4}, {SD(reg, offset, base), 8}, {LWC1(fpr, offset, base), 4},
                    {SWC1(fpr, offset, base), 4}, {LDC1(fpr, offset, base), 8}, {SDC1(fpr, offset, base), 8}}};
            const auto [op, op_size] = ops[below(ops.size())];
            size = op_size;
            return op;
        };

        code.push_back(ADDIU(20, 0, 3));
        const auto loop = code.size();
        for (int i = 0; i < 12; ++i)
        {
            const auto offset = static_cast<int16_t>(below(2) ? static_cast<int32_t>(below(256)) - 128 : 8 * below(8));
            // The offset has to be known for aligning the address.
            uint32_t size;
            auto state = rng;
            (void)access(8, offset, size);
            const uint32_t misalignment = unaligned && size > 1 && below(4) == 0 ? 1 + below(size - 1) : 0;
            const uint32_t address = area + 128 + size * below(32) + misalignment;
            compute(8, address - static_cast<uint32_t>(static_cast<int32_t>(offset)));
            auto after = rng;
            rng = state;
            code.push_back(access(8, offset, size));
            rng = after;
            // Another access through the same base, before something changes it.
            uint32_t second;
            const uint32_t again = access(8, offset, second);
            if (below(2) && !misalignment && second <= size) code.push_back(again);
            const uint8_t reg = gpr();
            code.push_back(below(2) ? DADDU(reg, reg, 8) : ADDU(reg, gpr(), 8));
            if (below(3) == 0)
            {
                // A jump to a function, or over the next instruction.
                const bool call = below(2);
                const bool link = call || below(2);
                if (call)
                    compute(8, callee_addr + 8 * below(3));
                else
                {
                    // Computing the target takes a variable number of instructions, so compute it twice.
                    const size_t at = code.size();
                    const auto state_before = rng;
                    compute(8, kEntryAddr);
                    const size_t length = code.size() - at;
                    code.resize(at);
                    rng = state_before;
                    compute(8, kEntryAddr + 4 * static_cast<uint32_t>(at + length + 3));
                }
                if (link)
                    code.push_back(JALR(31, 8));
                else
                    code.push_back(JR(8));
                code.push_back(ADDIU(2, 2, 1));
                if (!call) code.push_back(ADDIU(3, 3, 100));
                if (link) code.push_back(DADDU(4, 4, 31));
            }
        }
        code.push_back(BGTZ(20, static_cast<int16_t>(loop - code.size() - 1)));
        code.push_back(ADDIU(20, 20, -1));
        append_halt(code, kEntryAddr);

        const std::vector<uint32_t> callee = {
            ADDIU(5, 5, 1), NOP(), ADDIU(5, 5, 16), NOP(), ADDIU(5, 5, 256), SW(5, 0x200, 12), JR(31), DADDU(6, 6, 31)};
        // Logs what happened and continues behind the instruction.
        const std::vector<uint32_t> handler = {MFC0(27, 8), DADDU(25, 25, 25), DADDU(25, 25, 27), MFC0(27, 13),
            DADDU(25, 25, 27), MFC0(27, 14), ADDIU(27, 27, 4), MTC0(27, 14), kERET, NOP()};

        DynarecTestConfig tcfg;
        tcfg.fast_memory = seed % 4 != 1;
        tcfg.rdram_check_words = 192;
        for (uint8_t reg = 1; reg <= 6; ++reg) tcfg.initial_reg[reg] = random_wide(rng);
        tcfg.initial_reg[12] = static_cast<int32_t>(area);
        tcfg.initial_data = {{area, std::vector<uint32_t>(128)}};
        for (auto &word : tcfg.initial_data[0].words) word = static_cast<uint32_t>(rng());

        CAPTURE(seed);
        env.verify_equivalent({{kEntryAddr, code}, {callee_addr, callee}, {kExceptionVector, handler}}, tcfg);
    }
}

TEST_CASE("x64 dynarec keeps loop registers correct when they stop being words", "[dynarec][words][random]")
{
    CoreTestEnv env;
    for (uint32_t seed = 1; seed <= 400; ++seed)
    {
        std::mt19937 rng(seed);
        const auto below = [&](uint32_t limit) { return static_cast<uint32_t>(rng() % limit); };
        const bool likely = seed % 2 != 0;
        // $1-$5 change between words and other values, $6 collects them, and $20-$21 count the iterations.
        const uint8_t registers = seed % 3 == 0 ? 2 : 5;
        const auto gpr = [&] { return static_cast<uint8_t>(1 + below(registers)); };
        // Mostly works on one register, so that it often changes its kind within an iteration.
        const uint8_t main = gpr();
        const auto dest = [&] { return below(2) ? main : gpr(); };
        const auto change = [&]() -> uint32_t {
            const uint8_t rd = dest();
            const uint8_t rs = below(2) ? rd : gpr();
            const auto sa = static_cast<uint8_t>(below(32));
            const std::array ops{// Stop being words.
                DADDU(rd, rs, gpr()), DADDIU(rd, rs, 0x7FFF), DSLL(rd, rs, sa), DSLL32(rd, rs, sa), DSRL32(rd, rs, 0),
                LD(rd, static_cast<int16_t>(8 * below(8)), 28),
                // Become words.
                ADDU(rd, rs, gpr()), ADDU(rd, rs, 0), SLL(rd, rs, 0), SRA(rd, rs, sa), DSRA32(rd, rs, sa),
                LW(rd, static_cast<int16_t>(4 * below(16)), 28), ADDIU(rd, rs, static_cast<int16_t>(below(5) - 2)),
                // Either.
                OR(rd, rs, gpr()), XOR(rd, rs, gpr()), AND(rd, rs, gpr())};
            return ops[below(ops.size())];
        };
        std::vector<uint32_t> code = {LUI(28, 0x8001)};
        const auto compare = [&] {
            const uint8_t rs = dest();
            const uint8_t rt = below(4) == 0 ? 0 : gpr();
            switch (below(3))
            {
            case 0:
                code.push_back(below(2) ? SLT(7, rs, rt) : SLTU(7, rs, rt));
                code.insert(code.end(), {DADDU(6, 6, 6), DADDU(6, 6, 7)});
                break;
            default: {
                // Skips the change behind the delay slot if taken.
                const std::array ops{
                    BEQ(rs, rt, 2), BNE(rs, rt, 2), BLTZ(rs, 2), BGTZ(rs, 2), BEQL(rs, rt, 2), BNEL(rs, rt, 2)};
                code.push_back(ops[below(likely ? ops.size() : 4)]);
                code.push_back(below(2) ? DADDIU(6, 6, 1) : change());
                code.push_back(DADDU(6, 6, rs));
                break;
            }
            }
        };
        const auto body = [&](uint32_t length) {
            for (uint32_t i = 0; i < length; ++i)
                if (below(3) == 0)
                    compare();
                else
                    code.push_back(change());
        };

        // The registers are words when the loop is entered, apart from the ones that it compares against.
        for (uint8_t reg = 1; reg <= registers; ++reg)
            if (below(3) != 0) code.push_back(below(2) ? ADDU(reg, reg, 0) : SLL(reg, reg, 0));
        code.push_back(ADDIU(20, 0, static_cast<int16_t>(2 + below(4))));
        code.push_back(ADDIU(21, 0, static_cast<int16_t>(below(4))));
        const auto into = code.size();
        code.insert(code.end(), {NOP(), NOP()});
        const auto outer = code.size();
        body(1 + below(4));
        const auto middle = code.size();
        body(1 + below(4));
        code.push_back(ADDIU(21, 0, static_cast<int16_t>(1 + below(3))));
        const auto inner = code.size();
        body(1 + below(3));
        const auto inner_middle = code.size();
        body(1 + below(3));
        code.push_back(BGTZ(21, static_cast<int16_t>(inner - code.size() - 1)));
        code.push_back(ADDIU(21, 21, -1));
        body(below(3));
        compare();
        code.push_back(BGTZ(20, static_cast<int16_t>(outer - code.size() - 1)));
        code.push_back(ADDIU(20, 20, -1));
        // Branches into the middle of one of the loops, depending on $9.
        const size_t targets[] = {middle, inner_middle};
        code[into] = BNE(9, 0, static_cast<int16_t>(targets[seed / 2 % 2] - into - 1));
        for (uint8_t reg = 1; reg <= registers; ++reg)
            code.push_back(SD(reg, static_cast<int16_t>(0x100 + 8 * reg), 28));
        append_halt(code, kEntryAddr);

        DynarecTestConfig tcfg;
        tcfg.check_count_vs_interp = !likely;
        tcfg.rdram_check_words = 96;
        tcfg.initial_data = {{0x80010000u, {}}};
        // Low halves are often equal to the ones of other values.
        const auto value = [&]() -> int64_t {
            if (below(2)) return random_wide(rng);
            return static_cast<int64_t>((static_cast<uint64_t>(below(3)) << 32) | below(3));
        };
        for (int i = 0; i < 8; ++i) push_doubleword(tcfg.initial_data[0].words, value());
        for (uint8_t reg = 1; reg <= registers; ++reg) tcfg.initial_reg[reg] = value();
        for (int entry = 0; entry < 2; ++entry)
        {
            CAPTURE(seed, entry);
            tcfg.initial_reg[9] = entry;
            env.verify_equivalent({{kEntryAddr, code}}, tcfg);
        }
    }
}

TEST_CASE("x64 dynarec checks the registers that words get derived from", "[dynarec][words][branch]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80020000u;
    constexpr uint32_t data = 0x80010000u;
    // $1 and $2 always are words, unless the code gets entered behind the loads.
    const std::vector<std::vector<uint32_t>> derivations = {
        {OR(3, 1, 2)},
        {AND(3, 1, 2)},
        {XOR(3, 1, 2)},
        {NOR(3, 1, 2)},
        {ORI(3, 1, 0x100)},
        {XORI(3, 2, 0x100)},
        {OR(3, 1, 0)},
        {OR(3, 0, 2)},
        {DADDU(3, 1, 0)},
        {DADDU(3, 0, 2)},
        {MTLO(1), MFLO(3)},
        {MTHI(2), MFHI(3)},
        {OR(4, 1, 0), XOR(5, 4, 2), AND(3, 5, 4)},
    };
    for (size_t i = 0; i < derivations.size(); ++i)
    {
        CAPTURE(i);
        std::vector<uint32_t> callee = {LW(1, 0, 25), LW(2, 4, 25)};
        callee.insert(callee.end(), derivations[i].begin(), derivations[i].end());
        // Comparing with the result of a 32-bit instruction makes this rely on words.
        callee.insert(callee.end(), {ADDU(6, 7, 8), SLT(10, 3, 6), SLTU(11, 6, 3), XOR(12, 3, 6), JR(31), NOP()});
        const auto entries = static_cast<uint32_t>(callee.size() - 2);

        std::vector<uint32_t> code;
        load_constant(code, 25, data);
        load_constant(code, 24, 0x80030000u);
        for (int round = 0; round < 2; ++round)
        {
            for (uint32_t entry = 0; entry < entries; ++entry)
            {
                for (const uint8_t reg : {1, 2, 3, 4, 5, 6, 7, 8})
                    code.push_back(LD(reg, static_cast<int16_t>(8 * reg), 25));
                code.insert(code.end(), {MTLO(3), MTHI(4)});
                load_constant(code, 27, function + entry * 4);
                code.insert(code.end(), {JALR(31, 27), NOP()});
                for (const uint8_t reg : {3, 6, 10, 11, 12})
                    code.insert(code.end(), {SD(reg, 0, 24), ADDIU(24, 24, 8)});
            }
        }
        append_halt(code, kEntryAddr);

        ProgramPlacement values{data, {5, 0x80000001u}};
        for (const uint64_t value : {uint64_t{0x100000002}, uint64_t{0xFFFFFFFE00000003}, uint64_t{0x80000000},
                 uint64_t{0x7FFFFFFF00000001}, uint64_t{0x200000000}, uint64_t{0x3FFFFFFFF}, uint64_t{1}, uint64_t{2}})
            push_doubleword(values.words, static_cast<int64_t>(value));
        DynarecTestConfig tcfg;
        tcfg.rdram_check_base = 0x80030000u;
        tcfg.rdram_check_words = 2 * entries * 5 * 2;
        env.verify_equivalent({{kEntryAddr, code}, {function, callee}, values}, tcfg);
    }
}

TEST_CASE("x64 dynarec reports exceptions in delay slots of branches that rely on words", "[dynarec][words][branch]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80002000u;
    constexpr uint32_t vector = 0x80000180u;
    const uint32_t slot = GENERATE(as<uint32_t>{}, ADD(10, 18, 19), LW(10, 0, 18));
    const uint32_t branch = GENERATE(as<uint32_t>{}, BNE(1, 2, 4), BNEL(1, 2, 4));
    CAPTURE(slot, branch);

    const std::vector<uint32_t> callee = {
        ADDU(1, 4, 0), ADDU(2, 5, 0), branch, slot, ADDIU(12, 12, 1), NOP(), NOP(), ADDIU(13, 13, 1), JR(31), NOP()};
    std::vector<uint32_t> code = {LUI(16, 0x8001), LUI(18, 0x8001)};
    load_constant(code, 27, function);
    // Compiles everything first, without raising an exception.
    code.insert(code.end(), {JALR(31, 27), ADDU(19, 0, 0), JALR(31, 27), NOP()});
    // Only differ in their upper halves.
    code.insert(code.end(), {LUI(18, 0x8001), ORI(18, 18, 1), ADDU(19, 18, 0), DADDU(1, 21, 0), DADDU(2, 22, 0)});
    code.insert(code.end(), {ADDIU(27, 27, 8), JR(27), NOP()});
    append_halt(code, kEntryAddr);
    std::vector<uint32_t> handler = {MFC0(20, 13), MFC0(21, 14), SW(20, 0, 16), SW(21, 4, 16)};
    append_halt(handler, vector);

    DynarecTestConfig tcfg;
    tcfg.initial_reg[5] = 1;
    tcfg.initial_reg[21] = 0x100000001;
    tcfg.initial_reg[22] = 1;
    tcfg.rdram_check_words = 8;
    const std::vector<ProgramPlacement> programs = {{kEntryAddr, code}, {function, callee}, {vector, handler}};
    env.verify_equivalent(programs, tcfg);
    const auto dyna = env.run_once(programs, tcfg, ExecEngine::Dynarec);
    CHECK((dyna.rdram_slice[0] & 0x80000000u) != 0);
    CHECK(dyna.rdram_slice[1] == function + 4 * 2);
    CHECK(Core::R4300::g_state.delay_slot == 0);
}

TEST_CASE("x64 dynarec tells constant words from other constants", "[dynarec][words][optimizer]")
{
    CoreTestEnv env;
    for (const bool is_word : {false, true})
    {
        CAPTURE(is_word);
        std::vector<uint32_t> code = {LUI(25, 0x8001), ORI(1, 0, 5), is_word ? DSLL(2, 1, 4) : DSLL32(2, 1, 0),
            is_word ? DSRL(3, 1, 1) : DSRL(3, 2, 1), ADDU(6, 7, 8), SLT(10, 6, 2), SLTU(11, 2, 6), XOR(12, 6, 3),
            BNE(6, 2, 2), NOP(), ADDIU(13, 0, 1)};
        for (const uint8_t reg : {2, 3, 6, 10, 11, 12, 13}) code.push_back(SD(reg, static_cast<int16_t>(8 * reg), 25));
        append_halt(code, kEntryAddr);
        DynarecTestConfig tcfg;
        tcfg.initial_reg[7] = 3;
        tcfg.initial_reg[8] = 4;
        tcfg.rdram_check_words = 32;
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }
}

TEST_CASE("x64 dynarec checks registers when a loop loses its words one by one", "[dynarec][words][loop]")
{
    CoreTestEnv env;
    const int count = GENERATE(range(1, 10));
    CAPTURE(count);
    const auto reg = [](int i) { return static_cast<uint8_t>(1 + i); };

    // Every iteration moves the values along, so whether a register always holds a word depends on the next one. That's
    // more than the allocator keeps looking for, so the end of the loop has to check the registers.
    std::vector<uint32_t> code;
    load_constant(code, 20, 0x80000000u - 20 - static_cast<uint32_t>(count));
    for (int i = 0; i <= count; ++i) code.push_back(LUI(reg(i), 0x8000));
    const auto loop = code.size();
    for (int i = 0; i < count; ++i) code.push_back(OR(reg(i), reg(i + 1), 0));
    // The first subtraction already leaves the range of words.
    code.insert(code.end(), {DADDIU(reg(count), reg(count), -1), ADDIU(20, 20, 1)});
    // At some point, only the upper halves are different.
    code.insert(code.end(), {BEQ(reg(0), 20, 3), NOP()});
    code.push_back(BGTZ(20, static_cast<int16_t>(loop - code.size() - 1)));
    code.insert(code.end(), {NOP(), LUI(25, 0x8001), SD(20, 0, 25)});
    append_halt(code, kEntryAddr);

    DynarecTestConfig tcfg;
    tcfg.rdram_check_words = 2;
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    const auto dyna = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::Dynarec);
    CHECK(dyna.rdram_slice[1] == 0x80000000u);
}

TEST_CASE("x64 dynarec keeps words across function calls, exceptions and invalidation", "[dynarec][words][random]")
{
    CoreTestEnv env;
    constexpr std::array<uint32_t, 2> functions{0x80004000u, 0x80005000u};
    for (uint32_t seed = 1; seed <= 300; ++seed)
    {
        std::mt19937 rng(seed);
        const auto below = [&](uint32_t limit) { return static_cast<uint32_t>(rng() % limit); };
        // The cached interpreter doesn't notice changes to the code that it's running.
        const bool patches = seed % 2 != 0;
        const bool interrupts = seed % 4 < 2;
        // $1-$8: data, $20: iterations, $25: log of exceptions, $28: data address, $29: new code
        const auto gpr = [&] { return static_cast<uint8_t>(1 + below(8)); };
        const auto word_op = [&]() -> uint32_t {
            const uint8_t rd = gpr(), rs = below(2) ? rd : gpr(), rt = gpr();
            const std::array ops{ADDU(rd, rs, rt), SUBU(rd, rs, rt), ADDIU(rd, rs, static_cast<int16_t>(rng())),
                SLL(rd, rs, static_cast<uint8_t>(below(32))), SRA(rd, rs, static_cast<uint8_t>(below(32))),
                ADDU(rd, rs, 0), LUI(rd, static_cast<uint16_t>(rng())),
                LW(rd, static_cast<int16_t>(4 * below(16)), 28)};
            return ops[below(ops.size())];
        };
        const auto other_op = [&]() -> uint32_t {
            const uint8_t rd = gpr(), rs = below(2) ? rd : gpr(), rt = gpr();
            const std::array ops{SLT(rd, rs, rt), SLTU(rd, rs, rt), XOR(rd, rs, rt), OR(rd, rs, rt), AND(rd, rs, rt),
                NOR(rd, rs, rt), DADDU(rd, rs, rt), DSLL32(rd, rs, 0), SD(rs, static_cast<int16_t>(8 * below(8)), 28),
                LD(rd, static_cast<int16_t>(8 * below(8)), 28)};
            return ops[below(ops.size())];
        };
        // Instructions that compiled code leaves to the interpreter.
        const auto interpreted = [&]() -> uint32_t {
            const uint8_t rs = gpr(), rt = gpr();
            const auto offset = static_cast<int16_t>(below(56));
            const std::array ops{mips_r(0, rs, rt, 0, 0, 0x1C), mips_r(0, rs, rt, 0, 0, 0x1E), MFLO(rt), MFHI(rt),
                mips_r(0, rs, rt, 0, 0, 0x30), mips_r(0, rs, rt, 0, 0, 0x32), mips_r(0, rs, rt, 0, 0, 0x34),
                mips_r(0, rs, rt, 0, 0, 0x36), mips_i(1, rs, 0x0A, 0), mips_i(0x22, 28, rt, offset),
                mips_i(0x26, 28, rt, offset), mips_i(0x1A, 28, rt, offset), mips_i(0x1B, 28, rt, offset),
                mips_i(0x2A, 28, rt, offset), mips_i(0x2E, 28, rt, offset), mips_i(0x2C, 28, rt, offset),
                mips_r(0, 0, 0, 0, 0, 0x0C)};
            return ops[below(ops.size())];
        };

        std::vector<uint32_t> code = {LUI(28, 0x8001)};
        if (interrupts) code.insert(code.end(), {LUI(27, 0x3400), ORI(27, 27, 0x8001), MTC0(27, 12), ADDU(27, 0, 0)});
        code.push_back(ADDIU(20, 0, 4));
        const auto loop = code.size();
        const auto patch = [&](uint32_t address) {
            const uint32_t instruction = below(2) ? word_op() : DADDU(gpr(), gpr(), gpr());
            load_constant(code, 29, instruction);
            load_constant(code, 27, address);
            code.insert(code.end(), {SW(29, 0, 27), ADDU(27, 0, 0)});
        };
        for (int i = 0; i < 30; ++i)
        {
            switch (below(12))
            {
            case 0:
                code.push_back(JAL_OP(functions[below(2)]));
                code.push_back(word_op());
                break;
            case 1:
                code.push_back(interpreted());
                break;
            case 2: {
                const uint8_t rs = gpr(), rt = below(4) == 0 ? 0 : gpr();
                const std::array ops{BEQ(rs, rt, 2), BNE(rs, rt, 2), BLTZ(rs, 2), BGTZ(rs, 2)};
                code.insert(code.end(), {ops[below(ops.size())], word_op(), other_op()});
                break;
            }
            case 3:
                if (patches)
                {
                    // Changes the instruction behind the next jump, or one of a function. Like the cached interpreter,
                    // compiled code doesn't see changes behind a conditional branch of the same page.
                    if (below(3) == 0)
                        patch(functions[below(2)] + 4 * below(3));
                    else
                    {
                        const auto at = static_cast<uint32_t>(code.size());
                        patch(kEntryAddr + 4 * (at + 8));
                        code.insert(code.end(), {J_OP(kEntryAddr + 4 * (at + 8)), NOP(), word_op()});
                    }
                }
                break;
            case 4:
                if (interrupts)
                    code.insert(code.end(), {MFC0(27, 9), ADDIU(27, 27, static_cast<int16_t>(1 + below(30))),
                                                MTC0(27, 11), ADDU(27, 0, 0)});
                break;
            case 5:
            case 6:
                code.push_back(other_op());
                break;
            default:
                code.push_back(word_op());
                break;
            }
        }
        code.push_back(BGTZ(20, static_cast<int16_t>(loop - code.size() - 1)));
        code.push_back(ADDIU(20, 20, -1));
        for (uint8_t reg = 1; reg <= 8; ++reg) code.push_back(SD(reg, static_cast<int16_t>(0x100 + 8 * reg), 28));
        code.push_back(SD(25, 0x100, 28));
        append_halt(code, kEntryAddr);
        REQUIRE(code.size() < 0x400);

        std::vector<ProgramPlacement> programs = {{kEntryAddr, code}};
        for (const auto function : functions)
            programs.push_back({function,
                {word_op(), other_op(), word_op(), BNE(gpr(), gpr(), 2), word_op(), other_op(), JR(31), word_op()}});
        // Interrupts get acknowledged, and exceptions of instructions get skipped. Count differs between the
        // interpreters, so it doesn't stay in a register.
        programs.push_back(
            {kExceptionVector, {MFC0(27, 13), ANDI(27, 27, 0x7C), DADDU(25, 25, 27), BNE(27, 0, 6), NOP(), MFC0(27, 9),
                                   ADDIU(27, 27, 0x4000), MTC0(27, 11), BEQ(0, 0, 4), NOP(), MFC0(27, 14),
                                   ADDIU(27, 27, 4), MTC0(27, 14), ADDU(27, 0, 0), kERET, NOP()}});

        DynarecTestConfig tcfg;
        tcfg.rdram_check_words = 96;
        for (uint8_t reg = 1; reg <= 8; ++reg) tcfg.initial_reg[reg] = random_wide(rng);
        tcfg.initial_data = {{0x80010000u, {}}};
        for (int i = 0; i < 8; ++i) push_doubleword(tcfg.initial_data[0].words, random_wide(rng));

        CAPTURE(seed);
        if (patches)
        {
            const auto ref = env.run_once(programs, tcfg, ExecEngine::PureInterp);
            const auto dyna = env.run_once(programs, tcfg, ExecEngine::Dynarec);
            CoreTestEnv::check_snapshots(dyna, ref, false);
        }
        else
            env.verify_equivalent(programs, tcfg);
    }
}

namespace
{
constexpr uint32_t LWL(uint8_t rt, int16_t offset, uint8_t base)
{
    return mips_i(0x22, base, rt, static_cast<uint16_t>(offset));
}
constexpr uint32_t LWR(uint8_t rt, int16_t offset, uint8_t base)
{
    return mips_i(0x26, base, rt, static_cast<uint16_t>(offset));
}
constexpr uint32_t SWL(uint8_t rt, int16_t offset, uint8_t base)
{
    return mips_i(0x2A, base, rt, static_cast<uint16_t>(offset));
}
constexpr uint32_t SWR(uint8_t rt, int16_t offset, uint8_t base)
{
    return mips_i(0x2E, base, rt, static_cast<uint16_t>(offset));
}
constexpr uint32_t DMULT(uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, 0, 0, 0x1C);
}
constexpr uint32_t DDIV(uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, 0, 0, 0x1E);
}
constexpr uint32_t DDIVU(uint8_t rs, uint8_t rt)
{
    return mips_r(0, rs, rt, 0, 0, 0x1F);
}
} // namespace

TEST_CASE("x64 dynarec loads and stores unaligned words", "[dynarec][unaligned]")
{
    CoreTestEnv env;
    // Cached and uncached RDRAM, its end, and SP DMEM, which always takes the slow path.
    const uint32_t memory = GENERATE(0x80010000u, 0xA0010000u, 0x807FFFF0u, 0xA4000100u);
    const bool fast_memory = GENERATE(true, false);
    CAPTURE(memory, fast_memory);

    std::vector<uint32_t> code;
    load_constant(code, 16, memory);
    load_constant(code, 25, 0x80020000u);
    uint32_t results = 0;
    const auto store_result = [&](uint8_t reg) {
        code.insert(code.end(), {SD(reg, 0, 25), ADDIU(25, 25, 8)});
        ++results;
    };
    for (int16_t i = 0; i < 4; ++i) code.push_back(SW(static_cast<uint8_t>(20 + i), static_cast<int16_t>(4 * i), 16));
    for (int16_t offset = 0; offset < 4; ++offset)
    {
        // Contain a word, something that isn't one, and a zero-extended one.
        for (const uint8_t reg : {4, 5, 6})
        {
            for (const auto op : {LWL, LWR})
            {
                code.insert(code.end(), {DADDU(8, reg, 0), op(8, static_cast<int16_t>(4 + offset), 16)});
                store_result(8);
                // Relies on whether the result is a word.
                code.insert(code.end(),
                    {ADDU(9, reg, 0), op(9, static_cast<int16_t>(4 + offset), 16), SLT(10, 9, 7), DADDU(11, 9, 9)});
                store_result(10);
                store_result(11);
            }
            for (const auto op : {SWL, SWR})
            {
                code.insert(code.end(), {op(reg, static_cast<int16_t>(8 + offset), 16), LW(8, 8, 16)});
                store_result(8);
            }
        }
        // The base is the target, and nothing gets loaded.
        code.insert(code.end(), {ADDIU(8, 16, offset), LWL(8, 4, 8)});
        store_result(8);
        code.insert(code.end(), {ADDIU(8, 16, offset), LWR(8, 4, 8), LWL(0, offset, 16), LWR(0, offset, 16)});
        store_result(8);
        code.insert(code.end(), {SWL(0, static_cast<int16_t>(8 + offset), 16), LW(8, 8, 16)});
        store_result(8);
        // The usual pair for a whole word.
        code.insert(code.end(), {LWL(8, offset, 16), LWR(8, static_cast<int16_t>(offset + 3), 16),
                                    SWL(8, static_cast<int16_t>(4 + offset), 16),
                                    SWR(8, static_cast<int16_t>(7 + offset), 16), LD(9, 0, 16), LD(10, 8, 16)});
        for (const uint8_t reg : {8, 9, 10}) store_result(reg);
    }
    append_halt(code, kEntryAddr);

    DynarecTestConfig tcfg;
    tcfg.fast_memory = fast_memory;
    tcfg.initial_reg[4] = -0x12345678;
    tcfg.initial_reg[5] = 0x123456789ABCDEF0;
    tcfg.initial_reg[6] = 0xFEDCBA98;
    tcfg.initial_reg[7] = 5;
    tcfg.initial_reg[20] = 0x00112233;
    tcfg.initial_reg[21] = static_cast<int32_t>(0x84556677);
    tcfg.initial_reg[22] = static_cast<int32_t>(0x8899AABB);
    tcfg.initial_reg[23] = 0x7CDDEEFF;
    tcfg.rdram_check_base = 0x80020000u;
    tcfg.rdram_check_words = 2 * results;
    // The pure interpreter doesn't clear the rest of the word when storing a byte there.
    tcfg.check_pure_interp = memory != 0xA4000100u;
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("x64 dynarec runs random unaligned accesses and 64-bit divisions", "[dynarec][unaligned][random]")
{
    CoreTestEnv env;
    constexpr uint32_t area = 0x80010000u;
    for (uint32_t seed = 1; seed <= 300; ++seed)
    {
        CAPTURE(seed);
        std::mt19937 rng(seed);
        const auto below = [&](uint32_t limit) { return static_cast<uint32_t>(rng() % limit); };
        // The more registers there are, the more of them don't fit into host registers.
        const uint32_t count = seed % 2 ? 6 : 18;
        const auto reg = [&] { return static_cast<uint8_t>(below(count + 1)); };
        const auto target = [&] { return static_cast<uint8_t>(1 + below(count)); };
        const auto offset = [&] { return static_cast<int16_t>(static_cast<int32_t>(below(128)) - 64); };
        constexpr uint8_t base = 21;

        const auto instruction = [&]() -> uint32_t {
            switch (below(18))
            {
            case 0:
            case 1:
                return LWL(reg(), offset(), base);
            case 2:
            case 3:
                return LWR(reg(), offset(), base);
            case 4:
            case 5:
                return SWL(reg(), offset(), base);
            case 6:
            case 7:
                return SWR(reg(), offset(), base);
            case 8:
                return DMULT(reg(), reg());
            case 9:
                return DDIV(reg(), reg());
            case 10:
                return DDIVU(reg(), reg());
            case 11:
                return MFLO(target());
            case 12:
                return MFHI(target());
            case 13:
                return ADDU(target(), reg(), reg());
            case 14:
                return DADDU(target(), reg(), reg());
            case 15:
                return SLT(target(), reg(), reg());
            case 16:
                return LD(target(), static_cast<int16_t>(offset() & ~7), base);
            default:
                return DSLL32(target(), reg(), 0);
            }
        };
        std::vector<uint32_t> code;
        load_constant(code, base, area + 64 + below(4));
        // Doublewords need an aligned base.
        code.push_back(ADDIU(20, 0, 3));
        const auto loop = code.size();
        for (int i = 0; i < 60; ++i)
        {
            const auto word = instruction();
            if (word >> 26 == 0x37)
                code.insert(code.end(), {ORI(22, base, 7), XORI(22, 22, 7), (word & ~(31u << 21)) | (22u << 21)});
            else if (below(8) == 0)
                // Something else depends on the instruction in the delay slot, or it gets skipped.
                code.insert(
                    code.end(), {below(2) ? BNE(reg(), reg(), 2) : BEQL(reg(), reg(), 2), word, ADDIU(23, 23, 1)});
            else
                code.push_back(word);
        }
        code.push_back(ADDIU(20, 20, -1));
        code.push_back(BGTZ(20, static_cast<int16_t>(loop - code.size() - 1)));
        code.push_back(NOP());
        append_halt(code, kEntryAddr);

        DynarecTestConfig tcfg;
        tcfg.fast_memory = seed % 4 != 1;
        // Annulled likely branches count differently in compiled code.
        tcfg.check_count_vs_interp = false;
        for (uint8_t r = 1; r <= count; ++r)
        {
            constexpr std::array<int64_t, 6> special{0, -1, INT64_MIN, 1, INT32_MIN, 0xFFFFFFFF};
            tcfg.initial_reg[r] = below(2) ? special[below(special.size())] : random_wide(rng);
        }
        tcfg.initial_data = {{area, std::vector<uint32_t>(64)}};
        for (auto &word : tcfg.initial_data[0].words) word = static_cast<uint32_t>(rng());
        tcfg.rdram_check_words = 64;
        env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    }
}

TEST_CASE("x64 dynarec divides and multiplies doublewords like the interpreter", "[dynarec][unaligned]")
{
    CoreTestEnv env;
    constexpr std::array<int64_t, 9> values{0, 1, -1, INT64_MIN, INT64_MAX, 7, -7, 0x100000000, -0x123456789ABCDEF};
    std::vector<uint32_t> code;
    load_constant(code, 25, 0x80020000u);
    for (uint8_t rs = 0; rs < values.size(); ++rs)
    {
        for (uint8_t rt = 0; rt < values.size(); ++rt)
        {
            for (const auto op : {DMULT, DDIV, DDIVU})
                code.insert(
                    code.end(), {op(rs, rt), MFLO(10), MFHI(11), SD(10, 0, 25), SD(11, 8, 25), ADDIU(25, 25, 16)});
        }
    }
    append_halt(code, kEntryAddr);
    DynarecTestConfig tcfg;
    for (size_t i = 0; i < values.size(); ++i) tcfg.initial_reg[i] = values[i];
    tcfg.rdram_check_base = 0x80020000u;
    tcfg.rdram_check_words = static_cast<uint32_t>(values.size() * values.size() * 3 * 4);
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("x64 dynarec raises TLB exceptions for unaligned accesses", "[dynarec][unaligned]")
{
    CoreTestEnv env;
    const uint32_t access = GENERATE(as<uint32_t>{}, LWL(8, 1, 17), LWR(8, 2, 17), SWL(9, 1, 17), SWR(9, 2, 17));
    const bool in_delay_slot = GENERATE(false, true);
    CAPTURE(access, in_delay_slot);
    // Isn't mapped.
    std::vector<uint32_t> code = {LUI(17, 0x0123), LUI(16, 0x8001), ADDU(10, 9, 9)};
    if (in_delay_slot) code.push_back(BEQ(0, 0, 2));
    code.insert(code.end(), {access, ADDIU(12, 12, 1), DADDU(10, 10, 8), SD(8, 0, 16), SD(10, 8, 16)});
    append_halt(code, kEntryAddr);
    // Logs the exception and its state, and leaves.
    std::vector<uint32_t> handler = {LUI(16, 0x8001), SD(8, 16, 16), SD(9, 24, 16), SD(10, 32, 16), MFC0(20, 13),
        MFC0(21, 14), MFC0(22, 8), SW(20, 40, 16), SW(21, 44, 16), SW(22, 48, 16)};
    append_halt(handler, 0x80000000u);

    DynarecTestConfig tcfg;
    tcfg.initial_reg[8] = 0x123456789ABCDEF0;
    tcfg.initial_reg[9] = 0x76543210;
    tcfg.rdram_check_words = 32;
    // COMPAT: The dynarec doesn't count the instructions in front of a TLB exception.
    tcfg.check_count_vs_interp = false;
    const std::vector<ProgramPlacement> programs = {
        {kEntryAddr, code}, {0x80000000u, handler}, {kExceptionVector, handler}};
    env.verify_equivalent(programs, tcfg);
    const auto dyna = env.run_once(programs, tcfg, ExecEngine::Dynarec);
    // The exception has happened.
    CHECK(dyna.rdram_slice[11] == kEntryAddr + 4 * 3);
}

TEST_CASE("x64 dynarec notices unaligned stores into code", "[dynarec][unaligned][smc]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80002000u;
    const auto store = GENERATE(SWL, SWR);
    const int16_t offset = GENERATE(0, 1, 2, 3);
    const uint32_t alias = GENERATE(0u, 0x20000000u);
    const bool fast_memory = GENERATE(true, false);
    CAPTURE(offset, alias, fast_memory);
    // Compiles the function first, and replaces some bytes of its second instruction then. It stays an ADDIU.
    std::vector<uint32_t> code;
    load_constant(code, 17, (function | alias) + 4);
    load_constant(code, 9, 0x24242424u);
    code.insert(code.end(), {JAL_OP(function), NOP(), JAL_OP(function), NOP()});
    code.insert(code.end(), {store(9, offset, 17), JAL_OP(function), NOP(), JAL_OP(function), NOP()});
    append_halt(code, kEntryAddr);
    const std::vector<uint32_t> callee = {ADDIU(8, 8, 1), ADDIU(12, 12, 0x0202), JR(31), NOP()};
    DynarecTestConfig tcfg;
    tcfg.fast_memory = fast_memory;
    env.verify_equivalent({{kEntryAddr, code}, {function, callee}}, tcfg);
}

namespace
{
using MemoryHandler = void (*)();
int32_t g_mapped_calls;

// Counts the accesses to a mapped page that compiled code doesn't do itself.
template <auto Table, size_t Index> void count_mapped_calls()
{
    static MemoryHandler original;
    auto &entry = (Core::R4300::g_state.*Table)[Index];
    original = entry;
    entry = [] {
        ++g_mapped_calls;
        original();
    };
}

template <size_t Index> void count_all_mapped_calls()
{
    using State = std::remove_cvref_t<decltype(Core::R4300::g_state)>;
    count_mapped_calls<&State::readmem, Index>();
    count_mapped_calls<&State::readmemb, Index>();
    count_mapped_calls<&State::readmemh, Index>();
    count_mapped_calls<&State::readmemd, Index>();
    count_mapped_calls<&State::writemem, Index>();
    count_mapped_calls<&State::writememb, Index>();
    count_mapped_calls<&State::writememh, Index>();
    count_mapped_calls<&State::writememd, Index>();
}

// Runs a function that accesses the page at 0x00400000 through $s0 often enough to have been compiled.
std::vector<uint32_t> make_mapped_loop(const std::vector<uint32_t> &accesses)
{
    std::vector<uint32_t> code = {LUI(16, 0x0040), ADDIU(20, 0, 20)};
    code.insert(code.end(), accesses.begin(), accesses.end());
    // Longer loops check the accesses that share a base together.
    const size_t padding = accesses.size() > 1 ? 20 : 0;
    code.insert(code.end(), padding, NOP());
    const auto length = static_cast<int16_t>(accesses.size() + padding);
    code.insert(code.end(), {ADDIU(20, 20, -1), BGTZ(20, static_cast<int16_t>(-length - 2)), ADDIU(9, 9, 0x101)});
    append_halt(code, kEntryAddr);
    return code;
}
} // namespace

TEST_CASE("x64 dynarec accesses mapped memory directly", "[dynarec][mapped]")
{
    CoreTestEnv env;
    const auto accesses = GENERATE(as<std::vector<uint32_t>>{}, std::vector{LB(8, 3, 16)}, std::vector{LBU(8, 2, 16)},
        std::vector{LH(8, 6, 16)}, std::vector{LHU(8, 4, 16)}, std::vector{LW(8, 8, 16)}, std::vector{LWU(8, 8, 16)},
        std::vector{LD(8, 16, 16)}, std::vector{SB(9, 1, 16)}, std::vector{SH(9, 2, 16)}, std::vector{SW(9, 12, 16)},
        std::vector{SD(9, 24, 16)}, std::vector{LWC1(2, 4, 16)}, std::vector{LDC1(4, 8, 16)},
        std::vector{SWC1(2, 4, 16)}, std::vector{SDC1(4, 8, 16)}, std::vector{LWL(8, 1, 16)},
        std::vector{LWR(8, 2, 16)}, std::vector{SWL(9, 1, 16)}, std::vector{SWR(9, 2, 16)},
        // These only get checked once.
        std::vector{LW(8, 8, 16), LB(10, 3, 16), SW(9, 12, 16), LHU(11, 0xFFC, 16)},
        std::vector{SW(9, 0, 16), SB(9, 7, 16), SH(9, 0xFFE, 16)});
    CAPTURE(accesses[0], accesses.size());

    // Loads don't care whether the page is writable.
    const bool has_stores = std::ranges::any_of(accesses, [](uint32_t word) {
        const auto opcode = word >> 26;
        return opcode >= 0x28 && opcode != 0x31 && opcode != 0x35;
    });
    const bool writable = has_stores || GENERATE(true, false);
    CAPTURE(writable);

    DynarecTestConfig tcfg;
    tcfg.initial_data = {{0x80010000u, {0x81828384, 0x95969798, 0x7FEEDDCC, 0x80112233, 0xCAFEBABE, 5, 6, 7}},
        {0x80010FF8u, {0x12345678, 0x89ABCDEF}}};
    tcfg.rdram_check_words = 0x400;
    tcfg.initial_reg[8] = 0x123456789ABCDEF0;
    tcfg.initial_reg[9] = 0x7FFFFFF012345678;
    tcfg.prepare = [writable] {
        Core::TLB::map_tlb_pages(0x00400000, 0x00400FFF, 0x00010000, writable);
        count_all_mapped_calls<0x40>();
        g_mapped_calls = 0;
    };
    const std::vector<ProgramPlacement> programs = {{kEntryAddr, make_mapped_loop(accesses)}};
    env.verify_equivalent(programs, tcfg);
    env.run_once(programs, tcfg, ExecEngine::Dynarec);
    // The first iteration can get interpreted.
    CHECK(g_mapped_calls <= static_cast<int32_t>(accesses.size()));
}

TEST_CASE("x64 dynarec lets handlers access everything that isn't mapped to RDRAM", "[dynarec][mapped]")
{
    CoreTestEnv env;
    // DMEM, memory behind RDRAM, and the last page of RDRAM.
    const uint32_t physical = GENERATE(0x04000000u, 0x00800000u, 0x007FF000u);
    const uint32_t shift = GENERATE(0u, 0xFFCu);
    CAPTURE(physical, shift);
    const auto offset = static_cast<int16_t>(shift & 0xFFC);
    std::vector<uint32_t> code = {LUI(16, 0x0040), ADDIU(20, 0, 6), SW(9, offset, 16), LW(8, offset, 16),
        ADDU(10, 10, 8), SH(9, offset, 16), LHU(11, offset, 16), ADDU(10, 10, 11), ADDIU(20, 20, -1), BGTZ(20, -8),
        ADDIU(9, 9, 0x101)};
    append_halt(code, kEntryAddr);
    DynarecTestConfig tcfg;
    tcfg.initial_reg[9] = 0x12345678;
    // The pure interpreter doesn't clear the rest of the word when storing a halfword to DMEM.
    tcfg.check_pure_interp = physical != 0x04000000u;
    tcfg.rdram_check_base = 0x807FF000u;
    tcfg.rdram_check_words = 0x400;
    tcfg.prepare = [=] {
        std::fill_n(Core::R4300::g_state.rdram + 0x7FF000 / 4, 0x400, 0x11111111u);
        Core::TLB::map_tlb_pages(0x00400000, 0x00400FFF, physical, true);
    };
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
}

TEST_CASE("x64 dynarec keeps GoldenEye's fixed mapping", "[dynarec][mapped]")
{
    CoreTestEnv env;
    auto &rom_state = Core::R4300::g_state.rom;
    struct RestoreROM
    {
        decltype(Core::R4300::g_state.rom.data) data = Core::R4300::g_state.rom.data;
        size_t size = Core::R4300::g_state.rom.size;
        uint32_t crc = Core::R4300::g_state.rom.header.CRC1;
        ~RestoreROM()
        {
            Core::R4300::g_state.rom.data = data;
            Core::R4300::g_state.rom.size = size;
            Core::R4300::g_state.rom.header.CRC1 = crc;
        }
    } restore;
    std::vector<uint32_t> rom(0x40000 / 4);
    for (uint32_t i = 0; i < rom.size(); ++i) rom[i] = 0xAB000000u | i;
    rom_state.data = reinterpret_cast<decltype(rom_state.data)>(rom.data());
    rom_state.size = rom.size() * 4;
    const bool goldeneye = GENERATE(true, false);
    rom_state.header.CRC1 = goldeneye ? std::byteswap(0xDCBC50D1u) : 0;

    // One access on its own, one that's checked together with others, and one right in front of the mapping.
    std::vector<uint32_t> code = {LUI(16, 0x7F00), ADDIU(20, 0, 6), LW(8, 0, 16), ADDU(10, 10, 8), LW(11, 16, 16),
        LW(12, 20, 16), ADDU(10, 10, 12), LW(13, -4, 16), ADDU(10, 10, 13), ADDIU(20, 20, -1), BGTZ(20, -9), NOP()};
    append_halt(code, kEntryAddr);
    DynarecTestConfig tcfg;
    tcfg.prepare = [] {
        Core::TLB::map_tlb_pages(0x7EFFF000, 0x7F000FFF, 0x00010000, true);
        for (uint32_t i = 0; i < 0x800; ++i) Core::R4300::g_state.rdram[0x10000 / 4 + i] = 0xCD000000u | i;
    };
    env.verify_equivalent({{kEntryAddr, code}}, tcfg);
    const auto dyna = env.run_once({{kEntryAddr, code}}, tcfg, ExecEngine::Dynarec);
    CHECK((dyna.reg[8] & 0xFF000000) == (goldeneye ? 0xAB000000 : 0xCD000000));
    CHECK((dyna.reg[12] & 0xFF000000) == (goldeneye ? 0xAB000000 : 0xCD000000));
    CHECK((dyna.reg[13] & 0xFF000000) == 0xCD000000);
}

TEST_CASE("x64 dynarec runs random accesses to mapped memory", "[dynarec][mapped][random]")
{
    constexpr auto MTC0 = [](uint8_t rt, uint8_t rd) { return mips_r(16, 4, rt, rd, 0, 0); };
    constexpr uint32_t TLBWI = 0x42000002;
    constexpr uint32_t ERET = 0x42000018;
    CoreTestEnv env;
    const auto first_seed = GENERATE(range(0u, 300u, 50u));
    for (uint32_t seed = first_seed; seed < first_seed + 50; ++seed)
    {
        CAPTURE(seed);
        std::mt19937 rng(seed);
        const auto pick = [&](uint32_t count) { return static_cast<uint32_t>(rng() % count); };
        // $at to $t0
        const auto reg = [&] { return static_cast<uint8_t>(1 + pick(8)); };
        const auto fpr = [&] { return static_cast<uint8_t>(pick(4) * 2); };
        constexpr uint8_t first_base = 16;
        constexpr uint32_t base_count = 4;
        constexpr uint8_t scratch = 24;
        constexpr uint8_t log = 25;
        constexpr uint8_t kernel = 27;

        constexpr std::array<uint32_t, 4> regions{0x00400000, 0x10000000, 0xC0000000, 0x7FFFC000};
        // Each of them has two pages next to each other, which can be mapped to anything or not at all.
        const auto write_entry = [&](std::vector<uint32_t> &code, uint32_t index) {
            const auto entry_lo = [&]() -> uint32_t {
                constexpr std::array<uint32_t, 8> pages{0x20, 0x21, 0x22, 0x23, 0x24, 0x20, 0x4000, 0x800};
                const uint32_t flags = pick(8) == 0 ? 0 : pick(4) == 0 ? 2 : 6;
                return (pages[pick(pages.size())] << 6) | flags | 1;
            };
            load_constant(code, scratch, index);
            code.insert(code.end(), {MTC0(scratch, 0), MTC0(0, 5)});
            load_constant(code, scratch, regions[index]);
            code.push_back(MTC0(scratch, 10));
            load_constant(code, scratch, entry_lo());
            code.push_back(MTC0(scratch, 2));
            load_constant(code, scratch, entry_lo());
            code.insert(code.end(), {MTC0(scratch, 3), TLBWI});
        };

        uint8_t base = first_base;
        const auto access = [&]() -> uint32_t {
            // Accesses with the same base in a row get checked together.
            if (pick(3) == 0) base = static_cast<uint8_t>(first_base + pick(base_count));
            const auto offset = [&](uint32_t size) {
                const auto result = static_cast<int32_t>(pick(64)) - 32;
                return static_cast<int16_t>(pick(40) == 0 ? result : result & -static_cast<int32_t>(size));
            };
            switch (pick(20))
            {
            case 0:
                return LB(reg(), offset(1), base);
            case 1:
                return LBU(reg(), offset(1), base);
            case 2:
                return LH(reg(), offset(2), base);
            case 3:
                return LHU(reg(), offset(2), base);
            case 4:
            case 5:
                return LW(reg(), offset(4), base);
            case 6:
                return LWU(reg(), offset(4), base);
            case 7:
                return LD(reg(), offset(8), base);
            case 8:
                return SB(reg(), offset(1), base);
            case 9:
                return SH(reg(), offset(2), base);
            case 10:
            case 11:
                return SW(reg(), offset(4), base);
            case 12:
                return SD(reg(), offset(8), base);
            case 13:
                return LWC1(fpr(), offset(4), base);
            case 14:
                return SWC1(fpr(), offset(4), base);
            case 15:
                return pick(2) ? LDC1(fpr(), offset(8), base) : SDC1(fpr(), offset(8), base);
            case 16:
                return LWL(reg(), offset(1), base);
            case 17:
                return LWR(reg(), offset(1), base);
            case 18:
                return SWL(reg(), offset(1), base);
            default:
                return SWR(reg(), offset(1), base);
            }
        };

        std::vector<uint32_t> code;
        load_constant(code, log, 0x80030000u);
        for (uint32_t i = 0; i < regions.size(); ++i) write_entry(code, i);
        code.push_back(ADDIU(20, 0, 4));
        const auto loop = code.size();
        for (int32_t i = 0; i < 70; ++i)
        {
            if (pick(24) == 0) write_entry(code, pick(regions.size()));
            const auto word = access();
            if (pick(10) == 0)
                code.insert(code.end(), {BNE(reg(), reg(), 2), word, ADDU(reg(), reg(), reg())});
            else
                code.push_back(word);
        }
        code.insert(code.end(),
            {ADDIU(20, 20, -1), BGTZ(20, static_cast<int16_t>(loop - code.size() - 2)), ADDU(reg(), reg(), reg())});
        append_halt(code, kEntryAddr);

        // Logs the exception and continues behind the instruction.
        const std::vector<uint32_t> handler = {MFC0(kernel, 8), SW(kernel, 0, log), MFC0(kernel, 13),
            SW(kernel, 4, log), MFC0(kernel, 14), SW(kernel, 8, log), LW(26, 4, log), BGEZ(26, 2),
            ADDIU(kernel, kernel, 4), ADDIU(kernel, kernel, 4), MTC0(kernel, 14), ADDIU(log, log, 12), ERET, NOP()};

        DynarecTestConfig tcfg;
        for (uint8_t r = 1; r <= 8; ++r) tcfg.initial_reg[r] = random_wide(rng);
        for (uint32_t i = 0; i < base_count; ++i)
        {
            // Mostly close to the end of a page.
            uint32_t address = regions[pick(regions.size())] + pick(2) * 0x1000;
            address += pick(3) == 0 ? 0x40 : pick(2) ? 0xFF0 : 0x1000;
            if (pick(8) == 0) address += pick(8);
            tcfg.initial_reg[first_base + i] = static_cast<int32_t>(address);
            // 64-bit addresses aren't mapped, even if their lower half is.
            if (address < regions[1] && pick(4) == 0)
                tcfg.initial_reg[first_base + i] |= INT64_MIN | (INT64_C(1) << 60);
        }
        const bool kx = pick(2);
        tcfg.prepare = [kx] {
            if (kx) Core::R4300::Status() |= 0x80;
            // Would be in a different state for each engine otherwise.
            std::fill_n(Core::R4300::g_state.rdram + 0x20000 / 4, 0x5000 / 4, 0x5A5A1234u);
            std::fill_n(Core::R4300::g_state.rdram + 0x400000 / 4, 0x3000 / 4, 0x1234A5A5u);
        };
        // COMPAT: The dynarec doesn't count the instructions in front of a TLB exception.
        tcfg.check_count_vs_interp = false;
        // The pure interpreter doesn't clear the rest of the word when storing a byte to DMEM.
        tcfg.check_pure_interp = false;
        tcfg.rdram_check_base = 0x80020000u;
        tcfg.rdram_check_words = 0x12000 / 4;
        env.verify_equivalent(
            {{kEntryAddr, code}, {0x80000000u, handler}, {0x80000080u, handler}, {kExceptionVector, handler}}, tcfg);
    }
}

TEST_CASE("x64 dynarec notices stores into code through mapped pages", "[dynarec][mapped][smc]")
{
    CoreTestEnv env;
    // The function runs from its physical address or the page that gets written to.
    const uint32_t physical = 0x80020000u;
    const uint32_t mapped = 0x00400000u;
    const uint32_t function = GENERATE_COPY(physical, mapped);
    const uint32_t replacement = ADDIU(12, 12, 0x1000);
    const auto store = GENERATE_COPY(std::vector{SW(9, 4, 16)}, std::vector{SH(9, 6, 16)}, std::vector{SB(10, 6, 16)},
        std::vector{SW(9, 4, 16), SW(9, 0x40, 16)}, std::vector{SD(11, 0, 16)}, std::vector{SWL(9, 4, 16)},
        std::vector{SWR(9, 7, 16)}, std::vector{SWC1(2, 4, 16)});
    CAPTURE(function, store[0], store.size());
    std::vector<uint32_t> code;
    load_constant(code, 16, mapped);
    load_constant(code, 17, function);
    load_constant(code, 9, replacement);
    code.insert(code.end(), {SRL(10, 9, 8), MTC1(9, 2), LD(11, 0, 16)});
    load_constant(code, 8, 0xFFFFFFFF);
    code.insert(code.end(),
        {DSRL32(11, 11, 0), DSLL32(11, 11, 0), DSLL32(8, 9, 0), DSRL32(8, 8, 0), OR(11, 11, 8), ADDIU(20, 0, 4)});
    const auto loop = code.size();
    code.insert(code.end(), {JALR(31, 17), NOP(), JALR(31, 17), NOP()});
    code.insert(code.end(), store.begin(), store.end());
    code.insert(code.end(), {JALR(31, 17), NOP(), JALR(31, 17), NOP(), SW(0, 0x80, 16), ADDIU(20, 20, -1)});
    code.insert(code.end(), {BGTZ(20, static_cast<int16_t>(loop - code.size() - 1)), NOP()});
    append_halt(code, kEntryAddr);
    DynarecTestConfig tcfg;
    tcfg.prepare = [] { Core::TLB::map_tlb_pages(0x00400000, 0x00400FFF, 0x00020000, true); };
    env.verify_equivalent({{kEntryAddr, code}, {physical, {ADDIU(8, 8, 1), ADDIU(12, 12, 1), JR(31), NOP()}}}, tcfg);
}

TEST_CASE("x64 dynarec notices when mapped code changes itself through its mapping", "[dynarec][mapped][smc]")
{
    CoreTestEnv env;
    constexpr uint32_t mapped = 0x00400000u;
    // The second call changes an instruction that the first one has run. The branch behind the store leads to an
    // instruction that hasn't been compiled yet, so nothing in the page can be outdated from there on.
    const std::vector<uint32_t> function = {
        BEQ(20, 0, 4), // to the NOP in front of the store, since the first instruction gets interpreted
        NOP(),
        ADDIU(12, 12, 1), // gets replaced
        JR(31),
        NOP(),
        NOP(),
        SW(9, 8, 16),
        BNE(9, 0, 3),
        NOP(),
        JR(31),
        NOP(),
        ADDIU(8, 8, 0x10),
        BEQ(0, 0, -11), // to the replaced instruction
        NOP(),
    };
    std::vector<uint32_t> code;
    load_constant(code, 16, mapped);
    load_constant(code, 9, ADDIU(12, 12, 0x1000));
    code.insert(code.end(),
        {ADDIU(20, 0, 1), JALR(31, 16), NOP(), JALR(31, 16), ADDIU(20, 0, 0), JALR(31, 16), ADDIU(20, 0, 1)});
    append_halt(code, kEntryAddr);
    DynarecTestConfig tcfg;
    tcfg.prepare = [] { Core::TLB::map_tlb_pages(0x00400000, 0x00400FFF, 0x00020000, true); };
    const std::vector<ProgramPlacement> programs = {{kEntryAddr, code}, {0x80020000u, function}};
    // The cached interpreter still has a direct pointer to the outdated instruction.
    CoreTestEnv::check_snapshots(
        env.run_once(programs, tcfg, ExecEngine::Dynarec), env.run_once(programs, tcfg, ExecEngine::PureInterp), false);
}

namespace
{
// Checks that the pages and the code cache agree about which code is in use.
void check_code_cache()
{
    const auto &fragments = Core::Dynarec::code_fragments();
    std::vector<const Core::R4300::precomp_block *> pages;
    std::vector<const Core::Dynarec::CodeFragment *> outdated;
    for (const auto &fragment : fragments)
    {
        pages.push_back(fragment.owner);
        if (!fragment.page)
        {
            REQUIRE(fragment.ranges.empty());
            outdated.push_back(&fragment);
            continue;
        }
        REQUIRE(fragment.page == fragment.owner);
        REQUIRE_FALSE(fragment.ranges.empty());
        for (const auto range : fragment.ranges)
        {
            REQUIRE(range < fragment.page->ranges.size());
            REQUIRE(fragment.page->ranges[range].fragment == &fragment);
        }
    }
    std::ranges::sort(pages);
    pages.erase(std::ranges::unique(pages).begin(), pages.end());
    std::vector<const Core::Dynarec::CodeFragment *> listed;
    for (const auto *page : pages)
    {
        for (const auto &entry : page->outdated) listed.push_back(entry.fragment);
        for (size_t i = 0; i < page->ranges.size(); ++i)
        {
            const auto *fragment = page->ranges[i].fragment;
            if (fragment) REQUIRE(std::ranges::count(fragment->ranges, i) == 1);
        }
    }
    // Every outdated fragment can be found exactly once.
    std::ranges::sort(outdated);
    std::ranges::sort(listed);
    REQUIRE(outdated == listed);
}

uint32_t g_entered_parts{};

void count_part_fragments(std::string_view message)
{
    if (message.starts_with("[Dynarec] entered part")) ++g_entered_parts;
    count_compiled_fragments(message);
    count_reused_fragments(message);
}
} // namespace

TEST_CASE("x64 dynarec compiles functions with multiple returns at once", "[dynarec][function]")
{
    CoreTestEnv env;
    env.params.log_trace = count_part_fragments;
    DynarecTestConfig tcfg;
    tcfg.keep_blocks = true;
    std::vector<uint32_t> entry;
    append_halt(entry, kEntryAddr);

    constexpr uint32_t function = 0x80002000u;
    const std::vector<uint32_t> code = {
        BEQ(4, 0, 6), // to the second part
        NOP(),
        BEQ(5, 0, 8), // to the third one
        NOP(),
        ADDIU(8, 8, 1),
        JR(31),
        NOP(),
        // 7
        ADDIU(8, 8, 2),
        ADDIU(8, 8, 3),
        JR(31),
        NOP(),
        // 11
        ADDIU(8, 8, 4),
        ADDIU(8, 8, 5),
        JR(31),
        NOP(),
    };
    env.run_once({{kEntryAddr, entry}, {function, code}}, tcfg, ExecEngine::Dynarec);
    const auto &fragment = recompile_outdated(function);
    auto &block = Core::R4300::get_or_create_block(function);
    const auto &all = Core::Dynarec::code_fragments();
    CHECK(fragment.part_ends == std::vector<int32_t>{7, 11, 15});
    CHECK(fragment.ranges.size() == 1);

    const auto check_entered = [&](uint32_t start, uint32_t end, bool entered) {
        for (uint32_t i = start; i < end; ++i)
        {
            CAPTURE(i);
            CHECK(block.compiled[i] == entered);
            CHECK((Core::Dynarec::find_code(block, function + i * 4) != nullptr) == entered);
        }
    };
    check_entered(0, 7, true);
    check_entered(7, 16, false);
    CHECK(block.compiled.count() == 7);

    const auto count = all.size();
    g_compiled_fragments = 0;
    g_entered_parts = 0;
    const bool third_first = GENERATE(false, true);
    CAPTURE(third_first);
    const std::array<uint32_t, 2> starts =
        third_first ? std::array<uint32_t, 2>{11, 7} : std::array<uint32_t, 2>{7, 11};
    Core::R4300::recompile(function + starts[0] * 4);
    CHECK(&fragment_at(block, starts[0]) == &fragment);
    CHECK(fragment.ranges.size() == 2);
    check_entered(starts[0], starts[0] + 4, true);
    check_entered(starts[1], starts[1] + 4, false);
    CHECK(block.compiled.count() == 11);

    Core::R4300::recompile(function + starts[1] * 4);
    CHECK(&fragment_at(block, starts[1]) == &fragment);
    CHECK(fragment.ranges.size() == 3);
    check_entered(0, 15, true);
    CHECK(block.compiled.count() == 15);
    CHECK(all.size() == count);
    CHECK(g_compiled_fragments == 0);
    CHECK(g_entered_parts == 2);

    SECTION("entering in the middle of a part")
    {
        const uint32_t part = GENERATE(0u, 7u, 11u);
        CAPTURE(part);
        recompile_outdated(function);
        const auto before = all.size();
        Core::R4300::recompile(function + (part + 1) * 4);
        const auto &middle = fragment_at(block, part + 1);
        CHECK(&middle != &fragment);
        CHECK(middle.start == static_cast<int32_t>(part + 1));
        CHECK(all.size() == before + 1);
        // The start of the part still uses the code of the function.
        if (part)
        {
            Core::R4300::recompile(function + part * 4);
            CHECK(&fragment_at(block, part) == &fragment);
            CHECK(all.size() == before + 1);
        }
    }
    Core::R4300::free_blocks();
}

TEST_CASE("x64 dynarec compares every instruction before entering a part", "[dynarec][function]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.keep_blocks = true;
    std::vector<uint32_t> entry;
    append_halt(entry, kEntryAddr);

    constexpr uint32_t function = 0x80002010u;
    // Runs into the next page.
    constexpr uint32_t spanning = 0x80002FF0u;
    const std::vector<uint32_t> code = {
        BEQ(8, 0, 4), // to the second part
        LUI(9, 0x1234),
        ADDIU(10, 10, 1),
        JR(31),
        ADDIU(12, 12, 1),
        // 5
        LW(11, 4, 29),
        BNE(11, 0, 3), // to the third one
        SW(11, 8, 29),
        JR(31),
        ORI(9, 9, 0x5678),
        // 10
        ADDIU(8, 8, 1),
        JR(31),
        ADDIU(12, 12, 2),
        // Ends the function, even if one of its returns is gone.
        JR(31),
        NOP(),
    };
    env.run_once({{kEntryAddr, entry}, {function, code},
                     {spanning, {ADDIU(8, 8, 1), ADDIU(8, 8, 2), ADDIU(8, 8, 3), ADDIU(8, 8, 4), ADDIU(8, 8, 5),
                                    ADDIU(8, 8, 6), JR(31), NOP()}}},
        tcfg, ExecEngine::Dynarec);
    const auto &original = recompile_outdated(function);
    REQUIRE(original.part_ends ==
            std::vector<int32_t>{(function & 0xFFF) / 4 + 5, (function & 0xFFF) / 4 + 10, (function & 0xFFF) / 4 + 13});

    const auto [start, end] = GENERATE(std::pair{5u, 10u}, std::pair{10u, 13u});
    CAPTURE(start);
    const uint32_t part = function + start * 4;
    // Only the first part is in use afterwards.
    const auto reset = [&] { REQUIRE(&recompile_outdated(function) == &original); };
    const auto enter = [&]() -> const Core::Dynarec::CodeFragment * {
        Core::R4300::recompile(part);
        return &fragment_at(Core::R4300::get_or_create_block(part), (part & 0xFFF) / 4);
    };
    reset();
    REQUIRE(enter() == &original);

    SECTION("every bit")
    {
        // Includes the word behind the delay slot of the part.
        for (uint32_t i = start; i <= end; ++i)
        {
            for (uint32_t bit = 0; bit < 32; ++bit)
            {
                CAPTURE(i, bit);
                const uint32_t addr = function + i * 4;
                reset();
                // Writes to the page without the dynarec noticing.
                Core::Dynarec::unprotect_all_rdram();
                rdram_word(addr) = code[i] ^ (1u << bit);
                REQUIRE(enter() != &original);
                Core::R4300::recompile(UINT32_MAX);
                rdram_word(addr) = code[i];
                reset();
                const auto count = Core::Dynarec::code_fragments().size();
                REQUIRE(enter() == &original);
                REQUIRE(Core::Dynarec::code_fragments().size() == count);
            }
        }
    }

    SECTION("settings")
    {
        const auto check = [&](auto &setting, auto value) {
            reset();
            const auto previous = std::exchange(setting, value);
            REQUIRE(previous != setting);
            CHECK(enter() != &original);
            setting = previous;
            reset();
            CHECK(enter() == &original);
        };
        check(env.cfg.is_compiled_jump_enabled, 0);
        check(env.cfg.float_exception_emulation, 1);
        check(env.cfg.c_eq_s_nan_accurate, 0);
        check(env.cfg.wii_vc_emulation, 1);
        check(Core::R4300::g_state.fast_memory, false);
        reset();
        const auto tl_active = std::exchange(Core::g_ctx.tl_active, [] { return true; });
        CHECK(enter() != &original);
        Core::g_ctx.tl_active = tl_active;
        reset();
        CHECK(enter() == &original);
    }

    SECTION("whether the page can be left")
    {
        reset();
        Core::R4300::get_or_create_block(function).stays_in_page = true;
        CHECK(enter() != &original);
        Core::R4300::get_or_create_block(function).stays_in_page = false;
        reset();
        CHECK(enter() == &original);
    }

    SECTION("where the page's code ends")
    {
        reset();
        const auto &block = Core::R4300::get_or_create_block(function);
        REQUIRE(block.code_end == block.end);
        Core::R4300::recompile(spanning);
        REQUIRE(block.code_end > block.end);
        CHECK(enter() != &original);
    }
    Core::R4300::free_blocks();
}

TEST_CASE("x64 dynarec runs the current code of a part that changed before it was entered", "[dynarec][function]")
{
    enum class Region
    {
        Rdram,
        Mapped,
        Dmem,
    };
    // The "Own" ones are stores by the function itself, right in front of its branch into the changed part.
    enum class Store
    {
        None,
        Word,
        UncachedWord,
        Halves,
        Bytes,
        MappedWord,
        PiDma,
        SpDma,
        OwnWord,
        OwnUncachedWord,
        OwnMappedWord,
    };
    CoreTestEnv env;
    env.params.log_trace = count_part_fragments;

    const auto region = GENERATE(Region::Rdram, Region::Mapped, Region::Dmem);
    using enum Store;
    // NOTE: Narrow stores to DMEM behave differently in the pure interpreter.
    const std::vector<Store> stores =
        region == Region::Rdram ? std::vector{None, Word, UncachedWord, Halves, Bytes, PiDma, OwnWord, OwnUncachedWord}
        : region == Region::Mapped
            ? std::vector{None, Word, UncachedWord, Halves, Bytes, MappedWord, PiDma, OwnWord, OwnMappedWord}
            : std::vector{None, Word, SpDma, OwnWord};
    const auto store = GENERATE_COPY(from_range(stores));
    const uint32_t changed = GENERATE(6u, 7u, 9u);
    CAPTURE(static_cast<int>(region), static_cast<int>(store), changed);

    std::vector<uint32_t> function = {
        SW(9, 0, 17),
        BNE(4, 0, 4), // to the second part
        NOP(),
        ADDIU(8, 8, 1),
        JR(31),
        NOP(),
        ADDIU(8, 8, 0x10),
        ADDIU(8, 8, 0x100),
        JR(31),
        ADDIU(8, 8, 0x400),
    };
    const uint32_t replacement = ADDIU(8, 8, 0x2000);
    std::vector<uint32_t> modified = function;
    modified[changed] = replacement;

    const uint32_t address = region == Region::Rdram    ? 0x80002000u
                             : region == Region::Mapped ? 0x80020000u
                                                        : 0xA4000200u;
    const uint32_t called = region == Region::Mapped ? 0x00400000u : address;
    constexpr uint32_t scratch = 0x80010100u;
    constexpr uint32_t dma_source = 0x80010200u;
    const uint32_t target = address + changed * 4;
    constexpr uint8_t pointer = 21;
    constexpr uint8_t value = 22;

    std::vector<uint32_t> code;
    load_constant(code, 16, called);
    load_constant(code, 9, replacement);
    load_constant(code, 17, scratch);
    load_constant(code, 18, 0x80010000u);
    const auto call = [&](int16_t selector) {
        code.insert(code.end(), {ADDIU(4, 0, selector), JALR(31, 16), NOP(), SW(8, 0, 18), ADDIU(18, 18, 4)});
    };
    call(0);
    load_constant(code, value, replacement);
    switch (store)
    {
    case None:
        break;
    case Word:
        load_constant(code, pointer, target);
        code.push_back(SW(value, 0, pointer));
        break;
    case UncachedWord:
        load_constant(code, pointer, target + 0x20000000u);
        code.push_back(SW(value, 0, pointer));
        break;
    case Halves:
        load_constant(code, pointer, target);
        code.insert(code.end(), {SH(value, 2, pointer), SRL(value, value, 16), SH(value, 0, pointer)});
        break;
    case Bytes:
        load_constant(code, pointer, target);
        for (int16_t byte = 3; byte >= 0; --byte)
            code.insert(code.end(), {SB(value, byte, pointer), SRL(value, value, 8)});
        break;
    case MappedWord:
        load_constant(code, pointer, called + changed * 4);
        code.push_back(SW(value, 0, pointer));
        break;
    case PiDma:
        load_constant(code, pointer, 0xA4600000u);
        load_constant(code, value, address & 0x7FFFFF);
        code.push_back(SW(value, 0, pointer));
        load_constant(code, value, 0x10000000u);
        code.push_back(SW(value, 4, pointer));
        code.insert(
            code.end(), {ORI(value, 0, static_cast<uint16_t>(modified.size() * 4 - 1)), SW(value, 12, pointer)});
        break;
    case SpDma:
        load_constant(code, pointer, 0xA4040000u);
        code.insert(code.end(), {ORI(value, 0, static_cast<uint16_t>(address & 0xFFF)), SW(value, 0, pointer)});
        load_constant(code, value, dma_source & 0x7FFFFF);
        code.push_back(SW(value, 4, pointer));
        code.insert(code.end(), {ORI(value, 0, static_cast<uint16_t>(modified.size() * 4 - 1)), SW(value, 8, pointer)});
        break;
    case OwnWord:
        load_constant(code, 17, target);
        break;
    case OwnUncachedWord:
        load_constant(code, 17, target + 0x20000000u);
        break;
    case OwnMappedWord:
        load_constant(code, 17, called + changed * 4);
        break;
    }
    call(1);
    load_constant(code, 17, scratch);
    call(1);
    call(0);
    append_halt(code, kEntryAddr);

    DynarecTestConfig tcfg;
    tcfg.initial_data = {{dma_source, modified}};
    tcfg.prepare = [&] {
        if (region == Region::Mapped) Core::TLB::map_tlb_pages(0x00400000, 0x00400FFF, 0x00020000, true);
        if (region == Region::Dmem) std::ranges::copy(function, Core::R4300::g_state.SP_DMEM + (address & 0xFFF) / 4);
    };
    std::vector<ProgramPlacement> programs = {{kEntryAddr, code}};
    if (region != Region::Dmem) programs.push_back({address, function});

    auto &state = Core::R4300::g_state;
    const auto previous_rom = state.rom;
    state.rom.data = reinterpret_cast<decltype(state.rom.data)>(modified.data());
    state.rom.size = modified.size() * 4;
    const auto pure = env.run_once(programs, tcfg, ExecEngine::PureInterp);
    g_entered_parts = 0;
    const auto dyna = env.run_once(programs, tcfg, ExecEngine::Dynarec);
    state.rom = previous_rom;

    CoreTestEnv::check_snapshots(dyna, pure, false);
    uint32_t second_part = 0x10 + 0x100 + 0x400;
    if (store != None) second_part += 0x2000 - (function[changed] & 0xFFFF);
    CHECK(dyna.reg[8] == 2 + 2 * second_part);
    // Otherwise the unchanged case doesn't test entering a part.
    if (store == None) CHECK(g_entered_parts > 0);
}

TEST_CASE("x64 dynarec keeps loops inside of their parts", "[dynarec][function]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80002000u;
    // Jumps straight back.
    constexpr uint32_t other_page = 0x80003000u;
    // Which instruction the second part replaces between iterations, or none.
    const uint32_t changed = GENERATE(0u, 4u, 7u, 11u, 16u);
    // Changes only are certain to be noticed once the code has left the page.
    const bool leaves_page = changed || GENERATE(false, true);
    CAPTURE(changed, leaves_page);

    const std::vector<uint32_t> code = {
        OR(25, 31, 0),
        ADDIU(16, 0, 6),
        // loop:
        ADDIU(16, 16, -1),
        BGTZ(16, 3), // to the second part
        ADDIU(8, 8, 1),
        JR(25),
        NOP(),
        // 7
        ADDIU(8, 8, 0x10),
        ADDIU(11, 0, 3),
        ADDIU(11, 11, -1),
        BGTZ(11, -2), // loop inside of the second part
        ADDIU(10, 10, 1),
        SW(9, 0, 17),
        leaves_page ? BEQ(0, 0, static_cast<int16_t>((other_page - (function + 14 * 4)) / 4)) : NOP(),
        ADDIU(9, 9, 1), // Changes the immediate of the next replacement.
        BEQ(0, 0, -14), // to the loop in the first part
        ADDIU(13, 13, 1),
        JR(25),
        NOP(),
    };
    std::vector<uint32_t> entry;
    load_constant(entry, 17, changed ? function + changed * 4 : 0x80010100u);
    load_constant(entry, 9, changed ? code[changed] + 0x100 : 0);
    entry.insert(entry.end(), {ADDIU(20, 0, 3), JAL_OP(function), NOP(), ADDIU(20, 20, -1), BNE(20, 0, -4), NOP()});
    append_halt(entry, kEntryAddr);
    env.verify_equivalent(
        {{kEntryAddr, entry}, {function, code}, {other_page, {J_OP(function + 15 * 4), ADDIU(12, 12, 1)}}});
}

TEST_CASE("x64 dynarec returns from calls to the current code", "[dynarec][smc]")
{
    CoreTestEnv env;
    constexpr uint32_t function = 0x80002000u;
    constexpr uint32_t leaf = 0x80003000u;
    // The loop changes an instruction of its own page, and then calls into another one.
    const std::vector<uint32_t> code = {
        OR(25, 31, 0),
        ADDIU(16, 0, 6),
        // loop:
        ADDIU(8, 8, 1), // gets replaced
        SW(9, 0, 17),
        JAL_OP(leaf),
        ADDIU(9, 9, 1), // Changes the immediate of the next replacement.
        ADDIU(16, 16, -1),
        BGTZ(16, -6),
        NOP(),
        JR(25),
        NOP(),
    };
    std::vector<uint32_t> entry;
    load_constant(entry, 17, function + 2 * 4);
    load_constant(entry, 9, code[2] + 0x100);
    entry.insert(entry.end(), {JAL_OP(function), NOP()});
    append_halt(entry, kEntryAddr);
    env.verify_equivalent({{kEntryAddr, entry}, {function, code}, {leaf, {JR(31), ADDIU(12, 12, 1)}}});
}

TEST_CASE("x64 dynarec returns to the current code through all aliases of its page", "[dynarec][smc][tlb]")
{
    CoreTestEnv env;
    constexpr uint32_t page = 0x00002000u;
    constexpr uint32_t leaf = 0x00001000u; // In the next page.
    constexpr uint32_t mapped = 0x00400000u;
    const uint32_t function = GENERATE(0x80000000u, 0xA0000000u, 0x00400000u) + page;
    const uint32_t stored_to = GENERATE(0x80000000u, 0xA0000000u, 0x00400000u) + page;
    // The leaf can also be what changes the code.
    const bool leaf_stores = GENERATE(false, true);
    CAPTURE(function, stored_to, leaf_stores);
    const uint32_t store = SW(9, 0, 17);
    const uint32_t changed = leaf_stores ? 6 : 2;
    const std::vector<uint32_t> code = {
        OR(25, 31, 0),
        ADDIU(16, 0, 6),
        // loop:
        ADDIU(8, 8, 1), // gets replaced
        leaf_stores ? NOP() : store,
        JAL_OP(function + leaf),
        ADDIU(9, 9, 1),
        ADDIU(10, 10, 1), // gets replaced if the leaf stores
        ADDIU(16, 16, -1),
        BGTZ(16, -7),
        NOP(),
        JR(25),
        NOP(),
    };
    std::vector<uint32_t> entry;
    load_constant(entry, 17, stored_to + changed * 4);
    load_constant(entry, 9, code[changed] + 0x100);
    load_constant(entry, 19, function);
    entry.insert(entry.end(), {JALR(31, 19), NOP()});
    append_halt(entry, kEntryAddr);
    const std::vector<ProgramPlacement> sections = {{kEntryAddr, entry}, {0x80000000u + page, code},
        {0x80000000u + page + leaf, {leaf_stores ? store : NOP(), JR(31), ADDIU(12, 12, 1)}}};

    DynarecTestConfig tcfg;
    tcfg.prepare = [] { Core::TLB::map_tlb_pages(mapped + page, mapped + page + 0x1FFF, page, true); };
    const auto pure = env.run_once(sections, tcfg, ExecEngine::PureInterp);
    const auto dynarec = env.run_once(sections, tcfg, ExecEngine::Dynarec);
    CoreTestEnv::check_snapshots(dynarec, pure, true);
}

TEST_CASE("x64 dynarec returns to the page that is mapped by then", "[dynarec][smc][tlb]")
{
    CoreTestEnv env;
    constexpr uint32_t TLBWI = 0x42000002;
    constexpr uint32_t mapped = 0x00400000u;
    constexpr uint32_t leaf = 0x00402000u;
    const auto function = [](int16_t added) -> std::vector<uint32_t> {
        return {OR(25, 31, 0), JAL_OP(leaf), NOP(), ADDIU(8, 8, added), JR(25), NOP()};
    };
    // Swaps the page that the calls come from.
    const std::vector<uint32_t> remap = {XOR(9, 9, 10), MTC0(9, 2), TLBWI, NOP(), JR(31), NOP()};
    std::vector<uint32_t> entry = {LUI(11, 0x0040), MTC0(11, 10), MTC0(0, 5), MTC0(0, 0), ADDIU(12, 0, 1), MTC0(12, 3)};
    load_constant(entry, 9, (0x20 << 6) | 7);
    load_constant(entry, 10, (0x20 ^ 0x21) << 6);
    load_constant(entry, 18, mapped);
    entry.insert(entry.end(), {MTC0(9, 2), TLBWI, NOP()});
    for (int i = 0; i < 6; ++i) entry.insert(entry.end(), {JALR(31, 18), NOP()});
    append_halt(entry, kEntryAddr);
    DynarecTestConfig tcfg;
    tcfg.prepare = [] { Core::TLB::map_tlb_pages(leaf, leaf + 0xFFF, 0x00022000, true); };
    const std::vector<ProgramPlacement> sections = {
        {kEntryAddr, entry}, {0x80020000u, function(1)}, {0x80021000u, function(0x100)}, {0x80022000u, remap}};
    const auto pure = env.run_once(sections, tcfg, ExecEngine::PureInterp);
    const auto dynarec = env.run_once(sections, tcfg, ExecEngine::Dynarec);
    CHECK(pure.reg[8] == 0x303);
    CoreTestEnv::check_snapshots(dynarec, pure, true);
}

TEST_CASE("x64 dynarec keeps functions with several parts working while code expires", "[dynarec][function]")
{
    CoreTestEnv env;
    env.params.log_trace = count_part_fragments;

    constexpr uint32_t function_count = 8;
    constexpr auto function_addr = [](uint32_t index) { return 0x80002000u + index * 0x600u; };

    std::vector<ProgramPlacement> sections;
    std::vector<std::vector<uint32_t>> part_starts(function_count);
    for (uint32_t i = 0; i < function_count; ++i)
    {
        const uint32_t parts = 2 + i % 3;
        std::vector<uint32_t> code;
        for (uint32_t j = 0; j < parts; ++j)
        {
            part_starts[i].push_back(static_cast<uint32_t>(code.size()));
            std::vector<uint32_t> body = {LW(10, static_cast<int16_t>(j * 4), 16)};
            for (uint8_t k = 0; k < 6; ++k) body.push_back(ADDU(10 + k % 5, 10 + (k + 1) % 5, 8));
            body.insert(body.end(),
                {ADDIU(8, 8, static_cast<int16_t>(i * 16 + j + 1)), SW(10, static_cast<int16_t>((i * 4 + j) * 4), 16)});
            if (j % 2) body.insert(body.end(), {ADDIU(5, 0, 3), ADDIU(5, 5, -1), BGTZ(5, -2), ADDU(9, 9, 5)});
            body.insert(body.end(), {JR(31), XOR(15, 15, 8)});
            // Every part but the last one either runs or skips to the next one.
            if (j + 1 < parts)
                code.insert(code.end(), {BNE(4, 0, static_cast<int16_t>(body.size() + 1)), ADDIU(4, 4, -1)});
            code.insert(code.end(), body.begin(), body.end());
        }
        sections.push_back({function_addr(i), code});
    }

    std::vector<uint32_t> entry = {LUI(16, 0x8001), ADDIU(20, 0, 24)};
    const auto loop = entry.size();
    for (uint32_t i = 0; i < function_count; ++i)
    {
        entry.insert(entry.end(),
            {ANDI(4, 20, 3), JAL_OP(function_addr(i)), NOP(), ANDI(4, 20, 1), JAL_OP(function_addr(i)), NOP()});
    }
    for (uint32_t i = 0; i < function_count; i += 3)
    {
        // Calls the last part directly, and into the middle of the second one.
        for (const uint32_t index : {part_starts[i].back(), part_starts[i][1] + 2})
        {
            load_constant(entry, 21, function_addr(i) + index * 4);
            entry.insert(entry.end(), {ADDIU(4, 0, 0), JALR(31, 21), NOP()});
        }
    }
    entry.push_back(ADDIU(20, 20, -1));
    entry.push_back(
        BNE(20, 0, static_cast<int16_t>(static_cast<int32_t>(loop) - static_cast<int32_t>(entry.size()) - 1)));
    entry.push_back(NOP());
    append_halt(entry, kEntryAddr);
    // Ends the fragment, which would cover the rest of the page otherwise.
    entry.insert(entry.end(), {JR(31), NOP()});
    REQUIRE(kEntryAddr + entry.size() * 4 < function_addr(0));
    sections.push_back({kEntryAddr, entry});

    DynarecTestConfig tcfg;
    for (uint32_t i = 0; i < 4; ++i) tcfg.initial_data.push_back({0x80010000u + i * 4, {0x01020304u * (i + 1)}});
    env.verify_equivalent(sections, tcfg);
    g_entered_parts = 0;
    const auto full = env.run_once(sections, tcfg, ExecEngine::Dynarec);
    CHECK(g_entered_parts > 0);

    tcfg.keep_blocks = true;
    for (const size_t size : {size_t{12} * 1024, size_t{16} * 1024, size_t{24} * 1024, size_t{40} * 1024})
    {
        CAPTURE(size);
        const ScopedCodeCache cache{size};
        g_restored_fragments = 0;
        const auto tiny = env.run_once(sections, tcfg, ExecEngine::Dynarec);
        CoreTestEnv::check_snapshots(tiny, full, true);
        CHECK(g_restored_fragments > 0);
        check_code_cache();
        Core::R4300::free_blocks();
    }
}

TEST_CASE("x64 dynarec keeps the jumps of outdated functions redirected when it restores them", "[dynarec][function]")
{
    CoreTestEnv env;
    DynarecTestConfig tcfg;
    tcfg.keep_blocks = true;
    std::vector<uint32_t> entry;
    append_halt(entry, kEntryAddr);
    constexpr uint32_t function = 0x80002000u;
    const std::vector<uint32_t> code = {
        ADDIU(8, 8, 1),
        BEQ(8, 0, 4), // to the second part
        NOP(),
        ADDIU(8, 8, 1),
        JR(31),
        NOP(),
        // 6
        ADDIU(8, 8, 2),
        BNE(8, 0, -5), // to the first one
        NOP(),
        JR(31),
        NOP(),
    };
    env.run_once({{kEntryAddr, entry}, {function, code}}, tcfg, ExecEngine::Dynarec);
    recompile_outdated(function);
    Core::R4300::recompile(function + 6 * 4);
    auto &block = Core::R4300::get_or_create_block(function);
    const bool outdated = GENERATE(false, true);
    CAPTURE(outdated);

    // Expires the code of both parts.
    Core::Dynarec::reset_code_cache();
    if (outdated) Core::Dynarec::redirect_local_jumps(block);
    REQUIRE(block.redirected == outdated);
    REQUIRE(Core::Dynarec::restore_fragment(block, 0));
    REQUIRE(Core::Dynarec::restore_fragment(block, 6));
    const auto &fragment = fragment_at(block, 0);
    CHECK(&fragment_at(block, 6) == &fragment);
    CHECK(fragment.ranges.size() == 2);
    CHECK(block.redirected == outdated);
    int32_t local_jumps = 0;
    for (const auto &jump : fragment.jumps)
    {
        // The code behind the function hasn't been compiled.
        if (jump.mi_addr >= function + code.size() * 4) continue;
        ++local_jumps;
        const bool is_exit = jump_target(fragment.code + jump.pc_addr) == fragment.code + jump.exit;
        CHECK(is_exit == outdated);
        CHECK((jump.into == nullptr) == outdated);
    }
    CHECK(local_jumps > 0);
    // COMPAT: Jumping back to another part isn't a loop, which would keep running once it's outdated.
    CHECK(std::ranges::any_of(
        fragment.jumps, [&](const auto &jump) { return jump.mi_addr == function + 3 * 4 && jump.direct; }));
    check_code_cache();
    Core::R4300::free_blocks();
}

TEST_CASE("x64 dynarec never runs outdated code in random functions", "[dynarec][function][random]")
{
    CoreTestEnv env;
    env.params.log_trace = count_part_fragments;
    const auto seed = GENERATE(range(0u, 100u));
    const ScopedCodeCache cache{seed % 3 == 2 ? size_t{160} * 1024 : Core::Dynarec::code_cache_size};
    CAPTURE(seed);
    std::mt19937 rng(seed);
    const auto pick = [&](uint32_t count) { return static_cast<uint32_t>(rng() % count); };
    // $at to $a3
    const auto reg = [&] { return static_cast<uint8_t>(1 + pick(7)); };
    const auto imm = [&] { return static_cast<int16_t>(rng()); };

    constexpr uint8_t iterations = 20;
    constexpr uint8_t output = 23;
    constexpr uint8_t uncached = 24;
    constexpr uint8_t data = 25;
    constexpr uint8_t value = 26;
    constexpr uint8_t pointer = 27;
    constexpr uint8_t pi = 28;
    constexpr uint32_t length = 40;
    constexpr uint32_t steps = 40;
    constexpr uint32_t versions = 3;
    // The first two share a page, and the last one continues in the next page.
    constexpr std::array<uint32_t, 3> functions{0x80008100u, 0x80008800u, 0x80008FD0u};

    const auto alu = [&]() -> uint32_t {
        switch (pick(8))
        {
        case 0:
            return LUI(reg(), static_cast<uint16_t>(imm()));
        case 1:
            return XORI(reg(), reg(), static_cast<uint16_t>(imm()));
        case 2:
            return ADDU(reg(), reg(), reg());
        case 3:
            return SUBU(reg(), reg(), reg());
        case 4:
            return LW(reg(), static_cast<int16_t>(pick(16) * 4), data);
        case 5:
            return SW(reg(), static_cast<int16_t>(pick(16) * 4), data);
        case 6:
            return DADDU(reg(), reg(), reg());
        default:
            return ADDIU(reg(), reg(), imm());
        }
    };
    const auto is_branch = [](uint32_t word) { return word >> 26 == 4 || word >> 26 == 5 || word >> 26 == 7; };

    // What each word of the functions can be. Most of them only change by a few bits.
    using Words = std::array<std::array<uint32_t, versions>, length>;
    std::array<Words, functions.size()> words{};
    std::array<std::vector<uint32_t>, functions.size()> part_starts{};
    for (size_t f = 0; f < functions.size(); ++f)
    {
        // Where the returns are, the last one being at the end.
        const uint32_t returns = 2 + pick(3);
        std::array<bool, length> is_return{};
        for (uint32_t i = 0; i + 1 < returns; ++i)
            is_return[(i + 1) * length / returns - 2 - pick(length / returns - 4)] = true;
        is_return[length - 2] = true;

        part_starts[f].push_back(0);
        // What has to be in the delay slot of the current instruction.
        enum
        {
            None,
            Plain,
            Countdown,
        } slot = None;
        for (uint32_t i = 0; i < length; ++i)
        {
            auto &versions_of = words[f][i];
            const auto previous = std::exchange(slot, None);
            const bool can_branch = !previous && i + 2 < length && !is_return[i + 1];
            if (is_return[i])
            {
                versions_of.fill(JR(31));
                slot = Plain;
                if (i + 2 < length) part_starts[f].push_back(i + 2);
            }
            else if (previous == Countdown)
            {
                // Every way back uses up an iteration in its delay slot.
                versions_of = {ADDIU(iterations, iterations, -1), ADDIU(iterations, iterations, -2),
                    ADDIU(iterations, iterations, -1)};
            }
            // Every function has a branch to its second part close to its start.
            else if (can_branch && i + 3 < length && (i == 0 || pick(4) == 0))
            {
                // Often to the start of a later part, which gets compiled together with this one.
                const auto forward = [&] {
                    std::vector<uint32_t> starts;
                    for (uint32_t j = i + 2; j + 2 < length; ++j)
                        if (is_return[j - 2]) starts.push_back(j);
                    const auto target = !starts.empty() && (i == 0 || pick(2))
                                            ? starts[i == 0 ? 0 : pick(static_cast<uint32_t>(starts.size()))]
                                            : i + 2 + pick(length - 3 - i);
                    return static_cast<int16_t>(target - i - 1);
                };
                const auto lhs = reg(), rhs = reg();
                const auto offset = forward();
                versions_of = {BNE(lhs, rhs, offset), BEQ(lhs, rhs, offset), BNE(lhs, rhs, forward())};
                slot = Plain;
            }
            else if (can_branch && i && pick(5) == 0)
            {
                for (auto &word : versions_of)
                    word = BGTZ(iterations, static_cast<int16_t>(-1 - static_cast<int32_t>(1 + pick(i))));
                slot = Countdown;
            }
            else
            {
                const auto first = alu();
                for (auto &word : versions_of) word = pick(2) ? first : alu();
                versions_of[0] = first;
            }
        }
    }

    // Contains the first version of each function, for copying it back with DMA.
    std::vector<uint32_t> rom(functions.size() * length);
    std::vector<ProgramPlacement> sections;
    for (size_t f = 0; f < functions.size(); ++f)
    {
        ProgramPlacement section{functions[f], {}};
        for (uint32_t i = 0; i < length; ++i)
        {
            rom[f * length + i] = words[f][i][0];
            section.words.push_back(words[f][i][0]);
        }
        sections.push_back(section);
    }

    std::vector<uint32_t> code;
    load_constant(code, output, 0x80010000u);
    load_constant(code, data, 0x80030000u);
    load_constant(code, uncached, 0x20000000u);
    load_constant(code, pi, 0xA4600000u);
    for (uint32_t step = 0; step < steps; ++step)
    {
        const auto f = pick(functions.size());
        for (uint32_t changes = pick(4) ? 0 : 1 + pick(2); changes; --changes)
        {
            const auto i = pick(length);
            const uint32_t word = words[f][i][pick(versions)];
            load_constant(code, pointer, functions[f] + i * 4);
            if (pick(2)) code.push_back(ADDU(pointer, pointer, uncached));
            load_constant(code, value, word);
            switch (pick(4))
            {
            case 0:
                code.insert(code.end(), {SH(value, 2, pointer), SRL(value, value, 16), SH(value, 0, pointer)});
                break;
            case 1:
                for (int16_t byte = 3; byte >= 0; --byte)
                    code.insert(code.end(), {SB(value, byte, pointer), SRL(value, value, 8)});
                break;
            default:
                code.push_back(SW(value, 0, pointer));
            }
        }
        if (pick(8) == 0)
        {
            // Restores the function with DMA.
            load_constant(code, value, functions[f] & 0x7FFFFF);
            code.push_back(SW(value, 0, pi));
            load_constant(code, value, static_cast<uint32_t>(0x10000000u + f * length * 4));
            code.push_back(SW(value, 4, pi));
            code.insert(code.end(), {ORI(value, 0, length * 4 - 1), SW(value, 12, pi)});
        }
        // Mostly calls the same function, so that its later parts get entered before it changes again.
        const auto called = pick(3) ? f : pick(functions.size());
        uint32_t index = 0;
        const auto where = pick(4);
        if (where == 1) index = part_starts[called][pick(static_cast<uint32_t>(part_starts[called].size()))];
        if (where == 2) index = pick(length - 1);
        // Never between a branch and its delay slot.
        if (index && is_branch(words[called][index - 1][0])) --index;
        load_constant(code, value, functions[called] + index * 4);
        if (pick(4) == 0) code.push_back(ADDU(value, value, uncached));
        code.insert(code.end(), {ADDIU(iterations, 0, static_cast<int16_t>(pick(8))), JALR(31, value), NOP()});
        for (uint8_t r = 1; r < 8; ++r) code.push_back(SD(r, static_cast<int16_t>(r * 8), output));
        code.push_back(SD(iterations, 0, output));
        code.push_back(ADDIU(output, output, 64));
    }
    append_halt(code, kEntryAddr);
    REQUIRE(kEntryAddr + code.size() * 4 < functions[0] - 0x1000);
    sections.push_back({kEntryAddr, code});

    DynarecTestConfig tcfg;
    for (uint8_t r = 1; r < 8; ++r)
        tcfg.initial_reg[r] = static_cast<int64_t>((static_cast<uint64_t>(rng()) << 32) | rng());
    tcfg.rdram_check_words = (steps + 1) * 16;

    auto &state = Core::R4300::g_state;
    const auto previous_rom = state.rom;
    state.rom.data = reinterpret_cast<decltype(state.rom.data)>(rom.data());
    state.rom.size = rom.size() * 4;
    g_reused_fragments = 0;
    g_entered_parts = 0;
    env.verify_equivalent(sections, tcfg);
    tcfg.keep_blocks = true;
    env.run_once(sections, tcfg, ExecEngine::Dynarec);
    check_code_cache();
    Core::R4300::free_blocks();
    state.rom = previous_rom;
    // Otherwise this doesn't test anything.
    CHECK(g_reused_fragments > 0);
    CHECK(g_entered_parts > 0);
}
#endif
