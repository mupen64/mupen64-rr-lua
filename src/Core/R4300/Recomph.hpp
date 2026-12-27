/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Recomp.hpp"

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

void passe2(precomp_instr *dest, int32_t start, int32_t end, precomp_block *block);
void init_assembler(void *block_jumps_table, int32_t block_jumps_number);
void free_assembler(void **block_jumps_table, int32_t *block_jumps_number);
void patch_local_je(int32_t disp_pos, precomp_instr *delay_slot = nullptr);

void gencallinterp(uintptr_t addr, int32_t jump);

// Runtime helper: self-modifying-code invalidation check called from store codegen.
void dyna_mem_invalidate();

void genupdate_system(int32_t type);
void genbnel();
void genblezl();
void genlw();
void genlbu();
void genlhu();
void gensb();
void gensh();
void gensw();
void gencache();
void genlwc1();
void genld();
void gensd();
void genbeq();
void genbne();
void genblez();
void genaddi();
void genaddiu();
void genslti();
void gensltiu();
void genandi();
void genori();
void genxori();
void genlui();
void genbeql();
void genj();
void genjal();
void genslt();
void gensltu();
void gendsll32();
void gendsra32();
void genbgez();
void genbgezl();
void genbgezal();
void gentlbwi();
void generet();
void genmfc0();
void genmult();
void genmultu();
void genmflo();
void genmtlo();
void gendiv();
void gendmultu();
void genddivu();
void genadd();
void genaddu();
void gensubu();
void genand();
void genor();
void genxor();
void genreserved();
void gennop();
void gensll();
void gensrl();
void gensra();
void gensllv();
void gensrlv();
void genjr();
void genni();
void genmfhi();
void genmthi();
void genmtc0();
void genbltz();
void genlwl();
void genswl();
void gentlbp();
void gentlbr();
void genswr();
void genlwr();
void gensrav();
void genbgtz();
void genlb();
void genswc1();
void genldc1();
void genbc1t();
void genbc1tl();
void genbc1fl();
void genbgezal_idle();
void genj_idle();
void genbeq_idle();
void genlh();
void genbc1f();
void gennor();
void gensub();
void genblez_idle();
void gendivu();
void genbltzl();
void gensdc1();
void genjalr();
void genfin_block();
void genddiv();
void gendaddiu();
void genbgtzl();
void gendsrav();
void gendsllv();
void gendsrlv();
void gendsra();
void gendmult();
void gendsll();
void gensc();
#if defined(_M_X64) || defined(__x86_64__)
int32_t gen_not_compiled_stubs(precomp_instr *first, int32_t count);
#else
void gennotcompiled();
#endif
void genjal_idle();
void genjal_out();
void gendebug();
void genbeq_out();
void gensyscall();
void gensync();
void gendadd();
void gendaddu();
void gendsub();
void gendsubu();
void genteq();
void gendsrl();
void gendsrl32();
void genbltz_idle();
void genbltz_out();
void genbgez_idle();
void genbgez_out();
void genbltzl_idle();
void genbltzl_out();
void genbgezl_idle();
void genbgezl_out();
void genbltzal_idle();
void genbltzal_out();
void genbltzal();
void genbgezal_out();
void genbltzall_idle();
void genbltzall_out();
void genbltzall();
void genbgezall_idle();
void genbgezall_out();
void genbgezall();
void gentlbwr();
void genbc1f_idle();
void genbc1f_out();
void genbc1t_idle();
void genbc1t_out();
void genbc1fl_idle();
void genbc1fl_out();
void genbc1tl_idle();
void genbc1tl_out();
void genj_out();
void genbne_idle();
void genbne_out();
void genblez_out();
void genbgtz_idle();
void genbgtz_out();
void genbeql_idle();
void genbeql_out();
void genbnel_idle();
void genbnel_out();
void genblezl_idle();
void genblezl_out();
void genbgtzl_idle();
void genbgtzl_out();
void gendaddi();
void genldl();
void genldr();
void genlwu();
void gensdl();
void gensdr();
void genlink_subblock();
void gendelayslot();
void gencheck_interrupt_reg();
void gentest();
void gentest_out();
void gentest_idle();
void gentestl();
void gentestl_out();
void gencheck_cop1_unusable();
void genll();
