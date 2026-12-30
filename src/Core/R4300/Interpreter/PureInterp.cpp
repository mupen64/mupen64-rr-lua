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
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <type_traits>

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

/// Fetches the instruction at the current address from anywhere but RDRAM.
[[gnu::noinline]] uint32_t fetch_uncommon()
{
    uint32_t address = g_state.address;

    // If the address isn't mapped, this continues at the exception handler.
    while (address < 0x80000000 || address >= 0xC0000000)
    {
        const uint32_t physical = TLB::virtual_to_physical_address(address, 2);
        address = physical ? physical : g_state.address;
    }

    if ((address & 0xDF800000) == 0x80000000) return cpu.rdram[(address & 0x7FFFFF) / 4];
    if (address >= 0xA4000000 && address < 0xA4001000) return cpu.SP_DMEM[(address & 0xFFF) / 4];
    if (address > 0xB0000000) return reinterpret_cast<const uint32_t *>(cpu.rom.data)[(address & 0xFFFFFFF) / 4];

    R4300::critical_stop(std::format("Attempted to prefetch unmapped memory at {:#08x}", address));
    return 0;
}

/// Reads the instruction at the current address.
uint32_t fetch()
{
    // RDRAM through KSEG0 or KSEG1. Everything else is kept out of this function, so that it can be inlined.
    const uint32_t address = g_state.address;
    const uint32_t op = (address & 0xDF800000) == 0x80000000 ? cpu.rdram[(address & 0x7FFFFF) / 4] : fetch_uncommon();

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

constexpr uint32_t cop1_condition = 1u << 23;

/// Gets a floating point register. Its type determines which of the two register views gets used.
template <typename T> T &fpr(uint32_t index)
{
    if constexpr (sizeof(T) == sizeof(float))
        return *reinterpret_cast<T *>(cpu.reg_cop1_simple[index]);
    else
        return *reinterpret_cast<T *>(cpu.reg_cop1_double[index]);
}

/// Skips an idle loop and advances to the next interrupt.
bool skip_idle()
{
    if (!TLB::probe_nop(g_state.address + 4)) return false;

    R4300::update_count();
    const int32_t skip = cpu.next_interrupt - R4300::Count();
    if (skip <= 3) return false;

    R4300::Count() += skip & 0xFFFFFFFC;
    return true;
}

/// Runs the delay slot of a jump. Returns false if it raised an exception or loaded a savestate that already set the
/// address, in which case the jump has to be abandoned.
bool run_delay_slot()
{
    g_state.address += 4;
    cpu.delay_slot = 1;
    cpu.beq_ignore_jmp = false;
    execute(fetch());
    R4300::update_count();
    cpu.delay_slot = 0;
    return !cpu.skip_jump && !cpu.beq_ignore_jmp;
}

void finish_jump()
{
    cpu.last_addr = g_state.address;
    if (cpu.next_interrupt <= R4300::Count()) Interrupt::gen_interrupt();
}

void link(uint32_t index)
{
    write_reg(index, word(g_state.address + 8));
}

constexpr uint32_t LIKELY = 1;
constexpr uint32_t LINK = 2;
// COMPAT: The instructions in front of a likely branch that isn't taken don't advance Count. The cached interpreter
// does the same, and fixing it would change the timing of existing movies.
constexpr uint32_t UNCOUNTED = 4;
// COMPAT: The condition should be evaluated before the delay slot, but compilers might have moved a comparison there.
constexpr uint32_t LATE = 8;

// NOTE: Idle loops only get skipped if the branch is taken. This didn't use to be the case for BGTZ, but SM64 and its
// decomp hacks don't have loops that consist of a single BGTZ.
template <auto Condition, uint32_t Flags = 0> void branch(uint32_t op)
{
    bool taken = Condition(op);
    if constexpr (Flags & LINK) link(31);
    if (taken && immediate(op) == -1 && skip_idle()) return;

    if ((Flags & LIKELY) && !taken)
    {
        g_state.address += 8;
        if constexpr (!(Flags & UNCOUNTED)) R4300::update_count();
    }
    else
    {
        const bool completed = run_delay_slot();
        if constexpr (Flags & LATE) taken = Condition(op);
        // This is relative to the end of the delay slot, because likely branches in there can skip another instruction.
        if (taken && completed) g_state.address += (immediate(op) - 1) * 4;
    }
    finish_jump();
}

constexpr auto rs_equals_rt = [](uint32_t op) { return cpu.reg[rs(op)] == cpu.reg[rt(op)]; };
constexpr auto rs_differs_from_rt = [](uint32_t op) { return cpu.reg[rs(op)] != cpu.reg[rt(op)]; };
constexpr auto rs_negative = [](uint32_t op) { return cpu.reg[rs(op)] < 0; };
constexpr auto rs_not_negative = [](uint32_t op) { return cpu.reg[rs(op)] >= 0; };
constexpr auto rs_positive = [](uint32_t op) { return cpu.reg[rs(op)] > 0; };
constexpr auto rs_not_positive = [](uint32_t op) { return cpu.reg[rs(op)] <= 0; };
constexpr auto cop1_true = [](uint32_t) { return (cpu.FCR31 & cop1_condition) != 0; };
constexpr auto cop1_false = [](uint32_t) { return (cpu.FCR31 & cop1_condition) == 0; };

constexpr Handler BEQ = branch<rs_equals_rt>;
constexpr Handler BNE = branch<rs_differs_from_rt>;
constexpr Handler BLEZ = branch<rs_not_positive>;
constexpr Handler BGTZ = branch<rs_positive>;
constexpr Handler BEQL = branch<rs_equals_rt, LIKELY>;
constexpr Handler BNEL = branch<rs_differs_from_rt, LIKELY>;
constexpr Handler BLEZL = branch<rs_not_positive, LIKELY>;
constexpr Handler BGTZL = branch<rs_positive, LIKELY>;

constexpr Handler BLTZ = branch<rs_negative>;
constexpr Handler BGEZ = branch<rs_not_negative>;
constexpr Handler BLTZL = branch<rs_negative, LIKELY | UNCOUNTED>;
constexpr Handler BGEZL = branch<rs_not_negative, LIKELY | UNCOUNTED>;
constexpr Handler BLTZAL = branch<rs_negative, LINK>;
constexpr Handler BGEZAL = branch<rs_not_negative, LINK>;
constexpr Handler BLTZALL = branch<rs_negative, LIKELY | LINK | UNCOUNTED>;
constexpr Handler BGEZALL = branch<rs_not_negative, LIKELY | LINK | UNCOUNTED>;

constexpr Handler BC1F = branch<cop1_false, LATE>;
constexpr Handler BC1T = branch<cop1_true, LATE>;
constexpr Handler BC1FL = branch<cop1_false, LIKELY | UNCOUNTED>;
constexpr Handler BC1TL = branch<cop1_true, LIKELY | UNCOUNTED>;

template <bool Link> void jump_op(uint32_t op)
{
    const uint32_t target = (op & 0x3FFFFFF) << 2 | (g_state.address & 0xF0000000);
    if (target == g_state.address && skip_idle()) return;
    // The delay slot already sees the new link register.
    if constexpr (Link) link(31);
    if (run_delay_slot()) g_state.address = target;
    finish_jump();
}

constexpr Handler J = jump_op<false>;
constexpr Handler JAL = jump_op<true>;

// NOTE: An exception in the delay slot takes precedence over an unaligned target. JR used to raise both, but SM64 and
// its decomp hacks don't jump to unaligned addresses.
void jump_to_register(uint32_t target)
{
    if (run_delay_slot())
    {
        if (target & 3)
        {
            Exception::address_error_exception(target, 2);
            return;
        }
        g_state.address = target;
    }
    finish_jump();
}

void JR(uint32_t op)
{
    jump_to_register(cpu.reg[rs(op)]);
}

void JALR(uint32_t op)
{
    const uint32_t target = cpu.reg[rs(op)];
    link(rd(op));
    jump_to_register(target);
}

constexpr Handler interp_special[64] = {SLL, NI, SRL, SRA, SLLV, NI, SRLV, SRAV, JR, JALR, NI, NI, SYSCALL, BREAK, NI,
    SYNC, MFHI, MTHI, MFLO, MTLO, DSLLV, NI, DSRLV, DSRAV, MULT, MULTU, DIV, DIVU, DMULT, DMULTU, DDIV, DDIVU, ADD,
    ADDU, SUB, SUBU, AND, OR, XOR, NOR, NI, NI, SLT, SLTU, DADD, DADDU, DSUB, DSUBU, TGE, TGEU, TLT, TLTU, TEQ, NI, TNE,
    NI, DSLL, NI, DSRL, DSRA, DSLL32, NI, DSRL32, DSRA32};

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

constexpr Handler interp_cop1_bc[4] = {BC1F, BC1T, BC1FL, BC1TL};

void UNIMPLEMENTED(uint32_t)
{
    R4300::raise_cop1_unimplemented();
}

template <typename Float, auto Compute> void float_op(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(fpr<Float>(fs(op)))) return;
    if (R4300::reject_float_input(fpr<Float>(ft(op)))) return;
    fpr<Float>(fd(op)) = Compute(fpr<Float>(fs(op)), fpr<Float>(ft(op)));
    if (R4300::reject_float_output(fpr<Float>(fd(op)))) return;
    g_state.address += 4;
}

template <typename Float> void DIV_FMT(uint32_t op)
{
    if ((cpu.FCR31 & 0x400) && fpr<Float>(ft(op)) == 0) g_params->log_info("float division by 0");
    float_op<Float, [](Float a, Float b) { return a / b; }>(op);
}

template <typename Float> void SQRT_FMT(uint32_t op)
{
    R4300::set_rounding();
    if (R4300::reject_float_input(fpr<Float>(fs(op)))) return;
    fpr<Float>(fd(op)) = sqrt(fpr<Float>(fs(op)));
    if (R4300::reject_float_output(fpr<Float>(fd(op)))) return;
    g_state.address += 4;
}

template <typename Float> void ABS_FMT(uint32_t op)
{
    if (R4300::reject_float_input(fpr<Float>(fs(op)))) return;
    fpr<Float>(fd(op)) = fabs(fpr<Float>(fs(op)));
    g_state.address += 4;
}

template <typename Float> void NEG_FMT(uint32_t op)
{
    if (R4300::reject_float_input(fpr<Float>(fs(op)))) return;
    fpr<Float>(fd(op)) = -fpr<Float>(fs(op));
    g_state.address += 4;
}

template <typename Float> void MOV_FMT(uint32_t op)
{
    fpr<Float>(fd(op)) = fpr<Float>(fs(op));
    g_state.address += 4;
}

/// Implements the conversions to integers. The ones that use the rounding mode of FCR31 write their result to another
/// register view than the others.
// NOTE: TRUNC.L.D used to keep the host's rounding mode if its conversion raised an exception. Games can't observe
// that, because all instructions that round set the mode first. The cached interpreter always restores it too.
template <typename Float, typename Integer, int Mode = R4300::use_current_rounding> void to_integer_op(uint32_t op)
{
    using Destination = std::conditional_t<Mode == R4300::use_current_rounding, Float, double>;
    if (R4300::reject_float_input(fpr<Float>(fs(op)))) return;
    if constexpr (Mode == R4300::use_current_rounding) R4300::set_rounding();
    R4300::convert_to_integer<Integer, Mode>(&fpr<Float>(fs(op)), &fpr<Destination>(fd(op)));
    if (R4300::reject_float_conversion()) return;
    g_state.address += 4;
}

template <typename Integer, typename Float> void from_integer_op(uint32_t op)
{
    R4300::set_rounding();
    fpr<Float>(fd(op)) = fpr<Integer>(fs(op));
    g_state.address += 4;
}

void CVT_D_S(uint32_t op)
{
    if (R4300::reject_float_input(fpr<float>(fs(op)))) return;
    fpr<double>(fd(op)) = fpr<float>(fs(op));
    g_state.address += 4;
}

void CVT_S_D(uint32_t op)
{
    if (R4300::reject_float_input(fpr<double>(fs(op)))) return;
    R4300::set_rounding(g_params->cfg->wii_vc_emulation ? R4300::MUP_ROUND_TRUNC : cpu.rounding_mode);
    fpr<float>(fd(op)) = fpr<double>(fs(op));
    R4300::set_rounding();
    if (R4300::reject_float_output(fpr<float>(fd(op)))) return;
    g_state.address += 4;
}

/// Implements all comparisons. The lower bits of the instruction select the relations that they accept.
template <typename Float> void compare_op(uint32_t op)
{
    constexpr uint32_t accept_unordered = 1, accept_equal = 2, accept_less = 4, signaling = 8;
    const Float a = fpr<Float>(fs(op)), b = fpr<Float>(ft(op));
    bool condition;
    if (std::isnan(a) || std::isnan(b)) [[unlikely]]
    {
        if ((op & signaling) && g_params->cfg->float_exception_emulation)
        {
            R4300::fail_float_input();
            return;
        }
        // COMPAT: On hardware, signaling comparisons of unordered operands raise an exception. They fail here instead.
        condition = (op & accept_unordered) && !(op & signaling);
    }
    else
    {
        condition = ((op & accept_less) && a < b) || ((op & accept_equal) && a == b);
    }
    cpu.FCR31 = condition ? cpu.FCR31 | cop1_condition : cpu.FCR31 & ~cop1_condition;
    g_state.address += 4;
}

using HandlerTable = std::array<Handler, 64>;

template <typename Float> constexpr HandlerTable make_float_table()
{
    HandlerTable table;
    table.fill(UNIMPLEMENTED);
    table[0x00] = float_op<Float, [](Float a, Float b) { return a + b; }>;
    table[0x01] = float_op<Float, [](Float a, Float b) { return a - b; }>;
    table[0x02] = float_op<Float, [](Float a, Float b) { return a * b; }>;
    table[0x03] = DIV_FMT<Float>;
    table[0x04] = SQRT_FMT<Float>;
    table[0x05] = ABS_FMT<Float>;
    table[0x06] = MOV_FMT<Float>;
    table[0x07] = NEG_FMT<Float>;
    table[0x08] = to_integer_op<Float, int64_t, R4300::MUP_ROUND_NEAREST>;
    table[0x09] = to_integer_op<Float, int64_t, R4300::MUP_ROUND_TRUNC>;
    table[0x0A] = to_integer_op<Float, int64_t, R4300::MUP_ROUND_CEIL>;
    table[0x0B] = to_integer_op<Float, int64_t, R4300::MUP_ROUND_FLOOR>;
    table[0x0C] = to_integer_op<Float, int32_t, R4300::MUP_ROUND_NEAREST>;
    table[0x0D] = to_integer_op<Float, int32_t, R4300::MUP_ROUND_TRUNC>;
    table[0x0E] = to_integer_op<Float, int32_t, R4300::MUP_ROUND_CEIL>;
    table[0x0F] = to_integer_op<Float, int32_t, R4300::MUP_ROUND_FLOOR>;
    if constexpr (sizeof(Float) == sizeof(float))
        table[0x21] = CVT_D_S;
    else
        table[0x20] = CVT_S_D;
    table[0x24] = to_integer_op<Float, int32_t>;
    table[0x25] = to_integer_op<Float, int64_t>;
    for (uint32_t function = 0x30; function < 0x40; ++function) table[function] = compare_op<Float>;
    return table;
}

template <typename Integer> constexpr HandlerTable make_integer_table()
{
    HandlerTable table;
    table.fill(UNIMPLEMENTED);
    table[0x20] = from_integer_op<Integer, float>;
    table[0x21] = from_integer_op<Integer, double>;
    return table;
}

constexpr HandlerTable interp_cop1_s = make_float_table<float>();
constexpr HandlerTable interp_cop1_d = make_float_table<double>();
constexpr HandlerTable interp_cop1_w = make_integer_table<int32_t>();
constexpr HandlerTable interp_cop1_l = make_integer_table<int64_t>();

template <const HandlerTable &Table> void cop1_format(uint32_t op)
{
    Table[op & 0x3F](op);
}

void MFC1(uint32_t op)
{
    write_reg(rt(op), fpr<int32_t>(fs(op)));
    g_state.address += 4;
}

void DMFC1(uint32_t op)
{
    write_reg(rt(op), fpr<int64_t>(fs(op)));
    g_state.address += 4;
}

void CFC1(uint32_t op)
{
    if (fs(op) == 31) write_reg(rt(op), cpu.FCR31);
    if (fs(op) == 0) write_reg(rt(op), cpu.FCR0);
    g_state.address += 4;
}

void MTC1(uint32_t op)
{
    fpr<int32_t>(fs(op)) = cpu.reg[rt(op)];
    g_state.address += 4;
}

void DMTC1(uint32_t op)
{
    fpr<int64_t>(fs(op)) = cpu.reg[rt(op)];
    g_state.address += 4;
}

void CTC1(uint32_t op)
{
    constexpr int32_t modes[] = {
        R4300::MUP_ROUND_NEAREST, R4300::MUP_ROUND_TRUNC, R4300::MUP_ROUND_CEIL, R4300::MUP_ROUND_FLOOR};
    if (fs(op) == 31) cpu.FCR31 = cpu.reg[rt(op)] & R4300::fcr31_write_mask;
    cpu.rounding_mode = modes[cpu.FCR31 & 3];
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

constexpr Handler interp_cop1[32] = {MFC1, DMFC1, CFC1, UNIMPLEMENTED, MTC1, DMTC1, CTC1, UNIMPLEMENTED, BC,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    cop1_format<interp_cop1_s>, cop1_format<interp_cop1_d>, UNIMPLEMENTED, UNIMPLEMENTED, cop1_format<interp_cop1_w>,
    cop1_format<interp_cop1_l>, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED,
    UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED, UNIMPLEMENTED};

void SPECIAL(uint32_t op)
{
    interp_special[op & 0x3F](op);
}

void REGIMM(uint32_t op)
{
    interp_regimm[(op >> 16) & 0x1F](op);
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

constexpr uint32_t uncached_bit = 0x20000000;

/// Gets where RDRAM stores the bytes of an address, for an access of the given size.
template <typename T> void *rdram_at(uint32_t address)
{
    constexpr uint32_t swizzle = sizeof(T) < 4 ? 4 - sizeof(T) : 0;
    return reinterpret_cast<uint8_t *>(cpu.rdram) + ((address & 0xFFFFFF) ^ swizzle);
}

constexpr uint64_t swap_words(uint64_t value)
{
    return value << 32 | value >> 32;
}

/// Reads an unsigned integer from memory. Returns false if that raised an exception.
template <typename T> bool read_memory(uint32_t address, uint64_t &value)
{
    void (*handler)();
    void (*rdram_handler)();
    if constexpr (sizeof(T) == 1)
        handler = cpu.readmemb[address >> 16], rdram_handler = Memory::read_rdramb;
    else if constexpr (sizeof(T) == 2)
        handler = cpu.readmemh[address >> 16], rdram_handler = Memory::read_rdramh;
    else if constexpr (sizeof(T) == 4)
        handler = cpu.readmem[address >> 16], rdram_handler = Memory::read_rdram;
    else
        handler = cpu.readmemd[address >> 16], rdram_handler = Memory::read_rdramd;

    if (handler == rdram_handler) [[likely]]
    {
        T result;
        std::memcpy(&result, rdram_at<T>(address), sizeof(T));
        if constexpr (sizeof(T) == 8) result = swap_words(result);
        value = result;
        return true;
    }

    cpu.address = address;
    cpu.rdword = &value;
    handler();
    return cpu.address != 0;
}

/// Writes the lower bytes of a register to memory. Returns false if that raised an exception.
template <typename T> bool write_memory(uint32_t address, uint64_t value)
{
    void (*handler)();
    void (*rdram_handler)();
    if constexpr (sizeof(T) == 1)
        handler = cpu.writememb[address >> 16], rdram_handler = Memory::write_rdramb;
    else if constexpr (sizeof(T) == 2)
        handler = cpu.writememh[address >> 16], rdram_handler = Memory::write_rdramh;
    else if constexpr (sizeof(T) == 4)
        handler = cpu.writemem[address >> 16], rdram_handler = Memory::write_rdram;
    else
        handler = cpu.writememd[address >> 16], rdram_handler = Memory::write_rdramd;

    // Uncached stores can be affected by the repeat mode of the MI, which the handler takes care of.
    if (handler == rdram_handler && !(address & uncached_bit)) [[likely]]
    {
        const T result = sizeof(T) == 8 ? swap_words(value) : value;
        std::memcpy(rdram_at<T>(address), &result, sizeof(T));
        return true;
    }

    cpu.address = address;
    cpu.byte = value;
    cpu.hword = value;
    cpu.word = value;
    cpu.dword = value;
    handler();
    return cpu.address != 0;
}

uint32_t memory_address(uint32_t op)
{
    return R4300::translate64(cpu.reg[rs(op)] + immediate(op));
}

/// Raises an exception and returns false if an address isn't aligned to the size of an access.
template <typename T> bool check_alignment(uint32_t address, bool store)
{
    if (!(address & (sizeof(T) - 1))) [[likely]]
        return true;
    Exception::address_error_exception(address, store);
    return false;
}

// NOTE: Loads that raise an exception don't modify their register. LB and the unaligned loads used to extend or merge
// it regardless, but SM64 and its decomp hacks don't return from the exceptions that this could affect.
/// Loads an integer and extends it to the size of a register, depending on whether its type is signed.
template <typename T> void load_op(uint32_t op)
{
    const uint32_t address = memory_address(op);
    if (!check_alignment<T>(address, false)) return;
    g_state.address += 4;
    uint64_t value = 0;
    if (read_memory<std::make_unsigned_t<T>>(address, value)) write_reg(rt(op), static_cast<T>(value));
}

template <typename T> void store_op(uint32_t op)
{
    const uint32_t address = memory_address(op);
    if (!check_alignment<T>(address, true)) return;
    g_state.address += 4;
    write_memory<T>(address, cpu.reg[rt(op)]);
}

constexpr Handler LB = load_op<int8_t>;
constexpr Handler LBU = load_op<uint8_t>;
constexpr Handler LH = load_op<int16_t>;
constexpr Handler LHU = load_op<uint16_t>;
constexpr Handler LW = load_op<int32_t>;
constexpr Handler LWU = load_op<uint32_t>;
constexpr Handler LD = load_op<int64_t>;
constexpr Handler SB = store_op<uint8_t>;
constexpr Handler SH = store_op<uint16_t>;
constexpr Handler SW = store_op<uint32_t>;
constexpr Handler SD = store_op<uint64_t>;

/// Loads the bytes from an address up to the end of its word or doubleword into the upper bytes of a register.
template <typename T> void load_left_op(uint32_t op)
{
    constexpr uint32_t offset_mask = sizeof(T) - 1;
    const uint32_t address = memory_address(op);
    g_state.address += 4;
    uint64_t value = 0;
    if (!read_memory<T>(address & ~offset_mask, value)) return;

    const uint32_t shift = (address & offset_mask) * 8;
    const T kept = static_cast<T>(cpu.reg[rt(op)]) & ((T{1} << shift) - 1);
    write_reg(rt(op), static_cast<std::make_signed_t<T>>(kept | static_cast<T>(value) << shift));
}

/// Loads the bytes from the start of a word or doubleword up to an address into the lower bytes of a register.
template <typename T> void load_right_op(uint32_t op)
{
    constexpr uint32_t offset_mask = sizeof(T) - 1;
    const uint32_t address = memory_address(op);
    g_state.address += 4;
    uint64_t value = 0;
    if (!read_memory<T>(address & ~offset_mask, value)) return;

    // LWR only sign-extends the register if it loads the whole word.
    const uint32_t shift = (~address & offset_mask) * 8;
    const uint64_t kept = shift ? cpu.reg[rt(op)] & ~static_cast<uint64_t>(static_cast<T>(~T{0}) >> shift) : 0;
    const uint64_t loaded = static_cast<T>(value) >> shift;
    write_reg(rt(op), shift ? kept | loaded : static_cast<std::make_signed_t<T>>(loaded));
}

/// Implements the unaligned stores, which only replace a part of a word or doubleword.
template <typename T, bool Left> void store_unaligned_op(uint32_t op)
{
    constexpr uint32_t offset_mask = sizeof(T) - 1;
    const uint32_t address = memory_address(op);
    g_state.address += 4;
    if (!TLB::check_store(address)) return;

    const uint32_t shift = ((Left ? address : ~address) & offset_mask) * 8;
    const T value = cpu.reg[rt(op)];
    uint64_t old_value = 0;
    if (shift) read_memory<T>(address & ~offset_mask, old_value);

    constexpr T all = ~T{0};
    const T stored_bits = Left ? all >> shift : all << shift;
    const T stored = Left ? value >> shift : value << shift;
    write_memory<T>(address & ~offset_mask, stored | (static_cast<T>(old_value) & ~stored_bits));
}

constexpr Handler LWL = load_left_op<uint32_t>;
constexpr Handler LWR = load_right_op<uint32_t>;
constexpr Handler LDL = load_left_op<uint64_t>;
constexpr Handler LDR = load_right_op<uint64_t>;
constexpr Handler SWL = store_unaligned_op<uint32_t, true>;
constexpr Handler SWR = store_unaligned_op<uint32_t, false>;
constexpr Handler SDL = store_unaligned_op<uint64_t, true>;
constexpr Handler SDR = store_unaligned_op<uint64_t, false>;

template <typename T> void load_linked_op(uint32_t op)
{
    const uint32_t address = memory_address(op);
    if (!check_alignment<T>(address, false)) return;
    g_state.address += 4;
    uint64_t value = 0;
    if (!read_memory<std::make_unsigned_t<T>>(address, value)) return;

    // The handler of mapped addresses replaces them with the physical one.
    const bool mapped = address < 0x80000000 || address >= 0xC0000000;
    R4300::LLAddr() = ((mapped ? cpu.address : address) & 0x1FFFFFFF) >> 4;
    write_reg(rt(op), static_cast<T>(value));
    cpu.llbit = 1;
}

template <typename T> void store_conditional_op(uint32_t op)
{
    if (cpu.llbit)
    {
        const uint32_t address = memory_address(op);
        if (!check_alignment<T>(address, true)) return;
        g_state.address += 4;
        if (!write_memory<T>(address, cpu.reg[rt(op)])) return;
        cpu.llbit = 0;
        write_reg(rt(op), 1);
    }
    else
    {
        g_state.address += 4;
        write_reg(rt(op), 0);
    }
}

constexpr Handler LL = load_linked_op<int32_t>;
constexpr Handler LLD = load_linked_op<int64_t>;
constexpr Handler SC = store_conditional_op<uint32_t>;
constexpr Handler SCD = store_conditional_op<uint64_t>;

template <typename T> void load_cop1_op(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    const uint32_t address = memory_address(op);
    if (!check_alignment<T>(address, false)) return;
    g_state.address += 4;
    uint64_t value = 0;
    if (read_memory<T>(address, value)) fpr<T>(ft(op)) = value;
}

template <typename T> void store_cop1_op(uint32_t op)
{
    if (R4300::check_cop1_unusable()) return;
    const uint32_t address = memory_address(op);
    if (!check_alignment<T>(address, true)) return;
    g_state.address += 4;
    write_memory<T>(address, fpr<T>(ft(op)));
}

constexpr Handler LWC1 = load_cop1_op<uint32_t>;
constexpr Handler LDC1 = load_cop1_op<uint64_t>;
constexpr Handler SWC1 = store_cop1_op<uint32_t>;
constexpr Handler SDC1 = store_cop1_op<uint64_t>;

void CACHE(uint32_t)
{
    g_state.address += 4;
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
    }
    cpu.PC->addr = g_state.address;
}
} // namespace Core::PureInterp
