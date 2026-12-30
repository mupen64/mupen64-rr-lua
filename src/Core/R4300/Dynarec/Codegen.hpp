/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/InstructionDecode.hpp>
#include <R4300/Precomp.hpp>

namespace Core::Dynarec
{
struct RecompState
{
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
#if defined(_M_IX86) || defined(__i386__)
        int32_t branch_taken{};
#endif
    } runtime;
};

extern DynarecState g_state;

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

void init_block_code(R4300::precomp_block &block, int32_t length, bool new_block);
void begin_block(R4300::precomp_block &block, int32_t start, int32_t end, const int32_t *source);
void begin_instruction(R4300::precomp_instr &instruction, uint32_t word);
void begin_delay_slot_instruction();
void emit_instruction(R4300::InstructionOpcode opcode);
void emit_block_end(R4300::precomp_instr &instruction);
#if defined(_M_X64) || defined(__x86_64__)
/** Emits the copy of a delay slot that runs when it is entered on its own, and continues after it. */
void emit_standalone_delay_slot(R4300::precomp_instr &instruction, uint32_t word, R4300::InstructionOpcode opcode);
#endif
void finish_block(R4300::precomp_block &block, uint32_t addr, int32_t start, int32_t end, int32_t guest_slots);
void flush_registers();
void free_blocks();
void protect_rdram_page(uint32_t guest_addr);
void invalidate_rdram_page(uint32_t guest_addr);
#if defined(_M_X64) || defined(__x86_64__)
/** Makes the jumps inside of an outdated block look up their targets again, instead of staying in the block. */
void redirect_local_jumps(R4300::precomp_block &block);
#endif
void unprotect_all_rdram();

void finalize_code(R4300::precomp_instr *dest, int32_t start, int32_t end, R4300::precomp_block *block);
void init_assembler(void *block_jumps_table, int32_t block_jumps_number);
void finish_assembler(void **block_jumps_table, int32_t *block_jumps_number);

void emit_interpreter_call(uintptr_t addr, int32_t jump);

void compile_delay_slot();
bool delay_slot_is_nop();
/** Gets the instruction in the delay slot of the current instruction. */
uint32_t delay_slot_word();
/**
 * Keeps the register cache alive for the instruction after the delay slot that was just compiled.
 * Returns false if that isn't possible, in which case the registers have to be freed.
 */
bool keep_registers_after_delay_slot();

void emit_update_system(int32_t type);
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
#if defined(_M_X64) || defined(__x86_64__)
int32_t emit_not_compiled_stubs(R4300::precomp_instr *first, int32_t count);
#else
void emit_not_compiled();
#endif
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
void emit_link_subblock();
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

bool can_compile_jump();
void emit_beq_test();
void emit_local_branch(LocalBranchKind kind, bool likely);
void emit_bne_test();
void emit_blez_test();
void emit_bgtz_test();
void emit_bltz_test();
void emit_bgez_test();
void emit_bc1f_test();
void emit_bc1t_test();
void emit_branchlink();
} // namespace Core::Dynarec
