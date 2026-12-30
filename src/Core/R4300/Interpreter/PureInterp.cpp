/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Core/Types.hpp"
#include "R4300/InstructionDecode.hpp"
#include <Core.hpp>
#include <Core/API.hpp>
#include <Memory/Memory.hpp>
#include <Memory/TLB.hpp>
#include <R4300/Cop1Helpers.hpp>
#include <R4300/Debug.hpp>
#include <R4300/Exception.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Interpreter/PureInterp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Rom.hpp>
#include <R4300/Tracelog.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>

namespace Core::PureInterp
{
PureInterpreterState g_state;

void prefetch();

namespace
{
struct PureInterpreterInternal
{
    R4300::precomp_instr decoded_instruction{};
};

PureInterpreterInternal g_pure_interpreter_internal;

extern void (*const interp_ops[64])();
} // namespace

static void NI()
{
    R4300::raise_reserved_instruction();
}

static uint64_t *load_target(int64_t *rt, uint64_t &sink)
{
    return rt == R4300::g_state.reg ? &sink : reinterpret_cast<uint64_t *>(rt);
}

static void SLL()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
    {
        R4300::rrd32() = (uint32_t)(R4300::rrt32()) << R4300::rsa();
        R4300::sign_extended(R4300::rrd());
    }
    g_state.address += 4;
}

static void SRL()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
    {
        R4300::rrd32() = (uint32_t)R4300::rrt32() >> R4300::rsa();
        R4300::sign_extended(R4300::rrd());
    }
    g_state.address += 4;
}

static void SRA()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
    {
        R4300::rrd32() = static_cast<int32_t>(R4300::rrt() >> R4300::rsa());
        R4300::sign_extended(R4300::rrd());
    }
    g_state.address += 4;
}

static void SLLV()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
    {
        R4300::rrd32() = (uint32_t)(R4300::rrt32()) << (R4300::rrs32() & 0x1F);
        R4300::sign_extended(R4300::rrd());
    }
    g_state.address += 4;
}

static void SRLV()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
    {
        R4300::rrd32() = (uint32_t)R4300::rrt32() >> (R4300::rrs32() & 0x1F);
        R4300::sign_extended(R4300::rrd());
    }
    g_state.address += 4;
}

static void SRAV()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
    {
        R4300::rrd32() = static_cast<int32_t>(R4300::rrt() >> (R4300::rrs32() & 0x1F));
        R4300::sign_extended(R4300::rrd());
    }
    g_state.address += 4;
}

static void JR()
{
    R4300::g_state.local_rs32 = R4300::irs32();
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (static_cast<uint32_t>(R4300::g_state.local_rs32) & 3u)
    {
        Exception::address_error_exception(static_cast<uint32_t>(R4300::g_state.local_rs32), 2);
        return;
    }
    g_state.address = R4300::g_state.local_rs32;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void JALR()
{
    uint64_t *dest = (uint64_t *)R4300::g_state.PC->f.r.rd;
    R4300::g_state.local_rs32 = R4300::rrs32();
    // The delay slot already sees the new link register.
    if (dest != reinterpret_cast<uint64_t *>(R4300::g_state.reg))
        *dest = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (!R4300::g_state.skip_jump)
    {
        if (static_cast<uint32_t>(R4300::g_state.local_rs32) & 3u)
        {
            Exception::address_error_exception(static_cast<uint32_t>(R4300::g_state.local_rs32), 2);
            return;
        }

        g_state.address = R4300::g_state.local_rs32;
    }
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void SYSCALL()
{
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | (8u << 2);
    Exception::exception_general();
}

static void BREAK()
{
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | (9u << 2);
    Exception::exception_general();
}

static void raise_trap()
{
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | (13u << 2);
    Exception::exception_general();
}

static void SYNC()
{
#ifdef LUA_BREAKPOINTSYNC_PURE
    LuaBreakpointSyncPure();
#else
    g_state.address += 4;
#endif
}

static void MFHI()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::g_state.hi;
    g_state.address += 4;
}

static void MTHI()
{
    R4300::g_state.hi = R4300::rrs();
    g_state.address += 4;
}

static void MFLO()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::g_state.lo;
    g_state.address += 4;
}

static void MTLO()
{
    R4300::g_state.lo = R4300::rrs();
    g_state.address += 4;
}

static void DSLLV()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrt() << (R4300::rrs32() & 0x3F);
    g_state.address += 4;
}

static void DSRLV()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
        R4300::rrd() = (uint64_t)R4300::rrt() >> (R4300::rrs32() & 0x3F);
    g_state.address += 4;
}

static void DSRAV()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
        R4300::rrd() = (int64_t)R4300::rrt() >> (R4300::rrs32() & 0x3F);
    g_state.address += 4;
}

static void MULT()
{
    const int64_t temp = R4300::mult_word(R4300::rrs(), R4300::rrt());
    R4300::g_state.hi = temp >> 32;
    R4300::g_state.lo = temp;
    R4300::sign_extended(R4300::g_state.lo);
    g_state.address += 4;
}

static void MULTU()
{
    uint64_t temp;
    temp = (uint32_t)R4300::rrs() * (uint64_t)((uint32_t)R4300::rrt());
    R4300::g_state.hi = (int64_t)temp >> 32;
    R4300::g_state.lo = temp;
    R4300::sign_extended(R4300::g_state.lo);
    g_state.address += 4;
}

static void DIV()
{
    if (!R4300::rrt32())
    {
        R4300::g_state.lo = (R4300::rrs32() < 0) ? 1 : -1;
        R4300::g_state.hi = R4300::rrs32();
    }
    else if (R4300::rrs32() == INT32_MIN && R4300::rrt32() == -1)
    {
        R4300::g_state.lo = INT32_MIN;
        R4300::g_state.hi = 0;
    }
    else
    {
        R4300::g_state.lo = R4300::rrs32() / R4300::rrt32();
        R4300::g_state.hi = R4300::rrs32() % R4300::rrt32();
    }
    R4300::sign_extended(R4300::g_state.lo);
    R4300::sign_extended(R4300::g_state.hi);
    g_state.address += 4;
}

static void DIVU()
{
    if (!R4300::rrt32())
    {
        R4300::g_state.lo = -1;
        R4300::g_state.hi = static_cast<int32_t>(R4300::rrs32());
    }
    else
    {
        R4300::g_state.lo =
            static_cast<int32_t>(static_cast<uint32_t>(R4300::rrs32()) / static_cast<uint32_t>(R4300::rrt32()));
        R4300::g_state.hi =
            static_cast<int32_t>(static_cast<uint32_t>(R4300::rrs32()) % static_cast<uint32_t>(R4300::rrt32()));
    }
    R4300::sign_extended(R4300::g_state.lo);
    R4300::sign_extended(R4300::g_state.hi);
    g_state.address += 4;
}

static void DMULT()
{
    uint64_t op1, op2, op3, op4;
    uint64_t result1, result2, result3, result4;
    uint64_t temp1, temp2, temp3, temp4;
    int32_t sign = 0;

    if (R4300::rrs() < 0)
    {
        op2 = -R4300::rrs();
        sign = 1 - sign;
    }
    else
        op2 = R4300::rrs();
    if (R4300::rrt() < 0)
    {
        op4 = -R4300::rrt();
        sign = 1 - sign;
    }
    else
        op4 = R4300::rrt();

    op1 = op2 & 0xFFFFFFFF;
    op2 = (op2 >> 32) & 0xFFFFFFFF;
    op3 = op4 & 0xFFFFFFFF;
    op4 = (op4 >> 32) & 0xFFFFFFFF;

    temp1 = op1 * op3;
    temp2 = (temp1 >> 32) + op1 * op4;
    temp3 = op2 * op3;
    temp4 = (temp3 >> 32) + op2 * op4;

    result1 = temp1 & 0xFFFFFFFF;
    result2 = temp2 + (temp3 & 0xFFFFFFFF);
    result3 = (result2 >> 32) + temp4;
    result4 = (result3 >> 32);

    R4300::g_state.lo = result1 | (result2 << 32);
    R4300::g_state.hi = (result3 & 0xFFFFFFFF) | (result4 << 32);
    if (sign)
    {
        R4300::g_state.hi = ~R4300::g_state.hi;
        if (!R4300::g_state.lo)
            R4300::g_state.hi++;
        else
            R4300::g_state.lo = ~R4300::g_state.lo + 1;
    }
    g_state.address += 4;
}

static void DMULTU()
{
    uint64_t op1, op2, op3, op4;
    uint64_t result1, result2, result3, result4;
    uint64_t temp1, temp2, temp3, temp4;

    op1 = R4300::rrs() & 0xFFFFFFFF;
    op2 = (R4300::rrs() >> 32) & 0xFFFFFFFF;
    op3 = R4300::rrt() & 0xFFFFFFFF;
    op4 = (R4300::rrt() >> 32) & 0xFFFFFFFF;

    temp1 = op1 * op3;
    temp2 = (temp1 >> 32) + op1 * op4;
    temp3 = op2 * op3;
    temp4 = (temp3 >> 32) + op2 * op4;

    result1 = temp1 & 0xFFFFFFFF;
    result2 = temp2 + (temp3 & 0xFFFFFFFF);
    result3 = (result2 >> 32) + temp4;
    result4 = (result3 >> 32);

    R4300::g_state.lo = result1 | (result2 << 32);
    R4300::g_state.hi = (result3 & 0xFFFFFFFF) | (result4 << 32);

    g_state.address += 4;
}

static void DDIV()
{
    if (!R4300::rrt())
    {
        R4300::g_state.lo = (R4300::rrs() < 0) ? 1 : -1;
        R4300::g_state.hi = R4300::rrs();
    }
    else if (R4300::rrs() == INT64_MIN && R4300::rrt() == -1)
    {
        R4300::g_state.lo = INT64_MIN;
        R4300::g_state.hi = 0;
    }
    else
    {
        R4300::g_state.lo = (int64_t)R4300::rrs() / (int64_t)R4300::rrt();
        R4300::g_state.hi = (int64_t)R4300::rrs() % (int64_t)R4300::rrt();
    }
    g_state.address += 4;
}

static void DDIVU()
{
    if (!R4300::rrt())
    {
        R4300::g_state.lo = -1;
        R4300::g_state.hi = R4300::rrs();
    }
    else
    {
        R4300::g_state.lo = (uint64_t)R4300::rrs() / (uint64_t)R4300::rrt();
        R4300::g_state.hi = (uint64_t)R4300::rrs() % (uint64_t)R4300::rrt();
    }
    g_state.address += 4;
}

static void ADD()
{
    int64_t result;
    if (R4300::add_overflows(R4300::rrs32(), R4300::rrt32(), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = result;
    g_state.address += 4;
}

static void ADDU()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
    {
        R4300::rrd32() = R4300::rrs32() + R4300::rrt32();
        R4300::sign_extended(R4300::rrd());
    }
    g_state.address += 4;
}

static void SUB()
{
    int64_t result;
    if (R4300::sub_overflows(R4300::rrs32(), R4300::rrt32(), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = result;
    g_state.address += 4;
}

static void SUBU()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
    {
        R4300::rrd32() = R4300::rrs32() - R4300::rrt32();
        R4300::sign_extended(R4300::rrd());
    }
    g_state.address += 4;
}

static void AND()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrs() & R4300::rrt();
    g_state.address += 4;
}

static void OR()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrs() | R4300::rrt();
    g_state.address += 4;
}

static void XOR()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrs() ^ R4300::rrt();
    g_state.address += 4;
}

static void NOR()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = ~(R4300::rrs() | R4300::rrt());
    g_state.address += 4;
}

static void SLT()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrs() < R4300::rrt() ? 1 : 0;
    g_state.address += 4;
}

static void SLTU()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg)
        R4300::rrd() = (uint64_t)R4300::rrs() < (uint64_t)R4300::rrt() ? 1 : 0;
    g_state.address += 4;
}

static void DADD()
{
    int64_t result;
    if (R4300::add_overflows(R4300::rrs(), R4300::rrt(), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = result;
    g_state.address += 4;
}

static void DADDU()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrs() + R4300::rrt();
    g_state.address += 4;
}

static void DSUB()
{
    int64_t result;
    if (R4300::sub_overflows(R4300::rrs(), R4300::rrt(), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = result;
    g_state.address += 4;
}

static void DSUBU()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrs() - R4300::rrt();
    g_state.address += 4;
}

static void TGE()
{
    if (R4300::rrs() >= R4300::rrt())
        raise_trap();
    else
        g_state.address += 4;
}

static void TGEU()
{
    if (static_cast<uint64_t>(R4300::rrs()) >= static_cast<uint64_t>(R4300::rrt()))
        raise_trap();
    else
        g_state.address += 4;
}

static void TLT()
{
    if (R4300::rrs() < R4300::rrt())
        raise_trap();
    else
        g_state.address += 4;
}

static void TLTU()
{
    if (static_cast<uint64_t>(R4300::rrs()) < static_cast<uint64_t>(R4300::rrt()))
        raise_trap();
    else
        g_state.address += 4;
}

static void TEQ()
{
    if (R4300::rrs() == R4300::rrt())
        raise_trap();
    else
        g_state.address += 4;
}

static void TNE()
{
    if (R4300::rrs() != R4300::rrt())
        raise_trap();
    else
        g_state.address += 4;
}

static void TGEI()
{
    if (R4300::irs() >= static_cast<int64_t>(R4300::iimmediate()))
        raise_trap();
    else
        g_state.address += 4;
}

static void TGEIU()
{
    if (static_cast<uint64_t>(R4300::irs()) >= static_cast<uint64_t>(static_cast<int64_t>(R4300::iimmediate())))
        raise_trap();
    else
        g_state.address += 4;
}

static void TLTI()
{
    if (R4300::irs() < static_cast<int64_t>(R4300::iimmediate()))
        raise_trap();
    else
        g_state.address += 4;
}

static void TLTIU()
{
    if (static_cast<uint64_t>(R4300::irs()) < static_cast<uint64_t>(static_cast<int64_t>(R4300::iimmediate())))
        raise_trap();
    else
        g_state.address += 4;
}

static void TEQI()
{
    if (R4300::irs() == static_cast<int64_t>(R4300::iimmediate()))
        raise_trap();
    else
        g_state.address += 4;
}

static void TNEI()
{
    if (R4300::irs() != static_cast<int64_t>(R4300::iimmediate()))
        raise_trap();
    else
        g_state.address += 4;
}

static void DSLL()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrt() << R4300::rsa();
    g_state.address += 4;
}

static void DSRL()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = (uint64_t)R4300::rrt() >> R4300::rsa();
    g_state.address += 4;
}

static void DSRA()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrt() >> R4300::rsa();
    g_state.address += 4;
}

static void DSLL32()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = R4300::rrt() << (32 + R4300::rsa());
    g_state.address += 4;
}

static void DSRL32()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = (uint64_t)R4300::rrt() >> (32 + R4300::rsa());
    g_state.address += 4;
}

static void DSRA32()
{
    if (R4300::g_state.PC->f.r.rd != R4300::g_state.reg) R4300::rrd() = (int64_t)R4300::rrt() >> (32 + R4300::rsa());
    g_state.address += 4;
}

static constexpr void (*interp_special[64])(void) = {SLL, NI, SRL, SRA, SLLV, NI, SRLV, SRAV, JR, JALR, NI, NI, SYSCALL,
    BREAK, NI, SYNC, MFHI, MTHI, MFLO, MTLO, DSLLV, NI, DSRLV, DSRAV, MULT, MULTU, DIV, DIVU, DMULT, DMULTU, DDIV,
    DDIVU, ADD, ADDU, SUB, SUBU, AND, OR, XOR, NOR, NI, NI, SLT, SLTU, DADD, DADDU, DSUB, DSUBU, TGE, TGEU, TLT, TLTU,
    TEQ, NI, TNE, NI, DSLL, NI, DSRL, DSRA, DSLL32, NI, DSRL32, DSRA32};

static void BLTZ()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::g_state.local_rs < 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (R4300::g_state.local_rs < 0) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BGEZ()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::g_state.local_rs >= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (R4300::g_state.local_rs >= 0) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BLTZL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::irs() < 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (R4300::irs() < 0)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BGEZL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::irs() >= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (R4300::irs() >= 0)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BLTZAL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    R4300::g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::g_state.local_rs < 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (R4300::g_state.local_rs < 0) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BGEZAL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    R4300::g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::g_state.local_rs >= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (R4300::g_state.local_rs >= 0) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BLTZALL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    R4300::g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::g_state.local_rs < 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (R4300::g_state.local_rs < 0)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BGEZALL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    R4300::g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::g_state.local_rs >= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (R4300::g_state.local_rs >= 0)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static constexpr void (*interp_regimm[32])(void) = {BLTZ, BGEZ, BLTZL, BGEZL, NI, NI, NI, NI, TGEI, TGEIU, TLTI, TLTIU,
    TEQI, NI, TNEI, NI, BLTZAL, BGEZAL, BLTZALL, BGEZALL, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI};

static void TLBR()
{
    int32_t index;
    index = R4300::Index() & 0x1F;
    R4300::PageMask() = R4300::g_state.tlb_e[index].mask << 13;
    R4300::EntryHi() = ((R4300::g_state.tlb_e[index].vpn2 << 13) | R4300::g_state.tlb_e[index].asid);
    R4300::EntryLo0() = (R4300::g_state.tlb_e[index].pfn_even << 6) | (R4300::g_state.tlb_e[index].c_even << 3) |
                        (R4300::g_state.tlb_e[index].d_even << 2) | (R4300::g_state.tlb_e[index].v_even << 1) |
                        R4300::g_state.tlb_e[index].g;
    R4300::EntryLo1() = (R4300::g_state.tlb_e[index].pfn_odd << 6) | (R4300::g_state.tlb_e[index].c_odd << 3) |
                        (R4300::g_state.tlb_e[index].d_odd << 2) | (R4300::g_state.tlb_e[index].v_odd << 1) |
                        R4300::g_state.tlb_e[index].g;
    g_state.address += 4;
}

static void clear_tlb_pages(uint32_t start, uint32_t end, bool writable)
{
    if (start >= end) return;

    const uint32_t first_page = start >> 12;
    const uint32_t page_count = ((end - 1) >> 12) - first_page + 1;
    std::fill_n(R4300::g_state.tlb_lut_r + first_page, page_count, 0);
    if (writable) std::fill_n(R4300::g_state.tlb_lut_w + first_page, page_count, 0);
}

static void TLBWI()
{
    if (R4300::g_state.tlb_e[R4300::Index() & 0x3F].v_even)
        clear_tlb_pages(R4300::g_state.tlb_e[R4300::Index() & 0x3F].start_even,
            R4300::g_state.tlb_e[R4300::Index() & 0x3F].end_even, R4300::g_state.tlb_e[R4300::Index() & 0x3F].d_even);
    if (R4300::g_state.tlb_e[R4300::Index() & 0x3F].v_odd)
        clear_tlb_pages(R4300::g_state.tlb_e[R4300::Index() & 0x3F].start_odd,
            R4300::g_state.tlb_e[R4300::Index() & 0x3F].end_odd, R4300::g_state.tlb_e[R4300::Index() & 0x3F].d_odd);
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].g = (R4300::EntryLo0() & R4300::EntryLo1() & 1);
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].pfn_even = (R4300::EntryLo0() & 0x3FFFFFC0) >> 6;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].pfn_odd = (R4300::EntryLo1() & 0x3FFFFFC0) >> 6;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].c_even = (R4300::EntryLo0() & 0x38) >> 3;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].c_odd = (R4300::EntryLo1() & 0x38) >> 3;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].d_even = (R4300::EntryLo0() & 0x4) >> 2;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].d_odd = (R4300::EntryLo1() & 0x4) >> 2;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].v_even = (R4300::EntryLo0() & 0x2) >> 1;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].v_odd = (R4300::EntryLo1() & 0x2) >> 1;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].asid = (R4300::EntryHi() & 0xFF);
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].vpn2 = (R4300::EntryHi() & 0xFFFFE000) >> 13;
    // tlb_e[Index&0x3F].r = (EntryHi & 0xC000000000000000LL) >> 62;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].mask = (R4300::PageMask() & 0x1FFE000) >> 13;

    R4300::g_state.tlb_e[R4300::Index() & 0x3F].start_even = R4300::g_state.tlb_e[R4300::Index() & 0x3F].vpn2 << 13;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].end_even = R4300::g_state.tlb_e[R4300::Index() & 0x3F].start_even +
                                                           (R4300::g_state.tlb_e[R4300::Index() & 0x3F].mask << 12) +
                                                           0xFFF;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].phys_even = R4300::g_state.tlb_e[R4300::Index() & 0x3F].pfn_even << 12;

    if (R4300::g_state.tlb_e[R4300::Index() & 0x3F].v_even)
        TLB::map_tlb_pages(R4300::g_state.tlb_e[R4300::Index() & 0x3F].start_even,
            R4300::g_state.tlb_e[R4300::Index() & 0x3F].end_even, R4300::g_state.tlb_e[R4300::Index() & 0x3F].phys_even,
            R4300::g_state.tlb_e[R4300::Index() & 0x3F].d_even);

    R4300::g_state.tlb_e[R4300::Index() & 0x3F].start_odd = R4300::g_state.tlb_e[R4300::Index() & 0x3F].end_even + 1;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].end_odd = R4300::g_state.tlb_e[R4300::Index() & 0x3F].start_odd +
                                                          (R4300::g_state.tlb_e[R4300::Index() & 0x3F].mask << 12) +
                                                          0xFFF;
    R4300::g_state.tlb_e[R4300::Index() & 0x3F].phys_odd = R4300::g_state.tlb_e[R4300::Index() & 0x3F].pfn_odd << 12;

    if (R4300::g_state.tlb_e[R4300::Index() & 0x3F].v_odd)
        TLB::map_tlb_pages(R4300::g_state.tlb_e[R4300::Index() & 0x3F].start_odd,
            R4300::g_state.tlb_e[R4300::Index() & 0x3F].end_odd, R4300::g_state.tlb_e[R4300::Index() & 0x3F].phys_odd,
            R4300::g_state.tlb_e[R4300::Index() & 0x3F].d_odd);
    g_state.address += 4;
}

static void TLBWR()
{
    R4300::update_count();
    R4300::Random() = (R4300::Count() / 2 % (32 - R4300::Wired())) + R4300::Wired();
    if (R4300::g_state.tlb_e[R4300::Random()].v_even)
        clear_tlb_pages(R4300::g_state.tlb_e[R4300::Random()].start_even,
            R4300::g_state.tlb_e[R4300::Random()].end_even, R4300::g_state.tlb_e[R4300::Random()].d_even);
    if (R4300::g_state.tlb_e[R4300::Random()].v_odd)
        clear_tlb_pages(R4300::g_state.tlb_e[R4300::Random()].start_odd, R4300::g_state.tlb_e[R4300::Random()].end_odd,
            R4300::g_state.tlb_e[R4300::Random()].d_odd);
    R4300::g_state.tlb_e[R4300::Random()].g = (R4300::EntryLo0() & R4300::EntryLo1() & 1);
    R4300::g_state.tlb_e[R4300::Random()].pfn_even = (R4300::EntryLo0() & 0x3FFFFFC0) >> 6;
    R4300::g_state.tlb_e[R4300::Random()].pfn_odd = (R4300::EntryLo1() & 0x3FFFFFC0) >> 6;
    R4300::g_state.tlb_e[R4300::Random()].c_even = (R4300::EntryLo0() & 0x38) >> 3;
    R4300::g_state.tlb_e[R4300::Random()].c_odd = (R4300::EntryLo1() & 0x38) >> 3;
    R4300::g_state.tlb_e[R4300::Random()].d_even = (R4300::EntryLo0() & 0x4) >> 2;
    R4300::g_state.tlb_e[R4300::Random()].d_odd = (R4300::EntryLo1() & 0x4) >> 2;
    R4300::g_state.tlb_e[R4300::Random()].v_even = (R4300::EntryLo0() & 0x2) >> 1;
    R4300::g_state.tlb_e[R4300::Random()].v_odd = (R4300::EntryLo1() & 0x2) >> 1;
    R4300::g_state.tlb_e[R4300::Random()].asid = (R4300::EntryHi() & 0xFF);
    R4300::g_state.tlb_e[R4300::Random()].vpn2 = (R4300::EntryHi() & 0xFFFFE000) >> 13;
    // tlb_e[Random].r = (EntryHi & 0xC000000000000000LL) >> 62;
    R4300::g_state.tlb_e[R4300::Random()].mask = (R4300::PageMask() & 0x1FFE000) >> 13;

    R4300::g_state.tlb_e[R4300::Random()].start_even = R4300::g_state.tlb_e[R4300::Random()].vpn2 << 13;
    R4300::g_state.tlb_e[R4300::Random()].end_even =
        R4300::g_state.tlb_e[R4300::Random()].start_even + (R4300::g_state.tlb_e[R4300::Random()].mask << 12) + 0xFFF;
    R4300::g_state.tlb_e[R4300::Random()].phys_even = R4300::g_state.tlb_e[R4300::Random()].pfn_even << 12;

    if (R4300::g_state.tlb_e[R4300::Random()].v_even)
        TLB::map_tlb_pages(R4300::g_state.tlb_e[R4300::Random()].start_even,
            R4300::g_state.tlb_e[R4300::Random()].end_even, R4300::g_state.tlb_e[R4300::Random()].phys_even,
            R4300::g_state.tlb_e[R4300::Random()].d_even);
    R4300::g_state.tlb_e[R4300::Random()].start_odd = R4300::g_state.tlb_e[R4300::Random()].end_even + 1;
    R4300::g_state.tlb_e[R4300::Random()].end_odd =
        R4300::g_state.tlb_e[R4300::Random()].start_odd + (R4300::g_state.tlb_e[R4300::Random()].mask << 12) + 0xFFF;
    R4300::g_state.tlb_e[R4300::Random()].phys_odd = R4300::g_state.tlb_e[R4300::Random()].pfn_odd << 12;

    if (R4300::g_state.tlb_e[R4300::Random()].v_odd)
        TLB::map_tlb_pages(R4300::g_state.tlb_e[R4300::Random()].start_odd,
            R4300::g_state.tlb_e[R4300::Random()].end_odd, R4300::g_state.tlb_e[R4300::Random()].phys_odd,
            R4300::g_state.tlb_e[R4300::Random()].d_odd);
    g_state.address += 4;
}

static void TLBP()
{
    int32_t i;
    R4300::Index() |= 0x80000000;
    for (i = 0; i < 32; i++)
    {
        if (((R4300::g_state.tlb_e[i].vpn2 & (~R4300::g_state.tlb_e[i].mask)) ==
                (((R4300::EntryHi() & 0xFFFFE000) >> 13) & (~R4300::g_state.tlb_e[i].mask))) &&
            ((R4300::g_state.tlb_e[i].g) || (R4300::g_state.tlb_e[i].asid == (R4300::EntryHi() & 0xFF))))
        {
            R4300::Index() = i;
            break;
        }
    }
    g_state.address += 4;
}

static void ERET()
{
    R4300::update_count();
    if (R4300::Status() & 0x4u)
    {
        R4300::Status() &= ~0x4u;
        g_state.address = R4300::ErrorEPC();
    }
    else
    {
        R4300::Status() &= ~0x2u;
        g_state.address = R4300::EPC();
    }
    R4300::g_state.llbit = 0;
    Interrupt::check_interrupt();
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void NOP()
{
    g_state.address += 4;
}

static constexpr void (*interp_tlb[64])(void) = {NOP, TLBR, TLBWI, NOP, NOP, NOP, TLBWR, NOP, TLBP, NOP, NOP, NOP, NOP,
    NOP, NOP, NOP, NI, NOP, NOP, NOP, NOP, NOP, NOP, NOP, ERET, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP,
    NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP,
    NOP, NOP, NOP, NOP, NOP};

static void MFC0()
{
    if (R4300::g_state.PC->f.r.rt != R4300::g_state.reg)
    {
        const uint32_t nrd = R4300::g_state.PC->f.r.nrd;
        R4300::rrt32() =
            R4300::is_cop0_computed_reg(nrd) ? R4300::read_cop0_computed(nrd) : R4300::g_state.reg_cop0[nrd];
        R4300::sign_extended(R4300::rrt());
    }
    g_state.address += 4;
}

static void DMFC0()
{
    if (R4300::g_state.PC->f.r.rt != R4300::g_state.reg)
    {
        const uint32_t nrd = R4300::g_state.PC->f.r.nrd;
        R4300::rrt() = R4300::is_cop0_computed_reg(nrd) ? R4300::read_cop0_computed(nrd)
                       : R4300::is_cop0_64bit_reg(nrd)  ? R4300::cop0_get_64(nrd)
                                                        : static_cast<uint64_t>(R4300::g_state.reg_cop0[nrd]);
    }
    g_state.address += 4;
}

static void MTC0()
{
    R4300::g_state.cop0_latch = R4300::rrt();
    switch (R4300::g_state.PC->f.r.nrd)
    {
    case 0: // Index
        R4300::Index() = R4300::rrt() & 0x8000003F;
        break;
    case 1: // Random
        break;
    case 2: // EntryLo0
        R4300::EntryLo0() = R4300::rrt() & 0x3FFFFFFF;
        break;
    case 3: // EntryLo1
        R4300::EntryLo1() = R4300::rrt() & 0x3FFFFFFF;
        break;
    case 4: // Context
        R4300::cop0_set_64(4, (static_cast<uint64_t>(R4300::rrt()) & 0xFFFFFFFFFF800000ULL) |
                                  (R4300::cop0_get_64(4) & 0x00000000007FFFF0ULL));
        break;
    case 5: // PageMask
        R4300::PageMask() = R4300::rrt() & 0x01FFE000;
        break;
    case 6: // Wired
        R4300::Wired() = R4300::rrt() & R4300::cop0_wired_write_mask;
        R4300::Random() = 31;
        break;
    case 8: // BadVAddr
        break;
    case 9: // Count
        R4300::update_count();
        if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        R4300::g_state.debug_count += R4300::Count();
        Interrupt::translate_event_queue(R4300::rrt() & 0xFFFFFFFF);
        R4300::Count() = R4300::rrt() & 0xFFFFFFFF;
        R4300::g_state.debug_count -= R4300::Count();
        break;
    case 10: // EntryHi
        R4300::cop0_set_64(10, static_cast<uint64_t>(R4300::rrt()) & 0xC00000FFFFFFE0FFULL);
        break;
    case 11: // Compare
        R4300::update_count();
        Interrupt::remove_event(Interrupt::COMPARE_INT);
        Interrupt::add_interrupt_event_count(Interrupt::COMPARE_INT, (uint32_t)R4300::rrt());
        R4300::Compare() = R4300::rrt();
        R4300::Cause() = R4300::Cause() & 0xFFFF7FFF; // Timer interrupt is clear
        break;
    case 12: { // Status
        const uint32_t new_status =
            (R4300::Status() & R4300::cop0_status_preserve_mask) | (R4300::rrt32() & R4300::cop0_status_write_mask);
        if ((new_status & 0x04000000) != (R4300::Status() & 0x04000000))
        {
            if (new_status & 0x04000000)
            {
                int32_t i;
                for (i = 0; i < 32; i++)
                {
                    // reg_cop1_fgr_64[i]=reg_cop1_fgr_32[i];
                    R4300::g_state.reg_cop1_double[i] = (double *)&R4300::g_state.reg_cop1_fgr_64[i];
                    R4300::g_state.reg_cop1_simple[i] = (float *)&R4300::g_state.reg_cop1_fgr_64[i];
                }
            }
            else
            {
                int32_t i;
                for (i = 0; i < 32; i++)
                {
                    R4300::g_state.reg_cop1_double[i] = (double *)&R4300::g_state.reg_cop1_fgr_64[i & ~1];
                    R4300::g_state.reg_cop1_simple[i] = (float *)&R4300::g_state.reg_cop1_fgr_64[i & ~1] + (i & 1);
                }
            }
        }
        R4300::Status() = new_status;
        g_state.address += 4;
        Interrupt::check_interrupt();
        R4300::update_count();
        if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        g_state.address -= 4;
        break;
    }
    case 13: // Cause
        R4300::Cause() =
            (R4300::Cause() & ~R4300::cop0_cause_write_mask) | (R4300::rrt32() & R4300::cop0_cause_write_mask);
        g_state.address += 4;
        Interrupt::check_interrupt();
        R4300::update_count();
        if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        g_state.address -= 4;
        break;
    case 14: // EPC
        R4300::cop0_set_64(14, static_cast<uint64_t>(R4300::rrt()));
        break;
    case 15: // PRevID
        break;
    case 16: // Config
        R4300::Config_cop0() =
            (R4300::Config_cop0() & ~R4300::cop0_config_write_mask) | (R4300::rrt32() & R4300::cop0_config_write_mask);
        break;
    case 17: // LLAddr
        R4300::LLAddr() = R4300::rrt();
        break;
    case 18: // WatchLo
        R4300::WatchLo() = R4300::rrt() & 0xFFFFFFFF;
        break;
    case 19: // WatchHi
        R4300::WatchHi() = R4300::rrt() & 0xFFFFFFFF;
        break;
    case 20: // XContext (bits 63:33 are PTEBase R/W; lower 33 bits are R/BadVPN2/0, read-only)
        R4300::cop0_set_64(20, (static_cast<uint64_t>(R4300::rrt()) & 0xFFFFFFFE00000000ULL) |
                                   (R4300::cop0_get_64(20) & 0x00000001FFFFFFF0ULL));
        break;
    case 26: // PErr
        R4300::PErr() = R4300::rrt32() & R4300::cop0_perr_write_mask;
        break;
    case 27: // CacheErr
        break;
    case 28: // TagLo
        R4300::TagLo() = R4300::rrt() & 0x0FFFFFC0;
        break;
    case 29: // TagHi
        R4300::TagHi() = 0;
        break;
    case 30: // ErrorEPC
        R4300::cop0_set_64(30, static_cast<uint64_t>(R4300::rrt()));
        break;
    case 7: // Unused COP0 registers: writes only affect the latch
    case 21:
    case 22:
    case 23:
    case 24:
    case 25:
    case 31:
        break;
    default:
        R4300::critical_stop(std::format("Unknown mtc0 write to {}", R4300::g_state.PC->f.r.nrd));
    }
    g_state.address += 4;
}

static void TLB()
{
    interp_tlb[(R4300::g_state.vr_op & 0x3F)]();
}

static constexpr void (*interp_cop0[32])(void) = {MFC0, DMFC0, NOP, NI, MTC0, MTC0, NOP, NI, NOP, NI, NI, NI, NI, NI,
    NI, NI, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB};

static void BC1F()
{
    int16_t local_immediate = R4300::iimmediate();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if ((R4300::g_state.FCR31 & 0x800000) == 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if ((R4300::g_state.FCR31 & 0x800000) == 0) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BC1T()
{
    int16_t local_immediate = R4300::iimmediate();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if ((R4300::g_state.FCR31 & 0x800000) != 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if ((R4300::g_state.FCR31 & 0x800000) != 0) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BC1FL()
{
    int16_t local_immediate = R4300::iimmediate();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if ((R4300::g_state.FCR31 & 0x800000) == 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if ((R4300::g_state.FCR31 & 0x800000) == 0)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BC1TL()
{
    int16_t local_immediate = R4300::iimmediate();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if ((R4300::g_state.FCR31 & 0x800000) != 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if ((R4300::g_state.FCR31 & 0x800000) != 0)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static constexpr void (*interp_cop1_bc[4])(void) = {BC1F, BC1T, BC1FL, BC1TL};

static void ADD_S()
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cfft()])) return;
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] =
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] + *R4300::g_state.reg_cop1_simple[R4300::cfft()];
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_simple[R4300::cffd()])) return;
    g_state.address += 4;
}

static void SUB_S()
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cfft()])) return;
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] =
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] - *R4300::g_state.reg_cop1_simple[R4300::cfft()];
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_simple[R4300::cffd()])) return;
    g_state.address += 4;
}

static void MUL_S()
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cfft()])) return;
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] =
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] * *R4300::g_state.reg_cop1_simple[R4300::cfft()];
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_simple[R4300::cffd()])) return;
    g_state.address += 4;
}

static void DIV_S()
{
    if ((R4300::g_state.FCR31 & 0x400) && *R4300::g_state.reg_cop1_simple[R4300::cfft()] == 0)
    {
        g_params->log_info("div_s by 0");
    }
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cfft()])) return;
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] =
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] / *R4300::g_state.reg_cop1_simple[R4300::cfft()];
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_simple[R4300::cffd()])) return;
    g_state.address += 4;
}

static void SQRT_S()
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] = sqrt(*R4300::g_state.reg_cop1_simple[R4300::cffs()]);
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_simple[R4300::cffd()])) return;
    g_state.address += 4;
}

static void ABS_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] = fabs(*R4300::g_state.reg_cop1_simple[R4300::cffs()]);
    g_state.address += 4;
}

static void MOV_S()
{
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] = *R4300::g_state.reg_cop1_simple[R4300::cffs()];
    g_state.address += 4;
}

static void NEG_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] = -(*R4300::g_state.reg_cop1_simple[R4300::cffs()]);
    g_state.address += 4;
}

static void ROUND_L_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_NEAREST>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void TRUNC_L_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_TRUNC>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void CEIL_L_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_CEIL>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void FLOOR_L_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_FLOOR>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void ROUND_W_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_NEAREST>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void TRUNC_W_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_TRUNC>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void CEIL_W_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_CEIL>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void FLOOR_W_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_FLOOR>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void CVT_D_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    *R4300::g_state.reg_cop1_double[R4300::cffd()] = *R4300::g_state.reg_cop1_simple[R4300::cffs()];
    g_state.address += 4;
}

static void CVT_W_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::set_rounding();
    R4300::convert_to_integer<int32_t>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_simple[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void CVT_L_S()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_simple[R4300::cffs()])) return;
    R4300::set_rounding();
    R4300::convert_to_integer<int64_t>(
        R4300::g_state.reg_cop1_simple[R4300::cffs()], R4300::g_state.reg_cop1_simple[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void C_F_S()
{
    R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_UN_S()
{
    if (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()]))
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_EQ_S()
{
    if (!std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) &&
        !std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()]) &&
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] == *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_UEQ_S()
{
    if (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()]) ||
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] == *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_OLT_S()
{
    if (!std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) &&
        !std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()]) &&
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] < *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_ULT_S()
{
    if (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()]) ||
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] < *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_OLE_S()
{
    if (!std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) &&
        !std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()]) &&
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] <= *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_ULE_S()
{
    if (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()]) ||
        *R4300::g_state.reg_cop1_simple[R4300::cffs()] <= *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_SF_S()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_NGLE_S()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_SEQ_S()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_simple[R4300::cffs()] == *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_NGL_S()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_simple[R4300::cffs()] == *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_LT_S()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_simple[R4300::cffs()] < *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_NGE_S()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_simple[R4300::cffs()] < *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_LE_S()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_simple[R4300::cffs()] <= *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_NGT_S()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_simple[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_simple[R4300::cffs()] <= *R4300::g_state.reg_cop1_simple[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static constexpr void (*interp_cop1_s[64])(void) = {ADD_S, SUB_S, MUL_S, DIV_S, SQRT_S, ABS_S, MOV_S, NEG_S, ROUND_L_S,
    TRUNC_L_S, CEIL_L_S, FLOOR_L_S, ROUND_W_S, TRUNC_W_S, CEIL_W_S, FLOOR_W_S, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, CVT_D_S, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, CVT_W_S,
    CVT_L_S, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, C_F_S, C_UN_S, C_EQ_S, C_UEQ_S, C_OLT_S, C_ULT_S, C_OLE_S, C_ULE_S, C_SF_S,
    C_NGLE_S, C_SEQ_S, C_NGL_S, C_LT_S, C_NGE_S, C_LE_S, C_NGT_S};

static void ADD_D()
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cfft()])) return;
    *R4300::g_state.reg_cop1_double[R4300::cffd()] =
        *R4300::g_state.reg_cop1_double[R4300::cffs()] + *R4300::g_state.reg_cop1_double[R4300::cfft()];
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_double[R4300::cffd()])) return;
    g_state.address += 4;
}

static void SUB_D()
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cfft()])) return;
    *R4300::g_state.reg_cop1_double[R4300::cffd()] =
        *R4300::g_state.reg_cop1_double[R4300::cffs()] - *R4300::g_state.reg_cop1_double[R4300::cfft()];
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_double[R4300::cffd()])) return;
    g_state.address += 4;
}

static void MUL_D()
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cfft()])) return;
    *R4300::g_state.reg_cop1_double[R4300::cffd()] =
        *R4300::g_state.reg_cop1_double[R4300::cffs()] * *R4300::g_state.reg_cop1_double[R4300::cfft()];
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_double[R4300::cffd()])) return;
    g_state.address += 4;
}

static void DIV_D()
{
    if ((R4300::g_state.FCR31 & 0x400) && *R4300::g_state.reg_cop1_double[R4300::cfft()] == 0)
    {
        // FCR31 |= 0x8020;
        /*FCR31 |= 0x8000;
        R4300::Cause() = 15 << 2;
        exception_general();*/
        g_params->log_info("div_d by 0");
        // return;
    }
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cfft()])) return;
    *R4300::g_state.reg_cop1_double[R4300::cffd()] =
        *R4300::g_state.reg_cop1_double[R4300::cffs()] / *R4300::g_state.reg_cop1_double[R4300::cfft()];
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_double[R4300::cffd()])) return;
    g_state.address += 4;
}

static void SQRT_D()
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    *R4300::g_state.reg_cop1_double[R4300::cffd()] = sqrt(*R4300::g_state.reg_cop1_double[R4300::cffs()]);
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_double[R4300::cffd()])) return;
    g_state.address += 4;
}

static void ABS_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    *R4300::g_state.reg_cop1_double[R4300::cffd()] = fabs(*R4300::g_state.reg_cop1_double[R4300::cffs()]);
    g_state.address += 4;
}

static void MOV_D()
{
    *R4300::g_state.reg_cop1_double[R4300::cffd()] = *R4300::g_state.reg_cop1_double[R4300::cffs()];
    g_state.address += 4;
}

static void NEG_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    *R4300::g_state.reg_cop1_double[R4300::cffd()] = -(*R4300::g_state.reg_cop1_double[R4300::cffs()]);
    g_state.address += 4;
}

static void ROUND_L_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_NEAREST>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void TRUNC_L_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    // COMPAT: TRUNC.L.D checks exceptions before restoring the rounding mode???
    R4300::set_rounding(R4300::MUP_ROUND_TRUNC);
    R4300::convert_to_integer<int64_t>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    R4300::set_rounding();
    g_state.address += 4;
}

static void CEIL_L_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_CEIL>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void FLOOR_L_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_FLOOR>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void ROUND_W_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_NEAREST>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void TRUNC_W_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_TRUNC>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void CEIL_W_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_CEIL>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void FLOOR_W_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_FLOOR>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void CVT_S_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    if (g_params->cfg->wii_vc_emulation)
    {
        R4300::set_rounding(R4300::MUP_ROUND_TRUNC);
    }
    else
    {
        R4300::set_rounding();
    }
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] = *R4300::g_state.reg_cop1_double[R4300::cffs()];
    R4300::set_rounding();
    if (R4300::reject_float_output(*R4300::g_state.reg_cop1_simple[R4300::cffd()])) return;
    g_state.address += 4;
}

static void CVT_W_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::set_rounding();
    R4300::convert_to_integer<int32_t>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void CVT_L_D()
{
    if (R4300::reject_float_input(*R4300::g_state.reg_cop1_double[R4300::cffs()])) return;
    R4300::set_rounding();
    R4300::convert_to_integer<int64_t>(
        R4300::g_state.reg_cop1_double[R4300::cffs()], R4300::g_state.reg_cop1_double[R4300::cffd()]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

static void C_F_D()
{
    R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_UN_D()
{
    if (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()]))
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_EQ_D()
{
    if (!std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) &&
        !std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()]) &&
        *R4300::g_state.reg_cop1_double[R4300::cffs()] == *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_UEQ_D()
{
    if (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()]) ||
        *R4300::g_state.reg_cop1_double[R4300::cffs()] == *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_OLT_D()
{
    if (!std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) &&
        !std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()]) &&
        *R4300::g_state.reg_cop1_double[R4300::cffs()] < *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_ULT_D()
{
    if (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()]) ||
        *R4300::g_state.reg_cop1_double[R4300::cffs()] < *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_OLE_D()
{
    if (!std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) &&
        !std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()]) &&
        *R4300::g_state.reg_cop1_double[R4300::cffs()] <= *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_ULE_D()
{
    if (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()]) ||
        *R4300::g_state.reg_cop1_double[R4300::cffs()] <= *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_SF_D()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_NGLE_D()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_SEQ_D()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_double[R4300::cffs()] == *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_NGL_D()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_double[R4300::cffs()] == *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_LT_D()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_double[R4300::cffs()] < *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_NGE_D()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_double[R4300::cffs()] < *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_LE_D()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_double[R4300::cffs()] <= *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static void C_NGT_D()
{
    if (g_params->cfg->float_exception_emulation && (std::isnan(*R4300::g_state.reg_cop1_double[R4300::cffs()]) ||
                                                        std::isnan(*R4300::g_state.reg_cop1_double[R4300::cfft()])))
    {
        R4300::fail_float_input();
    }
    if (*R4300::g_state.reg_cop1_double[R4300::cffs()] <= *R4300::g_state.reg_cop1_double[R4300::cfft()])
        R4300::g_state.FCR31 |= 0x800000;
    else
        R4300::g_state.FCR31 &= ~0x800000;
    g_state.address += 4;
}

static constexpr void (*interp_cop1_d[64])(void) = {ADD_D, SUB_D, MUL_D, DIV_D, SQRT_D, ABS_D, MOV_D, NEG_D, ROUND_L_D,
    TRUNC_L_D, CEIL_L_D, FLOOR_L_D, ROUND_W_D, TRUNC_W_D, CEIL_W_D, FLOOR_W_D, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, CVT_S_D,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, CVT_W_D, CVT_L_D,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, C_F_D, C_UN_D, C_EQ_D, C_UEQ_D, C_OLT_D, C_ULT_D, C_OLE_D, C_ULE_D, C_SF_D,
    C_NGLE_D, C_SEQ_D, C_NGL_D, C_LT_D, C_NGE_D, C_LE_D, C_NGT_D};

static void CVT_S_W()
{
    R4300::set_rounding();
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] = *((int32_t *)R4300::g_state.reg_cop1_simple[R4300::cffs()]);
    g_state.address += 4;
}

static void CVT_D_W()
{
    R4300::set_rounding();
    *R4300::g_state.reg_cop1_double[R4300::cffd()] = *((int32_t *)R4300::g_state.reg_cop1_simple[R4300::cffs()]);
    g_state.address += 4;
}

static constexpr void (*interp_cop1_w[64])(void) = {R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, CVT_S_W, CVT_D_W,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented};

static void CVT_S_L()
{
    R4300::set_rounding();
    *R4300::g_state.reg_cop1_simple[R4300::cffd()] = *((int64_t *)(R4300::g_state.reg_cop1_double[R4300::cffs()]));
    g_state.address += 4;
}

static void CVT_D_L()
{
    R4300::set_rounding();
    *R4300::g_state.reg_cop1_double[R4300::cffd()] = *((int64_t *)(R4300::g_state.reg_cop1_double[R4300::cffs()]));
    g_state.address += 4;
}

static constexpr void (*interp_cop1_l[64])(void) = {R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, CVT_S_L, CVT_D_L,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented};

static void MFC1()
{
    if (R4300::check_cop1_unusable()) return;
    if (R4300::g_state.PC->f.r.rt != R4300::g_state.reg)
    {
        R4300::rrt32() = *((int32_t *)R4300::g_state.reg_cop1_simple[R4300::rfs()]);
        R4300::sign_extended(R4300::rrt());
    }
    g_state.address += 4;
}

static void DMFC1()
{
    if (R4300::check_cop1_unusable()) return;
    if (R4300::g_state.PC->f.r.rt != R4300::g_state.reg)
        R4300::rrt() = *((int64_t *)(R4300::g_state.reg_cop1_double[R4300::rfs()]));
    g_state.address += 4;
}

static void CFC1()
{
    if (R4300::check_cop1_unusable()) return;
    if (R4300::g_state.PC->f.r.rt != R4300::g_state.reg)
    {
        if (R4300::rfs() == 31)
        {
            R4300::rrt32() = R4300::g_state.FCR31;
            R4300::sign_extended(R4300::rrt());
        }
        if (R4300::rfs() == 0)
        {
            R4300::rrt32() = R4300::g_state.FCR0;
            R4300::sign_extended(R4300::rrt());
        }
    }
    g_state.address += 4;
}

static void MTC1()
{
    *((int32_t *)R4300::g_state.reg_cop1_simple[R4300::rfs()]) = R4300::rrt32();
    g_state.address += 4;
}

static void DMTC1()
{
    *((int64_t *)R4300::g_state.reg_cop1_double[R4300::rfs()]) = R4300::rrt();
    g_state.address += 4;
}

static void CTC1()
{
    if (R4300::check_cop1_unusable()) return;
    if (R4300::rfs() == 31) R4300::g_state.FCR31 = R4300::rrt32() & R4300::fcr31_write_mask;
    switch ((R4300::g_state.FCR31 & 3))
    {
    case 0:
        R4300::g_state.rounding_mode = R4300::MUP_ROUND_NEAREST;
        break;
    case 1:
        R4300::g_state.rounding_mode = R4300::MUP_ROUND_TRUNC;
        break;
    case 2:
        R4300::g_state.rounding_mode = R4300::MUP_ROUND_CEIL;
        break;
    case 3:
        R4300::g_state.rounding_mode = R4300::MUP_ROUND_FLOOR;
        break;
    }
    // if ((FCR31 >> 7) & 0x1F) g_core->log_info("FPU Exception enabled : {:#06x}\n",
    //				   (int32_t)((FCR31 >> 7) & 0x1F));
    R4300::set_rounding();
    if (R4300::rfs() == 31 && R4300::check_fcr31_exception()) return;
    g_state.address += 4;
}

static void BC()
{
    if ((R4300::g_state.vr_op >> 18) & 7)
    {
        R4300::raise_cop1_unimplemented();
        return;
    }
    interp_cop1_bc[(R4300::g_state.vr_op >> 16) & 3]();
}

static void S()
{
    interp_cop1_s[(R4300::g_state.vr_op & 0x3F)]();
}

static void D()
{
    interp_cop1_d[(R4300::g_state.vr_op & 0x3F)]();
}

static void W()
{
    interp_cop1_w[(R4300::g_state.vr_op & 0x3F)]();
}

static void L()
{
    interp_cop1_l[(R4300::g_state.vr_op & 0x3F)]();
}

static constexpr void (*interp_cop1[32])(void) = {MFC1, DMFC1, CFC1, R4300::raise_cop1_unimplemented, MTC1, DMTC1, CTC1,
    R4300::raise_cop1_unimplemented, BC, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, S, D, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, W, L, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented,
    R4300::raise_cop1_unimplemented, R4300::raise_cop1_unimplemented};

static void SPECIAL()
{
    interp_special[(R4300::g_state.vr_op & 0x3F)]();
}

static void REGIMM()
{
    interp_regimm[((R4300::g_state.vr_op >> 16) & 0x1F)]();
}

// skips idle loop and advances to next interrupt
static inline bool skip_idle()
{
    if (!TLB::probe_nop(g_state.address + 4)) return false;

    R4300::update_count();
    const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
    if (skip <= 3) return false;

    R4300::Count() += skip & 0xFFFFFFFC;
    return true;
}

static void J()
{
    uint32_t naddr = (R4300::g_state.PC->f.j.inst_index << 2) | (g_state.address & 0xF0000000);
    if (naddr == g_state.address)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    g_state.address = naddr;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void JAL()
{
    uint32_t naddr = (R4300::g_state.PC->f.j.inst_index << 2) | (g_state.address & 0xF0000000);
    if (naddr == g_state.address)
    {
        if (skip_idle()) return;
    }
    // The delay slot already sees the new link register.
    R4300::g_state.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (!R4300::g_state.skip_jump) g_state.address = naddr;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BEQ()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    R4300::g_state.local_rt = R4300::irt();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address &&
        R4300::g_state.local_rs == R4300::g_state.local_rt)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (R4300::g_state.local_rs == R4300::g_state.local_rt && !R4300::g_state.beq_ignore_jmp)
        g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BNE()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    R4300::g_state.local_rt = R4300::irt();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address &&
        R4300::g_state.local_rs != R4300::g_state.local_rt)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (R4300::g_state.local_rs != R4300::g_state.local_rt) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BLEZ()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address && R4300::g_state.local_rs <= 0)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (R4300::g_state.local_rs <= 0) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BGTZ()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address && R4300::g_state.local_rs <= 0)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    R4300::g_state.delay_slot = 1;
    prefetch();
    interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    R4300::update_count();
    R4300::g_state.delay_slot = 0;
    if (R4300::g_state.local_rs > 0) g_state.address += (local_immediate - 1) * 4;
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void ADDI()
{
    int64_t result;
    if (R4300::add_overflows(R4300::irs32(), static_cast<int32_t>(R4300::iimmediate()), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg) R4300::irt() = result;
    g_state.address += 4;
}

static void ADDIU()
{
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg)
    {
        R4300::irt32() = R4300::irs32() + R4300::iimmediate();
        R4300::sign_extended(R4300::irt());
    }
    g_state.address += 4;
}

static void SLTI()
{
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg) R4300::irt() = R4300::irs() < R4300::iimmediate() ? 1 : 0;
    g_state.address += 4;
}

static void SLTIU()
{
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg)
        R4300::irt() = (uint64_t)R4300::irs() < (uint64_t)((int64_t)R4300::iimmediate()) ? 1 : 0;
    g_state.address += 4;
}

static void ANDI()
{
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg) R4300::irt() = R4300::irs() & (uint16_t)R4300::iimmediate();
    g_state.address += 4;
}

static void ORI()
{
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg) R4300::irt() = R4300::irs() | (uint16_t)R4300::iimmediate();
    g_state.address += 4;
}

static void XORI()
{
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg) R4300::irt() = R4300::irs() ^ (uint16_t)R4300::iimmediate();
    g_state.address += 4;
}

static void LUI()
{
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg)
    {
        R4300::irt32() = R4300::iimmediate() << 16;
        R4300::sign_extended(R4300::irt());
    }
    g_state.address += 4;
}

static void COP0()
{
    interp_cop0[((R4300::g_state.vr_op >> 21) & 0x1F)]();
}

static void COP2_LS()
{
    if (!(R4300::Status() & (1u << 30)))
    {
        R4300::raise_cop_unusable(2);
        return;
    }
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | (2u << 28) | (10u << 2);
    Exception::exception_general();
}

static void COP2()
{
    if (!(R4300::Status() & (1u << 30)))
    {
        R4300::raise_cop_unusable(2);
        return;
    }
    const uint32_t sub = (R4300::g_state.vr_op >> 21) & 0x1Fu;
    auto *const rt = R4300::g_state.PC->f.r.rt;
    switch (sub)
    {
    case 0: // MFC2
    case 2: // CFC2
        if (rt != R4300::g_state.reg)
            *rt = static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(R4300::g_state.cop2_latch)));
        g_state.address += 4;
        return;
    case 1: // DMFC2
        if (rt != R4300::g_state.reg) *rt = static_cast<int64_t>(R4300::g_state.cop2_latch);
        g_state.address += 4;
        return;
    case 4: // MTC2
    case 5: // DMTC2
    case 6: // CTC2
        R4300::g_state.cop2_latch = static_cast<uint64_t>(*rt);
        g_state.address += 4;
        return;
    default:
        R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | (2u << 28) | (10u << 2);
        Exception::exception_general();
        return;
    }
}

static void COP3()
{
    R4300::raise_reserved_instruction();
}

static void COP1()
{
    if (R4300::check_cop1_unusable()) return;
    interp_cop1[((R4300::g_state.vr_op >> 21) & 0x1F)]();
}

static void BEQL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    R4300::g_state.local_rt = R4300::irt();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::irs() == R4300::irt())
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (R4300::g_state.local_rs == R4300::g_state.local_rt)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_state.address += 8;
        R4300::update_count();
    }
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BNEL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    R4300::g_state.local_rt = R4300::irt();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::irs() != R4300::irt())
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (R4300::g_state.local_rs != R4300::g_state.local_rt)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_state.address += 8;
        R4300::update_count();
    }
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BLEZL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::irs() <= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (R4300::g_state.local_rs <= 0)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_state.address += 8;
        R4300::update_count();
    }
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void BGTZL()
{
    int16_t local_immediate = R4300::iimmediate();
    R4300::g_state.local_rs = R4300::irs();
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (R4300::irs() > 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = R4300::g_state.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (R4300::g_state.local_rs > 0)
    {
        g_state.address += 4;
        R4300::g_state.delay_slot = 1;
        prefetch();
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::update_count();
        R4300::g_state.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_state.address += 8;
        R4300::update_count();
    }
    R4300::g_state.last_addr = g_state.address;
    if (R4300::g_state.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

static void DADDI()
{
    int64_t result;
    if (R4300::add_overflows(R4300::irs(), static_cast<int64_t>(R4300::iimmediate()), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg) R4300::irt() = result;
    g_state.address += 4;
}

static void DADDIU()
{
    if (R4300::g_state.PC->f.i.rt != R4300::g_state.reg) R4300::irt() = R4300::irs() + R4300::iimmediate();
    g_state.address += 4;
}

static void LDL()
{
    uint64_t word = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const bool write_rt = rt != R4300::g_state.reg;
    g_state.address += 4;
    switch ((R4300::translate64(R4300::iimmediate() + R4300::irs())) & 7)
    {
    case 0:
        R4300::g_state.address = R4300::translate64(R4300::iimmediate() + R4300::irs());
        R4300::g_state.rdword = load_target(rt, word);
        Memory::read_dword_in_memory();
        break;
    case 1:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFF) | (word << 8);
        break;
    case 2:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFF) | (word << 16);
        break;
    case 3:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFF) | (word << 24);
        break;
    case 4:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFF) | (word << 32);
        break;
    case 5:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFFLL) | (word << 40);
        break;
    case 6:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFFFFLL) | (word << 48);
        break;
    case 7:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFFFFFFLL) | (word << 56);
        break;
    }
}

static void LDR()
{
    uint64_t word = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const bool write_rt = rt != R4300::g_state.reg;
    g_state.address += 4;
    switch ((R4300::translate64(R4300::iimmediate() + R4300::irs())) & 7)
    {
    case 0:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFFFFFF00LL) | (word >> 56);
        break;
    case 1:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFFFF0000LL) | (word >> 48);
        break;
    case 2:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFF000000LL) | (word >> 40);
        break;
    case 3:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFF00000000LL) | (word >> 32);
        break;
    case 4:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFF0000000000LL) | (word >> 24);
        break;
    case 5:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFF000000000000LL) | (word >> 16);
        break;
    case 6:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFF00000000000000LL) | (word >> 8);
        break;
    case 7:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = load_target(rt, word);
        Memory::read_dword_in_memory();
        break;
    }
}

static void LB()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    g_state.address += 4;
    R4300::g_state.address = R4300::translate64(R4300::iimmediate() + R4300::irs());
    R4300::g_state.rdword = load_target(rt, sink);
    Memory::read_byte_in_memory();
    if (rt != R4300::g_state.reg) R4300::sign_extendedb(R4300::irt());
}

static void LH()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 1u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.rdword = load_target(rt, sink);
    Memory::read_hword_in_memory();
    if (R4300::g_state.address && rt != R4300::g_state.reg) R4300::sign_extendedh(R4300::irt());
}

static void LWL()
{
    uint64_t word = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const bool write_rt = rt != R4300::g_state.reg;
    g_state.address += 4;
    switch ((R4300::translate64(R4300::iimmediate() + R4300::irs())) & 3)
    {
    case 0:
        R4300::g_state.address = R4300::translate64(R4300::iimmediate() + R4300::irs());
        R4300::g_state.rdword = load_target(rt, word);
        Memory::read_word_in_memory();
        break;
    case 1:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFF) | (word << 8);
        break;
    case 2:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFF) | (word << 16);
        break;
    case 3:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFF) | (word << 24);
        break;
    }
    if (write_rt) R4300::sign_extended(R4300::irt());
}

static void LW()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    R4300::g_state.address = addr;
    R4300::g_state.rdword = load_target(rt, sink);
    g_state.address += 4;
    Memory::read_word_in_memory();
    if (R4300::g_state.address && rt != R4300::g_state.reg) R4300::sign_extended(R4300::irt());
}

static void LBU()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    g_state.address += 4;
    R4300::g_state.address = R4300::translate64(R4300::iimmediate() + R4300::irs());
    R4300::g_state.rdword = load_target(rt, sink);
    Memory::read_byte_in_memory();
}

static void LHU()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 1u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.rdword = load_target(rt, sink);
    Memory::read_hword_in_memory();
}

static void LWR()
{
    uint64_t word = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const bool write_rt = rt != R4300::g_state.reg;
    g_state.address += 4;
    switch ((R4300::translate64(R4300::iimmediate() + R4300::irs())) & 3)
    {
    case 0:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFFFFFF00LL) | ((word >> 24) & 0xFF);
        break;
    case 1:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFFFF0000LL) | ((word >> 16) & 0xFFFF);
        break;
    case 2:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) R4300::irt() = (R4300::irt() & 0xFFFFFFFFFF000000LL) | ((word >> 8) & 0xFFFFFF);
        break;
    case 3:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = load_target(rt, word);
        Memory::read_word_in_memory();
        if (write_rt) R4300::sign_extended(R4300::irt());
    }
}

static void LWU()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    R4300::g_state.address = addr;
    R4300::g_state.rdword = load_target(rt, sink);
    g_state.address += 4;
    Memory::read_word_in_memory();
}

static void SB()
{
    g_state.address += 4;
    R4300::g_state.address = R4300::translate64(R4300::iimmediate() + R4300::irs());
    R4300::g_state.byte = (unsigned char)(R4300::irt() & 0xFF);
    R4300::g_state.word = (uint32_t)R4300::irt();
    Memory::write_byte_in_memory();
}

static void SH()
{
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 1u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.hword = (uint16_t)(R4300::irt() & 0xFFFF);
    R4300::g_state.word = (uint32_t)R4300::irt();
    Memory::write_hword_in_memory();
}

static void SWL()
{
    uint64_t old_word = 0;
    g_state.address += 4;
    switch ((R4300::translate64(R4300::iimmediate() + R4300::irs())) & 3)
    {
    case 0:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.word = (uint32_t)R4300::irt();
        Memory::write_word_in_memory();
        break;
    case 1:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        R4300::g_state.word = ((uint32_t)R4300::irt() >> 8) | (old_word & 0xFF000000);
        Memory::write_word_in_memory();
        break;
    case 2:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        R4300::g_state.word = ((uint32_t)R4300::irt() >> 16) | (old_word & 0xFFFF0000);
        Memory::write_word_in_memory();
        break;
    case 3:
        R4300::g_state.address = R4300::translate64(R4300::iimmediate() + R4300::irs());
        R4300::g_state.byte = (unsigned char)(R4300::irt() >> 24);
        R4300::g_state.word = R4300::g_state.byte;
        Memory::write_byte_in_memory();
        break;
    }
}

static void SW()
{
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.word = (uint32_t)(R4300::irt() & 0xFFFFFFFF);
    Memory::write_word_in_memory();
}

static void SDL()
{
    uint64_t old_word = 0;
    g_state.address += 4;
    switch ((R4300::translate64(R4300::iimmediate() + R4300::irs())) & 7)
    {
    case 0:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.dword = R4300::irt();
        Memory::write_dword_in_memory();
        break;
    case 1:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = ((uint64_t)R4300::irt() >> 8) | (old_word & 0xFF00000000000000LL);
        Memory::write_dword_in_memory();
        break;
    case 2:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = ((uint64_t)R4300::irt() >> 16) | (old_word & 0xFFFF000000000000LL);
        Memory::write_dword_in_memory();
        break;
    case 3:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = ((uint64_t)R4300::irt() >> 24) | (old_word & 0xFFFFFF0000000000LL);
        Memory::write_dword_in_memory();
        break;
    case 4:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = ((uint64_t)R4300::irt() >> 32) | (old_word & 0xFFFFFFFF00000000LL);
        Memory::write_dword_in_memory();
        break;
    case 5:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = ((uint64_t)R4300::irt() >> 40) | (old_word & 0xFFFFFFFFFF000000LL);
        Memory::write_dword_in_memory();
        break;
    case 6:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = ((uint64_t)R4300::irt() >> 48) | (old_word & 0xFFFFFFFFFFFF0000LL);
        Memory::write_dword_in_memory();
        break;
    case 7:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = ((uint64_t)R4300::irt() >> 56) | (old_word & 0xFFFFFFFFFFFFFF00LL);
        Memory::write_dword_in_memory();
        break;
    }
}

static void SDR()
{
    uint64_t old_word = 0;
    g_state.address += 4;
    switch ((R4300::translate64(R4300::iimmediate() + R4300::irs())) & 7)
    {
    case 0:
        R4300::g_state.address = R4300::translate64(R4300::iimmediate() + R4300::irs());
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = (R4300::irt() << 56) | (old_word & 0x00FFFFFFFFFFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 1:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = (R4300::irt() << 48) | (old_word & 0x0000FFFFFFFFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 2:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = (R4300::irt() << 40) | (old_word & 0x000000FFFFFFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 3:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = (R4300::irt() << 32) | (old_word & 0x00000000FFFFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 4:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = (R4300::irt() << 24) | (old_word & 0x0000000000FFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 5:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = (R4300::irt() << 16) | (old_word & 0x000000000000FFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 6:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.rdword = &old_word;
        Memory::read_dword_in_memory();
        R4300::g_state.dword = (R4300::irt() << 8) | (old_word & 0x00000000000000FFLL);
        Memory::write_dword_in_memory();
        break;
    case 7:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFF8;
        R4300::g_state.dword = R4300::irt();
        Memory::write_dword_in_memory();
        break;
    }
}

static void SWR()
{
    uint64_t old_word = 0;
    g_state.address += 4;
    switch ((R4300::translate64(R4300::iimmediate() + R4300::irs())) & 3)
    {
    case 0:
        R4300::g_state.address = R4300::translate64(R4300::iimmediate() + R4300::irs());
        R4300::g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        R4300::g_state.word = ((uint32_t)R4300::irt() << 24) | (old_word & 0x00FFFFFF);
        Memory::write_word_in_memory();
        break;
    case 1:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        R4300::g_state.word = ((uint32_t)R4300::irt() << 16) | (old_word & 0x0000FFFF);
        Memory::write_word_in_memory();
        break;
    case 2:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.rdword = &old_word;
        Memory::read_word_in_memory();
        R4300::g_state.word = ((uint32_t)R4300::irt() << 8) | (old_word & 0x000000FF);
        Memory::write_word_in_memory();
        break;
    case 3:
        R4300::g_state.address = (R4300::translate64(R4300::iimmediate() + R4300::irs())) & 0xFFFFFFFC;
        R4300::g_state.word = (uint32_t)R4300::irt();
        Memory::write_word_in_memory();
        break;
    }
}

static void CACHE()
{
    g_state.address += 4;
}

static void LL()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    R4300::g_state.address = addr;
    R4300::g_state.rdword = load_target(rt, sink);
    g_state.address += 4;
    Memory::read_word_in_memory();
    if (R4300::g_state.address)
    {
        const uint32_t paddr =
            ((addr < 0x80000000u || addr >= 0xC0000000u) ? R4300::g_state.address : addr) & 0x1FFFFFFFu;
        R4300::LLAddr() = paddr >> 4;
        if (rt != R4300::g_state.reg) R4300::sign_extended(R4300::irt());
        R4300::g_state.llbit = 1;
    }
}

static void LLD()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    R4300::g_state.address = addr;
    R4300::g_state.rdword = load_target(rt, sink);
    g_state.address += 4;
    Memory::read_dword_in_memory();
    if (R4300::g_state.address)
    {
        const uint32_t paddr =
            ((addr < 0x80000000u || addr >= 0xC0000000u) ? R4300::g_state.address : addr) & 0x1FFFFFFFu;
        R4300::LLAddr() = paddr >> 4;
        R4300::g_state.llbit = 1;
    }
}

static void LWC1()
{
    uint64_t temp;
    if (R4300::check_cop1_unusable()) return;
    const uint32_t addr = R4300::translate64(R4300::lfoffset() + R4300::g_state.reg[R4300::lfbase()]);
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.rdword = &temp;
    Memory::read_word_in_memory();
    if (R4300::g_state.address) *((int32_t *)R4300::g_state.reg_cop1_simple[R4300::lfft()]) = *R4300::g_state.rdword;
}

static void LDC1()
{
    if (R4300::check_cop1_unusable()) return;
    const uint32_t addr = R4300::translate64(R4300::lfoffset() + R4300::g_state.reg[R4300::lfbase()]);
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.rdword = (uint64_t *)R4300::g_state.reg_cop1_double[R4300::lfft()];
    Memory::read_dword_in_memory();
}

static void LD()
{
    uint64_t sink = 0;
    auto *const rt = R4300::g_state.PC->f.i.rt;
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.rdword = load_target(rt, sink);
    Memory::read_dword_in_memory();
}

static void SC()
{
    auto *const rt = R4300::g_state.PC->f.i.rt;
    if (R4300::g_state.llbit)
    {
        const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
        if (addr & 3u)
        {
            Exception::address_error_exception(addr, 1);
            return;
        }
        g_state.address += 4;
        R4300::g_state.address = addr;
        R4300::g_state.word = (uint32_t)(R4300::irt() & 0xFFFFFFFF);
        Memory::write_word_in_memory();
        if (R4300::g_state.address)
        {
            R4300::g_state.llbit = 0;
            if (rt != R4300::g_state.reg) R4300::irt() = 1;
        }
    }
    else
    {
        g_state.address += 4;
        if (rt != R4300::g_state.reg) R4300::irt() = 0;
    }
}

static void SCD()
{
    auto *const rt = R4300::g_state.PC->f.i.rt;
    if (R4300::g_state.llbit)
    {
        const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
        if (addr & 7u)
        {
            Exception::address_error_exception(addr, 1);
            return;
        }
        g_state.address += 4;
        R4300::g_state.address = addr;
        R4300::g_state.dword = R4300::irt();
        Memory::write_dword_in_memory();
        if (R4300::g_state.address)
        {
            R4300::g_state.llbit = 0;
            if (rt != R4300::g_state.reg) R4300::irt() = 1;
        }
    }
    else
    {
        g_state.address += 4;
        if (rt != R4300::g_state.reg) R4300::irt() = 0;
    }
}

static void SWC1()
{
    if (R4300::check_cop1_unusable()) return;
    const uint32_t addr = R4300::translate64(R4300::lfoffset() + R4300::g_state.reg[R4300::lfbase()]);
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.word = *((int32_t *)R4300::g_state.reg_cop1_simple[R4300::lfft()]);
    Memory::write_word_in_memory();
}

static void SDC1()
{
    if (R4300::check_cop1_unusable()) return;
    const uint32_t addr = R4300::translate64(R4300::lfoffset() + R4300::g_state.reg[R4300::lfbase()]);
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.dword = *((uint64_t *)R4300::g_state.reg_cop1_double[R4300::lfft()]);
    Memory::write_dword_in_memory();
}

static void SD()
{
    const uint32_t addr = R4300::translate64(R4300::iimmediate() + R4300::irs());
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    R4300::g_state.address = addr;
    R4300::g_state.dword = R4300::irt();
    Memory::write_dword_in_memory();
}

namespace
{
void (*const interp_ops[64])() = {SPECIAL, REGIMM, J, JAL, BEQ, BNE, BLEZ, BGTZ, ADDI, ADDIU, SLTI, SLTIU, ANDI, ORI,
    XORI, LUI, COP0, COP1, COP2, COP3, BEQL, BNEL, BLEZL, BGTZL, DADDI, DADDIU, LDL, LDR, NI, NI, NI, NI, LB, LH, LWL,
    LW, LBU, LHU, LWR, LWU, SB, SH, SWL, SW, SDL, SDR, SWR, CACHE, LL, LWC1, COP2_LS, NI, LLD, LDC1, COP2_LS, LD, SC,
    SWC1, COP2_LS, NI, SCD, SDC1, COP2_LS, SD};
} // namespace

// Get opcode from address (interp_address)
void prefetch()
{
    if ((g_state.address >= 0x80000000) && (g_state.address < 0xc0000000))
    {
        if ((g_state.address < 0x80800000) || (g_state.address >= 0xa0000000 && g_state.address < 0xa0800000))
        {
            R4300::g_state.vr_op = *(uint32_t *)&((unsigned char *)R4300::g_state.rdram)[(g_state.address & 0x7FFFFF)];
            /*if ((debug_count+Count) > 0xabaa20)
              g_params->log_info("count:%x, add:%x, op:%x, l{}\n", (int32_t)(Count+debug_count),
                 interp_addr, op, line);*/
            R4300::decode_instruction(*R4300::g_state.PC, R4300::g_state.vr_op);
        }
        else if ((g_state.address >= 0xa4000000) && (g_state.address < 0xa4001000))
        {
            R4300::g_state.vr_op = R4300::g_state.SP_DMEM[(g_state.address & 0xFFF) / 4];
            R4300::decode_instruction(*R4300::g_state.PC, R4300::g_state.vr_op);
        }
        else if ((g_state.address > 0xb0000000))
        {
            R4300::g_state.vr_op = ((uint32_t *)R4300::g_state.rom.data)[(g_state.address & 0xFFFFFFF) / 4];
            R4300::decode_instruction(*R4300::g_state.PC, R4300::g_state.vr_op);
        }
        else
        {
            R4300::critical_stop(
                std::format("Attempted to prefetch unmapped memory at {:#08x}", (int32_t)g_state.address));
        }
    }
    else
    {
        uint32_t addr = g_state.address, phys;
        phys = TLB::virtual_to_physical_address(g_state.address, 2);
        if (phys != 0x00000000)
            g_state.address = phys;
        else
        {
            prefetch();
            return;
        }
        prefetch();
        g_state.address = addr;
        return;
    }
    if (g_ctx.tl_active()) Tracelog::log_pure();
}

void run()
{
    g_state.address = 0xa4000040;
    R4300::g_state.stop = 0;
    g_pure_interpreter_internal.decoded_instruction = {};
    R4300::g_state.PC = &g_pure_interpreter_internal.decoded_instruction;
    R4300::g_state.last_addr = g_state.address;
    R4300::g_state.core_executing = true;
    g_params->callbacks.core_executing_changed(R4300::g_state.core_executing);
    g_params->log_info(std::format("core_executing: {}", (bool)R4300::g_state.core_executing));
    while (!R4300::g_state.stop)
    {
        const uint32_t instr_addr = g_state.address;

        prefetch();

        CoreDbgCPUState state = {.address = instr_addr, .opcode = R4300::g_state.vr_op};

        Debug::call_breakpoints_and_wait(state);

        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
        R4300::g_state.beq_ignore_jmp = false;
    }
    R4300::g_state.PC->addr = g_state.address;
}

void interprete_section(uint32_t addr)
{
    g_state.address = addr;
    g_pure_interpreter_internal.decoded_instruction = {};
    R4300::g_state.PC = &g_pure_interpreter_internal.decoded_instruction;
    R4300::g_state.last_addr = g_state.address;
    while (!R4300::g_state.stop && (addr >> 12) == (g_state.address >> 12))
    {
        prefetch();
        if (g_ctx.tl_active()) Tracelog::log_pure();
        R4300::g_state.PC->addr = g_state.address;
        interp_ops[((R4300::g_state.vr_op >> 26) & 0x3F)]();
    }
    R4300::g_state.PC->addr = g_state.address;
}
} // namespace Core::PureInterp
