/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "InstructionDecode.hpp"

#include <R4300/Ops.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/R4300.hpp>

namespace
{
// Selector values are local to the MIPS opcode tables.
enum class OpcodeSelector : uint8_t
{
#define OP(opcode, ...) opcode,
#define BRANCH(opcode, ...) opcode, opcode##_IDLE, opcode##_OUT,
#include "InstructionTable.inc"
#undef BRANCH
#undef OP
    SELECT_TLB,
    SELECT_BC,
    SELECT_S,
    SELECT_D,
    SELECT_W,
    SELECT_L,
    SELECT_SPECIAL,
    SELECT_REGIMM,
    SELECT_COP0,
    SELECT_COP1,
};

using enum OpcodeSelector;

constexpr OpcodeSelector special_table[64] = {SLL, RESERVED, SRL, SRA, SLLV, RESERVED, SRLV, SRAV, JR, JALR, RESERVED,
    RESERVED, SYSCALL, NI, RESERVED, SYNC, MFHI, MTHI, MFLO, MTLO, DSLLV, RESERVED, DSRLV, DSRAV, MULT, MULTU, DIV,
    DIVU, DMULT, DMULTU, DDIV, DDIVU, ADD, ADDU, SUB, SUBU, AND, OR, XOR, NOR, RESERVED, RESERVED, SLT, SLTU, DADD,
    DADDU, DSUB, DSUBU, NI, NI, NI, NI, TEQ, RESERVED, NI, RESERVED, DSLL, RESERVED, DSRL, DSRA, DSLL32, RESERVED,
    DSRL32, DSRA32};

constexpr OpcodeSelector regimm_table[32] = {BLTZ, BGEZ, BLTZL, BGEZL, RESERVED, RESERVED, RESERVED, RESERVED, NI, NI,
    NI, NI, NI, RESERVED, NI, RESERVED, BLTZAL, BGEZAL, BLTZALL, BGEZALL, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED};

constexpr OpcodeSelector tlb_table[64] = {RESERVED, TLBR, TLBWI, RESERVED, RESERVED, RESERVED, TLBWR, RESERVED, TLBP,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, ERET, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED};

constexpr OpcodeSelector cop0_table[32] = {MFC0, RESERVED, RESERVED, RESERVED, MTC0, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, SELECT_TLB, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED};

constexpr OpcodeSelector bc_table[4] = {BC1F, BC1T, BC1FL, BC1TL};

constexpr OpcodeSelector s_table[64] = {ADD_S, SUB_S, MUL_S, DIV_S, SQRT_S, ABS_S, MOV_S, NEG_S, ROUND_L_S, TRUNC_L_S,
    CEIL_L_S, FLOOR_L_S, ROUND_W_S, TRUNC_W_S, CEIL_W_S, FLOOR_W_S, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, CVT_D_S, RESERVED, RESERVED, CVT_W_S, CVT_L_S, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, C_F_S, C_UN_S, C_EQ_S, C_UEQ_S, C_OLT_S, C_ULT_S, C_OLE_S, C_ULE_S, C_SF_S,
    C_NGLE_S, C_SEQ_S, C_NGL_S, C_LT_S, C_NGE_S, C_LE_S, C_NGT_S};

constexpr OpcodeSelector d_table[64] = {ADD_D, SUB_D, MUL_D, DIV_D, SQRT_D, ABS_D, MOV_D, NEG_D, ROUND_L_D, TRUNC_L_D,
    CEIL_L_D, FLOOR_L_D, ROUND_W_D, TRUNC_W_D, CEIL_W_D, FLOOR_W_D, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    CVT_S_D, RESERVED, RESERVED, RESERVED, CVT_W_D, CVT_L_D, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, C_F_D, C_UN_D, C_EQ_D, C_UEQ_D, C_OLT_D, C_ULT_D, C_OLE_D, C_ULE_D, C_SF_D,
    C_NGLE_D, C_SEQ_D, C_NGL_D, C_LT_D, C_NGE_D, C_LE_D, C_NGT_D};

constexpr OpcodeSelector w_table[64] = {RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, CVT_S_W, CVT_D_W, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED};

constexpr OpcodeSelector l_table[64] = {RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, CVT_S_L, CVT_D_L, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED};

constexpr OpcodeSelector cop1_table[32] = {MFC1, DMFC1, CFC1, RESERVED, MTC1, DMTC1, CTC1, RESERVED, SELECT_BC,
    RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, SELECT_S, SELECT_D, RESERVED, RESERVED,
    SELECT_W, SELECT_L, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED, RESERVED,
    RESERVED};

constexpr OpcodeSelector ops_table[64] = {SELECT_SPECIAL, SELECT_REGIMM, J, JAL, BEQ, BNE, BLEZ, BGTZ, ADDI, ADDIU,
    SLTI, SLTIU, ANDI, ORI, XORI, LUI, SELECT_COP0, SELECT_COP1, RESERVED, RESERVED, BEQL, BNEL, BLEZL, BGTZL, DADDI,
    DADDIU, LDL, LDR, RESERVED, RESERVED, RESERVED, RESERVED, LB, LH, LWL, LW, LBU, LHU, LWR, LWU, SB, SH, SWL, SW, SDL,
    SDR, SWR, CACHE, LL, LWC1, RESERVED, RESERVED, NI_IMMEDIATE, LDC1, RESERVED, LD, SC, SWC1, RESERVED, RESERVED,
    NI_IMMEDIATE, SDC1, RESERVED, SD};

enum class OperandFormat : uint8_t
{
    None,
    Immediate,
    Jump,
    Register,
    FloatMemory,
    Float,
    Cop0Read,
    CopRegister,
};

enum class ZeroRegister : uint8_t
{
    None,
    ImmediateRt,
    RegisterRt,
    RegisterRd,
    RegisterRdWithEmitter,
};

struct Instruction
{
    void (*handler)();
    OperandFormat format;
    ZeroRegister zero;
};

constexpr Instruction instructions[] = {
#define OP(opcode, handler, emitter, format, zero) {::handler, OperandFormat::format, ZeroRegister::zero},
#define BRANCH(opcode, handler, emitter, format, idle, idle_emitter, outside, outside_emitter)                         \
    {::handler, OperandFormat::format, ZeroRegister::None}, {}, {},
#include "InstructionTable.inc"
#undef BRANCH
#undef OP
};

static_assert(sizeof(instructions) / sizeof(*instructions) == static_cast<unsigned>(InstructionOpcode::Count));

void decode_operands(precomp_instr &instruction, uint32_t word, OperandFormat format)
{
    const auto rs = (word >> 21) & 0x1f;
    const auto rt = (word >> 16) & 0x1f;
    const auto rd = (word >> 11) & 0x1f;
    const auto sa = (word >> 6) & 0x1f;

    switch (format)
    {
    case OperandFormat::Immediate:
        instruction.f.i.rs = g_r4300.reg + rs;
        instruction.f.i.rt = g_r4300.reg + rt;
        instruction.f.i.immediate = static_cast<int16_t>(word);
        break;
    case OperandFormat::Jump:
        instruction.f.j.inst_index = word & 0x3ffffff;
        break;
    case OperandFormat::Cop0Read:
    case OperandFormat::CopRegister:
    case OperandFormat::Register:
        instruction.f.r.rs = g_r4300.reg + rs;
        instruction.f.r.rt = g_r4300.reg + rt;
        instruction.f.r.rd =
            format == OperandFormat::Cop0Read ? reinterpret_cast<int64_t *>(g_r4300.reg_cop0 + rd) : g_r4300.reg + rd;
        instruction.f.r.sa = sa;
        if (format != OperandFormat::Register) instruction.f.r.nrd = rd;
        break;
    case OperandFormat::FloatMemory:
        instruction.f.lf.base = rs;
        instruction.f.lf.ft = rt;
        instruction.f.lf.offset = static_cast<int16_t>(word);
        break;
    case OperandFormat::Float:
        instruction.f.cf.ft = rt;
        instruction.f.cf.fs = rd;
        instruction.f.cf.fd = sa;
        break;
    case OperandFormat::None:
        break;
    }
}
} // namespace

InstructionOpcode identify_opcode(uint32_t word)
{
    auto opcode = ops_table[word >> 26];
    switch (opcode)
    {
    case SELECT_SPECIAL:
        opcode = special_table[word & 0x3f];
        break;
    case SELECT_REGIMM:
        opcode = regimm_table[(word >> 16) & 0x1f];
        break;
    case SELECT_COP0:
        opcode = cop0_table[(word >> 21) & 0x1f];
        if (opcode == SELECT_TLB) opcode = tlb_table[word & 0x3f];
        break;
    case SELECT_COP1:
        opcode = cop1_table[(word >> 21) & 0x1f];
        switch (opcode)
        {
        case SELECT_BC:
            opcode = bc_table[(word >> 16) & 3];
            break;
        case SELECT_S:
            opcode = s_table[word & 0x3f];
            break;
        case SELECT_D:
            opcode = d_table[word & 0x3f];
            break;
        case SELECT_W:
            opcode = w_table[word & 0x3f];
            break;
        case SELECT_L:
            opcode = l_table[word & 0x3f];
            break;
        default:
            break;
        }
        break;
    default:
        break;
    }
    return static_cast<InstructionOpcode>(opcode);
}

InstructionOpcode decode_instruction(precomp_instr &instruction, uint32_t word)
{
    const auto opcode = identify_opcode(word);
    const auto &description = instructions[static_cast<unsigned>(opcode)];
    decode_operands(instruction, word, description.format);
    instruction.ops = description.handler;

    switch (description.zero)
    {
    case ZeroRegister::ImmediateRt:
        if (instruction.f.i.rt != g_r4300.reg) return opcode;
        break;
    case ZeroRegister::RegisterRt:
        if (instruction.f.r.rt != g_r4300.reg) return opcode;
        break;
    case ZeroRegister::RegisterRd:
        if (instruction.f.r.rd != g_r4300.reg) return opcode;
        break;
    case ZeroRegister::RegisterRdWithEmitter:
        if (instruction.f.r.rd != g_r4300.reg) return opcode;
        // These two legacy emitters run after emitting the zero-register NOP.
        instruction.ops = ::NOP;
        return opcode == InstructionOpcode::SUB ? InstructionOpcode::SUB_ZERO : InstructionOpcode::NOR_ZERO;
    case ZeroRegister::None:
        return opcode;
    }

    instruction.ops = ::NOP;
    return InstructionOpcode::NOP;
}
