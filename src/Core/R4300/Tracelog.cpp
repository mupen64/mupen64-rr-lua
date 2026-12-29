/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Tracelog.hpp"

#include <Common/IOUtils.hpp>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "Disasm.hpp"
#include "Interpreter/PureInterp.hpp"
#include "R4300.hpp"
#include <R4300/Precomp.hpp>
#include "R4300/BlockCache.hpp"

namespace Core::Tracelog
{
namespace
{
struct TracelogInternal
{
    bool enabled{};
    bool use_binary{};
    FILE *log_file{};
    char buffer[0x10000]{};
    char *cursor = buffer;
};

TracelogInternal g_tracelogi;
} // namespace

bool active()
{
    return g_tracelogi.enabled;
}

void flush_buf()
{
    fwrite(g_tracelogi.buffer, 1, g_tracelogi.cursor - g_tracelogi.buffer, g_tracelogi.log_file);
    g_tracelogi.cursor = g_tracelogi.buffer;
}

void write_buf()
{
    const char *const buflength = g_tracelogi.buffer + sizeof(g_tracelogi.buffer) - 512;
    if (g_tracelogi.cursor >= buflength)
    {
        flush_buf();
    }
}

void log_bin(uint32_t pc, uint32_t w)
{
    char *&p = g_tracelogi.cursor;
    Disasm::INSTDECODE decode;
    // little endian
    const auto write_value = [&p](uint32_t value) {
        std::memcpy(p, &value, sizeof(value));
        p += sizeof(value);
    };
    const auto write_cpu = [&](int32_t index) { write_value(R4300::g_state.reg[index]); };
    const auto write_fpu = [&](int32_t index) {
        uint32_t bits;
        std::memcpy(&bits, R4300::g_state.reg_cop1_simple[index], sizeof(bits));
        write_value(bits);
    };

    Disasm::DecodeInstruction(w, &decode);
    write_value(pc);
    write_value(w);
    Disasm::INSTOPERAND &o = decode.operand;
    switch (decode.format)
    {
    case Disasm::INSTF_NONE:
        write_value(0);
        write_value(0);
        break;
    case Disasm::INSTF_J:
    case Disasm::INSTF_0BRANCH:
        write_value(0);
        write_value(0);
        break;
    case Disasm::INSTF_LUI:
        write_value(0);
        write_value(0);
        break;
    case Disasm::INSTF_1BRANCH:
    case Disasm::INSTF_JR:
    case Disasm::INSTF_ISIGN:
    case Disasm::INSTF_IUNSIGN:
        write_cpu(o.i.rs);
        write_value(0);
        break;
    case Disasm::INSTF_2BRANCH:
        write_cpu(o.i.rs);
        write_cpu(o.i.rt);
        break;
    case Disasm::INSTF_ADDRW:
        write_value(R4300::g_state.reg[o.i.rs] + (int16_t)o.i.immediate);
        write_cpu(o.i.rt);
        break;
    case Disasm::INSTF_ADDRR:
        write_value(R4300::g_state.reg[o.i.rs] + (int16_t)o.i.immediate);
        write_value(0);
        break;
    case Disasm::INSTF_LFW:
        write_value(R4300::g_state.reg[o.lf.base] + (int16_t)o.lf.offset);
        write_fpu(o.lf.ft);
        break;
    case Disasm::INSTF_LFR:
        write_value(R4300::g_state.reg[o.lf.base] + (int16_t)o.lf.offset);
        write_value(0);
        break;
    case Disasm::INSTF_R1:
        write_cpu(o.r.rd);
        write_value(0);
        break;
    case Disasm::INSTF_R2:
        write_cpu(o.i.rs);
        write_cpu(o.i.rt);
        break;
    case Disasm::INSTF_R3:
        write_cpu(o.i.rs);
        write_cpu(o.i.rt);
        break;
    case Disasm::INSTF_MTC0:
    case Disasm::INSTF_MTC1:
    case Disasm::INSTF_SA:
        write_cpu(o.r.rt);
        write_value(0);
        break;
    case Disasm::INSTF_R2F:
        write_fpu(o.cf.fs);
        write_value(0);
        break;
    case Disasm::INSTF_R3F:
    case Disasm::INSTF_C:
        write_fpu(o.cf.fs);
        write_fpu(o.cf.ft);
        break;
    case Disasm::INSTF_MFC0:
        write_value(0);
        write_value(0);
        break;
    case Disasm::INSTF_MFC1:
        write_fpu(((uint8_t)o.r.rs));
        write_value(0);
        break;
    case Disasm::INSTF_COUNT:
        break;
    }
    write_buf();
}

void log(uint32_t pc, uint32_t w)
{
    char *&p = g_tracelogi.cursor;
    Disasm::INSTDECODE decode;
    const char *const x = "0123456789abcdef";
    const auto write_hex = [&p, x](uint32_t value) {
        for (int shift = 28; shift >= 0; shift -= 4) *p++ = x[(value >> shift) & 0xF];
    };

    Disasm::DecodeInstruction(w, &decode);
    write_hex(pc);
    *(p++) = ':';
    *(p++) = ' ';
    write_hex(w);
    *(p++) = ' ';
    const char *ps = p;
    if (w == 0x00000000)
    {
        *(p++) = 'n';
        *(p++) = 'o';
        *(p++) = 'p';
    }
    else
    {
        for (const char *q = Disasm::GetOpecodeString(&decode); *q; q++)
        {
            *(p++) = *q;
        }
        *(p++) = ' ';
        p = Disasm::GetOperandString(p, &decode, pc);
    }
    for (int32_t i = p - ps + 3; i < 24; i += 4)
    {
        *(p++) = '\t';
    }
    *(p++) = ';';
    Disasm::INSTOPERAND &o = decode.operand;
    const auto write_cpu = [&](int32_t index) {
        if (index == 0) return;
        for (const char *name = Disasm::CPURegisterName[index]; *name; ++name) *p++ = *name;
        *p++ = '=';
        write_hex(R4300::g_state.reg[index]);
    };
    const auto write_cpu_pair = [&](int32_t first, int32_t second) {
        write_cpu(first);
        if (first != second && second != 0)
        {
            *p++ = ',';
            write_cpu(second);
        }
    };
    const auto write_fpu = [&](int32_t index) {
        *p++ = 'f';
        *p++ = x[index / 10];
        *p++ = x[index % 10];
        *p++ = '=';
        p += snprintf(
            p, sizeof(g_tracelogi.buffer) - (p - g_tracelogi.buffer), "%f", *R4300::g_state.reg_cop1_simple[index]);
    };
    const auto write_fpu_pair = [&](int32_t first, int32_t second) {
        write_fpu(first);
        if (first != second)
        {
            *p++ = ',';
            write_fpu(second);
        }
    };

    if (R4300::g_state.delay_slot)
    {
        *(p++) = '#';
    }
    switch (decode.format)
    {
    case Disasm::INSTF_NONE:
        break;
    case Disasm::INSTF_J:
    case Disasm::INSTF_0BRANCH:
        break;
    case Disasm::INSTF_LUI:
        break;
    case Disasm::INSTF_1BRANCH:
    case Disasm::INSTF_JR:
    case Disasm::INSTF_ISIGN:
    case Disasm::INSTF_IUNSIGN:
        write_cpu(o.i.rs);
        break;
    case Disasm::INSTF_2BRANCH:
        write_cpu_pair(o.i.rs, o.i.rt);
        break;
    case Disasm::INSTF_ADDRW:
        write_cpu(o.i.rt);
        if (o.i.rt != 0)
        {
            *p++ = ',';
        }
    case Disasm::INSTF_ADDRR:
        *(p++) = '@';
        *(p++) = '=';
        write_hex(R4300::g_state.reg[o.i.rs] + (int16_t)o.i.immediate);
        break;
    case Disasm::INSTF_LFW:
        write_fpu(o.lf.ft);
        *p++ = ',';
    case Disasm::INSTF_LFR:
        *(p++) = '@';
        *(p++) = '=';
        write_hex(R4300::g_state.reg[o.lf.base] + (int16_t)o.lf.offset);
        break;
    case Disasm::INSTF_R1:
        write_cpu(o.r.rd);
        break;
    case Disasm::INSTF_R2:
        write_cpu_pair(o.i.rs, o.i.rt);
        break;
    case Disasm::INSTF_R3:
        write_cpu_pair(o.i.rs, o.i.rt);
        break;
    case Disasm::INSTF_MTC0:
    case Disasm::INSTF_MTC1:
    case Disasm::INSTF_SA:
        write_cpu(o.r.rt);
        break;
    case Disasm::INSTF_R2F:
        write_fpu(o.cf.fs);
        break;
    case Disasm::INSTF_R3F:
    case Disasm::INSTF_C:
        write_fpu_pair(o.cf.fs, o.cf.ft);
        break;
    case Disasm::INSTF_MFC0:
        break;
    case Disasm::INSTF_MFC1:
        write_fpu(((uint8_t)o.r.rs));
        break;
    case Disasm::INSTF_COUNT:
        break;
    }
    *(p++) = '\n';

    write_buf();
}

void log_pure()
{
    if (!g_tracelogi.use_binary)
    {
        log(PureInterp::g_state.address, R4300::g_state.vr_op);
    }
    else
    {
        log_bin(PureInterp::g_state.address, R4300::g_state.vr_op);
    }
}

void log_interp_ops()
{
    if (g_tracelogi.enabled)
    {
        if (!g_tracelogi.use_binary)
        {
            log(R4300::g_state.PC->addr, R4300::g_state.PC->src);
        }
        else
        {
            log_bin(R4300::g_state.PC->addr, R4300::g_state.PC->src);
        }
    }
    R4300::g_state.PC->s_ops();
}

void start(std::filesystem::path path, bool binary, bool append)
{
    g_tracelogi.use_binary = binary;
    IOUtils::path_fopen_s(g_tracelogi.log_file, path, "wb");

    g_tracelogi.enabled = true;
    if (R4300::g_state.interpcore == 0)
    {
        R4300::recompile(UINT32_MAX);
    }
}

void stop()
{
    g_tracelogi.enabled = false;
    flush_buf();
    fclose(g_tracelogi.log_file);
}
} // namespace Core::Tracelog
