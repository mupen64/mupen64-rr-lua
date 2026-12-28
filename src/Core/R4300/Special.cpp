/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Ops.hpp>
#include <R4300/Exception.hpp>
#include <R4300/Macros.hpp>
#include <cstdint>

void NOP()
{
    g_r4300.PC++;
}

void SLL()
{
    rrd32 = (uint32_t)(rrt32) << core_rsa;
    sign_extended(core_rrd);
    g_r4300.PC++;
}

void SRL()
{
    rrd32 = (uint32_t)rrt32 >> core_rsa;
    sign_extended(core_rrd);
    g_r4300.PC++;
}

void SRA()
{
    rrd32 = static_cast<int32_t>(core_rrt >> core_rsa);
    sign_extended(core_rrd);
    g_r4300.PC++;
}

void SLLV()
{
    rrd32 = (uint32_t)(rrt32) << (rrs32 & 0x1F);
    sign_extended(core_rrd);
    g_r4300.PC++;
}

void SRLV()
{
    rrd32 = (uint32_t)rrt32 >> (rrs32 & 0x1F);
    sign_extended(core_rrd);
    g_r4300.PC++;
}

void SRAV()
{
    rrd32 = static_cast<int32_t>(core_rrt >> (rrs32 & 0x1F));
    sign_extended(core_rrd);
    g_r4300.PC++;
}

void JR()
{
    g_r4300.local_rs32 = irs32;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (static_cast<uint32_t>(g_r4300.local_rs32) & 3u)
    {
        address_error_exception(static_cast<uint32_t>(g_r4300.local_rs32), 2);
        return;
    }
    jump_to(g_r4300.local_rs32);
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void JALR()
{
    uint64_t *dest = (uint64_t *)g_r4300.PC->f.r.rd;
    g_r4300.local_rs32 = rrs32;
    g_r4300.PC++;
    g_r4300.delay_slot = 1;
    g_r4300.PC->ops();
    update_count();
    g_r4300.delay_slot = 0;
    if (!g_r4300.skip_jump)
    {
        if (dest != reinterpret_cast<uint64_t *>(g_r4300.reg))
        {
            *dest = g_r4300.PC->addr;
            sign_extended(*dest);
        }

        if (static_cast<uint32_t>(g_r4300.local_rs32) & 3u)
        {
            address_error_exception(static_cast<uint32_t>(g_r4300.local_rs32), 2);
            return;
        }

        jump_to(g_r4300.local_rs32);
    }
    g_r4300.last_addr = g_r4300.PC->addr;
    if (g_r4300.next_interrupt <= core_Count) gen_interrupt();
}

void SYSCALL()
{
    core_Cause = (core_Cause & 0x8000FF00u) | (8u << 2);
    exception_general();
}

void BREAK()
{
    core_Cause = (core_Cause & 0x8000FF00u) | (9u << 2);
    exception_general();
}

void SYNC()
{
    g_r4300.PC++;
}

void MFHI()
{
    core_rrd = g_r4300.hi;
    g_r4300.PC++;
}

void MTHI()
{
    g_r4300.hi = core_rrs;
    g_r4300.PC++;
}

void MFLO()
{
    core_rrd = g_r4300.lo;
    g_r4300.PC++;
}

void MTLO()
{
    g_r4300.lo = core_rrs;
    g_r4300.PC++;
}

void DSLLV()
{
    core_rrd = core_rrt << (rrs32 & 0x3F);
    g_r4300.PC++;
}

void DSRLV()
{
    core_rrd = (uint64_t)core_rrt >> (rrs32 & 0x3F);
    g_r4300.PC++;
}

void DSRAV()
{
    core_rrd = (int64_t)core_rrt >> (rrs32 & 0x3F);
    g_r4300.PC++;
}

void MULT()
{
    int64_t temp;
    temp = core_rrs * core_rrt;
    g_r4300.hi = temp >> 32;
    g_r4300.lo = temp;
    sign_extended(g_r4300.lo);
    g_r4300.PC++;
}

void MULTU()
{
    uint64_t temp;
    temp = (uint32_t)core_rrs * (uint64_t)((uint32_t)core_rrt);
    g_r4300.hi = (int64_t)temp >> 32;
    g_r4300.lo = temp;
    sign_extended(g_r4300.lo);
    g_r4300.PC++;
}

void DIV()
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
    g_r4300.PC++;
}

void DIVU()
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
    g_r4300.PC++;
}

void DMULT()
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
    g_r4300.PC++;
}

void DMULTU()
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

    g_r4300.PC++;
}

void DDIV()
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
    g_r4300.PC++;
}

void DDIVU()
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
    g_r4300.PC++;
}

void ADD()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = rrs32 + rrt32;
        sign_extended(core_rrd);
    }
    g_r4300.PC++;
}

void ADDU()
{
    rrd32 = rrs32 + rrt32;
    sign_extended(core_rrd);
    g_r4300.PC++;
}

void SUB()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg)
    {
        rrd32 = rrs32 - rrt32;
        sign_extended(core_rrd);
    }
    g_r4300.PC++;
}

void SUBU()
{
    rrd32 = rrs32 - rrt32;
    sign_extended(core_rrd);
    g_r4300.PC++;
}

void AND()
{
    core_rrd = core_rrs & core_rrt;
    g_r4300.PC++;
}

void OR()
{
    core_rrd = core_rrs | core_rrt;
    g_r4300.PC++;
}

void XOR()
{
    core_rrd = core_rrs ^ core_rrt;
    g_r4300.PC++;
}

void NOR()
{
    core_rrd = ~(core_rrs | core_rrt);
    g_r4300.PC++;
}

void SLT()
{
    if (core_rrs < core_rrt)
        core_rrd = 1;
    else
        core_rrd = 0;
    g_r4300.PC++;
}

void SLTU()
{
    if ((uint64_t)core_rrs < (uint64_t)core_rrt)
        core_rrd = 1;
    else
        core_rrd = 0;
    g_r4300.PC++;
}

void DADD()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs + core_rrt;
    g_r4300.PC++;
}

void DADDU()
{
    core_rrd = core_rrs + core_rrt;
    g_r4300.PC++;
}

void DSUB()
{
    if (g_r4300.PC->f.r.rd != g_r4300.reg) core_rrd = core_rrs - core_rrt;
    g_r4300.PC++;
}

void DSUBU()
{
    core_rrd = core_rrs - core_rrt;
    g_r4300.PC++;
}

static void raise_trap()
{
    core_Cause = (core_Cause & 0x8000FF00u) | (13u << 2);
    exception_general();
}

void TGE()
{
    if (core_rrs >= core_rrt)
        raise_trap();
    else
        g_r4300.PC++;
}

void TGEU()
{
    if (static_cast<uint64_t>(core_rrs) >= static_cast<uint64_t>(core_rrt))
        raise_trap();
    else
        g_r4300.PC++;
}

void TLT()
{
    if (core_rrs < core_rrt)
        raise_trap();
    else
        g_r4300.PC++;
}

void TLTU()
{
    if (static_cast<uint64_t>(core_rrs) < static_cast<uint64_t>(core_rrt))
        raise_trap();
    else
        g_r4300.PC++;
}

void TEQ()
{
    if (core_rrs == core_rrt)
        raise_trap();
    else
        g_r4300.PC++;
}

void TNE()
{
    if (core_rrs != core_rrt)
        raise_trap();
    else
        g_r4300.PC++;
}

void TGEI()
{
    if (core_irs >= static_cast<int64_t>(core_iimmediate))
        raise_trap();
    else
        g_r4300.PC++;
}

void TGEIU()
{
    if (static_cast<uint64_t>(core_irs) >= static_cast<uint64_t>(static_cast<int64_t>(core_iimmediate)))
        raise_trap();
    else
        g_r4300.PC++;
}

void TLTI()
{
    if (core_irs < static_cast<int64_t>(core_iimmediate))
        raise_trap();
    else
        g_r4300.PC++;
}

void TLTIU()
{
    if (static_cast<uint64_t>(core_irs) < static_cast<uint64_t>(static_cast<int64_t>(core_iimmediate)))
        raise_trap();
    else
        g_r4300.PC++;
}

void TEQI()
{
    if (core_irs == static_cast<int64_t>(core_iimmediate))
        raise_trap();
    else
        g_r4300.PC++;
}

void TNEI()
{
    if (core_irs != static_cast<int64_t>(core_iimmediate))
        raise_trap();
    else
        g_r4300.PC++;
}

void DSLL()
{
    core_rrd = core_rrt << core_rsa;
    g_r4300.PC++;
}

void DSRL()
{
    core_rrd = (uint64_t)core_rrt >> core_rsa;
    g_r4300.PC++;
}

void DSRA()
{
    core_rrd = core_rrt >> core_rsa;
    g_r4300.PC++;
}

void DSLL32()
{
    core_rrd = core_rrt << (32 + core_rsa);
    g_r4300.PC++;
}

void DSRL32()
{
    core_rrd = (uint64_t)core_rrt >> (32 + core_rsa);
    g_r4300.PC++;
}

void DSRA32()
{
    core_rrd = (int64_t)core_rrt >> (32 + core_rsa);
    g_r4300.PC++;
}
