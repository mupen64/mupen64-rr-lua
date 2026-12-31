/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/Alu.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/Ops.hpp>
#include <R4300/Exception.hpp>
#include <R4300/Macros.hpp>
#include <cstdint>

namespace Core::R4300
{
namespace
{
// Shifts by the shift amount of the instruction.
template <auto Compute> void shift_op()
{
    rrd() = Compute(rrt(), rsa());
    g_state.PC++;
}

template <auto Compute> void register_op()
{
    rrd() = Compute(rrs(), rrt());
    g_state.PC++;
}

template <auto Compute> void immediate_op()
{
    irt() = Compute(irs(), iimmediate());
    g_state.PC++;
}

// The additions and subtractions that raise an exception if they overflow. The exception happens even if the
// destination is $zero.
template <typename Integer, auto Overflows> void overflow_op()
{
    int64_t result;
    if (Overflows(static_cast<Integer>(rrs()), static_cast<Integer>(rrt()), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (g_state.PC->f.r.rd != g_state.reg) rrd() = result;
    g_state.PC++;
}

template <typename Integer> void overflow_immediate_op()
{
    int64_t result;
    if (add_overflows(static_cast<Integer>(irs()), static_cast<Integer>(iimmediate()), result))
    {
        Exception::integer_overflow_exception();
        return;
    }
    if (g_state.PC->f.i.rt != g_state.reg) irt() = result;
    g_state.PC++;
}

// Multiplications and divisions.
template <auto Compute> void hi_lo_op()
{
    const Alu::HiLo result = Compute(rrs(), rrt());
    g_state.hi = result.hi;
    g_state.lo = result.lo;
    g_state.PC++;
}

void trap_if(bool condition)
{
    if (!condition)
    {
        g_state.PC++;
        return;
    }
    Cause() = (Cause() & 0x8000FF00u) | (13u << 2);
    Exception::exception_general();
}

template <auto Condition> void trap_op()
{
    trap_if(Condition(rrs(), rrt()));
}

template <auto Condition> void trap_immediate_op()
{
    trap_if(Condition(irs(), iimmediate()));
}
} // namespace

void NOP()
{
    g_state.PC++;
}

void SLL()
{
    shift_op<Alu::sll>();
}

void SRL()
{
    shift_op<Alu::srl>();
}

void SRA()
{
    shift_op<Alu::sra>();
}

void SLLV()
{
    register_op<Alu::sllv>();
}

void SRLV()
{
    register_op<Alu::srlv>();
}

void SRAV()
{
    register_op<Alu::srav>();
}

void JR()
{
    g_state.local_rs32 = irs32();
    g_state.PC++;
    run_delay_slot();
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
    run_delay_slot();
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
    register_op<Alu::dsllv>();
}

void DSRLV()
{
    register_op<Alu::dsrlv>();
}

void DSRAV()
{
    register_op<Alu::dsrav>();
}

void MULT()
{
    hi_lo_op<Alu::mult>();
}

void MULTU()
{
    hi_lo_op<Alu::multu>();
}

void DIV()
{
    hi_lo_op<Alu::divide<int32_t>>();
}

void DIVU()
{
    hi_lo_op<Alu::divide<uint32_t>>();
}

void DMULT()
{
    hi_lo_op<Alu::dmult>();
}

void DMULTU()
{
    hi_lo_op<Alu::dmultu>();
}

void DDIV()
{
    hi_lo_op<Alu::divide<int64_t>>();
}

void DDIVU()
{
    hi_lo_op<Alu::divide<uint64_t>>();
}

void ADD()
{
    overflow_op<int32_t, Alu::add>();
}

void ADDU()
{
    register_op<Alu::addu>();
}

void SUB()
{
    overflow_op<int32_t, Alu::sub>();
}

void SUBU()
{
    register_op<Alu::subu>();
}

void AND()
{
    register_op<Alu::and_>();
}

void OR()
{
    register_op<Alu::or_>();
}

void XOR()
{
    register_op<Alu::xor_>();
}

void NOR()
{
    register_op<Alu::nor>();
}

void SLT()
{
    register_op<Alu::less>();
}

void SLTU()
{
    register_op<Alu::less_unsigned>();
}

void DADD()
{
    overflow_op<int64_t, Alu::add>();
}

void DADDU()
{
    register_op<Alu::daddu>();
}

void DSUB()
{
    overflow_op<int64_t, Alu::sub>();
}

void DSUBU()
{
    register_op<Alu::dsubu>();
}

void TGE()
{
    trap_op<Alu::greater_equal>();
}

void TGEU()
{
    trap_op<Alu::greater_equal_unsigned>();
}

void TLT()
{
    trap_op<Alu::less>();
}

void TLTU()
{
    trap_op<Alu::less_unsigned>();
}

void TEQ()
{
    trap_op<Alu::equal>();
}

void TNE()
{
    trap_op<Alu::not_equal>();
}

void TGEI()
{
    trap_immediate_op<Alu::greater_equal>();
}

void TGEIU()
{
    trap_immediate_op<Alu::greater_equal_unsigned>();
}

void TLTI()
{
    trap_immediate_op<Alu::less>();
}

void TLTIU()
{
    trap_immediate_op<Alu::less_unsigned>();
}

void TEQI()
{
    trap_immediate_op<Alu::equal>();
}

void TNEI()
{
    trap_immediate_op<Alu::not_equal>();
}

void DSLL()
{
    shift_op<Alu::dsll>();
}

void DSRL()
{
    shift_op<Alu::dsrl>();
}

void DSRA()
{
    shift_op<Alu::dsra>();
}

void DSLL32()
{
    shift_op<Alu::dsll32>();
}

void DSRL32()
{
    shift_op<Alu::dsrl32>();
}

void DSRA32()
{
    shift_op<Alu::dsra32>();
}

// The immediate instructions.

void ADDI()
{
    overflow_immediate_op<int32_t>();
}

void ADDIU()
{
    immediate_op<Alu::addiu>();
}

void DADDIU()
{
    immediate_op<Alu::daddiu>();
}

void SLTI()
{
    immediate_op<Alu::less>();
}

void SLTIU()
{
    immediate_op<Alu::less_unsigned>();
}

void ANDI()
{
    immediate_op<Alu::andi>();
}

void ORI()
{
    immediate_op<Alu::ori>();
}

void XORI()
{
    immediate_op<Alu::xori>();
}

void LUI()
{
    immediate_op<Alu::lui>();
}

void DADDI()
{
    overflow_immediate_op<int64_t>();
}
} // namespace Core::R4300
