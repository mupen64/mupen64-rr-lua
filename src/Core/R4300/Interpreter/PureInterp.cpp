/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <Core/API.hpp>
#include <Core/Types.hpp>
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
#include <cmath>
#include <cstdint>
#include <format>

namespace Core::PureInterp
{
PureInterpreterState g_state;

namespace
{
// Handlers decode the operands themselves. They only need a few shifts for that, which is a lot cheaper than decoding
// the whole instruction in advance.
using Handler = void (*)(uint32_t op);

extern const Handler interp_ops[64];

constexpr auto &cpu = R4300::g_state;

constexpr uint32_t rs(uint32_t op)
{
    return (op >> 21) & 0x1F;
}

constexpr uint32_t rt(uint32_t op)
{
    return (op >> 16) & 0x1F;
}

constexpr uint32_t rd(uint32_t op)
{
    return (op >> 11) & 0x1F;
}

constexpr uint32_t sa(uint32_t op)
{
    return (op >> 6) & 0x1F;
}

constexpr uint32_t ft(uint32_t op)
{
    return rt(op);
}

constexpr uint32_t fs(uint32_t op)
{
    return rd(op);
}

constexpr uint32_t fd(uint32_t op)
{
    return sa(op);
}

constexpr int64_t immediate(uint32_t op)
{
    return static_cast<int16_t>(op);
}

/// Sign-extends the lower word of a value, like all instructions with word results do.
constexpr int64_t word(uint64_t value)
{
    return static_cast<int32_t>(value);
}

void write_reg(uint32_t index, int64_t value)
{
    if (index) cpu.reg[index] = value;
}

/// Reads the instruction at the current address.
uint32_t fetch()
{
    uint32_t address = g_state.address;

    // RDRAM through KSEG0 or KSEG1
    if ((address & 0xDF800000) != 0x80000000) [[unlikely]]
    {
        // If the address isn't mapped, this continues at the exception handler.
        while (address < 0x80000000 || address >= 0xC0000000)
        {
            const uint32_t physical = TLB::virtual_to_physical_address(address, 2);
            address = physical ? physical : g_state.address;
        }
    }

    uint32_t op = 0;
    if ((address & 0xDF800000) == 0x80000000) [[likely]]
        op = cpu.rdram[(address & 0x7FFFFF) / 4];
    else if (address >= 0xA4000000 && address < 0xA4001000)
        op = cpu.SP_DMEM[(address & 0xFFF) / 4];
    else if (address > 0xB0000000)
        op = reinterpret_cast<const uint32_t *>(cpu.rom.data)[(address & 0xFFFFFFF) / 4];
    else
        R4300::critical_stop(std::format("Attempted to prefetch unmapped memory at {:#08x}", address));

    if (Tracelog::active()) [[unlikely]]
        Tracelog::log_pure(g_state.address, op);
    return op;
}

void execute(uint32_t op)
{
    interp_ops[op >> 26](op);
}

void NI(uint32_t)
{
    R4300::raise_reserved_instruction();
}

void NOP(uint32_t)
{
    g_state.address += 4;
}

template <auto Compute> void register_op(uint32_t op)
{
    write_reg(rd(op), Compute(cpu.reg[rs(op)], cpu.reg[rt(op)]));
    g_state.address += 4;
}

template <auto Compute> void shift_op(uint32_t op)
{
    write_reg(rd(op), Compute(cpu.reg[rt(op)], sa(op)));
    g_state.address += 4;
}

template <auto Compute> void immediate_op(uint32_t op)
{
    write_reg(rt(op), Compute(cpu.reg[rs(op)], immediate(op)));
    g_state.address += 4;
}

void write_unless_overflowed(uint32_t index, bool overflowed, int64_t result)
{
    if (overflowed)
    {
        Exception::integer_overflow_exception();
        return;
    }
    write_reg(index, result);
    g_state.address += 4;
}

template <typename Integer> void add_op(uint32_t op)
{
    int64_t result;
    const bool overflowed =
        R4300::add_overflows(static_cast<Integer>(cpu.reg[rs(op)]), static_cast<Integer>(cpu.reg[rt(op)]), result);
    write_unless_overflowed(rd(op), overflowed, result);
}

template <typename Integer> void add_immediate_op(uint32_t op)
{
    int64_t result;
    const bool overflowed =
        R4300::add_overflows(static_cast<Integer>(cpu.reg[rs(op)]), static_cast<Integer>(immediate(op)), result);
    write_unless_overflowed(rt(op), overflowed, result);
}

template <typename Integer> void sub_op(uint32_t op)
{
    int64_t result;
    const bool overflowed =
        R4300::sub_overflows(static_cast<Integer>(cpu.reg[rs(op)]), static_cast<Integer>(cpu.reg[rt(op)]), result);
    write_unless_overflowed(rd(op), overflowed, result);
}

void raise_exception(uint32_t code)
{
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | (code << 2);
    Exception::exception_general();
}

void trap_if(bool condition)
{
    if (condition)
        raise_exception(13);
    else
        g_state.address += 4;
}

template <auto Condition> void trap_op(uint32_t op)
{
    trap_if(Condition(cpu.reg[rs(op)], cpu.reg[rt(op)]));
}

template <auto Condition> void trap_immediate_op(uint32_t op)
{
    trap_if(Condition(cpu.reg[rs(op)], immediate(op)));
}

constexpr auto equal = [](int64_t a, int64_t b) { return a == b; };
constexpr auto not_equal = [](int64_t a, int64_t b) { return a != b; };
constexpr auto less = [](int64_t a, int64_t b) { return a < b; };
constexpr auto less_unsigned = [](uint64_t a, uint64_t b) { return a < b; };
constexpr auto greater_equal = [](int64_t a, int64_t b) { return a >= b; };
constexpr auto greater_equal_unsigned = [](uint64_t a, uint64_t b) { return a >= b; };

constexpr Handler SLL = shift_op<[](uint32_t rt, uint32_t sa) { return word(rt << sa); }>;
constexpr Handler SRL = shift_op<[](uint32_t rt, uint32_t sa) { return word(rt >> sa); }>;
constexpr Handler SRA = shift_op<[](int64_t rt, uint32_t sa) { return word(rt >> sa); }>;
constexpr Handler DSLL = shift_op<[](uint64_t rt, uint32_t sa) { return rt << sa; }>;
constexpr Handler DSRL = shift_op<[](uint64_t rt, uint32_t sa) { return rt >> sa; }>;
constexpr Handler DSRA = shift_op<[](int64_t rt, uint32_t sa) { return rt >> sa; }>;
constexpr Handler DSLL32 = shift_op<[](uint64_t rt, uint32_t sa) { return rt << (32 + sa); }>;
constexpr Handler DSRL32 = shift_op<[](uint64_t rt, uint32_t sa) { return rt >> (32 + sa); }>;
constexpr Handler DSRA32 = shift_op<[](int64_t rt, uint32_t sa) { return rt >> (32 + sa); }>;

constexpr Handler SLLV = register_op<[](uint32_t rs, uint32_t rt) { return word(rt << (rs & 0x1F)); }>;
constexpr Handler SRLV = register_op<[](uint32_t rs, uint32_t rt) { return word(rt >> (rs & 0x1F)); }>;
constexpr Handler SRAV = register_op<[](uint32_t rs, int64_t rt) { return word(rt >> (rs & 0x1F)); }>;
constexpr Handler DSLLV = register_op<[](uint32_t rs, uint64_t rt) { return rt << (rs & 0x3F); }>;
constexpr Handler DSRLV = register_op<[](uint32_t rs, uint64_t rt) { return rt >> (rs & 0x3F); }>;
constexpr Handler DSRAV = register_op<[](uint32_t rs, int64_t rt) { return rt >> (rs & 0x3F); }>;

constexpr Handler ADDU = register_op<[](uint32_t rs, uint32_t rt) { return word(rs + rt); }>;
constexpr Handler SUBU = register_op<[](uint32_t rs, uint32_t rt) { return word(rs - rt); }>;
constexpr Handler DADDU = register_op<[](uint64_t rs, uint64_t rt) { return rs + rt; }>;
constexpr Handler DSUBU = register_op<[](uint64_t rs, uint64_t rt) { return rs - rt; }>;
constexpr Handler AND = register_op<[](int64_t rs, int64_t rt) { return rs & rt; }>;
constexpr Handler OR = register_op<[](int64_t rs, int64_t rt) { return rs | rt; }>;
constexpr Handler XOR = register_op<[](int64_t rs, int64_t rt) { return rs ^ rt; }>;
constexpr Handler NOR = register_op<[](int64_t rs, int64_t rt) { return ~(rs | rt); }>;
constexpr Handler SLT = register_op<less>;
constexpr Handler SLTU = register_op<less_unsigned>;

constexpr Handler ADDIU = immediate_op<[](uint32_t rs, uint32_t immediate) { return word(rs + immediate); }>;
constexpr Handler DADDIU = immediate_op<[](uint64_t rs, uint64_t immediate) { return rs + immediate; }>;
constexpr Handler SLTI = immediate_op<less>;
constexpr Handler SLTIU = immediate_op<less_unsigned>;
constexpr Handler ANDI = immediate_op<[](int64_t rs, uint16_t immediate) { return rs & immediate; }>;
constexpr Handler ORI = immediate_op<[](int64_t rs, uint16_t immediate) { return rs | immediate; }>;
constexpr Handler XORI = immediate_op<[](int64_t rs, uint16_t immediate) { return rs ^ immediate; }>;
constexpr Handler LUI = immediate_op<[](int64_t, uint32_t immediate) { return word(immediate << 16); }>;

constexpr Handler ADD = add_op<int32_t>;
constexpr Handler SUB = sub_op<int32_t>;
constexpr Handler ADDI = add_immediate_op<int32_t>;
constexpr Handler DADD = add_op<int64_t>;
constexpr Handler DSUB = sub_op<int64_t>;
constexpr Handler DADDI = add_immediate_op<int64_t>;

constexpr Handler TGE = trap_op<greater_equal>;
constexpr Handler TGEU = trap_op<greater_equal_unsigned>;
constexpr Handler TLT = trap_op<less>;
constexpr Handler TLTU = trap_op<less_unsigned>;
constexpr Handler TEQ = trap_op<equal>;
constexpr Handler TNE = trap_op<not_equal>;
constexpr Handler TGEI = trap_immediate_op<greater_equal>;
constexpr Handler TGEIU = trap_immediate_op<greater_equal_unsigned>;
constexpr Handler TLTI = trap_immediate_op<less>;
constexpr Handler TLTIU = trap_immediate_op<less_unsigned>;
constexpr Handler TEQI = trap_immediate_op<equal>;
constexpr Handler TNEI = trap_immediate_op<not_equal>;

void SYSCALL(uint32_t)
{
    raise_exception(8);
}

void BREAK(uint32_t)
{
    raise_exception(9);
}

void SYNC(uint32_t)
{
#ifdef LUA_BREAKPOINTSYNC_PURE
    LuaBreakpointSyncPure();
#else
    g_state.address += 4;
#endif
}

void MFHI(uint32_t op)
{
    write_reg(rd(op), cpu.hi);
    g_state.address += 4;
}

void MTHI(uint32_t op)
{
    cpu.hi = cpu.reg[rs(op)];
    g_state.address += 4;
}

void MFLO(uint32_t op)
{
    write_reg(rd(op), cpu.lo);
    g_state.address += 4;
}

void MTLO(uint32_t op)
{
    cpu.lo = cpu.reg[rs(op)];
    g_state.address += 4;
}

void write_hi_lo(int64_t hi, int64_t lo)
{
    cpu.hi = hi;
    cpu.lo = lo;
    g_state.address += 4;
}

void MULT(uint32_t op)
{
    const int64_t result = R4300::mult_word(cpu.reg[rs(op)], cpu.reg[rt(op)]);
    write_hi_lo(result >> 32, word(result));
}

void MULTU(uint32_t op)
{
    const uint64_t result =
        static_cast<uint64_t>(static_cast<uint32_t>(cpu.reg[rs(op)])) * static_cast<uint32_t>(cpu.reg[rt(op)]);
    write_hi_lo(word(result >> 32), word(result));
}

void DIV(uint32_t op)
{
    const auto a = static_cast<int32_t>(cpu.reg[rs(op)]);
    const auto b = static_cast<int32_t>(cpu.reg[rt(op)]);
    if (b == 0)
        write_hi_lo(a, a < 0 ? 1 : -1);
    else if (a == INT32_MIN && b == -1)
        write_hi_lo(0, INT32_MIN);
    else
        write_hi_lo(a % b, a / b);
}

void DIVU(uint32_t op)
{
    const auto a = static_cast<uint32_t>(cpu.reg[rs(op)]);
    const auto b = static_cast<uint32_t>(cpu.reg[rt(op)]);
    if (b == 0)
        write_hi_lo(word(a), -1);
    else
        write_hi_lo(word(a % b), word(a / b));
}

uint64_t multiply_high(uint64_t a, uint64_t b)
{
    const uint64_t a_low = static_cast<uint32_t>(a), a_high = a >> 32;
    const uint64_t b_low = static_cast<uint32_t>(b), b_high = b >> 32;
    const uint64_t middle = ((a_low * b_low) >> 32) + a_low * b_high;
    const uint64_t carry = middle + static_cast<uint64_t>(static_cast<uint32_t>(a_high * b_low));
    return (carry >> 32) + ((a_high * b_low) >> 32) + a_high * b_high;
}

void DMULT(uint32_t op)
{
    const uint64_t a = cpu.reg[rs(op)], b = cpu.reg[rt(op)];
    // A negative operand is 2^64 lower than its unsigned value.
    const uint64_t excess = (cpu.reg[rs(op)] < 0 ? b : 0) + (cpu.reg[rt(op)] < 0 ? a : 0);
    write_hi_lo(multiply_high(a, b) - excess, a * b);
}

void DMULTU(uint32_t op)
{
    const uint64_t a = cpu.reg[rs(op)], b = cpu.reg[rt(op)];
    write_hi_lo(multiply_high(a, b), a * b);
}

void DDIV(uint32_t op)
{
    const int64_t a = cpu.reg[rs(op)], b = cpu.reg[rt(op)];
    if (b == 0)
        write_hi_lo(a, a < 0 ? 1 : -1);
    else if (a == INT64_MIN && b == -1)
        write_hi_lo(0, INT64_MIN);
    else
        write_hi_lo(a % b, a / b);
}

void DDIVU(uint32_t op)
{
    const uint64_t a = cpu.reg[rs(op)], b = cpu.reg[rt(op)];
    if (b == 0)
        write_hi_lo(a, -1);
    else
        write_hi_lo(a % b, a / b);
}

uint64_t *load_target(uint32_t index, uint64_t &sink)
{
    return index ? reinterpret_cast<uint64_t *>(&cpu.reg[index]) : &sink;
}

void JR(uint32_t op)
{
    cpu.local_rs32 = cpu.reg[rs(op)];
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (static_cast<uint32_t>(cpu.local_rs32) & 3u)
    {
        Exception::address_error_exception(static_cast<uint32_t>(cpu.local_rs32), 2);
        return;
    }
    g_state.address = cpu.local_rs32;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void JALR(uint32_t op)
{
    cpu.local_rs32 = cpu.reg[rs(op)];
    // The delay slot already sees the new link register.
    write_reg(rd(op), word(g_state.address + 8));
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (!cpu.skip_jump)
    {
        if (static_cast<uint32_t>(cpu.local_rs32) & 3u)
        {
            Exception::address_error_exception(static_cast<uint32_t>(cpu.local_rs32), 2);
            return;
        }

        g_state.address = cpu.local_rs32;
    }
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

constexpr Handler interp_special[64] = {SLL, NI, SRL, SRA, SLLV, NI, SRLV, SRAV, JR, JALR, NI, NI, SYSCALL, BREAK, NI,
    SYNC, MFHI, MTHI, MFLO, MTLO, DSLLV, NI, DSRLV, DSRAV, MULT, MULTU, DIV, DIVU, DMULT, DMULTU, DDIV, DDIVU, ADD,
    ADDU, SUB, SUBU, AND, OR, XOR, NOR, NI, NI, SLT, SLTU, DADD, DADDU, DSUB, DSUBU, TGE, TGEU, TLT, TLTU, TEQ, NI, TNE,
    NI, DSLL, NI, DSRL, DSRA, DSLL32, NI, DSRL32, DSRA32};

void BLTZ(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.local_rs < 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (cpu.local_rs < 0) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BGEZ(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.local_rs >= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (cpu.local_rs >= 0) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BLTZL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.reg[rs(op)] < 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (cpu.reg[rs(op)] < 0)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BGEZL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.reg[rs(op)] >= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (cpu.reg[rs(op)] >= 0)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BLTZAL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    cpu.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.local_rs < 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (cpu.local_rs < 0) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BGEZAL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    cpu.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.local_rs >= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (cpu.local_rs >= 0) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BLTZALL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    cpu.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.local_rs < 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (cpu.local_rs < 0)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BGEZALL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    cpu.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.local_rs >= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (cpu.local_rs >= 0)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

constexpr Handler interp_regimm[32] = {BLTZ, BGEZ, BLTZL, BGEZL, NI, NI, NI, NI, TGEI, TGEIU, TLTI, TLTIU, TEQI, NI,
    TNEI, NI, BLTZAL, BGEZAL, BLTZALL, BGEZALL, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI, NI};

void TLBR(uint32_t op)
{
    TLB::read_entry(R4300::Index());
    g_state.address += 4;
}

void TLBWI(uint32_t op)
{
    TLB::write_entry(R4300::Index());
    g_state.address += 4;
}

void TLBWR(uint32_t op)
{
    R4300::update_count();
    const uint32_t wired = R4300::Wired();
    R4300::Random() = wired >= 32 ? R4300::Count() / 2 % 32 : R4300::Count() / 2 % (32 - wired) + wired;
    TLB::write_entry(R4300::Random());
    g_state.address += 4;
}

void TLBP(uint32_t op)
{
    TLB::probe_entry();
    g_state.address += 4;
}

void ERET(uint32_t op)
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
    cpu.llbit = 0;
    Interrupt::check_interrupt();
    cpu.last_addr = g_state.address;
    if (cpu.delay_slot)
    {
        // Abandon the branch, like exceptions do.
        cpu.skip_jump = g_state.address;
        cpu.next_interrupt = 0;
        return;
    }
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

constexpr Handler interp_tlb[64] = {NOP, TLBR, TLBWI, NOP, NOP, NOP, TLBWR, NOP, TLBP, NOP, NOP, NOP, NOP, NOP, NOP,
    NOP, NI, NOP, NOP, NOP, NOP, NOP, NOP, NOP, ERET, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP,
    NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP,
    NOP, NOP, NOP};

void MFC0(uint32_t op)
{
    const uint32_t index = rd(op);
    write_reg(
        rt(op), word(R4300::is_cop0_computed_reg(index) ? R4300::read_cop0_computed(index) : cpu.reg_cop0[index]));
    g_state.address += 4;
}

void DMFC0(uint32_t op)
{
    const uint32_t index = rd(op);
    write_reg(rt(op), R4300::is_cop0_computed_reg(index) ? R4300::read_cop0_computed(index)
                      : R4300::is_cop0_64bit_reg(index)  ? R4300::cop0_get_64(index)
                                                         : cpu.reg_cop0[index]);
    g_state.address += 4;
}

void MTC0(uint32_t op)
{
    const uint64_t value = cpu.reg[rt(op)];
    cpu.cop0_latch = value;
    switch (rd(op))
    {
    case 0: // Index
        R4300::Index() = value & 0x8000003F;
        break;
    case 1: // Random
        break;
    case 2: // EntryLo0
        R4300::EntryLo0() = value & 0x3FFFFFFF;
        break;
    case 3: // EntryLo1
        R4300::EntryLo1() = value & 0x3FFFFFFF;
        break;
    case 4: // Context
        R4300::cop0_set_64(4, (value & 0xFFFFFFFFFF800000ULL) | (R4300::cop0_get_64(4) & 0x00000000007FFFF0ULL));
        break;
    case 5: // PageMask
        R4300::PageMask() = value & 0x01FFE000;
        break;
    case 6: // Wired
        R4300::Wired() = value & R4300::cop0_wired_write_mask;
        R4300::Random() = 31;
        break;
    case 8: // BadVAddr
        break;
    case 9: // Count
        R4300::update_count();
        if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        cpu.debug_count += R4300::Count();
        Interrupt::translate_event_queue(value);
        R4300::Count() = value;
        cpu.debug_count -= R4300::Count();
        break;
    case 10: // EntryHi
        R4300::cop0_set_64(10, value & 0xC00000FFFFFFE0FFULL);
        break;
    case 11: // Compare
        R4300::update_count();
        Interrupt::remove_event(Interrupt::COMPARE_INT);
        Interrupt::add_interrupt_event_count(Interrupt::COMPARE_INT, value);
        R4300::Compare() = value;
        R4300::Cause() = R4300::Cause() & 0xFFFF7FFF; // Timer interrupt is clear
        break;
    case 12: { // Status
        const uint32_t new_status =
            (R4300::Status() & R4300::cop0_status_preserve_mask) | (value & R4300::cop0_status_write_mask);
        const bool fr = new_status & 0x04000000;
        if (fr != static_cast<bool>(R4300::Status() & 0x04000000))
        {
            // Without FR, pairs of registers share the 64 bits of the even one.
            for (int32_t i = 0; i < 32; i++)
            {
                auto *const storage = &cpu.reg_cop1_fgr_64[fr ? i : i & ~1];
                cpu.reg_cop1_double[i] = reinterpret_cast<double *>(storage);
                cpu.reg_cop1_simple[i] = reinterpret_cast<float *>(storage) + (fr ? 0 : i & 1);
            }
        }
        R4300::Status() = new_status;
        g_state.address += 4;
        Interrupt::check_interrupt();
        R4300::update_count();
        if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        g_state.address -= 4;
        break;
    }
    case 13: // Cause
        R4300::Cause() = (R4300::Cause() & ~R4300::cop0_cause_write_mask) | (value & R4300::cop0_cause_write_mask);
        g_state.address += 4;
        Interrupt::check_interrupt();
        R4300::update_count();
        if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
        g_state.address -= 4;
        break;
    case 14: // EPC
        R4300::cop0_set_64(14, value);
        break;
    case 15: // PRevID
        break;
    case 16: // Config
        R4300::Config_cop0() =
            (R4300::Config_cop0() & ~R4300::cop0_config_write_mask) | (value & R4300::cop0_config_write_mask);
        break;
    case 17: // LLAddr
        R4300::LLAddr() = value;
        break;
    case 18: // WatchLo
        R4300::WatchLo() = value;
        break;
    case 19: // WatchHi
        R4300::WatchHi() = value;
        break;
    case 20: // XContext (bits 63:33 are PTEBase R/W; lower 33 bits are R/BadVPN2/0, read-only)
        R4300::cop0_set_64(20, (value & 0xFFFFFFFE00000000ULL) | (R4300::cop0_get_64(20) & 0x00000001FFFFFFF0ULL));
        break;
    case 26: // PErr
        R4300::PErr() = value & R4300::cop0_perr_write_mask;
        break;
    case 27: // CacheErr
        break;
    case 28: // TagLo
        R4300::TagLo() = value & 0x0FFFFFC0;
        break;
    case 29: // TagHi
        R4300::TagHi() = 0;
        break;
    case 30: // ErrorEPC
        R4300::cop0_set_64(30, value);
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
        R4300::critical_stop(std::format("Unknown mtc0 write to {}", rd(op)));
    }
    g_state.address += 4;
}

void TLB(uint32_t op)
{
    interp_tlb[op & 0x3F](op);
}

constexpr Handler interp_cop0[32] = {MFC0, DMFC0, NOP, NI, MTC0, MTC0, NOP, NI, NOP, NI, NI, NI, NI, NI, NI, NI, TLB,
    TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB, TLB};

void BC1F(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if ((cpu.FCR31 & 0x800000) == 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if ((cpu.FCR31 & 0x800000) == 0) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BC1T(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if ((cpu.FCR31 & 0x800000) != 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if ((cpu.FCR31 & 0x800000) != 0) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BC1FL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if ((cpu.FCR31 & 0x800000) == 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if ((cpu.FCR31 & 0x800000) == 0)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BC1TL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if ((cpu.FCR31 & 0x800000) != 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if ((cpu.FCR31 & 0x800000) != 0)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
        g_state.address += 8;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

constexpr Handler interp_cop1_bc[4] = {BC1F, BC1T, BC1FL, BC1TL};

void UNIMPLEMENTED(uint32_t)
{
    R4300::raise_cop1_unimplemented();
}

void ADD_S(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[ft(op)])) return;
    *cpu.reg_cop1_simple[fd(op)] = *cpu.reg_cop1_simple[fs(op)] + *cpu.reg_cop1_simple[ft(op)];
    if (R4300::reject_float_output(*cpu.reg_cop1_simple[fd(op)])) return;
    g_state.address += 4;
}

void SUB_S(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[ft(op)])) return;
    *cpu.reg_cop1_simple[fd(op)] = *cpu.reg_cop1_simple[fs(op)] - *cpu.reg_cop1_simple[ft(op)];
    if (R4300::reject_float_output(*cpu.reg_cop1_simple[fd(op)])) return;
    g_state.address += 4;
}

void MUL_S(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[ft(op)])) return;
    *cpu.reg_cop1_simple[fd(op)] = *cpu.reg_cop1_simple[fs(op)] * *cpu.reg_cop1_simple[ft(op)];
    if (R4300::reject_float_output(*cpu.reg_cop1_simple[fd(op)])) return;
    g_state.address += 4;
}

void DIV_S(uint32_t op)
{
    if ((cpu.FCR31 & 0x400) && *cpu.reg_cop1_simple[ft(op)] == 0)
    {
        g_params->log_info("div_s by 0");
    }
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[ft(op)])) return;
    *cpu.reg_cop1_simple[fd(op)] = *cpu.reg_cop1_simple[fs(op)] / *cpu.reg_cop1_simple[ft(op)];
    if (R4300::reject_float_output(*cpu.reg_cop1_simple[fd(op)])) return;
    g_state.address += 4;
}

void SQRT_S(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    *cpu.reg_cop1_simple[fd(op)] = sqrt(*cpu.reg_cop1_simple[fs(op)]);
    if (R4300::reject_float_output(*cpu.reg_cop1_simple[fd(op)])) return;
    g_state.address += 4;
}

void ABS_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    *cpu.reg_cop1_simple[fd(op)] = fabs(*cpu.reg_cop1_simple[fs(op)]);
    g_state.address += 4;
}

void MOV_S(uint32_t op)
{
    *cpu.reg_cop1_simple[fd(op)] = *cpu.reg_cop1_simple[fs(op)];
    g_state.address += 4;
}

void NEG_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    *cpu.reg_cop1_simple[fd(op)] = -(*cpu.reg_cop1_simple[fs(op)]);
    g_state.address += 4;
}

void ROUND_L_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_NEAREST>(
        cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void TRUNC_L_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_TRUNC>(
        cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void CEIL_L_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_CEIL>(cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void FLOOR_L_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_FLOOR>(
        cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void ROUND_W_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_NEAREST>(
        cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void TRUNC_W_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_TRUNC>(
        cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void CEIL_W_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_CEIL>(cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void FLOOR_W_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_FLOOR>(
        cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void CVT_D_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    *cpu.reg_cop1_double[fd(op)] = *cpu.reg_cop1_simple[fs(op)];
    g_state.address += 4;
}

void CVT_W_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::set_rounding();
    R4300::convert_to_integer<int32_t>(cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_simple[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void CVT_L_S(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_simple[fs(op)])) return;
    R4300::set_rounding();
    R4300::convert_to_integer<int64_t>(cpu.reg_cop1_simple[fs(op)], cpu.reg_cop1_simple[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void C_F_S(uint32_t op)
{
    cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_UN_S(uint32_t op)
{
    if (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)]))
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_EQ_S(uint32_t op)
{
    if (!std::isnan(*cpu.reg_cop1_simple[fs(op)]) && !std::isnan(*cpu.reg_cop1_simple[ft(op)]) &&
        *cpu.reg_cop1_simple[fs(op)] == *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_UEQ_S(uint32_t op)
{
    if (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)]) ||
        *cpu.reg_cop1_simple[fs(op)] == *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_OLT_S(uint32_t op)
{
    if (!std::isnan(*cpu.reg_cop1_simple[fs(op)]) && !std::isnan(*cpu.reg_cop1_simple[ft(op)]) &&
        *cpu.reg_cop1_simple[fs(op)] < *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_ULT_S(uint32_t op)
{
    if (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)]) ||
        *cpu.reg_cop1_simple[fs(op)] < *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_OLE_S(uint32_t op)
{
    if (!std::isnan(*cpu.reg_cop1_simple[fs(op)]) && !std::isnan(*cpu.reg_cop1_simple[ft(op)]) &&
        *cpu.reg_cop1_simple[fs(op)] <= *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_ULE_S(uint32_t op)
{
    if (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)]) ||
        *cpu.reg_cop1_simple[fs(op)] <= *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_SF_S(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_NGLE_S(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_SEQ_S(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_simple[fs(op)] == *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_NGL_S(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_simple[fs(op)] == *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_LT_S(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_simple[fs(op)] < *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_NGE_S(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_simple[fs(op)] < *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_LE_S(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_simple[fs(op)] <= *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_NGT_S(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_simple[fs(op)]) || std::isnan(*cpu.reg_cop1_simple[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_simple[fs(op)] <= *cpu.reg_cop1_simple[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

constexpr Handler interp_cop1_s[64] = {ADD_S, SUB_S, MUL_S, DIV_S, SQRT_S, ABS_S, MOV_S, NEG_S, ROUND_L_S, TRUNC_L_S,
    CEIL_L_S, FLOOR_L_S, ROUND_W_S, TRUNC_W_S, CEIL_W_S, FLOOR_W_S, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, CVT_D_S,
    UNIMPLEMENTED, UNIMPLEMENTED, CVT_W_S, CVT_L_S, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, C_F_S, C_UN_S, C_EQ_S,
    C_UEQ_S, C_OLT_S, C_ULT_S, C_OLE_S, C_ULE_S, C_SF_S, C_NGLE_S, C_SEQ_S, C_NGL_S, C_LT_S, C_NGE_S, C_LE_S, C_NGT_S};

void ADD_D(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    if (R4300::reject_float_input(*cpu.reg_cop1_double[ft(op)])) return;
    *cpu.reg_cop1_double[fd(op)] = *cpu.reg_cop1_double[fs(op)] + *cpu.reg_cop1_double[ft(op)];
    if (R4300::reject_float_output(*cpu.reg_cop1_double[fd(op)])) return;
    g_state.address += 4;
}

void SUB_D(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    if (R4300::reject_float_input(*cpu.reg_cop1_double[ft(op)])) return;
    *cpu.reg_cop1_double[fd(op)] = *cpu.reg_cop1_double[fs(op)] - *cpu.reg_cop1_double[ft(op)];
    if (R4300::reject_float_output(*cpu.reg_cop1_double[fd(op)])) return;
    g_state.address += 4;
}

void MUL_D(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    if (R4300::reject_float_input(*cpu.reg_cop1_double[ft(op)])) return;
    *cpu.reg_cop1_double[fd(op)] = *cpu.reg_cop1_double[fs(op)] * *cpu.reg_cop1_double[ft(op)];
    if (R4300::reject_float_output(*cpu.reg_cop1_double[fd(op)])) return;
    g_state.address += 4;
}

void DIV_D(uint32_t op)
{
    if ((cpu.FCR31 & 0x400) && *cpu.reg_cop1_double[ft(op)] == 0)
    {
        // FCR31 |= 0x8020;
        /*FCR31 |= 0x8000;
        R4300::Cause() = 15 << 2;
        exception_general();*/
        g_params->log_info("div_d by 0");
        // return;
    }
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    if (R4300::reject_float_input(*cpu.reg_cop1_double[ft(op)])) return;
    *cpu.reg_cop1_double[fd(op)] = *cpu.reg_cop1_double[fs(op)] / *cpu.reg_cop1_double[ft(op)];
    if (R4300::reject_float_output(*cpu.reg_cop1_double[fd(op)])) return;
    g_state.address += 4;
}

void SQRT_D(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    *cpu.reg_cop1_double[fd(op)] = sqrt(*cpu.reg_cop1_double[fs(op)]);
    if (R4300::reject_float_output(*cpu.reg_cop1_double[fd(op)])) return;
    g_state.address += 4;
}

void ABS_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    *cpu.reg_cop1_double[fd(op)] = fabs(*cpu.reg_cop1_double[fs(op)]);
    g_state.address += 4;
}

void MOV_D(uint32_t op)
{
    *cpu.reg_cop1_double[fd(op)] = *cpu.reg_cop1_double[fs(op)];
    g_state.address += 4;
}

void NEG_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    *cpu.reg_cop1_double[fd(op)] = -(*cpu.reg_cop1_double[fs(op)]);
    g_state.address += 4;
}

void ROUND_L_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_NEAREST>(
        cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void TRUNC_L_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    // COMPAT: TRUNC.L.D checks exceptions before restoring the rounding mode???
    R4300::set_rounding(R4300::MUP_ROUND_TRUNC);
    R4300::convert_to_integer<int64_t>(cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    R4300::set_rounding();
    g_state.address += 4;
}

void CEIL_L_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_CEIL>(cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void FLOOR_L_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::convert_to_integer<int64_t, R4300::MUP_ROUND_FLOOR>(
        cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void ROUND_W_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_NEAREST>(
        cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void TRUNC_W_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_TRUNC>(
        cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void CEIL_W_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_CEIL>(cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void FLOOR_W_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::convert_to_integer<int32_t, R4300::MUP_ROUND_FLOOR>(
        cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void CVT_S_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    if (g_params->cfg->wii_vc_emulation)
    {
        R4300::set_rounding(R4300::MUP_ROUND_TRUNC);
    }
    else
    {
        R4300::set_rounding();
    }
    *cpu.reg_cop1_simple[fd(op)] = *cpu.reg_cop1_double[fs(op)];
    R4300::set_rounding();
    if (R4300::reject_float_output(*cpu.reg_cop1_simple[fd(op)])) return;
    g_state.address += 4;
}

void CVT_W_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::set_rounding();
    R4300::convert_to_integer<int32_t>(cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void CVT_L_D(uint32_t op)
{
    if (R4300::reject_float_input(*cpu.reg_cop1_double[fs(op)])) return;
    R4300::set_rounding();
    R4300::convert_to_integer<int64_t>(cpu.reg_cop1_double[fs(op)], cpu.reg_cop1_double[fd(op)]);
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

void C_F_D(uint32_t op)
{
    cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_UN_D(uint32_t op)
{
    if (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)]))
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_EQ_D(uint32_t op)
{
    if (!std::isnan(*cpu.reg_cop1_double[fs(op)]) && !std::isnan(*cpu.reg_cop1_double[ft(op)]) &&
        *cpu.reg_cop1_double[fs(op)] == *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_UEQ_D(uint32_t op)
{
    if (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)]) ||
        *cpu.reg_cop1_double[fs(op)] == *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_OLT_D(uint32_t op)
{
    if (!std::isnan(*cpu.reg_cop1_double[fs(op)]) && !std::isnan(*cpu.reg_cop1_double[ft(op)]) &&
        *cpu.reg_cop1_double[fs(op)] < *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_ULT_D(uint32_t op)
{
    if (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)]) ||
        *cpu.reg_cop1_double[fs(op)] < *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_OLE_D(uint32_t op)
{
    if (!std::isnan(*cpu.reg_cop1_double[fs(op)]) && !std::isnan(*cpu.reg_cop1_double[ft(op)]) &&
        *cpu.reg_cop1_double[fs(op)] <= *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_ULE_D(uint32_t op)
{
    if (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)]) ||
        *cpu.reg_cop1_double[fs(op)] <= *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_SF_D(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_NGLE_D(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_SEQ_D(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_double[fs(op)] == *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_NGL_D(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_double[fs(op)] == *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_LT_D(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_double[fs(op)] < *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_NGE_D(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_double[fs(op)] < *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_LE_D(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_double[fs(op)] <= *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

void C_NGT_D(uint32_t op)
{
    if (g_params->cfg->float_exception_emulation &&
        (std::isnan(*cpu.reg_cop1_double[fs(op)]) || std::isnan(*cpu.reg_cop1_double[ft(op)])))
    {
        R4300::fail_float_input();
        return;
    }
    if (*cpu.reg_cop1_double[fs(op)] <= *cpu.reg_cop1_double[ft(op)])
        cpu.FCR31 |= 0x800000;
    else
        cpu.FCR31 &= ~0x800000;
    g_state.address += 4;
}

constexpr Handler interp_cop1_d[64] = {ADD_D, SUB_D, MUL_D, DIV_D, SQRT_D, ABS_D, MOV_D, NEG_D, ROUND_L_D, TRUNC_L_D,
    CEIL_L_D, FLOOR_L_D, ROUND_W_D, TRUNC_W_D, CEIL_W_D, FLOOR_W_D, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, CVT_S_D, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, CVT_W_D, CVT_L_D, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, C_F_D, C_UN_D, C_EQ_D,
    C_UEQ_D, C_OLT_D, C_ULT_D, C_OLE_D, C_ULE_D, C_SF_D, C_NGLE_D, C_SEQ_D, C_NGL_D, C_LT_D, C_NGE_D, C_LE_D, C_NGT_D};

void CVT_S_W(uint32_t op)
{
    R4300::set_rounding();
    *cpu.reg_cop1_simple[fd(op)] = *((int32_t *)cpu.reg_cop1_simple[fs(op)]);
    g_state.address += 4;
}

void CVT_D_W(uint32_t op)
{
    R4300::set_rounding();
    *cpu.reg_cop1_double[fd(op)] = *((int32_t *)cpu.reg_cop1_simple[fs(op)]);
    g_state.address += 4;
}

constexpr Handler interp_cop1_w[64] = {UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, CVT_S_W, CVT_D_W,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED};

void CVT_S_L(uint32_t op)
{
    R4300::set_rounding();
    *cpu.reg_cop1_simple[fd(op)] = *((int64_t *)(cpu.reg_cop1_double[fs(op)]));
    g_state.address += 4;
}

void CVT_D_L(uint32_t op)
{
    R4300::set_rounding();
    *cpu.reg_cop1_double[fd(op)] = *((int64_t *)(cpu.reg_cop1_double[fs(op)]));
    g_state.address += 4;
}

constexpr Handler interp_cop1_l[64] = {UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, CVT_S_L, CVT_D_L,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED};

void MFC1(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    if (rt(op) != 0)
    {
        cpu.reg[rt(op)] = word(*((int32_t *)cpu.reg_cop1_simple[fs(op)]));
    }
    g_state.address += 4;
}

void DMFC1(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    if (rt(op) != 0) cpu.reg[rt(op)] = *((int64_t *)(cpu.reg_cop1_double[fs(op)]));
    g_state.address += 4;
}

void CFC1(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    if (rt(op) != 0)
    {
        if (fs(op) == 31)
        {
            cpu.reg[rt(op)] = word(cpu.FCR31);
        }
        if (fs(op) == 0)
        {
            cpu.reg[rt(op)] = word(cpu.FCR0);
        }
    }
    g_state.address += 4;
}

void MTC1(uint32_t op)
{
    *((int32_t *)cpu.reg_cop1_simple[fs(op)]) = static_cast<int32_t>(cpu.reg[rt(op)]);
    g_state.address += 4;
}

void DMTC1(uint32_t op)
{
    *((int64_t *)cpu.reg_cop1_double[fs(op)]) = cpu.reg[rt(op)];
    g_state.address += 4;
}

void CTC1(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    if (fs(op) == 31) cpu.FCR31 = static_cast<int32_t>(cpu.reg[rt(op)]) & R4300::fcr31_write_mask;
    switch ((cpu.FCR31 & 3))
    {
    case 0:
        cpu.rounding_mode = R4300::MUP_ROUND_NEAREST;
        break;
    case 1:
        cpu.rounding_mode = R4300::MUP_ROUND_TRUNC;
        break;
    case 2:
        cpu.rounding_mode = R4300::MUP_ROUND_CEIL;
        break;
    case 3:
        cpu.rounding_mode = R4300::MUP_ROUND_FLOOR;
        break;
    }
    // if ((FCR31 >> 7) & 0x1F) g_core->log_info("FPU Exception enabled : {:#06x}\n",
    //				   (int32_t)((FCR31 >> 7) & 0x1F));
    R4300::set_rounding();
    if (fs(op) == 31 && R4300::check_fcr31_exception()) return;
    g_state.address += 4;
}

void BC(uint32_t op)
{
    if ((op >> 18) & 7)
    {
        R4300::raise_cop1_unimplemented();
        return;
    }
    interp_cop1_bc[(op >> 16) & 3](op);
}

void S(uint32_t op)
{
    interp_cop1_s[op & 0x3F](op);
}

void D(uint32_t op)
{
    interp_cop1_d[op & 0x3F](op);
}

void W(uint32_t op)
{
    interp_cop1_w[op & 0x3F](op);
}

void L(uint32_t op)
{
    interp_cop1_l[op & 0x3F](op);
}

constexpr Handler interp_cop1[32] = {MFC1, DMFC1, CFC1, UNIMPLEMENTED, MTC1, DMTC1, CTC1, UNIMPLEMENTED, BC,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, S, D,
    UNIMPLEMENTED, UNIMPLEMENTED, W, L, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED};

void SPECIAL(uint32_t op)
{
    interp_special[op & 0x3F](op);
}

void REGIMM(uint32_t op)
{
    interp_regimm[(op >> 16) & 0x1F](op);
}

// skips idle loop and advances to next interrupt
bool skip_idle()
{
    if (!TLB::probe_nop(g_state.address + 4)) return false;

    R4300::update_count();
    const int32_t skip = cpu.next_interrupt - R4300::Count();
    if (skip <= 3) return false;

    R4300::Count() += skip & 0xFFFFFFFC;
    return true;
}

void J(uint32_t op)
{
    uint32_t naddr = ((op & 0x3FFFFFF) << 2) | (g_state.address & 0xF0000000);
    if (naddr == g_state.address)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    g_state.address = naddr;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void JAL(uint32_t op)
{
    uint32_t naddr = ((op & 0x3FFFFFF) << 2) | (g_state.address & 0xF0000000);
    if (naddr == g_state.address)
    {
        if (skip_idle()) return;
    }
    // The delay slot already sees the new link register.
    cpu.reg[31] = static_cast<int64_t>(static_cast<int32_t>(g_state.address + 8));
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (!cpu.skip_jump) g_state.address = naddr;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BEQ(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    cpu.local_rt = cpu.reg[rt(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address && cpu.local_rs == cpu.local_rt)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (cpu.local_rs == cpu.local_rt && !cpu.beq_ignore_jmp) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BNE(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    cpu.local_rt = cpu.reg[rt(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address && cpu.local_rs != cpu.local_rt)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (cpu.local_rs != cpu.local_rt) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BLEZ(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address && cpu.local_rs <= 0)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (cpu.local_rs <= 0) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BGTZ(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address && cpu.local_rs <= 0)
    {
        if (skip_idle()) return;
    }
    g_state.address += 4;
    cpu.delay_slot = 1;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    if (cpu.local_rs > 0) g_state.address += (local_immediate - 1) * 4;
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void COP0(uint32_t op)
{
    interp_cop0[(op >> 21) & 0x1F](op);
}

bool check_cop2_unusable()
{
    if (R4300::Status() & (1u << 30)) return false;
    R4300::raise_cop_unusable(2);
    return true;
}

void raise_cop2_reserved_instruction()
{
    R4300::Cause() = (R4300::Cause() & 0x8000FF00u) | (2u << 28) | (10u << 2);
    Exception::exception_general();
}

void COP2_LS(uint32_t)
{
    if (check_cop2_unusable()) return;
    raise_cop2_reserved_instruction();
}

void COP2(uint32_t op)
{
    if (check_cop2_unusable()) return;
    switch (rs(op))
    {
    case 0: // MFC2
    case 2: // CFC2
        write_reg(rt(op), word(cpu.cop2_latch));
        break;
    case 1: // DMFC2
        write_reg(rt(op), cpu.cop2_latch);
        break;
    case 4: // MTC2
    case 5: // DMTC2
    case 6: // CTC2
        cpu.cop2_latch = cpu.reg[rt(op)];
        break;
    default:
        raise_cop2_reserved_instruction();
        return;
    }
    g_state.address += 4;
}

void COP1(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    interp_cop1[(op >> 21) & 0x1F](op);
}

void BEQL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    cpu.local_rt = cpu.reg[rt(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.reg[rs(op)] == cpu.reg[rt(op)])
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (cpu.local_rs == cpu.local_rt)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_state.address += 8;
        R4300::update_count();
    }
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BNEL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    cpu.local_rt = cpu.reg[rt(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.reg[rs(op)] != cpu.reg[rt(op)])
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (cpu.local_rs != cpu.local_rt)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_state.address += 8;
        R4300::update_count();
    }
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BLEZL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.reg[rs(op)] <= 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (cpu.local_rs <= 0)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_state.address += 8;
        R4300::update_count();
    }
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void BGTZL(uint32_t op)
{
    int16_t local_immediate = immediate(op);
    cpu.local_rs = cpu.reg[rs(op)];
    if ((g_state.address + (local_immediate + 1) * 4) == g_state.address)
        if (cpu.reg[rs(op)] > 0)
        {
            if (TLB::probe_nop(g_state.address + 4))
            {
                R4300::update_count();
                const int32_t skip = cpu.next_interrupt - R4300::Count();
                if (skip > 3)
                {
                    R4300::Count() += (skip & 0xFFFFFFFC);
                    return;
                }
            }
        }
    if (cpu.local_rs > 0)
    {
        g_state.address += 4;
        cpu.delay_slot = 1;
        execute(fetch());
        R4300::update_count();
        cpu.delay_slot = 0;
        g_state.address += (local_immediate - 1) * 4;
    }
    else
    {
        g_state.address += 8;
        R4300::update_count();
    }
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void LDL(uint32_t op)
{
    uint64_t word = 0;
    const uint32_t target = rt(op);
    const bool write_rt = target != 0;
    g_state.address += 4;
    switch ((R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 7)
    {
    case 0:
        cpu.address = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
        cpu.rdword = load_target(target, word);
        Memory::read_dword_in_memory();
        break;
    case 1:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFF) | (word << 8);
        break;
    case 2:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFF) | (word << 16);
        break;
    case 3:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFF) | (word << 24);
        break;
    case 4:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFF) | (word << 32);
        break;
    case 5:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFFLL) | (word << 40);
        break;
    case 6:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFFFFLL) | (word << 48);
        break;
    case 7:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFFFFFFLL) | (word << 56);
        break;
    }
}

void LDR(uint32_t op)
{
    uint64_t word = 0;
    const uint32_t target = rt(op);
    const bool write_rt = target != 0;
    g_state.address += 4;
    switch ((R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 7)
    {
    case 0:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFFFFFF00LL) | (word >> 56);
        break;
    case 1:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFFFF0000LL) | (word >> 48);
        break;
    case 2:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFF000000LL) | (word >> 40);
        break;
    case 3:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFF00000000LL) | (word >> 32);
        break;
    case 4:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFF0000000000LL) | (word >> 24);
        break;
    case 5:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFF000000000000LL) | (word >> 16);
        break;
    case 6:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &word;
        Memory::read_dword_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFF00000000000000LL) | (word >> 8);
        break;
    case 7:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = load_target(target, word);
        Memory::read_dword_in_memory();
        break;
    }
}

void LB(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    g_state.address += 4;
    cpu.address = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    cpu.rdword = load_target(target, sink);
    Memory::read_byte_in_memory();
    if (target != 0) R4300::sign_extendedb(cpu.reg[rt(op)]);
}

void LH(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 1u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.rdword = load_target(target, sink);
    Memory::read_hword_in_memory();
    if (cpu.address && target != 0) R4300::sign_extendedh(cpu.reg[rt(op)]);
}

void LWL(uint32_t op)
{
    uint64_t word = 0;
    const uint32_t target = rt(op);
    const bool write_rt = target != 0;
    g_state.address += 4;
    switch ((R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 3)
    {
    case 0:
        cpu.address = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
        cpu.rdword = load_target(target, word);
        Memory::read_word_in_memory();
        break;
    case 1:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFF) | (word << 8);
        break;
    case 2:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFF) | (word << 16);
        break;
    case 3:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFF) | (word << 24);
        break;
    }
    if (write_rt) R4300::sign_extended(cpu.reg[rt(op)]);
}

void LW(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    cpu.address = addr;
    cpu.rdword = load_target(target, sink);
    g_state.address += 4;
    Memory::read_word_in_memory();
    if (cpu.address && target != 0) R4300::sign_extended(cpu.reg[rt(op)]);
}

void LBU(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    g_state.address += 4;
    cpu.address = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    cpu.rdword = load_target(target, sink);
    Memory::read_byte_in_memory();
}

void LHU(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 1u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.rdword = load_target(target, sink);
    Memory::read_hword_in_memory();
}

void LWR(uint32_t op)
{
    uint64_t word = 0;
    const uint32_t target = rt(op);
    const bool write_rt = target != 0;
    g_state.address += 4;
    switch ((R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 3)
    {
    case 0:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFFFFFF00LL) | ((word >> 24) & 0xFF);
        break;
    case 1:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFFFF0000LL) | ((word >> 16) & 0xFFFF);
        break;
    case 2:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &word;
        Memory::read_word_in_memory();
        if (write_rt) cpu.reg[rt(op)] = (cpu.reg[rt(op)] & 0xFFFFFFFFFF000000LL) | ((word >> 8) & 0xFFFFFF);
        break;
    case 3:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = load_target(target, word);
        Memory::read_word_in_memory();
        if (write_rt) R4300::sign_extended(cpu.reg[rt(op)]);
    }
}

void LWU(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    cpu.address = addr;
    cpu.rdword = load_target(target, sink);
    g_state.address += 4;
    Memory::read_word_in_memory();
}

void SB(uint32_t op)
{
    g_state.address += 4;
    cpu.address = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    cpu.byte = (unsigned char)(cpu.reg[rt(op)] & 0xFF);
    cpu.word = (uint32_t)cpu.reg[rt(op)];
    Memory::write_byte_in_memory();
}

void SH(uint32_t op)
{
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 1u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.hword = (uint16_t)(cpu.reg[rt(op)] & 0xFFFF);
    cpu.word = (uint32_t)cpu.reg[rt(op)];
    Memory::write_hword_in_memory();
}

void SWL(uint32_t op)
{
    uint64_t old_word = 0;
    g_state.address += 4;
    if (!TLB::check_store(R4300::translate64(immediate(op) + cpu.reg[rs(op)]))) return;
    switch ((R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 3)
    {
    case 0:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.word = (uint32_t)cpu.reg[rt(op)];
        Memory::write_word_in_memory();
        break;
    case 1:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &old_word;
        Memory::read_word_in_memory();
        cpu.word = ((uint32_t)cpu.reg[rt(op)] >> 8) | (old_word & 0xFF000000);
        Memory::write_word_in_memory();
        break;
    case 2:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &old_word;
        Memory::read_word_in_memory();
        cpu.word = ((uint32_t)cpu.reg[rt(op)] >> 16) | (old_word & 0xFFFF0000);
        Memory::write_word_in_memory();
        break;
    case 3:
        cpu.address = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
        cpu.byte = (unsigned char)(cpu.reg[rt(op)] >> 24);
        cpu.word = cpu.byte;
        Memory::write_byte_in_memory();
        break;
    }
}

void SW(uint32_t op)
{
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.word = (uint32_t)(cpu.reg[rt(op)] & 0xFFFFFFFF);
    Memory::write_word_in_memory();
}

void SDL(uint32_t op)
{
    uint64_t old_word = 0;
    g_state.address += 4;
    if (!TLB::check_store(R4300::translate64(immediate(op) + cpu.reg[rs(op)]))) return;
    switch ((R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 7)
    {
    case 0:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.dword = cpu.reg[rt(op)];
        Memory::write_dword_in_memory();
        break;
    case 1:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = ((uint64_t)cpu.reg[rt(op)] >> 8) | (old_word & 0xFF00000000000000LL);
        Memory::write_dword_in_memory();
        break;
    case 2:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = ((uint64_t)cpu.reg[rt(op)] >> 16) | (old_word & 0xFFFF000000000000LL);
        Memory::write_dword_in_memory();
        break;
    case 3:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = ((uint64_t)cpu.reg[rt(op)] >> 24) | (old_word & 0xFFFFFF0000000000LL);
        Memory::write_dword_in_memory();
        break;
    case 4:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = ((uint64_t)cpu.reg[rt(op)] >> 32) | (old_word & 0xFFFFFFFF00000000LL);
        Memory::write_dword_in_memory();
        break;
    case 5:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = ((uint64_t)cpu.reg[rt(op)] >> 40) | (old_word & 0xFFFFFFFFFF000000LL);
        Memory::write_dword_in_memory();
        break;
    case 6:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = ((uint64_t)cpu.reg[rt(op)] >> 48) | (old_word & 0xFFFFFFFFFFFF0000LL);
        Memory::write_dword_in_memory();
        break;
    case 7:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = ((uint64_t)cpu.reg[rt(op)] >> 56) | (old_word & 0xFFFFFFFFFFFFFF00LL);
        Memory::write_dword_in_memory();
        break;
    }
}

void SDR(uint32_t op)
{
    uint64_t old_word = 0;
    g_state.address += 4;
    if (!TLB::check_store(R4300::translate64(immediate(op) + cpu.reg[rs(op)]))) return;
    switch ((R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 7)
    {
    case 0:
        cpu.address = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = (cpu.reg[rt(op)] << 56) | (old_word & 0x00FFFFFFFFFFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 1:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = (cpu.reg[rt(op)] << 48) | (old_word & 0x0000FFFFFFFFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 2:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = (cpu.reg[rt(op)] << 40) | (old_word & 0x000000FFFFFFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 3:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = (cpu.reg[rt(op)] << 32) | (old_word & 0x00000000FFFFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 4:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = (cpu.reg[rt(op)] << 24) | (old_word & 0x0000000000FFFFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 5:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = (cpu.reg[rt(op)] << 16) | (old_word & 0x000000000000FFFFLL);
        Memory::write_dword_in_memory();
        break;
    case 6:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.rdword = &old_word;
        Memory::read_dword_in_memory();
        cpu.dword = (cpu.reg[rt(op)] << 8) | (old_word & 0x00000000000000FFLL);
        Memory::write_dword_in_memory();
        break;
    case 7:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFF8;
        cpu.dword = cpu.reg[rt(op)];
        Memory::write_dword_in_memory();
        break;
    }
}

void SWR(uint32_t op)
{
    uint64_t old_word = 0;
    g_state.address += 4;
    if (!TLB::check_store(R4300::translate64(immediate(op) + cpu.reg[rs(op)]))) return;
    switch ((R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 3)
    {
    case 0:
        cpu.address = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
        cpu.rdword = &old_word;
        Memory::read_word_in_memory();
        cpu.word = ((uint32_t)cpu.reg[rt(op)] << 24) | (old_word & 0x00FFFFFF);
        Memory::write_word_in_memory();
        break;
    case 1:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &old_word;
        Memory::read_word_in_memory();
        cpu.word = ((uint32_t)cpu.reg[rt(op)] << 16) | (old_word & 0x0000FFFF);
        Memory::write_word_in_memory();
        break;
    case 2:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.rdword = &old_word;
        Memory::read_word_in_memory();
        cpu.word = ((uint32_t)cpu.reg[rt(op)] << 8) | (old_word & 0x000000FF);
        Memory::write_word_in_memory();
        break;
    case 3:
        cpu.address = (R4300::translate64(immediate(op) + cpu.reg[rs(op)])) & 0xFFFFFFFC;
        cpu.word = (uint32_t)cpu.reg[rt(op)];
        Memory::write_word_in_memory();
        break;
    }
}

void CACHE(uint32_t op)
{
    g_state.address += 4;
}

void LL(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    cpu.address = addr;
    cpu.rdword = load_target(target, sink);
    g_state.address += 4;
    Memory::read_word_in_memory();
    if (cpu.address)
    {
        const uint32_t paddr = ((addr < 0x80000000u || addr >= 0xC0000000u) ? cpu.address : addr) & 0x1FFFFFFFu;
        R4300::LLAddr() = paddr >> 4;
        if (target != 0) R4300::sign_extended(cpu.reg[rt(op)]);
        cpu.llbit = 1;
    }
}

void LLD(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    cpu.address = addr;
    cpu.rdword = load_target(target, sink);
    g_state.address += 4;
    Memory::read_dword_in_memory();
    if (cpu.address)
    {
        const uint32_t paddr = ((addr < 0x80000000u || addr >= 0xC0000000u) ? cpu.address : addr) & 0x1FFFFFFFu;
        R4300::LLAddr() = paddr >> 4;
        cpu.llbit = 1;
    }
}

void LWC1(uint32_t op)
{
    uint64_t temp;
    if (R4300::check_cop1_unusable()) return;
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.rdword = &temp;
    Memory::read_word_in_memory();
    if (cpu.address) *((int32_t *)cpu.reg_cop1_simple[ft(op)]) = *cpu.rdword;
}

void LDC1(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.rdword = (uint64_t *)cpu.reg_cop1_double[ft(op)];
    Memory::read_dword_in_memory();
}

void LD(uint32_t op)
{
    uint64_t sink = 0;
    const uint32_t target = rt(op);
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 0);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.rdword = load_target(target, sink);
    Memory::read_dword_in_memory();
}

void SC(uint32_t op)
{
    const uint32_t target = rt(op);
    if (cpu.llbit)
    {
        const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
        if (addr & 3u)
        {
            Exception::address_error_exception(addr, 1);
            return;
        }
        g_state.address += 4;
        cpu.address = addr;
        cpu.word = (uint32_t)(cpu.reg[rt(op)] & 0xFFFFFFFF);
        Memory::write_word_in_memory();
        if (cpu.address)
        {
            cpu.llbit = 0;
            if (target != 0) cpu.reg[rt(op)] = 1;
        }
    }
    else
    {
        g_state.address += 4;
        if (target != 0) cpu.reg[rt(op)] = 0;
    }
}

void SCD(uint32_t op)
{
    const uint32_t target = rt(op);
    if (cpu.llbit)
    {
        const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
        if (addr & 7u)
        {
            Exception::address_error_exception(addr, 1);
            return;
        }
        g_state.address += 4;
        cpu.address = addr;
        cpu.dword = cpu.reg[rt(op)];
        Memory::write_dword_in_memory();
        if (cpu.address)
        {
            cpu.llbit = 0;
            if (target != 0) cpu.reg[rt(op)] = 1;
        }
    }
    else
    {
        g_state.address += 4;
        if (target != 0) cpu.reg[rt(op)] = 0;
    }
}

void SWC1(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 3u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.word = *((int32_t *)cpu.reg_cop1_simple[ft(op)]);
    Memory::write_word_in_memory();
}

void SDC1(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.dword = *((uint64_t *)cpu.reg_cop1_double[ft(op)]);
    Memory::write_dword_in_memory();
}

void SD(uint32_t op)
{
    const uint32_t addr = R4300::translate64(immediate(op) + cpu.reg[rs(op)]);
    if (addr & 7u)
    {
        Exception::address_error_exception(addr, 1);
        return;
    }
    g_state.address += 4;
    cpu.address = addr;
    cpu.dword = cpu.reg[rt(op)];
    Memory::write_dword_in_memory();
}

const Handler interp_ops[64] = {SPECIAL, REGIMM, J, JAL, BEQ, BNE, BLEZ, BGTZ, ADDI, ADDIU, SLTI, SLTIU, ANDI, ORI,
    XORI, LUI, COP0, COP1, COP2, NI, BEQL, BNEL, BLEZL, BGTZL, DADDI, DADDIU, LDL, LDR, NI, NI, NI, NI, LB, LH, LWL, LW,
    LBU, LHU, LWR, LWU, SB, SH, SWL, SW, SDL, SDR, SWR, CACHE, LL, LWC1, COP2_LS, NI, LLD, LDC1, COP2_LS, LD, SC, SWC1,
    COP2_LS, NI, SCD, SDC1, COP2_LS, SD};
} // namespace

void run()
{
    g_state.address = 0xa4000040;
    cpu.stop = 0;
    // Only holds the address, which gets read after the core has stopped.
    static R4300::precomp_instr instruction{};
    cpu.PC = &instruction;
    cpu.last_addr = g_state.address;
    cpu.core_executing = true;
    g_params->callbacks.core_executing_changed(cpu.core_executing);
    g_params->log_info(std::format("core_executing: {}", (bool)cpu.core_executing));
    while (!cpu.stop)
    {
        const uint32_t op = fetch();

        if (Debug::has_breakpoints()) [[unlikely]]
            Debug::call_breakpoints_and_wait({.address = g_state.address, .opcode = op});

        execute(op);
        cpu.beq_ignore_jmp = false;
    }
    cpu.PC->addr = g_state.address;
}
} // namespace Core::PureInterp
