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
struct RecompState
{
    // Points into the instructions of the current fragment.
    R4300::precomp_instr *dst{};
    R4300::precomp_block *dst_block{};
    uint32_t src{};
};

extern RecompState g_recomp;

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
void emit_instruction(R4300::InstructionOpcode opcode);
/** Emits an instruction of the current fragment, using the registers that have been planned for it. */
void emit_planned_instruction(int32_t index);
void free_blocks();
void protect_rdram_page(uint32_t guest_addr);
void invalidate_rdram_page(uint32_t guest_addr);
void unprotect_all_rdram();

/** Starts emitting the code of a fragment into an empty buffer. */
void init_assembler();

/** Runs the current instruction with a handler of the interpreter. Branches don't return to the emitted code. */
void emit_interpreter_call(uintptr_t handler, int32_t jump);

/** Makes the helper that has been called by the emitted code return into a block. */
void resume_at(R4300::precomp_block &block, uint32_t index);

// Called by the emitted code.
/** Runs the instruction at PC from memory. */
void interpret_at_pc();
/** Runs the instructions of the current run until it ends or something jumps out of it. */
void interpret_run();
/** Runs a single instruction of the current run, whose compiled code can't be entered with the current registers. */
void interpret_mismatch();
void run_interpreter_call();
void run_interpreted_branch();
void enter_not_compiled();
void enter_next_block();
/** Continues at PC after a jump inside of runtime.block that has no code to go to. */
void leave_fragment();

void compile_delay_slot();
/** Gets the instruction in the delay slot of the current instruction. */
R4300::InstructionOpcode delay_slot_opcode();

void emit_bnel();
void emit_blezl();
void emit_lw();
void emit_lbu();
void emit_lhu();
void emit_sb();
void emit_sh();
void emit_sw();
void emit_cache();
void emit_lwc1();
void emit_ld();
void emit_sd();
void emit_beq();
void emit_bne();
void emit_blez();
void emit_addi();
void emit_addiu();
void emit_slti();
void emit_sltiu();
void emit_andi();
void emit_ori();
void emit_xori();
void emit_lui();
void emit_beql();
void emit_j();
void emit_jal();
void emit_slt();
void emit_sltu();
void emit_dsll32();
void emit_dsra32();
void emit_bgez();
void emit_bgezl();
void emit_bgezal();
void emit_mfc0();
void emit_dmfc0();
void emit_mtc0();
void emit_dmtc0();
void emit_mult();
void emit_multu();
void emit_mflo();
void emit_mtlo();
void emit_div();
void emit_dmultu();
void emit_dmult();
void emit_ddiv();
void emit_ddivu();
void emit_add();
void emit_addu();
void emit_subu();
void emit_and();
void emit_or();
void emit_xor();
void emit_reserved();
void emit_nop();
void emit_sll();
void emit_srl();
void emit_sra();
void emit_sllv();
void emit_srlv();
void emit_jr();
void emit_ni();
void emit_mfhi();
void emit_mthi();
void emit_bltz();
void emit_srav();
void emit_bgtz();
void emit_lb();
void emit_swc1();
void emit_ldc1();
void emit_bc1t();
void emit_bc1tl();
void emit_bc1fl();
void emit_bgezal_idle();
void emit_j_idle();
void emit_beq_idle();
void emit_lh();
void emit_bc1f();
void emit_nor();
void emit_sub();
void emit_blez_idle();
void emit_divu();
void emit_bltzl();
void emit_sdc1();
void emit_jalr();
void emit_fin_block();
void emit_daddiu();
void emit_bgtzl();
void emit_dsrav();
void emit_dsllv();
void emit_dsrlv();
void emit_dsra();
void emit_dsll();
void emit_jal_idle();
void emit_jal_out();
void emit_debug();
void emit_beq_out();
void emit_syscall();
void emit_sync();
void emit_dadd();
void emit_daddu();
void emit_dsub();
void emit_dsubu();
void emit_dsrl();
void emit_dsrl32();
void emit_bltz_idle();
void emit_bltz_out();
void emit_bgez_idle();
void emit_bgez_out();
void emit_bltzl_idle();
void emit_bltzl_out();
void emit_bgezl_idle();
void emit_bgezl_out();
void emit_bltzal_idle();
void emit_bltzal_out();
void emit_bltzal();
void emit_bgezal_out();
void emit_bltzall_idle();
void emit_bltzall_out();
void emit_bltzall();
void emit_bgezall_idle();
void emit_bgezall_out();
void emit_bgezall();
void emit_bc1f_idle();
void emit_bc1f_out();
void emit_bc1t_idle();
void emit_bc1t_out();
void emit_bc1fl_idle();
void emit_bc1fl_out();
void emit_bc1tl_idle();
void emit_bc1tl_out();
void emit_j_out();
void emit_bne_idle();
void emit_bne_out();
void emit_blez_out();
void emit_bgtz_idle();
void emit_bgtz_out();
void emit_beql_idle();
void emit_beql_out();
void emit_bnel_idle();
void emit_bnel_out();
void emit_blezl_idle();
void emit_blezl_out();
void emit_bgtzl_idle();
void emit_bgtzl_out();
void emit_daddi();
void emit_lwu();
void emit_lwl();
void emit_lwr();
void emit_swl();
void emit_swr();
void emit_link_subblock(uint32_t next_addr);
void emit_delay_slot();
void emit_check_interrupt_reg();
void emit_branch_test();
void emit_branch_test_out();
void emit_branch_test_idle();
void emit_likely_branch_test();
void emit_likely_branch_test_out();
void emit_check_cop1_unusable();

void emit_mfc1();
void emit_dmfc1();
void emit_cfc1();
void emit_mtc1();
void emit_dmtc1();
void emit_ctc1();

void emit_add_s();
void emit_sub_s();
void emit_mul_s();
void emit_div_s();
void emit_sqrt_s();
void emit_abs_s();
void emit_mov_s();
void emit_neg_s();
void emit_round_l_s();
void emit_trunc_l_s();
void emit_ceil_l_s();
void emit_floor_l_s();
void emit_round_w_s();
void emit_trunc_w_s();
void emit_ceil_w_s();
void emit_floor_w_s();
void emit_cvt_d_s();
void emit_cvt_w_s();
void emit_cvt_l_s();
void emit_c_f_s();
void emit_c_un_s();
void emit_c_eq_s();
void emit_c_ueq_s();
void emit_c_olt_s();
void emit_c_ult_s();
void emit_c_ole_s();
void emit_c_ule_s();
void emit_c_sf_s();
void emit_c_ngle_s();
void emit_c_seq_s();
void emit_c_ngl_s();
void emit_c_lt_s();
void emit_c_nge_s();
void emit_c_le_s();
void emit_c_ngt_s();

void emit_add_d();
void emit_sub_d();
void emit_mul_d();
void emit_div_d();
void emit_sqrt_d();
void emit_abs_d();
void emit_mov_d();
void emit_neg_d();
void emit_round_l_d();
void emit_trunc_l_d();
void emit_ceil_l_d();
void emit_floor_l_d();
void emit_round_w_d();
void emit_trunc_w_d();
void emit_ceil_w_d();
void emit_floor_w_d();
void emit_cvt_s_d();
void emit_cvt_w_d();
void emit_cvt_l_d();
void emit_c_f_d();
void emit_c_un_d();
void emit_c_eq_d();
void emit_c_ueq_d();
void emit_c_olt_d();
void emit_c_ult_d();
void emit_c_ole_d();
void emit_c_ule_d();
void emit_c_sf_d();
void emit_c_ngle_d();
void emit_c_seq_d();
void emit_c_ngl_d();
void emit_c_lt_d();
void emit_c_nge_d();
void emit_c_le_d();
void emit_c_ngt_d();

void emit_cvt_s_w();
void emit_cvt_d_w();

void emit_cvt_s_l();
void emit_cvt_d_l();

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
bool can_compile_jump();
/** Stores in `branch_result_reg` whether a branch is taken. */
void emit_branch_condition(LocalBranchKind kind);
void emit_local_branch(LocalBranchKind kind, bool likely);
void emit_branchlink();
} // namespace Core::Dynarec
