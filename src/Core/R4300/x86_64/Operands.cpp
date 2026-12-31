/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/Macros.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/RegisterPlan.hpp>

#include <cstdint>

namespace Core::Dynarec
{
GuestValue gpr_value(const int64_t *addr)
{
    if (addr == &R4300::g_state.hi) return value_hi;
    if (addr == &R4300::g_state.lo) return value_lo;
    return static_cast<GuestValue>(addr - R4300::g_state.reg);
}

namespace
{
constexpr GuestValue value_zero = 0;

GuestValue non_zero(GuestValue value)
{
    return value == value_zero ? value_none : value;
}

// Writes to $zero get discarded.
Operands operands(GuestValue read0, GuestValue read1, GuestValue write)
{
    return {.reads = {read0, read1}, .writes = {non_zero(write), value_none}};
}

// For instructions whose emitters don't need a register for $zero.
Operands alu(GuestValue read0, GuestValue read1, GuestValue write)
{
    auto result = operands(non_zero(read0), non_zero(read1), write);
    result.transparent = true;
    return result;
}

Operands cop1(GuestValue read0 = value_none, GuestValue read1 = value_none, GuestValue write = value_none)
{
    auto result = operands(read0, read1, write);
    result.cop1 = true;
    return result;
}

constexpr Operands interpreted{.flush = true};
} // namespace

// Every register that an emitter asks for has to be listed here, and it has to write exactly the listed results.
static Operands describe_registers(R4300::InstructionOpcode opcode, const R4300::precomp_instr &instruction)
{
    // Only valid for the respective operand formats.
    const auto rs = [&] { return gpr_value(instruction.f.r.rs); };
    const auto rt = [&] { return gpr_value(instruction.f.r.rt); };
    const auto rd = [&] { return gpr_value(instruction.f.r.rd); };
    const auto nrd = instruction.f.r.nrd;
    const auto base = [&] { return static_cast<GuestValue>(instruction.f.lf.base); };
    const auto single = [](uint8_t fpr) { return fpr_value(fpr, FprWidth::Single); };
    const auto wide = [](uint8_t fpr) { return fpr_value(fpr, FprWidth::Double); };
    const auto &cf = instruction.f.cf;
    const auto &lf = instruction.f.lf;
    constexpr GuestValue ra = 31;
    const bool float_exceptions = g_params->cfg->float_exception_emulation != 0;

    using enum R4300::InstructionOpcode;
    switch (opcode)
    {
    case NOP:
    case SYNC:
    case CACHE:
        return alu(value_none, value_none, value_none);
    case NI:
    case NI_IMMEDIATE:
        return {};

    case ADDU:
    case SUBU:
    case AND:
    case OR:
    case XOR:
    case NOR:
    case SLT:
    case SLTU:
    case DADDU:
    case DSUBU:
        return alu(rs(), rt(), rd());
    case SLLV:
    case SRLV:
    case SRAV:
    case DSLLV:
    case DSRLV:
    case DSRAV: {
        auto result = operands(rs(), rt(), rd());
        result.transparent = true;
        return result;
    }
    case SLL:
    case SRL:
    case SRA:
    case DSLL:
    case DSRL:
    case DSRA:
    case DSLL32:
    case DSRL32:
    case DSRA32:
        return alu(rt(), value_none, rd());
    case ADDIU:
    case SLTI:
    case SLTIU:
    case ANDI:
    case ORI:
    case XORI:
    case DADDIU:
        return alu(rs(), value_none, rt());
    case LUI:
        return alu(value_none, value_none, rt());
    case MFHI:
        return alu(value_hi, value_none, rd());
    case MFLO:
        return alu(value_lo, value_none, rd());
    case MTHI:
    case MTLO: {
        auto result = operands(rs(), value_none, opcode == MTHI ? value_hi : value_lo);
        result.transparent = true;
        return result;
    }
    case MULT:
    case MULTU:
    case DIV:
    case DIVU:
    case DMULTU:
        return {.reads = {rs(), rt()}, .writes = {value_lo, value_hi}, .transparent = true};
    case DMULT:
    case DDIV:
    case DDIVU:
        return {.reads = {rs(), rt()}, .writes = {value_lo, value_hi}};

    case ADD:
    case SUB:
    case DADD:
    case DSUB:
        return operands(rs(), rt(), rd());
    case ADDI:
    case DADDI:
    case LB:
    case LBU:
    case LH:
    case LHU:
    case LW:
    case LWU:
    case LD:
        return operands(rs(), value_none, rt());
    case LWL:
    case LWR:
        // These only replace a part of the register.
        return operands(rs(), non_zero(rt()), rt());
    case SB:
    case SH:
    case SW:
    case SD:
    case SWL:
    case SWR:
        return operands(rs(), rt(), value_none);

    case LWC1:
        return cop1(base(), value_none, single(lf.ft));
    case LDC1:
        return cop1(base(), value_none, wide(lf.ft));
    case SWC1:
        return cop1(base(), single(lf.ft));
    case SDC1:
        return cop1(base(), wide(lf.ft));

    case MFC0:
        if (rt() == value_zero) return {};
        return R4300::is_cop0_computed_reg(nrd) ? interpreted : operands(value_none, value_none, rt());
    case DMFC0:
        if (rt() == value_zero) return {};
        return R4300::is_cop0_64bit_reg(nrd) || R4300::is_cop0_computed_reg(nrd)
                   ? interpreted
                   : operands(value_none, value_none, rt());
    case MTC0:
    case DMTC0: {
        auto result = operands(rt(), value_none, value_none);
        switch (nrd)
        {
        case 4:  // Context
        case 9:  // Count
        case 10: // EntryHi
        case 11: // Compare
        case 12: // Status
        case 13: // Cause
        case 14: // EPC
        case 20: // XContext
        case 30: // ErrorEPC
            result.flush = true;
            break;
        default:
            break;
        }
        return result;
    }

    case MFC1:
        return rt() == value_zero ? cop1() : cop1(single(nrd), value_none, rt());
    case DMFC1:
        return rt() == value_zero ? cop1() : cop1(wide(nrd), value_none, rt());
    case CFC1:
        return cop1(value_none, value_none, rt());
    case MTC1:
        return cop1(rt(), value_none, single(nrd));
    case DMTC1:
        return cop1(rt(), value_none, wide(nrd));
    case CTC1:
        return nrd == 31 ? cop1(rt()) : cop1();

    case ADD_S:
    case SUB_S:
    case MUL_S:
    case DIV_S:
        return cop1(single(cf.fs), single(cf.ft), single(cf.fd));
    case ADD_D:
    case SUB_D:
    case MUL_D:
    case DIV_D:
        return cop1(wide(cf.fs), wide(cf.ft), wide(cf.fd));
    case SQRT_S:
    case ABS_S:
    case MOV_S:
    case NEG_S:
    case CVT_S_W:
        return cop1(single(cf.fs), value_none, single(cf.fd));
    case SQRT_D:
    case ABS_D:
    case MOV_D:
    case NEG_D:
    case ROUND_L_D:
    case TRUNC_L_D:
    case CEIL_L_D:
    case FLOOR_L_D:
    case CVT_L_D:
    case CVT_D_L:
        return cop1(wide(cf.fs), value_none, wide(cf.fd));
    case CVT_D_S:
    case CVT_D_W:
        return cop1(single(cf.fs), value_none, wide(cf.fd));
    case ROUND_W_D:
    case TRUNC_W_D:
    case CEIL_W_D:
    case FLOOR_W_D:
    case CVT_W_D:
    case CVT_S_D:
    case CVT_S_L:
        return cop1(wide(cf.fs), value_none, single(cf.fd));
    case ROUND_W_S:
    case TRUNC_W_S:
    case CEIL_W_S:
    case FLOOR_W_S:
    case CVT_W_S:
        return float_exceptions ? interpreted : cop1(single(cf.fs), value_none, single(cf.fd));
    case ROUND_L_S:
    case TRUNC_L_S:
    case CEIL_L_S:
    case FLOOR_L_S:
    case CVT_L_S:
        return float_exceptions ? interpreted : cop1(single(cf.fs), value_none, wide(cf.fd));

    case C_F_S:
    case C_F_D:
        return cop1();
    case C_UN_S:
    case C_EQ_S:
    case C_UEQ_S:
    case C_OLT_S:
    case C_ULT_S:
    case C_OLE_S:
    case C_ULE_S:
        return cop1(single(cf.fs), single(cf.ft));
    case C_UN_D:
    case C_EQ_D:
    case C_UEQ_D:
    case C_OLT_D:
    case C_ULT_D:
    case C_OLE_D:
    case C_ULE_D:
        return cop1(wide(cf.fs), wide(cf.ft));
    case C_SF_S:
    case C_SF_D:
    case C_NGLE_S:
    case C_NGLE_D:
        return float_exceptions ? interpreted : cop1();
    case C_SEQ_S:
    case C_NGL_S:
    case C_LT_S:
    case C_NGE_S:
    case C_LE_S:
    case C_NGT_S:
        return float_exceptions ? interpreted : cop1(single(cf.fs), single(cf.ft));
    case C_SEQ_D:
    case C_NGL_D:
    case C_LT_D:
    case C_NGE_D:
    case C_LE_D:
    case C_NGT_D:
        return float_exceptions ? interpreted : cop1(wide(cf.fs), wide(cf.ft));

#define BRANCH_CASES(op)                                                                                               \
    case op:                                                                                                           \
    case op##_IDLE:                                                                                                    \
    case op##_OUT:
        BRANCH_CASES(BEQ)
        BRANCH_CASES(BNE)
        BRANCH_CASES(BEQL)
        BRANCH_CASES(BNEL)
        return operands(non_zero(rs()), non_zero(rt()), value_none);
        BRANCH_CASES(BLEZ)
        BRANCH_CASES(BGTZ)
        BRANCH_CASES(BLTZ)
        BRANCH_CASES(BGEZ)
        BRANCH_CASES(BLEZL)
        BRANCH_CASES(BGTZL)
        BRANCH_CASES(BLTZL)
        BRANCH_CASES(BGEZL)
    case JR:
        return operands(non_zero(rs()), value_none, value_none);
        BRANCH_CASES(BLTZAL)
        BRANCH_CASES(BGEZAL)
        BRANCH_CASES(BLTZALL)
        BRANCH_CASES(BGEZALL)
        return operands(non_zero(rs()), value_none, ra);
        BRANCH_CASES(BC1F)
        BRANCH_CASES(BC1T)
        BRANCH_CASES(BC1FL)
        BRANCH_CASES(BC1TL)
        return cop1();
        BRANCH_CASES(J)
        return {};
        BRANCH_CASES(JAL)
        return operands(value_none, value_none, ra);
#undef BRANCH_CASES
    case JALR:
        return operands(non_zero(rs()), value_none, rd());

    default:
        return interpreted;
    }
}

// Has to match what the emitters do with the upper halves of the registers. Anything that isn't listed uses all bits.
static void describe_words(Operands &operands, R4300::InstructionOpcode opcode, const R4300::precomp_instr &instruction)
{
    using enum R4300::InstructionOpcode;
    using enum WordUse;
    const auto set = [&](WordUse first, WordUse second, WordResult result = WordResult::Unknown) {
        operands.uses = {first, second};
        operands.result = result;
    };
    // $zero isn't a part of these reads.
    const bool has_one_input = (operands.reads[0] == value_none) != (operands.reads[1] == value_none);
    // Only valid for the respective operand formats.
    const auto has_shift = [&] { return (instruction.f.r.sa & 31) != 0; };
    switch (opcode)
    {
    case ADDU:
        set(Low, Low, WordResult::Word);
        operands.moves_word = has_one_input;
        break;
    case SUBU:
        set(Low, Low, WordResult::Word);
        operands.moves_word = has_one_input && operands.reads[0] != value_none;
        break;
    case ADDIU:
        set(Low, Low, WordResult::Word);
        operands.moves_word = has_one_input && !instruction.f.i.immediate;
        break;
    case SLL:
        set(Low, Low, WordResult::Word);
        operands.moves_word = has_one_input && !has_shift();
        break;
    case SRL:
        // Shifting zeros in leaves a positive word.
        set(Low, Low, has_shift() ? WordResult::Extended : WordResult::Word);
        operands.moves_word = has_one_input && !has_shift();
        break;
    case SRA:
        // The VR4300 shifts all 64 bits.
        set(has_shift() ? Word : Low, Low, WordResult::Word);
        operands.moves_word = has_one_input && !has_shift();
        break;
    case SRAV:
        set(Low, Word, WordResult::Word);
        break;
    case SLLV:
    case SRLV:
    case ADD:
    case SUB:
    case ADDI:
    case MFC1:
        set(Low, Low, WordResult::Word);
        break;

    case LUI:
    case ANDI:
    case MULTU:
    case DIV:
    case DIVU:
    case LB:
    case LBU:
    case LH:
    case LHU:
    case LW:
    case LWL:
    case CFC1:
        set(Low, Low, WordResult::Extended);
        break;
    case MULT:
        set(Full, Full, WordResult::Extended);
        break;
    case LWR:
        // Only sign-extends the word if it replaces all of it.
        set(Low, Full, WordResult::SameAsInputs);
        break;
    case SLT:
    case SLTU:
    case SLTI:
    case SLTIU:
        set(Word, Word, WordResult::Extended);
        break;

    case AND:
    case OR:
    case XOR:
    case NOR:
    case ORI:
    case XORI:
    case MFHI:
    case MFLO:
    case MTHI:
    case MTLO:
        set(Word, Word, WordResult::SameAsInputs);
        break;
    case DADDU:
        if (has_one_input) set(Word, Word, WordResult::SameAsInputs);
        break;

    case LWU:
    case LD:
    case SB:
    case SH:
    case SW:
    case SWL:
    case SWR:
    case LWC1:
    case LDC1:
    case SWC1:
    case SDC1:
    case MTC1:
    case JR:
    case JALR:
        set(Low, Low);
        break;
    case SD:
        set(Low, Full);
        break;

#define BRANCH_CASES(op)                                                                                               \
    case op:                                                                                                           \
    case op##_IDLE:                                                                                                    \
    case op##_OUT:
        BRANCH_CASES(BEQ)
        BRANCH_CASES(BNE)
        BRANCH_CASES(BEQL)
        BRANCH_CASES(BNEL)
        BRANCH_CASES(BLEZ)
        BRANCH_CASES(BGTZ)
        BRANCH_CASES(BLTZ)
        BRANCH_CASES(BGEZ)
        BRANCH_CASES(BLEZL)
        BRANCH_CASES(BGTZL)
        BRANCH_CASES(BLTZL)
        BRANCH_CASES(BGEZL)
        BRANCH_CASES(BLTZAL)
        BRANCH_CASES(BGEZAL)
        BRANCH_CASES(BLTZALL)
        BRANCH_CASES(BGEZALL)
#undef BRANCH_CASES
        set(Word, Word);
        break;
    default:
        break;
    }
}

Operands describe_operands(R4300::InstructionOpcode opcode, const R4300::precomp_instr &instruction)
{
    auto result = describe_registers(opcode, instruction);
    if (!result.flush) describe_words(result, opcode, instruction);
    return result;
}
} // namespace Core::Dynarec
