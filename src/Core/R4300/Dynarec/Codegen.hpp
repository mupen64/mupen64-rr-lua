/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Precomp.hpp>

struct RecompState
{
    precomp_instr *dst{};
    precomp_block *dst_block{};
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

extern DynarecState g_dynarec;

enum class InstructionOpcode : uint16_t;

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

void dynarec_init_block_code(precomp_block &block, int32_t length, bool new_block);
void dynarec_begin_block(precomp_block &block, int32_t start, const int32_t *source);
void dynarec_begin_instruction(precomp_instr &instruction, uint32_t word);
void dynarec_begin_delay_slot_instruction();
void dynarec_emit_instruction(InstructionOpcode opcode);
void dynarec_emit_block_end(precomp_instr &instruction);
void dynarec_finish_block(precomp_block &block, uint32_t addr, int32_t start, int32_t end, int32_t guest_slots);
void dynarec_flush_registers();
void dynarec_free_blocks();
void dynarec_protect_rdram_page(uint32_t guest_addr);
void dynarec_invalidate_rdram_page(uint32_t guest_addr);
void dynarec_unprotect_all_rdram();

void dynarec_finalize_code(precomp_instr *dest, int32_t start, int32_t end, precomp_block *block);
void dynarec_init_assembler(void *block_jumps_table, int32_t block_jumps_number);
void dynarec_finish_assembler(void **block_jumps_table, int32_t *block_jumps_number);

void dynarec_emit_interpreter_call(uintptr_t addr, int32_t jump);

void dynarec_compile_delay_slot();
bool dynarec_delay_slot_is_nop();

void dynarec_emit_update_system(int32_t type);
void dynarec_emit_bnel();
void dynarec_emit_blezl();
void dynarec_emit_lw();
void dynarec_emit_lbu();
void dynarec_emit_lhu();
void dynarec_emit_sb();
void dynarec_emit_sh();
void dynarec_emit_sw();
void dynarec_emit_cache();
void dynarec_emit_lwc1();
void dynarec_emit_ld();
void dynarec_emit_sd();
void dynarec_emit_beq();
void dynarec_emit_bne();
void dynarec_emit_blez();
void dynarec_emit_addi();
void dynarec_emit_addiu();
void dynarec_emit_slti();
void dynarec_emit_sltiu();
void dynarec_emit_andi();
void dynarec_emit_ori();
void dynarec_emit_xori();
void dynarec_emit_lui();
void dynarec_emit_beql();
void dynarec_emit_j();
void dynarec_emit_jal();
void dynarec_emit_slt();
void dynarec_emit_sltu();
void dynarec_emit_dsll32();
void dynarec_emit_dsra32();
void dynarec_emit_bgez();
void dynarec_emit_bgezl();
void dynarec_emit_bgezal();
void dynarec_emit_mfc0();
void dynarec_emit_dmfc0();
void dynarec_emit_mtc0();
void dynarec_emit_dmtc0();
void dynarec_emit_mult();
void dynarec_emit_multu();
void dynarec_emit_mflo();
void dynarec_emit_mtlo();
void dynarec_emit_div();
void dynarec_emit_dmultu();
void dynarec_emit_add();
void dynarec_emit_addu();
void dynarec_emit_subu();
void dynarec_emit_and();
void dynarec_emit_or();
void dynarec_emit_xor();
void dynarec_emit_reserved();
void dynarec_emit_nop();
void dynarec_emit_sll();
void dynarec_emit_srl();
void dynarec_emit_sra();
void dynarec_emit_sllv();
void dynarec_emit_srlv();
void dynarec_emit_jr();
void dynarec_emit_ni();
void dynarec_emit_mfhi();
void dynarec_emit_mthi();
void dynarec_emit_bltz();
void dynarec_emit_srav();
void dynarec_emit_bgtz();
void dynarec_emit_lb();
void dynarec_emit_swc1();
void dynarec_emit_ldc1();
void dynarec_emit_bc1t();
void dynarec_emit_bc1tl();
void dynarec_emit_bc1fl();
void dynarec_emit_bgezal_idle();
void dynarec_emit_j_idle();
void dynarec_emit_beq_idle();
void dynarec_emit_lh();
void dynarec_emit_bc1f();
void dynarec_emit_nor();
void dynarec_emit_sub();
void dynarec_emit_blez_idle();
void dynarec_emit_divu();
void dynarec_emit_bltzl();
void dynarec_emit_sdc1();
void dynarec_emit_jalr();
void dynarec_emit_fin_block();
void dynarec_emit_daddiu();
void dynarec_emit_bgtzl();
void dynarec_emit_dsrav();
void dynarec_emit_dsllv();
void dynarec_emit_dsrlv();
void dynarec_emit_dsra();
void dynarec_emit_dsll();
#if defined(_M_X64) || defined(__x86_64__)
int32_t dynarec_emit_not_compiled_stubs(precomp_instr *first, int32_t count);
#else
void dynarec_emit_not_compiled();
#endif
void dynarec_emit_jal_idle();
void dynarec_emit_jal_out();
void dynarec_emit_debug();
void dynarec_emit_beq_out();
void dynarec_emit_syscall();
void dynarec_emit_sync();
void dynarec_emit_dadd();
void dynarec_emit_daddu();
void dynarec_emit_dsub();
void dynarec_emit_dsubu();
void dynarec_emit_dsrl();
void dynarec_emit_dsrl32();
void dynarec_emit_bltz_idle();
void dynarec_emit_bltz_out();
void dynarec_emit_bgez_idle();
void dynarec_emit_bgez_out();
void dynarec_emit_bltzl_idle();
void dynarec_emit_bltzl_out();
void dynarec_emit_bgezl_idle();
void dynarec_emit_bgezl_out();
void dynarec_emit_bltzal_idle();
void dynarec_emit_bltzal_out();
void dynarec_emit_bltzal();
void dynarec_emit_bgezal_out();
void dynarec_emit_bltzall_idle();
void dynarec_emit_bltzall_out();
void dynarec_emit_bltzall();
void dynarec_emit_bgezall_idle();
void dynarec_emit_bgezall_out();
void dynarec_emit_bgezall();
void dynarec_emit_bc1f_idle();
void dynarec_emit_bc1f_out();
void dynarec_emit_bc1t_idle();
void dynarec_emit_bc1t_out();
void dynarec_emit_bc1fl_idle();
void dynarec_emit_bc1fl_out();
void dynarec_emit_bc1tl_idle();
void dynarec_emit_bc1tl_out();
void dynarec_emit_j_out();
void dynarec_emit_bne_idle();
void dynarec_emit_bne_out();
void dynarec_emit_blez_out();
void dynarec_emit_bgtz_idle();
void dynarec_emit_bgtz_out();
void dynarec_emit_beql_idle();
void dynarec_emit_beql_out();
void dynarec_emit_bnel_idle();
void dynarec_emit_bnel_out();
void dynarec_emit_blezl_idle();
void dynarec_emit_blezl_out();
void dynarec_emit_bgtzl_idle();
void dynarec_emit_bgtzl_out();
void dynarec_emit_daddi();
void dynarec_emit_lwu();
void dynarec_emit_link_subblock();
void dynarec_emit_delay_slot();
void dynarec_emit_check_interrupt_reg();
void dynarec_emit_branch_test();
void dynarec_emit_branch_test_out();
void dynarec_emit_branch_test_idle();
void dynarec_emit_likely_branch_test();
void dynarec_emit_likely_branch_test_out();
void dynarec_emit_check_cop1_unusable();

void dynarec_emit_mfc1();
void dynarec_emit_dmfc1();
void dynarec_emit_cfc1();
void dynarec_emit_mtc1();
void dynarec_emit_dmtc1();
void dynarec_emit_ctc1();

void dynarec_emit_add_s();
void dynarec_emit_sub_s();
void dynarec_emit_mul_s();
void dynarec_emit_div_s();
void dynarec_emit_sqrt_s();
void dynarec_emit_abs_s();
void dynarec_emit_mov_s();
void dynarec_emit_neg_s();
void dynarec_emit_round_l_s();
void dynarec_emit_trunc_l_s();
void dynarec_emit_ceil_l_s();
void dynarec_emit_floor_l_s();
void dynarec_emit_round_w_s();
void dynarec_emit_trunc_w_s();
void dynarec_emit_ceil_w_s();
void dynarec_emit_floor_w_s();
void dynarec_emit_cvt_d_s();
void dynarec_emit_cvt_w_s();
void dynarec_emit_cvt_l_s();
void dynarec_emit_c_f_s();
void dynarec_emit_c_un_s();
void dynarec_emit_c_eq_s();
void dynarec_emit_c_ueq_s();
void dynarec_emit_c_olt_s();
void dynarec_emit_c_ult_s();
void dynarec_emit_c_ole_s();
void dynarec_emit_c_ule_s();
void dynarec_emit_c_sf_s();
void dynarec_emit_c_ngle_s();
void dynarec_emit_c_seq_s();
void dynarec_emit_c_ngl_s();
void dynarec_emit_c_lt_s();
void dynarec_emit_c_nge_s();
void dynarec_emit_c_le_s();
void dynarec_emit_c_ngt_s();

void dynarec_emit_add_d();
void dynarec_emit_sub_d();
void dynarec_emit_mul_d();
void dynarec_emit_div_d();
void dynarec_emit_sqrt_d();
void dynarec_emit_abs_d();
void dynarec_emit_mov_d();
void dynarec_emit_neg_d();
void dynarec_emit_round_l_d();
void dynarec_emit_trunc_l_d();
void dynarec_emit_ceil_l_d();
void dynarec_emit_floor_l_d();
void dynarec_emit_round_w_d();
void dynarec_emit_trunc_w_d();
void dynarec_emit_ceil_w_d();
void dynarec_emit_floor_w_d();
void dynarec_emit_cvt_s_d();
void dynarec_emit_cvt_w_d();
void dynarec_emit_cvt_l_d();
void dynarec_emit_c_f_d();
void dynarec_emit_c_un_d();
void dynarec_emit_c_eq_d();
void dynarec_emit_c_ueq_d();
void dynarec_emit_c_olt_d();
void dynarec_emit_c_ult_d();
void dynarec_emit_c_ole_d();
void dynarec_emit_c_ule_d();
void dynarec_emit_c_sf_d();
void dynarec_emit_c_ngle_d();
void dynarec_emit_c_seq_d();
void dynarec_emit_c_ngl_d();
void dynarec_emit_c_lt_d();
void dynarec_emit_c_nge_d();
void dynarec_emit_c_le_d();
void dynarec_emit_c_ngt_d();

void dynarec_emit_cvt_s_w();
void dynarec_emit_cvt_d_w();

void dynarec_emit_cvt_s_l();
void dynarec_emit_cvt_d_l();

bool dynarec_can_compile_jump();
void dynarec_emit_beq_test();
void dynarec_emit_bne_test();
void dynarec_emit_blez_test();
void dynarec_emit_bgtz_test();
void dynarec_emit_bltz_test();
void dynarec_emit_bgez_test();
void dynarec_emit_bc1f_test();
void dynarec_emit_bc1t_test();
void dynarec_emit_branchlink();
