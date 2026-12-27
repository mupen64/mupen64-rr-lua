/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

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
