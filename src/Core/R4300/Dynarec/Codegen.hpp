/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/InstructionDecode.hpp>
#include <R4300/Precomp.hpp>

#include <array>
#include <cstdint>

namespace Core::Dynarec
{
/** Emits the code for an instruction of the current fragment. */
using Emitter = void (*)(const R4300::precomp_instr &instr);

struct DynarecState
{
    struct AssemblerState
    {
        int32_t code_length{};
        int32_t max_code_length{};
        unsigned char **inst_pointer{};
    } assembler;

    struct RuntimeState
    {
        uintptr_t *return_address{};

        // The only decoded instructions that exist while code runs. PC points to the current one, which just has its
        // address set unless it's being interpreted. The ones behind it are its delay slot and the instruction after
        // that, with some more in case there's another jump in the delay slot. The ones in front of it are only here
        // because handlers of branches look back at them.
        std::array<R4300::precomp_instr, 10> instructions{};

        struct
        {
            void (*handler)(){};
            uint32_t word{};
        } interpreter_call;

        // The run of instructions that's being interpreted.
        const unsigned char *run{};
        // The block that instructions are being interpreted for, until something jumps out of it.
        R4300::precomp_block *block{};
        // Compiled code has to let handlers access everything from here on, instead of using the TLB's lookup tables.
        uint32_t fixed_mapping_start{};
    } runtime;
};

/** Describes a run of instructions that compiled code can hand over to the interpreter. Lies next to that code. */
struct RunHeader
{
    R4300::precomp_block *block{};
    uint32_t start_addr{};
    uint32_t end_addr{};
    // Followed by the words that the code has been compiled from.
};

extern DynarecState g_state;

inline R4300::precomp_instr &current_instruction()
{
    return g_state.runtime.instructions[2];
}

class DynarecAssemblerScope
{
  public:
    explicit DynarecAssemblerScope(bool active);
    ~DynarecAssemblerScope();

    DynarecAssemblerScope(const DynarecAssemblerScope &) = delete;
    DynarecAssemblerScope &operator=(const DynarecAssemblerScope &) = delete;

  private:
    DynarecState::AssemblerState m_saved{};
    unsigned char *m_code{};
};

/**
 * Compiles the instructions of a block from index `start` to `end`.
 * If `ends_block` is set, they are followed by instructions that look up the next block.
 */
void compile_fragment(R4300::precomp_block &block, const int32_t *source, int32_t start, int32_t end, bool ends_block);
/**
 * Compiles the expired code of an instruction again, just like the first time. Returns false if the page isn't mapped,
 * which has raised an exception.
 */
bool restore_fragment(R4300::precomp_block &block, int32_t index);
void emit_instruction(const R4300::precomp_instr &instr, R4300::InstructionOpcode opcode);
/** Emits an instruction of the current fragment, using the registers that have been planned for it. */
void emit_planned_instruction(int32_t index);
void free_blocks();
void protect_rdram_page(uint32_t guest_addr);
void invalidate_rdram_page(uint32_t guest_addr);
void unprotect_all_rdram();

/** Starts emitting the code of a fragment into an empty buffer. */
void init_assembler();

/** Runs an instruction with a handler of the interpreter. Branches don't return to the emitted code. */
void emit_interpreter_call(const R4300::precomp_instr &instr, uintptr_t handler, int32_t jump);

/** Makes the helper that has been called by the emitted code return into a block. */
void resume_at(R4300::precomp_block &block, uint32_t index);

// Called by the emitted code.
/** Runs the instruction at PC from memory. */
void interpret_at_pc();
/** Runs the instructions of the current run until it ends or something jumps out of it. */
void interpret_run();
void run_interpreter_call();
void run_interpreted_branch();
void enter_not_compiled();
void enter_next_block();
/** Continues at PC after a jump inside of runtime.block that has no code to go to. */
void leave_fragment();

void compile_delay_slot(const R4300::precomp_instr &instr);
/** Gets the instruction in the delay slot of the current instruction. */
R4300::InstructionOpcode delay_slot_opcode(const R4300::precomp_instr &instr);

void emit_bnel(const R4300::precomp_instr &instr);
void emit_blezl(const R4300::precomp_instr &instr);
void emit_lw(const R4300::precomp_instr &instr);
void emit_lbu(const R4300::precomp_instr &instr);
void emit_lhu(const R4300::precomp_instr &instr);
void emit_sb(const R4300::precomp_instr &instr);
void emit_sh(const R4300::precomp_instr &instr);
void emit_sw(const R4300::precomp_instr &instr);
void emit_cache(const R4300::precomp_instr &instr);
void emit_lwc1(const R4300::precomp_instr &instr);
void emit_ld(const R4300::precomp_instr &instr);
void emit_sd(const R4300::precomp_instr &instr);
void emit_beq(const R4300::precomp_instr &instr);
void emit_bne(const R4300::precomp_instr &instr);
void emit_blez(const R4300::precomp_instr &instr);
void emit_addi(const R4300::precomp_instr &instr);
void emit_addiu(const R4300::precomp_instr &instr);
void emit_slti(const R4300::precomp_instr &instr);
void emit_sltiu(const R4300::precomp_instr &instr);
void emit_andi(const R4300::precomp_instr &instr);
void emit_ori(const R4300::precomp_instr &instr);
void emit_xori(const R4300::precomp_instr &instr);
void emit_lui(const R4300::precomp_instr &instr);
void emit_beql(const R4300::precomp_instr &instr);
void emit_j(const R4300::precomp_instr &instr);
void emit_jal(const R4300::precomp_instr &instr);
void emit_slt(const R4300::precomp_instr &instr);
void emit_sltu(const R4300::precomp_instr &instr);
void emit_dsll32(const R4300::precomp_instr &instr);
void emit_dsra32(const R4300::precomp_instr &instr);
void emit_bgez(const R4300::precomp_instr &instr);
void emit_bgezl(const R4300::precomp_instr &instr);
void emit_bgezal(const R4300::precomp_instr &instr);
void emit_mfc0(const R4300::precomp_instr &instr);
void emit_dmfc0(const R4300::precomp_instr &instr);
void emit_mtc0(const R4300::precomp_instr &instr);
void emit_dmtc0(const R4300::precomp_instr &instr);
void emit_mult(const R4300::precomp_instr &instr);
void emit_multu(const R4300::precomp_instr &instr);
void emit_mflo(const R4300::precomp_instr &instr);
void emit_mtlo(const R4300::precomp_instr &instr);
void emit_div(const R4300::precomp_instr &instr);
void emit_dmultu(const R4300::precomp_instr &instr);
void emit_dmult(const R4300::precomp_instr &instr);
void emit_ddiv(const R4300::precomp_instr &instr);
void emit_ddivu(const R4300::precomp_instr &instr);
void emit_add(const R4300::precomp_instr &instr);
void emit_addu(const R4300::precomp_instr &instr);
void emit_subu(const R4300::precomp_instr &instr);
void emit_and(const R4300::precomp_instr &instr);
void emit_or(const R4300::precomp_instr &instr);
void emit_xor(const R4300::precomp_instr &instr);
void emit_reserved(const R4300::precomp_instr &instr);
void emit_nop(const R4300::precomp_instr &instr);
void emit_sll(const R4300::precomp_instr &instr);
void emit_srl(const R4300::precomp_instr &instr);
void emit_sra(const R4300::precomp_instr &instr);
void emit_sllv(const R4300::precomp_instr &instr);
void emit_srlv(const R4300::precomp_instr &instr);
void emit_jr(const R4300::precomp_instr &instr);
void emit_ni(const R4300::precomp_instr &instr);
void emit_mfhi(const R4300::precomp_instr &instr);
void emit_mthi(const R4300::precomp_instr &instr);
void emit_bltz(const R4300::precomp_instr &instr);
void emit_srav(const R4300::precomp_instr &instr);
void emit_bgtz(const R4300::precomp_instr &instr);
void emit_lb(const R4300::precomp_instr &instr);
void emit_swc1(const R4300::precomp_instr &instr);
void emit_ldc1(const R4300::precomp_instr &instr);
void emit_bc1t(const R4300::precomp_instr &instr);
void emit_bc1tl(const R4300::precomp_instr &instr);
void emit_bc1fl(const R4300::precomp_instr &instr);
void emit_bgezal_idle(const R4300::precomp_instr &instr);
void emit_j_idle(const R4300::precomp_instr &instr);
void emit_beq_idle(const R4300::precomp_instr &instr);
void emit_lh(const R4300::precomp_instr &instr);
void emit_bc1f(const R4300::precomp_instr &instr);
void emit_nor(const R4300::precomp_instr &instr);
void emit_sub(const R4300::precomp_instr &instr);
void emit_blez_idle(const R4300::precomp_instr &instr);
void emit_divu(const R4300::precomp_instr &instr);
void emit_bltzl(const R4300::precomp_instr &instr);
void emit_sdc1(const R4300::precomp_instr &instr);
void emit_jalr(const R4300::precomp_instr &instr);
void emit_fin_block(const R4300::precomp_instr &instr);
void emit_daddiu(const R4300::precomp_instr &instr);
void emit_bgtzl(const R4300::precomp_instr &instr);
void emit_dsrav(const R4300::precomp_instr &instr);
void emit_dsllv(const R4300::precomp_instr &instr);
void emit_dsrlv(const R4300::precomp_instr &instr);
void emit_dsra(const R4300::precomp_instr &instr);
void emit_dsll(const R4300::precomp_instr &instr);
void emit_jal_idle(const R4300::precomp_instr &instr);
void emit_jal_out(const R4300::precomp_instr &instr);
void emit_debug(const R4300::precomp_instr &instr);
void emit_beq_out(const R4300::precomp_instr &instr);
void emit_syscall(const R4300::precomp_instr &instr);
void emit_sync(const R4300::precomp_instr &instr);
void emit_dadd(const R4300::precomp_instr &instr);
void emit_daddu(const R4300::precomp_instr &instr);
void emit_dsub(const R4300::precomp_instr &instr);
void emit_dsubu(const R4300::precomp_instr &instr);
void emit_dsrl(const R4300::precomp_instr &instr);
void emit_dsrl32(const R4300::precomp_instr &instr);
void emit_bltz_idle(const R4300::precomp_instr &instr);
void emit_bltz_out(const R4300::precomp_instr &instr);
void emit_bgez_idle(const R4300::precomp_instr &instr);
void emit_bgez_out(const R4300::precomp_instr &instr);
void emit_bltzl_idle(const R4300::precomp_instr &instr);
void emit_bltzl_out(const R4300::precomp_instr &instr);
void emit_bgezl_idle(const R4300::precomp_instr &instr);
void emit_bgezl_out(const R4300::precomp_instr &instr);
void emit_bltzal_idle(const R4300::precomp_instr &instr);
void emit_bltzal_out(const R4300::precomp_instr &instr);
void emit_bltzal(const R4300::precomp_instr &instr);
void emit_bgezal_out(const R4300::precomp_instr &instr);
void emit_bltzall_idle(const R4300::precomp_instr &instr);
void emit_bltzall_out(const R4300::precomp_instr &instr);
void emit_bltzall(const R4300::precomp_instr &instr);
void emit_bgezall_idle(const R4300::precomp_instr &instr);
void emit_bgezall_out(const R4300::precomp_instr &instr);
void emit_bgezall(const R4300::precomp_instr &instr);
void emit_bc1f_idle(const R4300::precomp_instr &instr);
void emit_bc1f_out(const R4300::precomp_instr &instr);
void emit_bc1t_idle(const R4300::precomp_instr &instr);
void emit_bc1t_out(const R4300::precomp_instr &instr);
void emit_bc1fl_idle(const R4300::precomp_instr &instr);
void emit_bc1fl_out(const R4300::precomp_instr &instr);
void emit_bc1tl_idle(const R4300::precomp_instr &instr);
void emit_bc1tl_out(const R4300::precomp_instr &instr);
void emit_j_out(const R4300::precomp_instr &instr);
void emit_bne_idle(const R4300::precomp_instr &instr);
void emit_bne_out(const R4300::precomp_instr &instr);
void emit_blez_out(const R4300::precomp_instr &instr);
void emit_bgtz_idle(const R4300::precomp_instr &instr);
void emit_bgtz_out(const R4300::precomp_instr &instr);
void emit_beql_idle(const R4300::precomp_instr &instr);
void emit_beql_out(const R4300::precomp_instr &instr);
void emit_bnel_idle(const R4300::precomp_instr &instr);
void emit_bnel_out(const R4300::precomp_instr &instr);
void emit_blezl_idle(const R4300::precomp_instr &instr);
void emit_blezl_out(const R4300::precomp_instr &instr);
void emit_bgtzl_idle(const R4300::precomp_instr &instr);
void emit_bgtzl_out(const R4300::precomp_instr &instr);
void emit_daddi(const R4300::precomp_instr &instr);
void emit_lwu(const R4300::precomp_instr &instr);
void emit_lwl(const R4300::precomp_instr &instr);
void emit_lwr(const R4300::precomp_instr &instr);
void emit_swl(const R4300::precomp_instr &instr);
void emit_swr(const R4300::precomp_instr &instr);
void emit_link_subblock(uint32_t next_addr);
void emit_delay_slot(const R4300::precomp_instr &instr);
void emit_check_interrupt_reg();
void emit_branch_test(const R4300::precomp_instr &instr);
void emit_branch_test_out(const R4300::precomp_instr &instr);
void emit_branch_test_idle(const R4300::precomp_instr &instr);
void emit_likely_branch_test(const R4300::precomp_instr &instr);
void emit_likely_branch_test_out(const R4300::precomp_instr &instr);
void emit_check_cop1_unusable(const R4300::precomp_instr &instr);

void emit_mfc1(const R4300::precomp_instr &instr);
void emit_dmfc1(const R4300::precomp_instr &instr);
void emit_cfc1(const R4300::precomp_instr &instr);
void emit_mtc1(const R4300::precomp_instr &instr);
void emit_dmtc1(const R4300::precomp_instr &instr);
void emit_ctc1(const R4300::precomp_instr &instr);

void emit_add_s(const R4300::precomp_instr &instr);
void emit_sub_s(const R4300::precomp_instr &instr);
void emit_mul_s(const R4300::precomp_instr &instr);
void emit_div_s(const R4300::precomp_instr &instr);
void emit_sqrt_s(const R4300::precomp_instr &instr);
void emit_abs_s(const R4300::precomp_instr &instr);
void emit_mov_s(const R4300::precomp_instr &instr);
void emit_neg_s(const R4300::precomp_instr &instr);
void emit_round_l_s(const R4300::precomp_instr &instr);
void emit_trunc_l_s(const R4300::precomp_instr &instr);
void emit_ceil_l_s(const R4300::precomp_instr &instr);
void emit_floor_l_s(const R4300::precomp_instr &instr);
void emit_round_w_s(const R4300::precomp_instr &instr);
void emit_trunc_w_s(const R4300::precomp_instr &instr);
void emit_ceil_w_s(const R4300::precomp_instr &instr);
void emit_floor_w_s(const R4300::precomp_instr &instr);
void emit_cvt_d_s(const R4300::precomp_instr &instr);
void emit_cvt_w_s(const R4300::precomp_instr &instr);
void emit_cvt_l_s(const R4300::precomp_instr &instr);
void emit_c_f_s(const R4300::precomp_instr &instr);
void emit_c_un_s(const R4300::precomp_instr &instr);
void emit_c_eq_s(const R4300::precomp_instr &instr);
void emit_c_ueq_s(const R4300::precomp_instr &instr);
void emit_c_olt_s(const R4300::precomp_instr &instr);
void emit_c_ult_s(const R4300::precomp_instr &instr);
void emit_c_ole_s(const R4300::precomp_instr &instr);
void emit_c_ule_s(const R4300::precomp_instr &instr);
void emit_c_sf_s(const R4300::precomp_instr &instr);
void emit_c_ngle_s(const R4300::precomp_instr &instr);
void emit_c_seq_s(const R4300::precomp_instr &instr);
void emit_c_ngl_s(const R4300::precomp_instr &instr);
void emit_c_lt_s(const R4300::precomp_instr &instr);
void emit_c_nge_s(const R4300::precomp_instr &instr);
void emit_c_le_s(const R4300::precomp_instr &instr);
void emit_c_ngt_s(const R4300::precomp_instr &instr);

void emit_add_d(const R4300::precomp_instr &instr);
void emit_sub_d(const R4300::precomp_instr &instr);
void emit_mul_d(const R4300::precomp_instr &instr);
void emit_div_d(const R4300::precomp_instr &instr);
void emit_sqrt_d(const R4300::precomp_instr &instr);
void emit_abs_d(const R4300::precomp_instr &instr);
void emit_mov_d(const R4300::precomp_instr &instr);
void emit_neg_d(const R4300::precomp_instr &instr);
void emit_round_l_d(const R4300::precomp_instr &instr);
void emit_trunc_l_d(const R4300::precomp_instr &instr);
void emit_ceil_l_d(const R4300::precomp_instr &instr);
void emit_floor_l_d(const R4300::precomp_instr &instr);
void emit_round_w_d(const R4300::precomp_instr &instr);
void emit_trunc_w_d(const R4300::precomp_instr &instr);
void emit_ceil_w_d(const R4300::precomp_instr &instr);
void emit_floor_w_d(const R4300::precomp_instr &instr);
void emit_cvt_s_d(const R4300::precomp_instr &instr);
void emit_cvt_w_d(const R4300::precomp_instr &instr);
void emit_cvt_l_d(const R4300::precomp_instr &instr);
void emit_c_f_d(const R4300::precomp_instr &instr);
void emit_c_un_d(const R4300::precomp_instr &instr);
void emit_c_eq_d(const R4300::precomp_instr &instr);
void emit_c_ueq_d(const R4300::precomp_instr &instr);
void emit_c_olt_d(const R4300::precomp_instr &instr);
void emit_c_ult_d(const R4300::precomp_instr &instr);
void emit_c_ole_d(const R4300::precomp_instr &instr);
void emit_c_ule_d(const R4300::precomp_instr &instr);
void emit_c_sf_d(const R4300::precomp_instr &instr);
void emit_c_ngle_d(const R4300::precomp_instr &instr);
void emit_c_seq_d(const R4300::precomp_instr &instr);
void emit_c_ngl_d(const R4300::precomp_instr &instr);
void emit_c_lt_d(const R4300::precomp_instr &instr);
void emit_c_nge_d(const R4300::precomp_instr &instr);
void emit_c_le_d(const R4300::precomp_instr &instr);
void emit_c_ngt_d(const R4300::precomp_instr &instr);

void emit_cvt_s_w(const R4300::precomp_instr &instr);
void emit_cvt_d_w(const R4300::precomp_instr &instr);

void emit_cvt_s_l(const R4300::precomp_instr &instr);
void emit_cvt_d_l(const R4300::precomp_instr &instr);

enum class LocalBranchKind : uint8_t
{
    Eq,
    Ne,
    LtZero,
    GeZero,
    LeZero,
    GtZero,
    Bc1f,
    Bc1t,
};

/** Returns whether the jump at an address can be compiled along with its delay slot. */
bool can_compile_jump(const R4300::precomp_block &block, uint32_t addr);
bool can_compile_jump(const R4300::precomp_instr &instr);
/** Stores in `branch_result_reg` whether a branch is taken. */
void emit_branch_condition(const R4300::precomp_instr &instr, LocalBranchKind kind);
void emit_local_branch(const R4300::precomp_instr &instr, LocalBranchKind kind, bool likely);
void emit_branchlink(const R4300::precomp_instr &instr);
} // namespace Core::Dynarec
