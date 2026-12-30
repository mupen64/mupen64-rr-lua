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

namespace Core::R4300
{
void NOP()
{
    g_state.PC++;
}

void SLL()
{
    rrd32() = (uint32_t)(rrt32()) << rsa();
    sign_extended(rrd());
    g_state.PC++;
}

void SRL()
{
    rrd32() = (uint32_t)rrt32() >> rsa();
    sign_extended(rrd());
    g_state.PC++;
}

void SRA()
{
    rrd32() = static_cast<int32_t>(rrt() >> rsa());
    sign_extended(rrd());
    g_state.PC++;
}

void SLLV()
{
    rrd32() = (uint32_t)(rrt32()) << (rrs32() & 0x1F);
    sign_extended(rrd());
    g_state.PC++;
}

void SRLV()
{
    rrd32() = (uint32_t)rrt32() >> (rrs32() & 0x1F);
    sign_extended(rrd());
    g_state.PC++;
}

void SRAV()
{
    rrd32() = static_cast<int32_t>(rrt() >> (rrs32() & 0x1F));
    sign_extended(rrd());
    g_state.PC++;
}

void JR()
{
    g_state.local_rs32 = irs32();
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (static_cast<uint32_t>(g_state.local_rs32) & 3u)
    {
        Exception::address_error_exception(static_cast<uint32_t>(g_state.local_rs32), 2);
        return;
    }
    jump_to(g_state.local_rs32);
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void JALR()
{
    uint64_t *dest = (uint64_t *)g_state.PC->f.r.rd;
    g_state.local_rs32 = rrs32();
    // The delay slot already sees the new link register.
    if (dest != reinterpret_cast<uint64_t *>(g_state.reg))
        *dest = static_cast<int64_t>(static_cast<int32_t>(g_state.PC->addr + 8));
    g_state.PC++;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    update_count();
    g_state.delay_slot = 0;
    if (!g_state.skip_jump)
    {
        if (static_cast<uint32_t>(g_state.local_rs32) & 3u)
        {
            Exception::address_error_exception(static_cast<uint32_t>(g_state.local_rs32), 2);
            return;
        }

        jump_to(g_state.local_rs32);
    }
    g_state.last_addr = g_state.PC->addr;
    if (g_state.next_interrupt <= Count()) Interrupt::gen_interrupt();
}

void SYSCALL()
{
    Cause() = (Cause() & 0x8000FF00u) | (8u << 2);
    Exception::exception_general();
}

void BREAK()
{
    Cause() = (Cause() & 0x8000FF00u) | (9u << 2);
    Exception::exception_general();
}

void SYNC()
{
    g_state.PC++;
}

void MFHI()
{
    rrd() = g_state.hi;
    g_state.PC++;
}

void MTHI()
{
    g_state.hi = rrs();
    g_state.PC++;
}

void MFLO()
{
    rrd() = g_state.lo;
    g_state.PC++;
}

void MTLO()
{
    g_state.lo = rrs();
    g_state.PC++;
}

void DSLLV()
{
    rrd() = rrt() << (rrs32() & 0x3F);
    g_state.PC++;
}

void DSRLV()
{
    rrd() = (uint64_t)rrt() >> (rrs32() & 0x3F);
    g_state.PC++;
}

void DSRAV()
{
    rrd() = (int64_t)rrt() >> (rrs32() & 0x3F);
    g_state.PC++;
}

void MULT()
{
    const int64_t temp = mult_word(rrs(), rrt());
    g_state.hi = temp >> 32;
    g_state.lo = temp;
    sign_extended(g_state.lo);
    g_state.PC++;
}

void MULTU()
{
    uint64_t temp;
    temp = (uint32_t)rrs() * (uint64_t)((uint32_t)rrt());
    g_state.hi = (int64_t)temp >> 32;
    g_state.lo = temp;
    sign_extended(g_state.lo);
    g_state.PC++;
}

void DIV()
{
    if (!rrt32())
    {
        g_state.lo = (rrs32() < 0) ? 1 : -1;
        g_state.hi = rrs32();
    }
    else if (rrs32() == INT32_MIN && rrt32() == -1)
    {
        g_state.lo = INT32_MIN;
        g_state.hi = 0;
    }
    else
    {
        g_state.lo = rrs32() / rrt32();
        g_state.hi = rrs32() % rrt32();
    }
    sign_extended(g_state.lo);
    sign_extended(g_state.hi);
    g_state.PC++;
}

void DIVU()
{
    if (!rrt32())
    {
        g_state.lo = -1;
        g_state.hi = static_cast<int32_t>(rrs32());
    }
    else
    {
        g_state.lo = static_cast<int32_t>(static_cast<uint32_t>(rrs32()) / static_cast<uint32_t>(rrt32()));
        g_state.hi = static_cast<int32_t>(static_cast<uint32_t>(rrs32()) % static_cast<uint32_t>(rrt32()));
    }
    sign_extended(g_state.lo);
    sign_extended(g_state.hi);
    g_state.PC++;
}

void DMULT()
{
    uint64_t op1, op2, op3, op4;
    uint64_t result1, result2, result3, result4;
    uint64_t temp1, temp2, temp3, temp4;
    int32_t sign = 0;

    if (rrs() < 0)
    {
        op2 = -rrs();
        sign = 1 - sign;
    }
    else
        op2 = rrs();
    if (rrt() < 0)
    {
        op4 = -rrt();
        sign = 1 - sign;
    }
    else
        op4 = rrt();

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

    g_state.lo = result1 | (result2 << 32);
    g_state.hi = (result3 & 0xFFFFFFFF) | (result4 << 32);
    if (sign)
    {
        g_state.hi = ~g_state.hi;
        if (!g_state.lo)
            g_state.hi++;
        else
            g_state.lo = ~g_state.lo + 1;
    }
    g_state.PC++;
}

void DMULTU()
{
    uint64_t op1, op2, op3, op4;
    uint64_t result1, result2, result3, result4;
    uint64_t temp1, temp2, temp3, temp4;

    op1 = rrs() & 0xFFFFFFFF;
    op2 = (rrs() >> 32) & 0xFFFFFFFF;
    op3 = rrt() & 0xFFFFFFFF;
    op4 = (rrt() >> 32) & 0xFFFFFFFF;

    temp1 = op1 * op3;
    temp2 = (temp1 >> 32) + op1 * op4;
    temp3 = op2 * op3;
    temp4 = (temp3 >> 32) + op2 * op4;

    result1 = temp1 & 0xFFFFFFFF;
    result2 = temp2 + (temp3 & 0xFFFFFFFF);
    result3 = (result2 >> 32) + temp4;
    result4 = (result3 >> 32);

    g_state.lo = result1 | (result2 << 32);
    g_state.hi = (result3 & 0xFFFFFFFF) | (result4 << 32);

    g_state.PC++;
}

void DDIV()
{
    if (!rrt())
    {
        g_state.lo = (rrs() < 0) ? 1 : -1;
        g_state.hi = rrs();
    }
    else if (rrs() == INT64_MIN && rrt() == -1)
    {
        g_state.lo = INT64_MIN;
        g_state.hi = 0;
    }
    else
    {
        g_state.lo = (int64_t)rrs() / (int64_t)rrt();
        g_state.hi = (int64_t)rrs() % (int64_t)rrt();
    }
    g_state.PC++;
}

void DDIVU()
{
    if (!rrt())
    {
        g_state.lo = -1;
        g_state.hi = rrs();
    }
    else
    {
        g_state.lo = (uint64_t)rrs() / (uint64_t)rrt();
        g_state.hi = (uint64_t)rrs() % (uint64_t)rrt();
    }
    g_state.PC++;
}

void ADD()
{
    int64_t result;
    if (add_overflows(rrs32(), rrt32(), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (g_state.PC->f.r.rd != g_state.reg) rrd() = result;
    g_state.PC++;
}

void ADDU()
{
    rrd32() = rrs32() + rrt32();
    sign_extended(rrd());
    g_state.PC++;
}

void SUB()
{
    int64_t result;
    if (sub_overflows(rrs32(), rrt32(), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (g_state.PC->f.r.rd != g_state.reg) rrd() = result;
    g_state.PC++;
}

void SUBU()
{
    rrd32() = rrs32() - rrt32();
    sign_extended(rrd());
    g_state.PC++;
}

void AND()
{
    rrd() = rrs() & rrt();
    g_state.PC++;
}

void OR()
{
    rrd() = rrs() | rrt();
    g_state.PC++;
}

void XOR()
{
    rrd() = rrs() ^ rrt();
    g_state.PC++;
}

void NOR()
{
    rrd() = ~(rrs() | rrt());
    g_state.PC++;
}

void SLT()
{
    if (rrs() < rrt())
        rrd() = 1;
    else
        rrd() = 0;
    g_state.PC++;
}

void SLTU()
{
    if ((uint64_t)rrs() < (uint64_t)rrt())
        rrd() = 1;
    else
        rrd() = 0;
    g_state.PC++;
}

void DADD()
{
    int64_t result;
    if (add_overflows(rrs(), rrt(), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (g_state.PC->f.r.rd != g_state.reg) rrd() = result;
    g_state.PC++;
}

void DADDU()
{
    rrd() = rrs() + rrt();
    g_state.PC++;
}

void DSUB()
{
    int64_t result;
    if (sub_overflows(rrs(), rrt(), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (g_state.PC->f.r.rd != g_state.reg) rrd() = result;
    g_state.PC++;
}

void DSUBU()
{
    rrd() = rrs() - rrt();
    g_state.PC++;
}

static void raise_trap()
{
    Cause() = (Cause() & 0x8000FF00u) | (13u << 2);
    Exception::exception_general();
}

void TGE()
{
    if (rrs() >= rrt())
        raise_trap();
    else
        g_state.PC++;
}

void TGEU()
{
    if (static_cast<uint64_t>(rrs()) >= static_cast<uint64_t>(rrt()))
        raise_trap();
    else
        g_state.PC++;
}

void TLT()
{
    if (rrs() < rrt())
        raise_trap();
    else
        g_state.PC++;
}

void TLTU()
{
    if (static_cast<uint64_t>(rrs()) < static_cast<uint64_t>(rrt()))
        raise_trap();
    else
        g_state.PC++;
}

void TEQ()
{
    if (rrs() == rrt())
        raise_trap();
    else
        g_state.PC++;
}

void TNE()
{
    if (rrs() != rrt())
        raise_trap();
    else
        g_state.PC++;
}

void TGEI()
{
    if (irs() >= static_cast<int64_t>(iimmediate()))
        raise_trap();
    else
        g_state.PC++;
}

void TGEIU()
{
    if (static_cast<uint64_t>(irs()) >= static_cast<uint64_t>(static_cast<int64_t>(iimmediate())))
        raise_trap();
    else
        g_state.PC++;
}

void TLTI()
{
    if (irs() < static_cast<int64_t>(iimmediate()))
        raise_trap();
    else
        g_state.PC++;
}

void TLTIU()
{
    if (static_cast<uint64_t>(irs()) < static_cast<uint64_t>(static_cast<int64_t>(iimmediate())))
        raise_trap();
    else
        g_state.PC++;
}

void TEQI()
{
    if (irs() == static_cast<int64_t>(iimmediate()))
        raise_trap();
    else
        g_state.PC++;
}

void TNEI()
{
    if (irs() != static_cast<int64_t>(iimmediate()))
        raise_trap();
    else
        g_state.PC++;
}

void DSLL()
{
    rrd() = rrt() << rsa();
    g_state.PC++;
}

void DSRL()
{
    rrd() = (uint64_t)rrt() >> rsa();
    g_state.PC++;
}

void DSRA()
{
    rrd() = rrt() >> rsa();
    g_state.PC++;
}

void DSLL32()
{
    rrd() = rrt() << (32 + rsa());
    g_state.PC++;
}

void DSRL32()
{
    rrd() = (uint64_t)rrt() >> (32 + rsa());
    g_state.PC++;
}

void DSRA32()
{
    rrd() = (int64_t)rrt() >> (32 + rsa());
    g_state.PC++;
}
} // namespace Core::R4300
