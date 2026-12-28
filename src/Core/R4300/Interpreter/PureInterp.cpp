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

PureInterpreterState g_pure_interpreter;

void prefetch();

namespace
{
struct PureInterpreterInternal
{
    precomp_instr decoded_instruction{};
};

PureInterpreterInternal g_pure_interpreter_internal;

extern void (*const interp_ops[64])();
} // namespace

static void NI()
{
    raise_reserved_instruction();
}

static uint64_t *load_target(int64_t *rt, uint64_t &sink)
{
    return rt == g_r4300.reg ? &sink : reinterpret_cast<uint64_t *>(rt);
}

static void SLL()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = (uint32_t)(rrt32) << core_rsa;
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void SRL()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = (uint32_t)rrt32 >> core_rsa;
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void SRA()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = static_cast<int32_t>(core_rrt >> core_rsa);
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void SLLV()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = (uint32_t)(rrt32) << (rrs32 & 0x1F);
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void SRLV()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = (uint32_t)rrt32 >> (rrs32 & 0x1F);
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void SRAV()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = static_cast<int32_t>(core_rrt >> (rrs32 & 0x1F));
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void JR()
{
    g_r4300.local_rs32 = irs32;
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (static_cast<uint32_t>(g_r4300.local_rs32) & 3u)
    {
        address_error_exception(static_cast<uint32_t>(g_r4300.local_rs32), 2);
        return;
    }
    g_pure_interpreter.address = g_r4300.local_rs32;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void JALR()
{
    uint64_t *dest = (uint64_t *)g_r4300.PC->f.r.rd;
    g_r4300.local_rs32 = rrs32;
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump)
    {
        if (dest != reinterpret_cast<uint64_t *>(g_r4300.reg))
        {
            *dest = g_pure_interpreter.address;
            sign_extended(*dest);
        }

        if (static_cast<uint32_t>(g_r4300.local_rs32) & 3u)
        {
            address_error_exception(static_cast<uint32_t>(g_r4300.local_rs32), 2);
            return;
        }

        g_pure_interpreter.address = g_r4300.local_rs32;
    }
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void SYSCALL()
{
    core_Cause = (core_Cause & 0x8000FF00u) | (8u << 2);
    exception_general();
}

static void BREAK()
{
    core_Cause = (core_Cause & 0x8000FF00u) | (9u << 2);
    exception_general();
}

static void raise_trap()
{
    core_Cause = (core_Cause & 0x8000FF00u) | (13u << 2);
    exception_general();
}

static void SYNC()
{
#ifdef LUA_BREAKPOINTSYNC_PURE
    LuaBreakpointSyncPure();
#else
    g_pure_interpreter.address += 4;
#endif
}

static void MFHI()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = g_r4300.hi;
    g_pure_interpreter.address += 4;
}

static void MTHI()
{
    g_r4300.hi = core_rrs;
    g_pure_interpreter.address += 4;
}

static void MFLO()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = g_r4300.lo;
    g_pure_interpreter.address += 4;
}

static void MTLO()
{
    g_r4300.lo = core_rrs;
    g_pure_interpreter.address += 4;
}

static void DSLLV()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrt << (rrs32 & 0x3F);
    g_pure_interpreter.address += 4;
}

static void DSRLV()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = (uint64_t)core_rrt >> (rrs32 & 0x3F);
    g_pure_interpreter.address += 4;
}

static void DSRAV()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = (int64_t)core_rrt >> (rrs32 & 0x3F);
    g_pure_interpreter.address += 4;
}

static void MULT()
{
    int64_t temp;
    temp = core_rrs * core_rrt;
    g_r4300.hi = temp >> 32;
    g_r4300.lo = temp;
    sign_extended(g_r4300.lo);
    g_pure_interpreter.address += 4;
}

static void MULTU()
{
    uint64_t temp;
    temp = (uint32_t)core_rrs * (uint64_t)((uint32_t)core_rrt);
    g_r4300.hi = (int64_t)temp >> 32;
    g_r4300.lo = temp;
    sign_extended(g_r4300.lo);
    g_pure_interpreter.address += 4;
}

static void DIV()
{
    if (!rrt32)
    {
        g_r4300.lo = (rrs32 < 0) ? 1 : -1;
        g_r4300.hi = rrs32;
    }
    else if (rrs32 == INT32_MIN && rrt32 == -1)
    {
        g_r4300.lo = INT32_MIN;
        g_r4300.hi = 0;
    }
    else
    {
        g_r4300.lo = rrs32 / rrt32;
        g_r4300.hi = rrs32 % rrt32;
    }
    sign_extended(g_r4300.lo);
    sign_extended(g_r4300.hi);
    g_pure_interpreter.address += 4;
}

static void DIVU()
{
    if (!rrt32)
    {
        g_r4300.lo = -1;
        g_r4300.hi = static_cast<int32_t>(rrs32);
    }
    else
    {
        g_r4300.lo = static_cast<int32_t>(static_cast<uint32_t>(rrs32) / static_cast<uint32_t>(rrt32));
        g_r4300.hi = static_cast<int32_t>(static_cast<uint32_t>(rrs32) % static_cast<uint32_t>(rrt32));
    }
    sign_extended(g_r4300.lo);
    sign_extended(g_r4300.hi);
    g_pure_interpreter.address += 4;
}

static void DMULT()
{
    uint64_t op1, op2, op3, op4;
    uint64_t result1, result2, result3, result4;
    uint64_t temp1, temp2, temp3, temp4;
    int32_t sign = 0;

    if (core_rrs < 0)
    {
        op2 = -core_rrs;
        sign = 1 - sign;
    }
    else
        op2 = core_rrs;
    if (core_rrt < 0)
    {
        op4 = -core_rrt;
        sign = 1 - sign;
    }
    else
        op4 = core_rrt;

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

    g_r4300.lo = result1 | (result2 << 32);
    g_r4300.hi = (result3 & 0xFFFFFFFF) | (result4 << 32);
    if (sign)
    {
        g_r4300.hi = ~g_r4300.hi;
        if (!g_r4300.lo)
            g_r4300.hi++;
        else
            g_r4300.lo = ~g_r4300.lo + 1;
    }
    g_pure_interpreter.address += 4;
}

static void DMULTU()
{
    uint64_t op1, op2, op3, op4;
    uint64_t result1, result2, result3, result4;
    uint64_t temp1, temp2, temp3, temp4;

    op1 = core_rrs & 0xFFFFFFFF;
    op2 = (core_rrs >> 32) & 0xFFFFFFFF;
    op3 = core_rrt & 0xFFFFFFFF;
    op4 = (core_rrt >> 32) & 0xFFFFFFFF;

    temp1 = op1 * op3;
    temp2 = (temp1 >> 32) + op1 * op4;
    temp3 = op2 * op3;
    temp4 = (temp3 >> 32) + op2 * op4;

    result1 = temp1 & 0xFFFFFFFF;
    result2 = temp2 + (temp3 & 0xFFFFFFFF);
    result3 = (result2 >> 32) + temp4;
    result4 = (result3 >> 32);

    g_r4300.lo = result1 | (result2 << 32);
    g_r4300.hi = (result3 & 0xFFFFFFFF) | (result4 << 32);

    g_pure_interpreter.address += 4;
}

static void DDIV()
{
    if (!core_rrt)
    {
        g_r4300.lo = (core_rrs < 0) ? 1 : -1;
        g_r4300.hi = core_rrs;
    }
    else if (core_rrs == INT64_MIN && core_rrt == -1)
    {
        g_r4300.lo = INT64_MIN;
        g_r4300.hi = 0;
    }
    else
    {
        g_r4300.lo = (int64_t)core_rrs / (int64_t)core_rrt;
        g_r4300.hi = (int64_t)core_rrs % (int64_t)core_rrt;
    }
    g_pure_interpreter.address += 4;
}

static void DDIVU()
{
    if (!core_rrt)
    {
        g_r4300.lo = -1;
        g_r4300.hi = core_rrs;
    }
    else
    {
        g_r4300.lo = (uint64_t)core_rrs / (uint64_t)core_rrt;
        g_r4300.hi = (uint64_t)core_rrs % (uint64_t)core_rrt;
    }
    g_pure_interpreter.address += 4;
}

static void ADD()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = rrs32 + rrt32;
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void ADDU()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = rrs32 + rrt32;
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void SUB()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = rrs32 - rrt32;
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void SUBU()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = rrs32 - rrt32;
        sign_extended(core_rrd);
    }
    g_pure_interpreter.address += 4;
}

static void AND()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs & core_rrt;
    g_pure_interpreter.address += 4;
}

static void OR()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs | core_rrt;
    g_pure_interpreter.address += 4;
}

static void XOR()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs ^ core_rrt;
    g_pure_interpreter.address += 4;
}

static void NOR()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = ~(core_rrs | core_rrt);
    g_pure_interpreter.address += 4;
}

static void SLT()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs < core_rrt ? 1 : 0;
    g_pure_interpreter.address += 4;
}

static void SLTU()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = (uint64_t)core_rrs < (uint64_t)core_rrt ? 1 : 0;
    g_pure_interpreter.address += 4;
}

static void DADD()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs + core_rrt;
    g_pure_interpreter.address += 4;
}

static void DADDU()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs + core_rrt;
    g_pure_interpreter.address += 4;
}

static void DSUB()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs - core_rrt;
    g_pure_interpreter.address += 4;
}

static void DSUBU()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs - core_rrt;
    g_pure_interpreter.address += 4;
}

static void TGE()
{
    if (core_rrs >= core_rrt)
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TGEU()
{
    if (static_cast<uint64_t>(core_rrs) >= static_cast<uint64_t>(core_rrt))
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TLT()
{
    if (core_rrs < core_rrt)
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TLTU()
{
    if (static_cast<uint64_t>(core_rrs) < static_cast<uint64_t>(core_rrt))
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TEQ()
{
    if (core_rrs == core_rrt)
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TNE()
{
    if (core_rrs != core_rrt)
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TGEI()
{
    if (core_irs >= static_cast<int64_t>(core_iimmediate))
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TGEIU()
{
    if (static_cast<uint64_t>(core_irs) >= static_cast<uint64_t>(static_cast<int64_t>(core_iimmediate)))
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TLTI()
{
    if (core_irs < static_cast<int64_t>(core_iimmediate))
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TLTIU()
{
    if (static_cast<uint64_t>(core_irs) < static_cast<uint64_t>(static_cast<int64_t>(core_iimmediate)))
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TEQI()
{
    if (core_irs == static_cast<int64_t>(core_iimmediate))
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void TNEI()
{
    if (core_irs != static_cast<int64_t>(core_iimmediate))
        raise_trap();
    else
        g_pure_interpreter.address += 4;
}

static void DSLL()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrt << core_rsa;
    g_pure_interpreter.address += 4;
}

static void DSRL()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = (uint64_t)core_rrt >> core_rsa;
    g_pure_interpreter.address += 4;
}

static void DSRA()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrt >> core_rsa;
    g_pure_interpreter.address += 4;
}

static void DSLL32()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrt << (32 + core_rsa);
    g_pure_interpreter.address += 4;
}

static void DSRL32()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = (uint64_t)core_rrt >> (32 + core_rsa);
    g_pure_interpreter.address += 4;
}

static void DSRA32()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = (int64_t)core_rrt >> (32 + core_rsa);
    g_pure_interpreter.address += 4;
}

static constexpr void (*interp_special[64])(void) = {SLL, NI, SRL, SRA, SLLV, NI, SRLV, SRAV, JR, JALR, NI, NI, SYSCALL,
    BREAK, NI, SYNC, MFHI, MTHI, MFLO, MTLO, DSLLV, NI, DSRLV, DSRAV, MULT, MULTU, DIV, DIVU, DMULT, DMULTU, DDIV, DDIVU,
    ADD, ADDU, SUB, SUBU, AND, OR, XOR, NOR, NI, NI, SLT, SLTU, DADD, DADDU, DSUB, DSUBU, TGE, TGEU, TLT, TLTU, TEQ, NI,
    TNE, NI, DSLL, NI, DSRL, DSRA, DSLL32, NI, DSRL32, DSRA32};

static void BLTZ()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (g_r4300.local_rs < 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs < 0) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BGEZ()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (g_r4300.local_rs >= 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs >= 0) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BLTZL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (core_irs < 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (core_irs < 0)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
        g_pure_interpreter.address += 8;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BGEZL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (core_irs >= 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (core_irs >= 0)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
        g_pure_interpreter.address += 8;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BLTZAL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_pure_interpreter.address + 8));
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (g_r4300.local_rs < 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs < 0) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BGEZAL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_pure_interpreter.address + 8));
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (g_r4300.local_rs >= 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs >= 0) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BLTZALL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_pure_interpreter.address + 8));
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (g_r4300.local_rs < 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (g_r4300.local_rs < 0)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
        g_pure_interpreter.address += 8;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BGEZALL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    g_r4300.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_pure_interpreter.address + 8));
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (g_r4300.local_rs >= 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (g_r4300.local_rs >= 0)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
        g_pure_interpreter.address += 8;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static constexpr void (*interp_regimm[32])(void) = {BLTZ, BGEZ, BLTZL, BGEZL, NI, NI, NI, NI, TGEI, TGEIU, TLTI,
    TLTIU, TEQI, NI, TNEI, NI, BLTZAL, BGEZAL, BLTZALL, BGEZALL, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI};

static void TLBR()
{
    int32_t index;
    index = core_Index & 0x1F;
    core_PageMask = g_r4300.tlb_e[index].mask << 13;
    core_EntryHi = ((g_r4300.tlb_e[index].vpn2 << 13) | g_r4300.tlb_e[index].asid);
    core_EntryLo0 = (g_r4300.tlb_e[index].pfn_even << 6) | (g_r4300.tlb_e[index].c_even << 3) |
                    (g_r4300.tlb_e[index].d_even << 2) | (g_r4300.tlb_e[index].v_even << 1) | g_r4300.tlb_e[index].g;
    core_EntryLo1 = (g_r4300.tlb_e[index].pfn_odd << 6) | (g_r4300.tlb_e[index].c_odd << 3) |
                    (g_r4300.tlb_e[index].d_odd << 2) | (g_r4300.tlb_e[index].v_odd << 1) | g_r4300.tlb_e[index].g;
    g_pure_interpreter.address += 4;
}

static void clear_tlb_pages(uint32_t start, uint32_t end, bool writable)
{
    if (start >= end) return;

    const uint32_t first_page = start >> 12;
    const uint32_t page_count = ((end - 1) >> 12) - first_page + 1;
    std::fill_n(g_r4300.tlb_lut_r + first_page, page_count, 0);
    if (writable) std::fill_n(g_r4300.tlb_lut_w + first_page, page_count, 0);
}

static void TLBWI()
{
    if (g_r4300.tlb_e[core_Index & 0x3F].v_even)
        clear_tlb_pages(g_r4300.tlb_e[core_Index & 0x3F].start_even, g_r4300.tlb_e[core_Index & 0x3F].end_even,
            g_r4300.tlb_e[core_Index & 0x3F].d_even);
    if (g_r4300.tlb_e[core_Index & 0x3F].v_odd)
        clear_tlb_pages(g_r4300.tlb_e[core_Index & 0x3F].start_odd, g_r4300.tlb_e[core_Index & 0x3F].end_odd,
            g_r4300.tlb_e[core_Index & 0x3F].d_odd);
    g_r4300.tlb_e[core_Index & 0x3F].g = (core_EntryLo0 & core_EntryLo1 & 1);
    g_r4300.tlb_e[core_Index & 0x3F].pfn_even = (core_EntryLo0 & 0x3FFFFFC0) >> 6;
    g_r4300.tlb_e[core_Index & 0x3F].pfn_odd = (core_EntryLo1 & 0x3FFFFFC0) >> 6;
    g_r4300.tlb_e[core_Index & 0x3F].c_even = (core_EntryLo0 & 0x38) >> 3;
    g_r4300.tlb_e[core_Index & 0x3F].c_odd = (core_EntryLo1 & 0x38) >> 3;
    g_r4300.tlb_e[core_Index & 0x3F].d_even = (core_EntryLo0 & 0x4) >> 2;
    g_r4300.tlb_e[core_Index & 0x3F].d_odd = (core_EntryLo1 & 0x4) >> 2;
    g_r4300.tlb_e[core_Index & 0x3F].v_even = (core_EntryLo0 & 0x2) >> 1;
    g_r4300.tlb_e[core_Index & 0x3F].v_odd = (core_EntryLo1 & 0x2) >> 1;
    g_r4300.tlb_e[core_Index & 0x3F].asid = (core_EntryHi & 0xFF);
    g_r4300.tlb_e[core_Index & 0x3F].vpn2 = (core_EntryHi & 0xFFFFE000) >> 13;
    // tlb_e[Index&0x3F].r = (EntryHi & 0xC000000000000000LL) >> 62;
    g_r4300.tlb_e[core_Index & 0x3F].mask = (core_PageMask & 0x1FFE000) >> 13;

    g_r4300.tlb_e[core_Index & 0x3F].start_even = g_r4300.tlb_e[core_Index & 0x3F].vpn2 << 13;
    g_r4300.tlb_e[core_Index & 0x3F].end_even =
        g_r4300.tlb_e[core_Index & 0x3F].start_even + (g_r4300.tlb_e[core_Index & 0x3F].mask << 12) + 0xFFF;
    g_r4300.tlb_e[core_Index & 0x3F].phys_even = g_r4300.tlb_e[core_Index & 0x3F].pfn_even << 12;

    if (g_r4300.tlb_e[core_Index & 0x3F].v_even)
        map_tlb_pages(g_r4300.tlb_e[core_Index & 0x3F].start_even, g_r4300.tlb_e[core_Index & 0x3F].end_even,
            g_r4300.tlb_e[core_Index & 0x3F].phys_even, g_r4300.tlb_e[core_Index & 0x3F].d_even);

    g_r4300.tlb_e[core_Index & 0x3F].start_odd = g_r4300.tlb_e[core_Index & 0x3F].end_even + 1;
    g_r4300.tlb_e[core_Index & 0x3F].end_odd =
        g_r4300.tlb_e[core_Index & 0x3F].start_odd + (g_r4300.tlb_e[core_Index & 0x3F].mask << 12) + 0xFFF;
    g_r4300.tlb_e[core_Index & 0x3F].phys_odd = g_r4300.tlb_e[core_Index & 0x3F].pfn_odd << 12;

    if (g_r4300.tlb_e[core_Index & 0x3F].v_odd)
        map_tlb_pages(g_r4300.tlb_e[core_Index & 0x3F].start_odd, g_r4300.tlb_e[core_Index & 0x3F].end_odd,
            g_r4300.tlb_e[core_Index & 0x3F].phys_odd, g_r4300.tlb_e[core_Index & 0x3F].d_odd);
    g_pure_interpreter.address += 4;
}

static void TLBWR()
{
    update_count();
    core_Random = (core_Count / 2 % (32 - core_Wired)) + core_Wired;
    if (g_r4300.tlb_e[core_Random].v_even)
        clear_tlb_pages(g_r4300.tlb_e[core_Random].start_even, g_r4300.tlb_e[core_Random].end_even,
            g_r4300.tlb_e[core_Random].d_even);
    if (g_r4300.tlb_e[core_Random].v_odd)
        clear_tlb_pages(
            g_r4300.tlb_e[core_Random].start_odd, g_r4300.tlb_e[core_Random].end_odd, g_r4300.tlb_e[core_Random].d_odd);
    g_r4300.tlb_e[core_Random].g = (core_EntryLo0 & core_EntryLo1 & 1);
    g_r4300.tlb_e[core_Random].pfn_even = (core_EntryLo0 & 0x3FFFFFC0) >> 6;
    g_r4300.tlb_e[core_Random].pfn_odd = (core_EntryLo1 & 0x3FFFFFC0) >> 6;
    g_r4300.tlb_e[core_Random].c_even = (core_EntryLo0 & 0x38) >> 3;
    g_r4300.tlb_e[core_Random].c_odd = (core_EntryLo1 & 0x38) >> 3;
    g_r4300.tlb_e[core_Random].d_even = (core_EntryLo0 & 0x4) >> 2;
    g_r4300.tlb_e[core_Random].d_odd = (core_EntryLo1 & 0x4) >> 2;
    g_r4300.tlb_e[core_Random].v_even = (core_EntryLo0 & 0x2) >> 1;
    g_r4300.tlb_e[core_Random].v_odd = (core_EntryLo1 & 0x2) >> 1;
    g_r4300.tlb_e[core_Random].asid = (core_EntryHi & 0xFF);
    g_r4300.tlb_e[core_Random].vpn2 = (core_EntryHi & 0xFFFFE000) >> 13;
    // tlb_e[Random].r = (EntryHi & 0xC000000000000000LL) >> 62;
    g_r4300.tlb_e[core_Random].mask = (core_PageMask & 0x1FFE000) >> 13;

    g_r4300.tlb_e[core_Random].start_even = g_r4300.tlb_e[core_Random].vpn2 << 13;
    g_r4300.tlb_e[core_Random].end_even =
        g_r4300.tlb_e[core_Random].start_even + (g_r4300.tlb_e[core_Random].mask << 12) + 0xFFF;
    g_r4300.tlb_e[core_Random].phys_even = g_r4300.tlb_e[core_Random].pfn_even << 12;

    if (g_r4300.tlb_e[core_Random].v_even)
        map_tlb_pages(g_r4300.tlb_e[core_Random].start_even, g_r4300.tlb_e[core_Random].end_even,
            g_r4300.tlb_e[core_Random].phys_even, g_r4300.tlb_e[core_Random].d_even);
    g_r4300.tlb_e[core_Random].start_odd = g_r4300.tlb_e[core_Random].end_even + 1;
    g_r4300.tlb_e[core_Random].end_odd =
        g_r4300.tlb_e[core_Random].start_odd + (g_r4300.tlb_e[core_Random].mask << 12) + 0xFFF;
    g_r4300.tlb_e[core_Random].phys_odd = g_r4300.tlb_e[core_Random].pfn_odd << 12;

    if (g_r4300.tlb_e[core_Random].v_odd)
        map_tlb_pages(g_r4300.tlb_e[core_Random].start_odd, g_r4300.tlb_e[core_Random].end_odd,
            g_r4300.tlb_e[core_Random].phys_odd, g_r4300.tlb_e[core_Random].d_odd);
    g_pure_interpreter.address += 4;
}

static void TLBP()
{
    int32_t i;
    core_Index |= 0x80000000;
    for (i = 0; i < 32; i++)
    {
        if (((g_r4300.tlb_e[i].vpn2 & (~g_r4300.tlb_e[i].mask)) ==
                (((core_EntryHi & 0xFFFFE000) >> 13) & (~g_r4300.tlb_e[i].mask))) &&
            ((g_r4300.tlb_e[i].g) || (g_r4300.tlb_e[i].asid == (core_EntryHi & 0xFF))))
        {
            core_Index = i;
            break;
        }
    }
    g_pure_interpreter.address += 4;
}

static void ERET()
{
    update_count();
    if (core_Status & 0x4u)
    {
        core_Status &= ~0x4u;
        g_pure_interpreter.address = core_ErrorEPC;
    }
    else
    {
        core_Status &= ~0x2u;
        g_pure_interpreter.address = core_EPC;
    }
    g_r4300.llbit = 0;
    check_interrupt();
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void TLB_NOP()
{
    g_pure_interpreter.address += 4;
}

static constexpr void (*interp_tlb[64])(void) = {TLB_NOP, TLBR, TLBWI, TLB_NOP, TLB_NOP, TLB_NOP, TLBWR, TLB_NOP, TLBP,
    TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, NI, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP,
    TLB_NOP, TLB_NOP, ERET, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP,
    TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP,
    TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP, TLB_NOP,
    TLB_NOP, TLB_NOP, TLB_NOP};

static void MFC0()
{
    if (g_r4300.PC->f.r.rt != g_r4300.reg)
    {
        rrt32 = g_r4300.reg_cop0[g_r4300.PC->f.r.nrd];
        sign_extended(core_rrt);
    }
    g_pure_interpreter.address += 4;
}

static void DMFC0()
{
    if (g_r4300.PC->f.r.rt != g_r4300.reg)
    {
        const uint32_t nrd = g_r4300.PC->f.r.nrd;
        core_rrt = is_cop0_64bit_reg(nrd) ? cop0_get_64(nrd) : static_cast<uint64_t>(g_r4300.reg_cop0[nrd]);
    }
    g_pure_interpreter.address += 4;
}

static void MTC0()
{
    switch (g_r4300.PC->f.r.nrd)
    {
    case 0: // Index
        core_Index = core_rrt & 0x8000003F;
        break;
    case 1: // Random
        break;
    case 2: // EntryLo0
        core_EntryLo0 = core_rrt & 0x3FFFFFFF;
        break;
    case 3: // EntryLo1
        core_EntryLo1 = core_rrt & 0x3FFFFFFF;
        break;
    case 4: // Context
        cop0_set_64(4, (static_cast<uint64_t>(core_rrt) & 0xFFFFFFFFFF800000ULL) |
                           (cop0_get_64(4) & 0x00000000007FFFF0ULL));
        break;
    case 5: // PageMask
        core_PageMask = core_rrt & 0x01FFE000;
        break;
    case 6: // Wired
        core_Wired = core_rrt & cop0_wired_write_mask;
        core_Random = 31;
        break;
    case 8: // BadVAddr
        break;
    case 9: // Count
        update_count();
        if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
        g_r4300.debug_count += core_Count;
        translate_event_queue(core_rrt & 0xFFFFFFFF);
        core_Count = core_rrt & 0xFFFFFFFF;
        g_r4300.debug_count -= core_Count;
        break;
    case 10: // EntryHi
        cop0_set_64(10, static_cast<uint64_t>(core_rrt) & 0xC00000FFFFFFE0FFULL);
        break;
    case 11: // Compare
        update_count();
        remove_event(COMPARE_INT);
        add_interrupt_event_count(COMPARE_INT, (uint32_t)core_rrt);
        core_Compare = core_rrt;
        core_Cause = core_Cause & 0xFFFF7FFF; // Timer interrupt is clear
        break;
    case 12: { // Status
        const uint32_t new_status = (core_Status & cop0_status_preserve_mask) | (rrt32 & cop0_status_write_mask);
        if ((new_status & 0x04000000) != (core_Status & 0x04000000))
        {
            if (new_status & 0x04000000)
            {
                int32_t i;
                for (i = 0; i < 32; i++)
                {
                    // reg_cop1_fgr_64[i]=reg_cop1_fgr_32[i];
                    g_r4300.reg_cop1_double[i] = (double *)&g_r4300.reg_cop1_fgr_64[i];
                    g_r4300.reg_cop1_simple[i] = (float *)&g_r4300.reg_cop1_fgr_64[i];
                }
            }
            else
            {
                int32_t i;
                for (i = 0; i < 32; i++)
                {
                    g_r4300.reg_cop1_double[i] = (double *)&g_r4300.reg_cop1_fgr_64[i & ~1];
                    g_r4300.reg_cop1_simple[i] = (float *)&g_r4300.reg_cop1_fgr_64[i & ~1] + (i & 1);
                }
            }
        }
        core_Status = new_status;
        g_pure_interpreter.address += 4;
        check_interrupt();
        update_count();
        if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
        g_pure_interpreter.address -= 4;
        break;
    }
    case 13: // Cause
        core_Cause = (core_Cause & ~cop0_cause_write_mask) | (rrt32 & cop0_cause_write_mask);
        g_pure_interpreter.address += 4;
        check_interrupt();
        update_count();
        if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
        g_pure_interpreter.address -= 4;
        break;
    case 14: // EPC
        cop0_set_64(14, static_cast<uint64_t>(core_rrt));
        break;
    case 15: // PRevID
        break;
    case 16: // Config
        core_Config_cop0 = (core_Config_cop0 & ~cop0_config_write_mask) | (rrt32 & cop0_config_write_mask);
        break;
    case 17: // LLAddr
        core_LLAddr = core_rrt;
        break;
    case 18: // WatchLo
        core_WatchLo = core_rrt & 0xFFFFFFFF;
        break;
    case 19: // WatchHi
        core_WatchHi = core_rrt & 0xFFFFFFFF;
        break;
    case 20: // XContext (bits 63:33 are PTEBase R/W; lower 33 bits are R/BadVPN2/0, read-only)
        cop0_set_64(20, (static_cast<uint64_t>(core_rrt) & 0xFFFFFFFE00000000ULL) |
                            (cop0_get_64(20) & 0x00000001FFFFFFF0ULL));
        break;
    case 26: // PErr
        core_PErr = rrt32 & cop0_perr_write_mask;
        break;
    case 27: // CacheErr
        break;
    case 28: // TagLo
        core_TagLo = core_rrt & 0x0FFFFFC0;
        break;
    case 29: // TagHi
        core_TagHi = 0;
        break;
    case 30: // ErrorEPC
        cop0_set_64(30, static_cast<uint64_t>(core_rrt));
        break;
    case 7: // Unused COP0 registers: writes are ignored on VR4300
    case 21:
    case 22:
    case 23:
    case 24:
    case 25:
    case 31:
        break;
    default:
        critical_stop(std::format("Unknown mtc0 write to {}", g_r4300.PC->f.r.nrd));
    }
    g_pure_interpreter.address += 4;
}

static void TLB()
{
    interp_tlb[(g_r4300.vr_op & 0x3F)]();
}

static constexpr void (*interp_cop0[32])(void) = {MFC0, DMFC0, NI, NI, MTC0, MTC0, NI, NI, NI, NI, NI, NI, NI, NI,
    NI, NI, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB};

static void BC1F()
{
    int16_t local_immediate = core_iimmediate;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if ((g_r4300.FCR31 & 0x800000) == 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if ((g_r4300.FCR31 & 0x800000) == 0) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BC1T()
{
    int16_t local_immediate = core_iimmediate;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if ((g_r4300.FCR31 & 0x800000) != 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if ((g_r4300.FCR31 & 0x800000) != 0) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BC1FL()
{
    int16_t local_immediate = core_iimmediate;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if ((g_r4300.FCR31 & 0x800000) == 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if ((g_r4300.FCR31 & 0x800000) == 0)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
        g_pure_interpreter.address += 8;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BC1TL()
{
    int16_t local_immediate = core_iimmediate;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if ((g_r4300.FCR31 & 0x800000) != 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if ((g_r4300.FCR31 & 0x800000) != 0)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
        g_pure_interpreter.address += 8;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static constexpr void (*interp_cop1_bc[4])(void) = {BC1F, BC1T, BC1FL, BC1TL};

static void ADD_S()
{
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cfft]);
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs] + *g_r4300.reg_cop1_simple[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void SUB_S()
{
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cfft]);
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs] - *g_r4300.reg_cop1_simple[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void MUL_S()
{
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cfft]);
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs] * *g_r4300.reg_cop1_simple[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void DIV_S()
{
    if ((g_r4300.FCR31 & 0x400) && *g_r4300.reg_cop1_simple[core_cfft] == 0)
    {
        g_core->log_info("div_s by 0");
    }
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cfft]);
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs] / *g_r4300.reg_cop1_simple[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void SQRT_S()
{
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    *g_r4300.reg_cop1_simple[core_cffd] = sqrt(*g_r4300.reg_cop1_simple[core_cffs]);
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void ABS_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    *g_r4300.reg_cop1_simple[core_cffd] = fabs(*g_r4300.reg_cop1_simple[core_cffs]);
    g_pure_interpreter.address += 4;
}

static void MOV_S()
{
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs];
    g_pure_interpreter.address += 4;
}

static void NEG_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    *g_r4300.reg_cop1_simple[core_cffd] = -(*g_r4300.reg_cop1_simple[core_cffs]);
    g_pure_interpreter.address += 4;
}

static void ROUND_L_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    convert_to_integer<int64_t, MUP_ROUND_NEAREST>(
        g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void TRUNC_L_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    convert_to_integer<int64_t, MUP_ROUND_TRUNC>(
        g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void CEIL_L_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    convert_to_integer<int64_t, MUP_ROUND_CEIL>(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void FLOOR_L_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    convert_to_integer<int64_t, MUP_ROUND_FLOOR>(
        g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void ROUND_W_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    convert_to_integer<int32_t, MUP_ROUND_NEAREST>(
        g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void TRUNC_W_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    convert_to_integer<int32_t, MUP_ROUND_TRUNC>(
        g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void CEIL_W_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    convert_to_integer<int32_t, MUP_ROUND_CEIL>(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void FLOOR_W_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    convert_to_integer<int32_t, MUP_ROUND_FLOOR>(
        g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void CVT_D_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_simple[core_cffs];
    g_pure_interpreter.address += 4;
}

static void CVT_W_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_rounding();
    convert_to_integer<int32_t>(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void CVT_L_S()
{
    CHECK_INPUT(*g_r4300.reg_cop1_simple[core_cffs]);
    set_rounding();
    convert_to_integer<int64_t>(g_r4300.reg_cop1_simple[core_cffs], g_r4300.reg_cop1_simple[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void C_F_S()
{
    g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_UN_S()
{
    if (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft]))
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_EQ_S()
{
    if (!std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) &&
        *g_r4300.reg_cop1_simple[core_cffs] == *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_UEQ_S()
{
    if (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) ||
        *g_r4300.reg_cop1_simple[core_cffs] == *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_OLT_S()
{
    if (!std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) &&
        *g_r4300.reg_cop1_simple[core_cffs] < *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_ULT_S()
{
    if (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) ||
        *g_r4300.reg_cop1_simple[core_cffs] < *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_OLE_S()
{
    if (!std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) &&
        *g_r4300.reg_cop1_simple[core_cffs] <= *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_ULE_S()
{
    if (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft]) ||
        *g_r4300.reg_cop1_simple[core_cffs] <= *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_SF_S()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_NGLE_S()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_SEQ_S()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] == *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_NGL_S()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] == *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_LT_S()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] < *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_NGE_S()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] < *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_LE_S()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] <= *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_NGT_S()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_simple[core_cffs]) || std::isnan(*g_r4300.reg_cop1_simple[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_simple[core_cffs] <= *g_r4300.reg_cop1_simple[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static constexpr void (*interp_cop1_s[64])(void) = {ADD_S, SUB_S, MUL_S, DIV_S, SQRT_S, ABS_S, MOV_S, NEG_S, ROUND_L_S,
    TRUNC_L_S, CEIL_L_S, FLOOR_L_S, ROUND_W_S, TRUNC_W_S, CEIL_W_S, FLOOR_W_S, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, CVT_D_S,
    raise_cop1_unimplemented, raise_cop1_unimplemented, CVT_W_S, CVT_L_S, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, C_F_S, C_UN_S, C_EQ_S, C_UEQ_S, C_OLT_S, C_ULT_S, C_OLE_S, C_ULE_S, C_SF_S, C_NGLE_S,
    C_SEQ_S, C_NGL_S, C_LT_S, C_NGE_S, C_LE_S, C_NGT_S};

static void ADD_D()
{
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cfft]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs] + *g_r4300.reg_cop1_double[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void SUB_D()
{
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cfft]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs] - *g_r4300.reg_cop1_double[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void MUL_D()
{
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cfft]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs] * *g_r4300.reg_cop1_double[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void DIV_D()
{
    if ((g_r4300.FCR31 & 0x400) && *g_r4300.reg_cop1_double[core_cfft] == 0)
    {
        // FCR31 |= 0x8020;
        /*FCR31 |= 0x8000;
        Cause = 15 << 2;
        exception_general();*/
        g_core->log_info("div_d by 0");
        // return;
    }
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cfft]);
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs] / *g_r4300.reg_cop1_double[core_cfft];
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void SQRT_D()
{
    set_rounding();
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    *g_r4300.reg_cop1_double[core_cffd] = sqrt(*g_r4300.reg_cop1_double[core_cffs]);
    CHECK_OUTPUT(*g_r4300.reg_cop1_double[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void ABS_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    *g_r4300.reg_cop1_double[core_cffd] = fabs(*g_r4300.reg_cop1_double[core_cffs]);
    g_pure_interpreter.address += 4;
}

static void MOV_D()
{
    *g_r4300.reg_cop1_double[core_cffd] = *g_r4300.reg_cop1_double[core_cffs];
    g_pure_interpreter.address += 4;
}

static void NEG_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    *g_r4300.reg_cop1_double[core_cffd] = -(*g_r4300.reg_cop1_double[core_cffs]);
    g_pure_interpreter.address += 4;
}

static void ROUND_L_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    convert_to_integer<int64_t, MUP_ROUND_NEAREST>(
        g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void TRUNC_L_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    // COMPAT: TRUNC.L.D checks exceptions before restoring the rounding mode???
    set_rounding(MUP_ROUND_TRUNC);
    convert_to_integer<int64_t>(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    set_rounding();
    g_pure_interpreter.address += 4;
}

static void CEIL_L_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    convert_to_integer<int64_t, MUP_ROUND_CEIL>(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void FLOOR_L_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    convert_to_integer<int64_t, MUP_ROUND_FLOOR>(
        g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void ROUND_W_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    convert_to_integer<int32_t, MUP_ROUND_NEAREST>(
        g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void TRUNC_W_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    convert_to_integer<int32_t, MUP_ROUND_TRUNC>(
        g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void CEIL_W_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    convert_to_integer<int32_t, MUP_ROUND_CEIL>(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void FLOOR_W_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    convert_to_integer<int32_t, MUP_ROUND_FLOOR>(
        g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void CVT_S_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    if (g_core->cfg->wii_vc_emulation)
    {
        set_rounding(MUP_ROUND_TRUNC);
    }
    else
    {
        set_rounding();
    }
    *g_r4300.reg_cop1_simple[core_cffd] = *g_r4300.reg_cop1_double[core_cffs];
    set_rounding();
    CHECK_OUTPUT(*g_r4300.reg_cop1_simple[core_cffd]);
    g_pure_interpreter.address += 4;
}

static void CVT_W_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_rounding();
    convert_to_integer<int32_t>(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void CVT_L_D()
{
    CHECK_INPUT(*g_r4300.reg_cop1_double[core_cffs]);
    set_rounding();
    convert_to_integer<int64_t>(g_r4300.reg_cop1_double[core_cffs], g_r4300.reg_cop1_double[core_cffd]);
    CHECK_CONVERT_EXCEPTIONS();
    g_pure_interpreter.address += 4;
}

static void C_F_D()
{
    g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_UN_D()
{
    if (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft]))
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_EQ_D()
{
    if (!std::isnan(*g_r4300.reg_cop1_double[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_double[core_cfft]) &&
        *g_r4300.reg_cop1_double[core_cffs] == *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_UEQ_D()
{
    if (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft]) ||
        *g_r4300.reg_cop1_double[core_cffs] == *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_OLT_D()
{
    if (!std::isnan(*g_r4300.reg_cop1_double[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_double[core_cfft]) &&
        *g_r4300.reg_cop1_double[core_cffs] < *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_ULT_D()
{
    if (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft]) ||
        *g_r4300.reg_cop1_double[core_cffs] < *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_OLE_D()
{
    if (!std::isnan(*g_r4300.reg_cop1_double[core_cffs]) && !std::isnan(*g_r4300.reg_cop1_double[core_cfft]) &&
        *g_r4300.reg_cop1_double[core_cffs] <= *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_ULE_D()
{
    if (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft]) ||
        *g_r4300.reg_cop1_double[core_cffs] <= *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_SF_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_NGLE_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_SEQ_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] == *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_NGL_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] == *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_LT_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] < *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_NGE_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] < *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_LE_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] <= *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static void C_NGT_D()
{
    if (g_core->cfg->float_exception_emulation &&
        (std::isnan(*g_r4300.reg_cop1_double[core_cffs]) || std::isnan(*g_r4300.reg_cop1_double[core_cfft])))
    {
        fail_float_input();
    }
    if (*g_r4300.reg_cop1_double[core_cffs] <= *g_r4300.reg_cop1_double[core_cfft])
        g_r4300.FCR31 |= 0x800000;
    else
        g_r4300.FCR31 &= ~0x800000;
    g_pure_interpreter.address += 4;
}

static constexpr void (*interp_cop1_d[64])(void) = {ADD_D, SUB_D, MUL_D, DIV_D, SQRT_D, ABS_D, MOV_D, NEG_D, ROUND_L_D,
    TRUNC_L_D, CEIL_L_D, FLOOR_L_D, ROUND_W_D, TRUNC_W_D, CEIL_W_D, FLOOR_W_D, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, CVT_S_D, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, CVT_W_D, CVT_L_D, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, C_F_D, C_UN_D, C_EQ_D, C_UEQ_D, C_OLT_D, C_ULT_D, C_OLE_D, C_ULE_D, C_SF_D, C_NGLE_D,
    C_SEQ_D, C_NGL_D, C_LT_D, C_NGE_D, C_LE_D, C_NGT_D};

static void CVT_S_W()
{
    set_rounding();
    *g_r4300.reg_cop1_simple[core_cffd] = *((int32_t *)g_r4300.reg_cop1_simple[core_cffs]);
    g_pure_interpreter.address += 4;
}

static void CVT_D_W()
{
    set_rounding();
    *g_r4300.reg_cop1_double[core_cffd] = *((int32_t *)g_r4300.reg_cop1_simple[core_cffs]);
    g_pure_interpreter.address += 4;
}

static constexpr void (*interp_cop1_w[64])(void) = {raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, CVT_S_W, CVT_D_W, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented};

static void CVT_S_L()
{
    set_rounding();
    *g_r4300.reg_cop1_simple[core_cffd] = *((int64_t *)(g_r4300.reg_cop1_double[core_cffs]));
    g_pure_interpreter.address += 4;
}

static void CVT_D_L()
{
    set_rounding();
    *g_r4300.reg_cop1_double[core_cffd] = *((int64_t *)(g_r4300.reg_cop1_double[core_cffs]));
    g_pure_interpreter.address += 4;
}

static constexpr void (*interp_cop1_l[64])(void) = {raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, CVT_S_L, CVT_D_L, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented};

static void MFC1()
{
    if (check_cop1_unusable()) return;
    if (g_r4300.PC->f.r.rt != g_r4300.reg)
    {
        rrt32 = *((int32_t *)g_r4300.reg_cop1_simple[core_rfs]);
        sign_extended(core_rrt);
    }
    g_pure_interpreter.address += 4;
}

static void DMFC1()
{
    if (check_cop1_unusable()) return;
    if (g_r4300.PC->f.r.rt != g_r4300.reg) core_rrt = *((int64_t *)(g_r4300.reg_cop1_double[core_rfs]));
    g_pure_interpreter.address += 4;
}

static void CFC1()
{
    if (check_cop1_unusable()) return;
    if (g_r4300.PC->f.r.rt != g_r4300.reg)
    {
        if (core_rfs == 31)
        {
            rrt32 = g_r4300.FCR31;
            sign_extended(core_rrt);
        }
        if (core_rfs == 0)
        {
            rrt32 = g_r4300.FCR0;
            sign_extended(core_rrt);
        }
    }
    g_pure_interpreter.address += 4;
}

static void MTC1()
{
    *((int32_t *)g_r4300.reg_cop1_simple[core_rfs]) = rrt32;
    g_pure_interpreter.address += 4;
}

static void DMTC1()
{
    *((int64_t *)g_r4300.reg_cop1_double[core_rfs]) = core_rrt;
    g_pure_interpreter.address += 4;
}

static void CTC1()
{
    if (check_cop1_unusable()) return;
    if (core_rfs == 31) g_r4300.FCR31 = rrt32 & fcr31_write_mask;
    switch ((g_r4300.FCR31 & 3))
    {
    case 0:
        g_r4300.rounding_mode = MUP_ROUND_NEAREST;
        break;
    case 1:
        g_r4300.rounding_mode = MUP_ROUND_TRUNC;
        break;
    case 2:
        g_r4300.rounding_mode = MUP_ROUND_CEIL;
        break;
    case 3:
        g_r4300.rounding_mode = MUP_ROUND_FLOOR;
        break;
    }
    // if ((FCR31 >> 7) & 0x1F) g_core->log_info("FPU Exception enabled : {:#06x}\n",
    //				   (int32_t)((FCR31 >> 7) & 0x1F));
    set_rounding();
    g_pure_interpreter.address += 4;
}

static void BC()
{
    interp_cop1_bc[(g_r4300.vr_op >> 16) & 3]();
}

static void S()
{
    interp_cop1_s[(g_r4300.vr_op & 0x3F)]();
}

static void D()
{
    interp_cop1_d[(g_r4300.vr_op & 0x3F)]();
}

static void W()
{
    interp_cop1_w[(g_r4300.vr_op & 0x3F)]();
}

static void L()
{
    interp_cop1_l[(g_r4300.vr_op & 0x3F)]();
}

static constexpr void (*interp_cop1[32])(void) = {MFC1, DMFC1, CFC1, raise_cop1_unimplemented, MTC1, DMTC1, CTC1,
    raise_cop1_unimplemented, BC, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, S, D,
    raise_cop1_unimplemented, raise_cop1_unimplemented, W, L, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented,
    raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented, raise_cop1_unimplemented};

static void SPECIAL()
{
    interp_special[(g_r4300.vr_op & 0x3F)]();
}

static void REGIMM()
{
    interp_regimm[((g_r4300.vr_op >> 16) & 0x1F)]();
}

// skips idle loop and advances to next interrupt
#define SKIP_IDLE()                                                                                                    \
    if (probe_nop(g_pure_interpreter.address + 4))                                                                     \
    {                                                                                                                  \
        update_count();                                                                                                \
        const int32_t skip = g_r4300.next_interrupt - core_Count;                                                      \
        if (skip > 3)                                                                                                  \
        {                                                                                                              \
            core_Count += (skip & 0xFFFFFFFC);                                                                         \
            return;                                                                                                    \
        }                                                                                                              \
    }

static void J()
{
    uint32_t naddr = (g_r4300.PC->f.j.inst_index << 2) | (g_pure_interpreter.address & 0xF0000000);
    if (naddr == g_pure_interpreter.address)
    {
        SKIP_IDLE()
    }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    g_pure_interpreter.address = naddr;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void JAL()
{
    uint32_t naddr = (g_r4300.PC->f.j.inst_index << 2) | (g_pure_interpreter.address & 0xF0000000);
    if (naddr == g_pure_interpreter.address)
    {
        SKIP_IDLE()
    }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump)
    {
        g_r4300.reg[31] = g_pure_interpreter.address;
        sign_extended(g_r4300.reg[31]);

        g_pure_interpreter.address = naddr;
    }
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BEQ()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    g_r4300.local_rt = core_irt;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address &&
        g_r4300.local_rs == g_r4300.local_rt)
    {
        SKIP_IDLE()
    }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs == g_r4300.local_rt && !g_r4300.beq_ignore_jmp)
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BNE()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    g_r4300.local_rt = core_irt;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address &&
        g_r4300.local_rs != g_r4300.local_rt)
    {
        SKIP_IDLE()
    }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs != g_r4300.local_rt) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BLEZ()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address && g_r4300.local_rs <= 0)
    {
        SKIP_IDLE()
    }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs <= 0) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BGTZ()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address && g_r4300.local_rs <= 0)
    {
        SKIP_IDLE()
    }
    g_pure_interpreter.address += 4;
    g_r4300.delay_slot = 1;
    prefetch();
    interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    update_count();
    g_r4300.delay_slot = 0;
    if (g_r4300.local_rs > 0) g_pure_interpreter.address += (local_immediate - 1) * 4;
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

#undef SKIP_IDLE

static void ADDI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg)
    {
        irt32 = irs32 + core_iimmediate;
        sign_extended(core_irt);
    }
    g_pure_interpreter.address += 4;
}

static void ADDIU()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg)
    {
        irt32 = irs32 + core_iimmediate;
        sign_extended(core_irt);
    }
    g_pure_interpreter.address += 4;
}

static void SLTI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg) core_irt = core_irs < core_iimmediate ? 1 : 0;
    g_pure_interpreter.address += 4;
}

static void SLTIU()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg) core_irt = (uint64_t)core_irs < (uint64_t)((int64_t)core_iimmediate) ? 1 : 0;
    g_pure_interpreter.address += 4;
}

static void ANDI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg) core_irt = core_irs & (uint16_t)core_iimmediate;
    g_pure_interpreter.address += 4;
}

static void ORI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg) core_irt = core_irs | (uint16_t)core_iimmediate;
    g_pure_interpreter.address += 4;
}

static void XORI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg) core_irt = core_irs ^ (uint16_t)core_iimmediate;
    g_pure_interpreter.address += 4;
}

static void LUI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg)
    {
        irt32 = core_iimmediate << 16;
        sign_extended(core_irt);
    }
    g_pure_interpreter.address += 4;
}

static void COP0()
{
    interp_cop0[((g_r4300.vr_op >> 21) & 0x1F)]();
}

static void COP2_LS()
{
    if (!(core_Status & (1u << 30)))
    {
        raise_cop_unusable(2);
        return;
    }
    core_Cause = (core_Cause & 0x8000FF00u) | (2u << 28) | (10u << 2);
    exception_general();
}

static void COP2()
{
    if (!(core_Status & (1u << 30)))
    {
        raise_cop_unusable(2);
        return;
    }
    const uint32_t sub = (g_r4300.vr_op >> 21) & 0x1Fu;
    auto *const rt = g_r4300.PC->f.r.rt;
    switch (sub)
    {
    case 0: // MFC2
    case 2: // CFC2
        if (rt != g_r4300.reg) *rt = static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(g_r4300.cop2_latch)));
        g_pure_interpreter.address += 4;
        return;
    case 1: // DMFC2
        if (rt != g_r4300.reg) *rt = static_cast<int64_t>(g_r4300.cop2_latch);
        g_pure_interpreter.address += 4;
        return;
    case 4: // MTC2
    case 5: // DMTC2
    case 6: // CTC2
        g_r4300.cop2_latch = static_cast<uint64_t>(*rt);
        g_pure_interpreter.address += 4;
        return;
    default:
        core_Cause = (core_Cause & 0x8000FF00u) | (2u << 28) | (10u << 2);
        exception_general();
        return;
    }
}

static void COP3()
{
    if (!(core_Status & (1u << 31)))
    {
        raise_cop_unusable(3);
        return;
    }
    raise_reserved_instruction();
}

static void COP1()
{
    if (check_cop1_unusable()) return;
    interp_cop1[((g_r4300.vr_op >> 21) & 0x1F)]();
}

static void BEQL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    g_r4300.local_rt = core_irt;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (core_irs == core_irt)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (g_r4300.local_rs == g_r4300.local_rt)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_pure_interpreter.address += 8;
        update_count();
    }
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BNEL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    g_r4300.local_rt = core_irt;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (core_irs != core_irt)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (g_r4300.local_rs != g_r4300.local_rt)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_pure_interpreter.address += 8;
        update_count();
    }
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BLEZL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (core_irs <= 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (g_r4300.local_rs <= 0)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_pure_interpreter.address += 8;
        update_count();
    }
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void BGTZL()
{
    int16_t local_immediate = core_iimmediate;
    g_r4300.local_rs = core_irs;
    if ((g_pure_interpreter.address + (local_immediate + 1) * 4) == g_pure_interpreter.address)
        if (core_irs > 0)
        {
            if (probe_nop(g_pure_interpreter.address + 4))
            {
                update_count();
                const int32_t skip = g_r4300.next_interrupt - core_Count;
                if (skip > 3)
                {
                    core_Count += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (g_r4300.local_rs > 0)
    {
        g_pure_interpreter.address += 4;
        g_r4300.delay_slot = 1;
        prefetch();
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        update_count();
        g_r4300.delay_slot = 0;
        g_pure_interpreter.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_pure_interpreter.address += 8;
        update_count();
    }
    g_r4300.last_addr = g_pure_interpreter.address;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

static void DADDI()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg) core_irt = core_irs + core_iimmediate;
    g_pure_interpreter.address += 4;
}

static void DADDIU()
{
    if (g_r4300.PC->f.i.rt != g_r4300.reg) core_irt = core_irs + core_iimmediate;
    g_pure_interpreter.address += 4;
}

static void LDL()
{
    uint64_t word = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const bool write_rt = rt != g_r4300.reg;
    g_pure_interpreter.address += 4;
    switch ((core_iimmediate + irs32) & 7)
    {
    case 0:
        g_r4300.address = core_iimmediate + irs32;
        g_r4300.rdword = load_target(rt, word);
        read_dword_in_memory();
        break;
    case 1:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFF) | (word << 8);
        break;
    case 2:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFF) | (word << 16);
        break;
    case 3:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFF) | (word << 24);
        break;
    case 4:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFF) | (word << 32);
        break;
    case 5:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFFLL) | (word << 40);
        break;
    case 6:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFFFFLL) | (word << 48);
        break;
    case 7:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFFFFFFLL) | (word << 56);
        break;
    }
}

static void LDR()
{
    uint64_t word = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const bool write_rt = rt != g_r4300.reg;
    g_pure_interpreter.address += 4;
    switch ((core_iimmediate + irs32) & 7)
    {
    case 0:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFFFFFF00LL) | (word >> 56);
        break;
    case 1:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFFFF0000LL) | (word >> 48);
        break;
    case 2:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFF000000LL) | (word >> 40);
        break;
    case 3:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFF00000000LL) | (word >> 32);
        break;
    case 4:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFF0000000000LL) | (word >> 24);
        break;
    case 5:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFF000000000000LL) | (word >> 16);
        break;
    case 6:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &word;
        read_dword_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFF00000000000000LL) | (word >> 8);
        break;
    case 7:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = load_target(rt, word);
        read_dword_in_memory();
        break;
    }
}

static void LB()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    g_pure_interpreter.address += 4;
    g_r4300.address = core_iimmediate + irs32;
    g_r4300.rdword = load_target(rt, sink);
    read_byte_in_memory();
    if (rt != g_r4300.reg) sign_extendedb(core_irt);
}

static void LH()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 1u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_hword_in_memory();
    if (g_r4300.address && rt != g_r4300.reg) sign_extendedh(core_irt);
}

static void LWL()
{
    uint64_t word = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const bool write_rt = rt != g_r4300.reg;
    g_pure_interpreter.address += 4;
    switch ((core_iimmediate + irs32) & 3)
    {
    case 0:
        g_r4300.address = core_iimmediate + irs32;
        g_r4300.rdword = load_target(rt, word);
        read_word_in_memory();
        break;
    case 1:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFF) | (word << 8);
        break;
    case 2:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFF) | (word << 16);
        break;
    case 3:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFF) | (word << 24);
        break;
    }
    if (write_rt) sign_extended(core_irt);
}

static void LW()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 3u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    g_pure_interpreter.address += 4;
    read_word_in_memory();
    if (g_r4300.address && rt != g_r4300.reg) sign_extended(core_irt);
}

static void LBU()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    g_pure_interpreter.address += 4;
    g_r4300.address = core_iimmediate + irs32;
    g_r4300.rdword = load_target(rt, sink);
    read_byte_in_memory();
}

static void LHU()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 1u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_hword_in_memory();
}

static void LWR()
{
    uint64_t word = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const bool write_rt = rt != g_r4300.reg;
    g_pure_interpreter.address += 4;
    switch ((core_iimmediate + irs32) & 3)
    {
    case 0:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFFFFFF00LL) | ((word >> 24) & 0xFF);
        break;
    case 1:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFFFF0000LL) | ((word >> 16) & 0xFFFF);
        break;
    case 2:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &word;
        read_word_in_memory();
        if (write_rt) core_irt = (core_irt & 0xFFFFFFFFFF000000LL) | ((word >> 8) & 0xFFFFFF);
        break;
    case 3:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = load_target(rt, word);
        read_word_in_memory();
        if (write_rt) sign_extended(core_irt);
    }
}

static void LWU()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 3u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    g_pure_interpreter.address += 4;
    read_word_in_memory();
}

static void SB()
{
    g_pure_interpreter.address += 4;
    g_r4300.address = core_iimmediate + irs32;
    g_r4300.byte = (unsigned char)(core_irt & 0xFF);
    write_byte_in_memory();
}

static void SH()
{
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 1u)
    {
        address_error_exception(addr, 1);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.hword = (uint16_t)(core_irt & 0xFFFF);
    write_hword_in_memory();
}

static void SWL()
{
    uint64_t old_word = 0;
    g_pure_interpreter.address += 4;
    switch ((core_iimmediate + irs32) & 3)
    {
    case 0:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.word = (uint32_t)core_irt;
        write_word_in_memory();
        break;
    case 1:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        g_r4300.word = ((uint32_t)core_irt >> 8) | (old_word & 0xFF000000);
        write_word_in_memory();
        break;
    case 2:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        g_r4300.word = ((uint32_t)core_irt >> 16) | (old_word & 0xFFFF0000);
        write_word_in_memory();
        break;
    case 3:
        g_r4300.address = core_iimmediate + irs32;
        g_r4300.byte = (unsigned char)(core_irt >> 24);
        write_byte_in_memory();
        break;
    }
}

static void SW()
{
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 3u)
    {
        address_error_exception(addr, 1);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.word = (uint32_t)(core_irt & 0xFFFFFFFF);
    write_word_in_memory();
}

static void SDL()
{
    uint64_t old_word = 0;
    g_pure_interpreter.address += 4;
    switch ((core_iimmediate + irs32) & 7)
    {
    case 0:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.dword = core_irt;
        write_dword_in_memory();
        break;
    case 1:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = ((uint64_t)core_irt >> 8) | (old_word & 0xFF00000000000000LL);
        write_dword_in_memory();
        break;
    case 2:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = ((uint64_t)core_irt >> 16) | (old_word & 0xFFFF000000000000LL);
        write_dword_in_memory();
        break;
    case 3:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = ((uint64_t)core_irt >> 24) | (old_word & 0xFFFFFF0000000000LL);
        write_dword_in_memory();
        break;
    case 4:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = ((uint64_t)core_irt >> 32) | (old_word & 0xFFFFFFFF00000000LL);
        write_dword_in_memory();
        break;
    case 5:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = ((uint64_t)core_irt >> 40) | (old_word & 0xFFFFFFFFFF000000LL);
        write_dword_in_memory();
        break;
    case 6:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = ((uint64_t)core_irt >> 48) | (old_word & 0xFFFFFFFFFFFF0000LL);
        write_dword_in_memory();
        break;
    case 7:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = ((uint64_t)core_irt >> 56) | (old_word & 0xFFFFFFFFFFFFFF00LL);
        write_dword_in_memory();
        break;
    }
}

static void SDR()
{
    uint64_t old_word = 0;
    g_pure_interpreter.address += 4;
    switch ((core_iimmediate + irs32) & 7)
    {
    case 0:
        g_r4300.address = core_iimmediate + irs32;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = (core_irt << 56) | (old_word & 0x00FFFFFFFFFFFFFFLL);
        write_dword_in_memory();
        break;
    case 1:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = (core_irt << 48) | (old_word & 0x0000FFFFFFFFFFFFLL);
        write_dword_in_memory();
        break;
    case 2:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = (core_irt << 40) | (old_word & 0x000000FFFFFFFFFFLL);
        write_dword_in_memory();
        break;
    case 3:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = (core_irt << 32) | (old_word & 0x00000000FFFFFFFFLL);
        write_dword_in_memory();
        break;
    case 4:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = (core_irt << 24) | (old_word & 0x0000000000FFFFFFLL);
        write_dword_in_memory();
        break;
    case 5:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = (core_irt << 16) | (old_word & 0x000000000000FFFFLL);
        write_dword_in_memory();
        break;
    case 6:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.rdword = &old_word;
        read_dword_in_memory();
        g_r4300.dword = (core_irt << 8) | (old_word & 0x00000000000000FFLL);
        write_dword_in_memory();
        break;
    case 7:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFF8;
        g_r4300.dword = core_irt;
        write_dword_in_memory();
        break;
    }
}

static void SWR()
{
    uint64_t old_word = 0;
    g_pure_interpreter.address += 4;
    switch ((core_iimmediate + irs32) & 3)
    {
    case 0:
        g_r4300.address = core_iimmediate + irs32;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        g_r4300.word = ((uint32_t)core_irt << 24) | (old_word & 0x00FFFFFF);
        write_word_in_memory();
        break;
    case 1:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        g_r4300.word = ((uint32_t)core_irt << 16) | (old_word & 0x0000FFFF);
        write_word_in_memory();
        break;
    case 2:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.rdword = &old_word;
        read_word_in_memory();
        g_r4300.word = ((uint32_t)core_irt << 8) | (old_word & 0x000000FF);
        write_word_in_memory();
        break;
    case 3:
        g_r4300.address = (core_iimmediate + irs32) & 0xFFFFFFFC;
        g_r4300.word = (uint32_t)core_irt;
        write_word_in_memory();
        break;
    }
}

static void CACHE()
{
    g_pure_interpreter.address += 4;
}

static void LL()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 3u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    g_pure_interpreter.address += 4;
    read_word_in_memory();
    if (g_r4300.address)
    {
        const uint32_t paddr = ((addr < 0x80000000u || addr >= 0xC0000000u) ? g_r4300.address : addr) & 0x1FFFFFFFu;
        core_LLAddr = paddr >> 4;
        if (rt != g_r4300.reg) sign_extended(core_irt);
        g_r4300.llbit = 1;
    }
}

static void LLD()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 7u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    g_pure_interpreter.address += 4;
    read_dword_in_memory();
    if (g_r4300.address)
    {
        const uint32_t paddr = ((addr < 0x80000000u || addr >= 0xC0000000u) ? g_r4300.address : addr) & 0x1FFFFFFFu;
        core_LLAddr = paddr >> 4;
        g_r4300.llbit = 1;
    }
}

static void LWC1()
{
    uint64_t temp;
    if (check_cop1_unusable()) return;
    const uint32_t addr = core_lfoffset + g_r4300.reg[core_lfbase];
    if (addr & 3u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.rdword = &temp;
    read_word_in_memory();
    if (g_r4300.address) *((int32_t *)g_r4300.reg_cop1_simple[core_lfft]) = *g_r4300.rdword;
}

static void LDC1()
{
    if (check_cop1_unusable()) return;
    const uint32_t addr = core_lfoffset + g_r4300.reg[core_lfbase];
    if (addr & 7u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.rdword = (uint64_t *)g_r4300.reg_cop1_double[core_lfft];
    read_dword_in_memory();
}

static void LD()
{
    uint64_t sink = 0;
    auto *const rt = g_r4300.PC->f.i.rt;
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 7u)
    {
        address_error_exception(addr, 0);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.rdword = load_target(rt, sink);
    read_dword_in_memory();
}

static void SC()
{
    auto *const rt = g_r4300.PC->f.i.rt;
    if (g_r4300.llbit)
    {
        const uint32_t addr = core_iimmediate + irs32;
        if (addr & 3u)
        {
            address_error_exception(addr, 1);
            return;
        }
        g_pure_interpreter.address += 4;
        g_r4300.address = addr;
        g_r4300.word = (uint32_t)(core_irt & 0xFFFFFFFF);
        write_word_in_memory();
        if (g_r4300.address)
        {
            g_r4300.llbit = 0;
            if (rt != g_r4300.reg) core_irt = 1;
        }
    }
    else
    {
        g_pure_interpreter.address += 4;
        if (rt != g_r4300.reg) core_irt = 0;
    }
}

static void SCD()
{
    auto *const rt = g_r4300.PC->f.i.rt;
    if (g_r4300.llbit)
    {
        const uint32_t addr = core_iimmediate + irs32;
        if (addr & 7u)
        {
            address_error_exception(addr, 1);
            return;
        }
        g_pure_interpreter.address += 4;
        g_r4300.address = addr;
        g_r4300.dword = core_irt;
        write_dword_in_memory();
        if (g_r4300.address)
        {
            g_r4300.llbit = 0;
            if (rt != g_r4300.reg) core_irt = 1;
        }
    }
    else
    {
        g_pure_interpreter.address += 4;
        if (rt != g_r4300.reg) core_irt = 0;
    }
}

static void SWC1()
{
    if (check_cop1_unusable()) return;
    const uint32_t addr = core_lfoffset + g_r4300.reg[core_lfbase];
    if (addr & 3u)
    {
        address_error_exception(addr, 1);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.word = *((int32_t *)g_r4300.reg_cop1_simple[core_lfft]);
    write_word_in_memory();
}

static void SDC1()
{
    if (check_cop1_unusable()) return;
    const uint32_t addr = core_lfoffset + g_r4300.reg[core_lfbase];
    if (addr & 7u)
    {
        address_error_exception(addr, 1);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.dword = *((uint64_t *)g_r4300.reg_cop1_double[core_lfft]);
    write_dword_in_memory();
}

static void SD()
{
    const uint32_t addr = core_iimmediate + irs32;
    if (addr & 7u)
    {
        address_error_exception(addr, 1);
        return;
    }
    g_pure_interpreter.address += 4;
    g_r4300.address = addr;
    g_r4300.dword = core_irt;
    write_dword_in_memory();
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
    if ((g_pure_interpreter.address >= 0x80000000) && (g_pure_interpreter.address < 0xc0000000))
    {
        if ((g_pure_interpreter.address < 0x80800000) ||
            (g_pure_interpreter.address >= 0xa0000000 && g_pure_interpreter.address < 0xa0800000))
        {
            g_r4300.vr_op = *(uint32_t *)&((unsigned char *)g_r4300.rdram)[(g_pure_interpreter.address & 0x7FFFFF)];
            /*if ((debug_count+Count) > 0xabaa20)
              g_core->log_info("count:%x, add:%x, op:%x, l{}\n", (int32_t)(Count+debug_count),
                 interp_addr, op, line);*/
            decode_instruction(*g_r4300.PC, g_r4300.vr_op);
        }
        else if ((g_pure_interpreter.address >= 0xa4000000) && (g_pure_interpreter.address < 0xa4001000))
        {
            g_r4300.vr_op = g_r4300.SP_DMEM[(g_pure_interpreter.address & 0xFFF) / 4];
            decode_instruction(*g_r4300.PC, g_r4300.vr_op);
        }
        else if ((g_pure_interpreter.address > 0xb0000000))
        {
            g_r4300.vr_op = ((uint32_t *)g_r4300.rom.data)[(g_pure_interpreter.address & 0xFFFFFFF) / 4];
            decode_instruction(*g_r4300.PC, g_r4300.vr_op);
        }
        else
        {
            critical_stop(
                std::format("Attempted to prefetch unmapped memory at {:#08x}", (int32_t)g_pure_interpreter.address));
        }
    }
    else
    {
        uint32_t addr = g_pure_interpreter.address, phys;
        phys = virtual_to_physical_address(g_pure_interpreter.address, 2);
        if (phys != 0x00000000)
            g_pure_interpreter.address = phys;
        else
        {
            prefetch();
            return;
        }
        prefetch();
        g_pure_interpreter.address = addr;
        return;
    }
    if (g_ctx.tl_active()) tracelog_log_pure();
}

void pure_interpreter()
{
    g_pure_interpreter.address = 0xa4000040;
    g_r4300.stop = 0;
    g_pure_interpreter_internal.decoded_instruction = {};
    g_r4300.PC = &g_pure_interpreter_internal.decoded_instruction;
    g_r4300.last_addr = g_pure_interpreter.address;
    g_r4300.core_executing = true;
    g_core->callbacks.core_executing_changed(g_r4300.core_executing);
    g_core->log_info(std::format("core_executing: {}", (bool)g_r4300.core_executing));
    while (!g_r4300.stop)
    {
        const uint32_t instr_addr = g_pure_interpreter.address;

        prefetch();

        CoreDbgCPUState state = {.address = instr_addr, .opcode = g_r4300.vr_op};

        dbg_call_breakpoints_and_wait(state);

        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
        g_r4300.beq_ignore_jmp = false;
    }
    g_r4300.PC->addr = g_pure_interpreter.address;
}

void interprete_section(uint32_t addr)
{
    g_pure_interpreter.address = addr;
    g_pure_interpreter_internal.decoded_instruction = {};
    g_r4300.PC = &g_pure_interpreter_internal.decoded_instruction;
    g_r4300.last_addr = g_pure_interpreter.address;
    while (!g_r4300.stop && (addr >> 12) == (g_pure_interpreter.address >> 12))
    {
        prefetch();
        if (g_ctx.tl_active()) tracelog_log_pure();
        g_r4300.PC->addr = g_pure_interpreter.address;
        interp_ops[((g_r4300.vr_op >> 26) & 0x3F)]();
    }
    g_r4300.PC->addr = g_pure_interpreter.address;
}
