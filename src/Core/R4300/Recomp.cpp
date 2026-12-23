/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Memory/TLB.hpp"
#include <R4300/Recomp.hpp>
#include <R4300/Recomph.hpp>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>

#include <Core.hpp>
#include <Memory/Memory.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Rom.hpp>
#include <R4300/Tracelog.hpp>
#if defined(_M_X64) || defined(__x86_64__)
#include <R4300/x86_64/RegCache.hpp>
#elif defined(_M_IX86) || defined(__i386__)
#include <R4300/x86/RegCache.hpp>
#elif defined(MUPEN64RR_ENABLE_DYNAREC)
#error "No dynarec backend exists for this architecture; build with MUPEN64RR_ENABLE_DYNAREC=OFF."
#endif
#include <Alloc.hpp>

// global variables :
precomp_instr *dst;           // destination structure for the recompiled instruction
int32_t code_length;          // current real recompiled code length
int32_t max_code_length;      // current recompiled code's buffer length
unsigned char **inst_pointer; // output buffer for recompiled code
precomp_block *dst_block;     // the current block that we are recompiling
uint32_t src;                 // the current recompiled instruction

uintptr_t *return_address; // that's where the dynarec will restart when
// going back from a C function

static int32_t *SRC;      // currently recompiled instruction in the input stream
static int32_t check_nop; // next instruction is nop ?
static int32_t delay_slot_compiled = 0;

static void RSV()
{
    dst->ops = RESERVED;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genreserved();
#endif
}

static void RFIN_BLOCK()
{
    dst->ops = FIN_BLOCK;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfin_block();
#endif
}

static void recompile_standard_i_type()
{
    dst->f.i.rs = g_r4300.reg + ((src >> 21) & 0x1F);
    dst->f.i.rt = g_r4300.reg + ((src >> 16) & 0x1F);
    dst->f.i.immediate = src & 0xFFFF;
}

static void recompile_standard_j_type()
{
    dst->f.j.inst_index = src & 0x3FFFFFF;
}

static void recompile_standard_r_type()
{
    dst->f.r.rs = g_r4300.reg + ((src >> 21) & 0x1F);
    dst->f.r.rt = g_r4300.reg + ((src >> 16) & 0x1F);
    dst->f.r.rd = g_r4300.reg + ((src >> 11) & 0x1F);
    dst->f.r.sa = (src >> 6) & 0x1F;
}

static void recompile_standard_lf_type()
{
    dst->f.lf.base = (src >> 21) & 0x1F;
    dst->f.lf.ft = (src >> 16) & 0x1F;
    dst->f.lf.offset = src & 0xFFFF;
}

static void recompile_standard_cf_type()
{
    dst->f.cf.ft = (src >> 16) & 0x1F;
    dst->f.cf.fs = (src >> 11) & 0x1F;
    dst->f.cf.fd = (src >> 6) & 0x1F;
}

//-------------------------------------------------------------------------
//                                  SPECIAL
//-------------------------------------------------------------------------

static void RNOP()
{
    dst->ops = NOP;
#ifdef MUPEN64RR_ENABLE_DYNAREC
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gennop();
#endif
#endif
}

static void RSLL()
{
    dst->ops = SLL;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();

#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensll();
#endif
}

static void RSRL()
{
    dst->ops = SRL;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensrl();
#endif
}

static void RSRA()
{
    dst->ops = SRA;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensra();
#endif
}

static void RSLLV()
{
    dst->ops = SLLV;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensllv();
#endif
}

static void RSRLV()
{
    dst->ops = SRLV;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensrlv();
#endif
}

static void RSRAV()
{
    dst->ops = SRAV;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensrav();
#endif
}

static void RJR()
{
    dst->ops = JR;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genjr();
#endif
}

static void RJALR()
{
    dst->ops = JALR;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genjalr();
#endif
}

static void RSYSCALL()
{
    dst->ops = SYSCALL;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensyscall();
#endif
}

static void RBREAK()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RSYNC()
{
    dst->ops = SYNC;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensync();
#endif
}

static void RMFHI()
{
    dst->ops = MFHI;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genmfhi();
#endif
}

static void RMTHI()
{
    dst->ops = MTHI;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmthi();
#endif
}

static void RMFLO()
{
    dst->ops = MFLO;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genmflo();
#endif
}

static void RMTLO()
{
    dst->ops = MTLO;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmtlo();
#endif
}

static void RDSLLV()
{
    dst->ops = DSLLV;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsllv();
#endif
}

static void RDSRLV()
{
    dst->ops = DSRLV;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsrlv();
#endif
}

static void RDSRAV()
{
    dst->ops = DSRAV;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsrav();
#endif
}

static void RMULT()
{
    dst->ops = MULT;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmult();
#endif
}

static void RMULTU()
{
    dst->ops = MULTU;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmultu();
#endif
}

static void RDIV()
{
    dst->ops = DIV;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendiv();
#endif
}

static void RDIVU()
{
    dst->ops = DIVU;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendivu();
#endif
}

static void RDMULT()
{
    dst->ops = DMULT;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendmult();
#endif
}

static void RDMULTU()
{
    dst->ops = DMULTU;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendmultu();
#endif
}

static void RDDIV()
{
    dst->ops = DDIV;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genddiv();
#endif
}

static void RDDIVU()
{
    dst->ops = DDIVU;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genddivu();
#endif
}

static void RADD()
{
    dst->ops = ADD;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genadd();
#endif
}

static void RADDU()
{
    dst->ops = ADDU;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genaddu();
#endif
}

static void RSUB()
{
    dst->ops = SUB;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensub();
#endif
}

static void RSUBU()
{
    dst->ops = SUBU;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensubu();
#endif
}

static void RAND()
{
    dst->ops = AND;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genand();
#endif
}

static void ROR()
{
    dst->ops = OR;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genor();
#endif
}

static void RXOR()
{
    dst->ops = XOR;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genxor();
#endif
}

static void RNOR()
{
    dst->ops = NOR;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gennor();
#endif
}

static void RSLT()
{
    dst->ops = SLT;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genslt();
#endif
}

static void RSLTU()
{
    dst->ops = SLTU;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensltu();
#endif
}

static void RDADD()
{
    dst->ops = DADD;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendadd();
#endif
}

static void RDADDU()
{
    dst->ops = DADDU;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendaddu();
#endif
}

static void RDSUB()
{
    dst->ops = DSUB;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsub();
#endif
}

static void RDSUBU()
{
    dst->ops = DSUBU;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsubu();
#endif
}

static void RTGE()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTGEU()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTLT()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTLTU()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTEQ()
{
    dst->ops = TEQ;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genteq();
#endif
}

static void RTNE()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RDSLL()
{
    dst->ops = DSLL;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsll();
#endif
}

static void RDSRL()
{
    dst->ops = DSRL;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsrl();
#endif
}

static void RDSRA()
{
    dst->ops = DSRA;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsra();
#endif
}

static void RDSLL32()
{
    dst->ops = DSLL32;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsll32();
#endif
}

static void RDSRL32()
{
    dst->ops = DSRL32;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsrl32();
#endif
}

static void RDSRA32()
{
    dst->ops = DSRA32;
    recompile_standard_r_type();
    if (dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsra32();
#endif
}

static void (*recomp_special[64])(void) = {RSLL, RSV, RSRL, RSRA, RSLLV, RSV, RSRLV, RSRAV, RJR, RJALR, RSV, RSV,
    RSYSCALL, RBREAK, RSV, RSYNC, RMFHI, RMTHI, RMFLO, RMTLO, RDSLLV, RSV, RDSRLV, RDSRAV, RMULT, RMULTU, RDIV, RDIVU,
    RDMULT, RDMULTU, RDDIV, RDDIVU, RADD, RADDU, RSUB, RSUBU, RAND, ROR, RXOR, RNOR, RSV, RSV, RSLT, RSLTU, RDADD,
    RDADDU, RDSUB, RDSUBU, RTGE, RTGEU, RTLT, RTLTU, RTEQ, RSV, RTNE, RSV, RDSLL, RSV, RDSRL, RDSRA, RDSLL32, RSV,
    RDSRL32, RDSRA32};

//-------------------------------------------------------------------------
//                                   REGIMM
//-------------------------------------------------------------------------

static void RBLTZ()
{
    uint32_t target;
    dst->ops = BLTZ;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BLTZ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbltz_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbltz();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BLTZ_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbltz_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbltz();
#endif
}

static void RBGEZ()
{
    uint32_t target;
    dst->ops = BGEZ;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BGEZ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgez_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgez();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BGEZ_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbgez_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbgez();
#endif
}

static void RBLTZL()
{
    uint32_t target;
    dst->ops = BLTZL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BLTZL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbltzl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbltzl();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BLTZL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbltzl_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbltzl();
#endif
}

static void RBGEZL()
{
    uint32_t target;
    dst->ops = BGEZL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BGEZL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgezl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgezl();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BGEZL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbgezl_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbgezl();
#endif
}

static void RTGEI()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTGEIU()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTLTI()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTLTIU()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTEQI()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTNEI()
{
    dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RBLTZAL()
{
    uint32_t target;
    dst->ops = BLTZAL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BLTZAL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbltzal_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbltzal();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BLTZAL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbltzal_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbltzal();
#endif
}

static void RBGEZAL()
{
    uint32_t target;
    dst->ops = BGEZAL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BGEZAL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgezal_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgezal();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BGEZAL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbgezal_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbgezal();
#endif
}

static void RBLTZALL()
{
    uint32_t target;
    dst->ops = BLTZALL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BLTZALL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbltzall_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbltzall();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BLTZALL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbltzall_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbltzall();
#endif
}

static void RBGEZALL()
{
    uint32_t target;
    dst->ops = BGEZALL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BGEZALL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgezall_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgezall();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BGEZALL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbgezall_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbgezall();
#endif
}

static void (*recomp_regimm[32])(void) = {RBLTZ, RBGEZ, RBLTZL, RBGEZL, RSV, RSV, RSV, RSV, RTGEI, RTGEIU, RTLTI,
    RTLTIU, RTEQI, RSV, RTNEI, RSV, RBLTZAL, RBGEZAL, RBLTZALL, RBGEZALL, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                     TLB
//-------------------------------------------------------------------------

static void RTLBR()
{
    dst->ops = TLBR;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentlbr();
#endif
}

static void RTLBWI()
{
    dst->ops = TLBWI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentlbwi();
#endif
}

static void RTLBWR()
{
    dst->ops = TLBWR;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentlbwr();
#endif
}

static void RTLBP()
{
    dst->ops = TLBP;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentlbp();
#endif
}

static void RERET()
{
    dst->ops = ERET;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) generet();
#endif
}

static void (*recomp_tlb[64])(void) = {RSV, RTLBR, RTLBWI, RSV, RSV, RSV, RTLBWR, RSV, RTLBP, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RERET, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                    COP0
//-------------------------------------------------------------------------

static void RMFC0()
{
    dst->ops = MFC0;
    recompile_standard_r_type();
    dst->f.r.rd = (int64_t *)(g_r4300.reg_cop0 + ((src >> 11) & 0x1F));
    dst->f.r.nrd = (src >> 11) & 0x1F;
    if (dst->f.r.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genmfc0();
#endif
}

static void RMTC0()
{
    dst->ops = MTC0;
    recompile_standard_r_type();
    dst->f.r.nrd = (src >> 11) & 0x1F;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmtc0();
#endif
}

static void RTLB()
{
    recomp_tlb[(src & 0x3F)]();
}

static void (*recomp_cop0[32])(void) = {RMFC0, RSV, RSV, RSV, RMTC0, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RTLB, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                     BC
//-------------------------------------------------------------------------

static void RBC1F()
{
    uint32_t target;
    dst->ops = BC1F;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BC1F_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbc1f_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbc1f();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BC1F_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbc1f_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbc1f();
#endif
}

static void RBC1T()
{
    uint32_t target;
    dst->ops = BC1T;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BC1T_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbc1t_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbc1t();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BC1T_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbc1t_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbc1t();
#endif
}

static void RBC1FL()
{
    uint32_t target;
    dst->ops = BC1FL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BC1FL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbc1fl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbc1fl();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BC1FL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbc1fl_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbc1fl();
#endif
}

static void RBC1TL()
{
    uint32_t target;
    dst->ops = BC1TL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BC1TL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbc1tl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbc1tl();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BC1TL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbc1tl_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbc1tl();
#endif
}

static void (*recomp_bc[4])(void) = {RBC1F, RBC1T, RBC1FL, RBC1TL};

//-------------------------------------------------------------------------
//                                     S
//-------------------------------------------------------------------------

static void RADD_S()
{
    dst->ops = ADD_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genadd_s();
#endif
}

static void RSUB_S()
{
    dst->ops = SUB_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensub_s();
#endif
}

static void RMUL_S()
{
    dst->ops = MUL_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmul_s();
#endif
}

static void RDIV_S()
{
    dst->ops = DIV_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendiv_s();
#endif
}

static void RSQRT_S()
{
    dst->ops = SQRT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensqrt_s();
#endif
}

static void RABS_S()
{
    dst->ops = ABS_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genabs_s();
#endif
}

static void RMOV_S()
{
    dst->ops = MOV_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmov_s();
#endif
}

static void RNEG_S()
{
    dst->ops = NEG_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genneg_s();
#endif
}

static void RROUND_L_S()
{
    dst->ops = ROUND_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genround_l_s();
#endif
}

static void RTRUNC_L_S()
{
    dst->ops = TRUNC_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentrunc_l_s();
#endif
}

static void RCEIL_L_S()
{
    dst->ops = CEIL_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genceil_l_s();
#endif
}

static void RFLOOR_L_S()
{
    dst->ops = FLOOR_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfloor_l_s();
#endif
}

static void RROUND_W_S()
{
    dst->ops = ROUND_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genround_w_s();
#endif
}

static void RTRUNC_W_S()
{
    dst->ops = TRUNC_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentrunc_w_s();
#endif
}

static void RCEIL_W_S()
{
    dst->ops = CEIL_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genceil_w_s();
#endif
}

static void RFLOOR_W_S()
{
    dst->ops = FLOOR_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfloor_w_s();
#endif
}

static void RCVT_D_S()
{
    dst->ops = CVT_D_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_d_s();
#endif
}

static void RCVT_W_S()
{
    dst->ops = CVT_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_w_s();
#endif
}

static void RCVT_L_S()
{
    dst->ops = CVT_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_l_s();
#endif
}

static void RC_F_S()
{
    dst->ops = C_F_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_f_s();
#endif
}

static void RC_UN_S()
{
    dst->ops = C_UN_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_un_s();
#endif
}

static void RC_EQ_S()
{
    dst->ops = C_EQ_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_eq_s();
#endif
}

static void RC_UEQ_S()
{
    dst->ops = C_UEQ_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ueq_s();
#endif
}

static void RC_OLT_S()
{
    dst->ops = C_OLT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_olt_s();
#endif
}

static void RC_ULT_S()
{
    dst->ops = C_ULT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ult_s();
#endif
}

static void RC_OLE_S()
{
    dst->ops = C_OLE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ole_s();
#endif
}

static void RC_ULE_S()
{
    dst->ops = C_ULE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ule_s();
#endif
}

static void RC_SF_S()
{
    dst->ops = C_SF_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_sf_s();
#endif
}

static void RC_NGLE_S()
{
    dst->ops = C_NGLE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngle_s();
#endif
}

static void RC_SEQ_S()
{
    dst->ops = C_SEQ_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_seq_s();
#endif
}

static void RC_NGL_S()
{
    dst->ops = C_NGL_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngl_s();
#endif
}

static void RC_LT_S()
{
    dst->ops = C_LT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_lt_s();
#endif
}

static void RC_NGE_S()
{
    dst->ops = C_NGE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_nge_s();
#endif
}

static void RC_LE_S()
{
    dst->ops = C_LE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_le_s();
#endif
}

static void RC_NGT_S()
{
    dst->ops = C_NGT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngt_s();
#endif
}

static void (*recomp_s[64])(void) = {RADD_S, RSUB_S, RMUL_S, RDIV_S, RSQRT_S, RABS_S, RMOV_S, RNEG_S, RROUND_L_S,
    RTRUNC_L_S, RCEIL_L_S, RFLOOR_L_S, RROUND_W_S, RTRUNC_W_S, RCEIL_W_S, RFLOOR_W_S, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RCVT_D_S, RSV, RSV, RCVT_W_S, RCVT_L_S, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RC_F_S, RC_UN_S, RC_EQ_S, RC_UEQ_S, RC_OLT_S, RC_ULT_S, RC_OLE_S, RC_ULE_S, RC_SF_S,
    RC_NGLE_S, RC_SEQ_S, RC_NGL_S, RC_LT_S, RC_NGE_S, RC_LE_S, RC_NGT_S};

//-------------------------------------------------------------------------
//                                     D
//-------------------------------------------------------------------------

static void RADD_D()
{
    dst->ops = ADD_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genadd_d();
#endif
}

static void RSUB_D()
{
    dst->ops = SUB_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensub_d();
#endif
}

static void RMUL_D()
{
    dst->ops = MUL_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmul_d();
#endif
}

static void RDIV_D()
{
    dst->ops = DIV_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendiv_d();
#endif
}

static void RSQRT_D()
{
    dst->ops = SQRT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensqrt_d();
#endif
}

static void RABS_D()
{
    dst->ops = ABS_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genabs_d();
#endif
}

static void RMOV_D()
{
    dst->ops = MOV_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmov_d();
#endif
}

static void RNEG_D()
{
    dst->ops = NEG_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genneg_d();
#endif
}

static void RROUND_L_D()
{
    dst->ops = ROUND_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genround_l_d();
#endif
}

static void RTRUNC_L_D()
{
    dst->ops = TRUNC_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentrunc_l_d();
#endif
}

static void RCEIL_L_D()
{
    dst->ops = CEIL_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genceil_l_d();
#endif
}

static void RFLOOR_L_D()
{
    dst->ops = FLOOR_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfloor_l_d();
#endif
}

static void RROUND_W_D()
{
    dst->ops = ROUND_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genround_w_d();
#endif
}

static void RTRUNC_W_D()
{
    dst->ops = TRUNC_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentrunc_w_d();
#endif
}

static void RCEIL_W_D()
{
    dst->ops = CEIL_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genceil_w_d();
#endif
}

static void RFLOOR_W_D()
{
    dst->ops = FLOOR_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfloor_w_d();
#endif
}

static void RCVT_S_D()
{
    dst->ops = CVT_S_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_s_d();
#endif
}

static void RCVT_W_D()
{
    dst->ops = CVT_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_w_d();
#endif
}

static void RCVT_L_D()
{
    dst->ops = CVT_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_l_d();
#endif
}

static void RC_F_D()
{
    dst->ops = C_F_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_f_d();
#endif
}

static void RC_UN_D()
{
    dst->ops = C_UN_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_un_d();
#endif
}

static void RC_EQ_D()
{
    dst->ops = C_EQ_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_eq_d();
#endif
}

static void RC_UEQ_D()
{
    dst->ops = C_UEQ_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ueq_d();
#endif
}

static void RC_OLT_D()
{
    dst->ops = C_OLT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_olt_d();
#endif
}

static void RC_ULT_D()
{
    dst->ops = C_ULT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ult_d();
#endif
}

static void RC_OLE_D()
{
    dst->ops = C_OLE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ole_d();
#endif
}

static void RC_ULE_D()
{
    dst->ops = C_ULE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ule_d();
#endif
}

static void RC_SF_D()
{
    dst->ops = C_SF_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_sf_d();
#endif
}

static void RC_NGLE_D()
{
    dst->ops = C_NGLE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngle_d();
#endif
}

static void RC_SEQ_D()
{
    dst->ops = C_SEQ_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_seq_d();
#endif
}

static void RC_NGL_D()
{
    dst->ops = C_NGL_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngl_d();
#endif
}

static void RC_LT_D()
{
    dst->ops = C_LT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_lt_d();
#endif
}

static void RC_NGE_D()
{
    dst->ops = C_NGE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_nge_d();
#endif
}

static void RC_LE_D()
{
    dst->ops = C_LE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_le_d();
#endif
}

static void RC_NGT_D()
{
    dst->ops = C_NGT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngt_d();
#endif
}

static void (*recomp_d[64])(void) = {RADD_D, RSUB_D, RMUL_D, RDIV_D, RSQRT_D, RABS_D, RMOV_D, RNEG_D, RROUND_L_D,
    RTRUNC_L_D, RCEIL_L_D, RFLOOR_L_D, RROUND_W_D, RTRUNC_W_D, RCEIL_W_D, RFLOOR_W_D, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RCVT_S_D, RSV, RSV, RSV, RCVT_W_D, RCVT_L_D, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RC_F_D, RC_UN_D, RC_EQ_D, RC_UEQ_D, RC_OLT_D, RC_ULT_D, RC_OLE_D, RC_ULE_D, RC_SF_D,
    RC_NGLE_D, RC_SEQ_D, RC_NGL_D, RC_LT_D, RC_NGE_D, RC_LE_D, RC_NGT_D};

//-------------------------------------------------------------------------
//                                     W
//-------------------------------------------------------------------------

static void RCVT_S_W()
{
    dst->ops = CVT_S_W;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_s_w();
#endif
}

static void RCVT_D_W()
{
    dst->ops = CVT_D_W;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_d_w();
#endif
}

static void (*recomp_w[64])(void) = {RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RCVT_S_W, RCVT_D_W, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                     L
//-------------------------------------------------------------------------

static void RCVT_S_L()
{
    dst->ops = CVT_S_L;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_s_l();
#endif
}

static void RCVT_D_L()
{
    dst->ops = CVT_D_L;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_d_l();
#endif
}

static void (*recomp_l[64])(void) = {
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RCVT_S_L,
    RCVT_D_L,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
    RSV,
};

//-------------------------------------------------------------------------
//                                    COP1
//-------------------------------------------------------------------------

static void RMFC1()
{
    dst->ops = MFC1;
    recompile_standard_r_type();
    dst->f.r.nrd = (src >> 11) & 0x1F;
    if (dst->f.r.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genmfc1();
#endif
}

static void RDMFC1()
{
    dst->ops = DMFC1;
    recompile_standard_r_type();
    dst->f.r.nrd = (src >> 11) & 0x1F;
    if (dst->f.r.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendmfc1();
#endif
}

static void RCFC1()
{
    dst->ops = CFC1;
    recompile_standard_r_type();
    dst->f.r.nrd = (src >> 11) & 0x1F;
    if (dst->f.r.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gencfc1();
#endif
}

static void RMTC1()
{
    dst->ops = MTC1;
    recompile_standard_r_type();
    dst->f.r.nrd = (src >> 11) & 0x1F;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmtc1();
#endif
}

static void RDMTC1()
{
    dst->ops = DMTC1;
    recompile_standard_r_type();
    dst->f.r.nrd = (src >> 11) & 0x1F;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendmtc1();
#endif
}

static void RCTC1()
{
    dst->ops = CTC1;
    recompile_standard_r_type();
    dst->f.r.nrd = (src >> 11) & 0x1F;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genctc1();
#endif
}

static void RBC()
{
    recomp_bc[((src >> 16) & 3)]();
}

static void RS()
{
    recomp_s[(src & 0x3F)]();
}

static void RD()
{
    recomp_d[(src & 0x3F)]();
}

static void RW()
{
    recomp_w[(src & 0x3F)]();
}

static void RL()
{
    recomp_l[(src & 0x3F)]();
}

static void (*recomp_cop1[32])(void) = {RMFC1, RDMFC1, RCFC1, RSV, RMTC1, RDMTC1, RCTC1, RSV, RBC, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RS, RD, RSV, RSV, RW, RL, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                   R4300
//-------------------------------------------------------------------------

static void RSPECIAL()
{
    recomp_special[(src & 0x3F)]();
}

static void RREGIMM()
{
    recomp_regimm[((src >> 16) & 0x1F)]();
}

static void RJ()
{
    uint32_t target;
    dst->ops = J_OUT;
    recompile_standard_j_type();
    target = (dst->f.j.inst_index << 2) | (dst->addr & 0xF0000000);
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = J_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genj_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genj();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = J_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genj_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genj();
#endif
}

static void RJAL()
{
    uint32_t target;
    dst->ops = JAL_OUT;
    recompile_standard_j_type();
    target = (dst->f.j.inst_index << 2) | (dst->addr & 0xF0000000);
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = JAL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genjal_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genjal();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = JAL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genjal_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genjal();
#endif
}

static void RBEQ()
{
    uint32_t target;
    dst->ops = BEQ;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BEQ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbeq_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbeq();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BEQ_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbeq_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbeq();
#endif
}

static void RBNE()
{
    uint32_t target;
    dst->ops = BNE;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BNE_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbne_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbne();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BNE_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbne_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbne();
#endif
}

static void RBLEZ()
{
    uint32_t target;
    dst->ops = BLEZ;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BLEZ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genblez_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genblez();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BLEZ_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genblez_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genblez();
#endif
}

static void RBGTZ()
{
    uint32_t target;
    dst->ops = BGTZ;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BGTZ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgtz_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgtz();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BGTZ_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbgtz_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbgtz();
#endif
}

static void RADDI()
{
    dst->ops = ADDI;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genaddi();
#endif
}

static void RADDIU()
{
    dst->ops = ADDIU;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genaddiu();
#endif
}

static void RSLTI()
{
    dst->ops = SLTI;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genslti();
#endif
}

static void RSLTIU()
{
    dst->ops = SLTIU;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensltiu();
#endif
}

static void RANDI()
{
    dst->ops = ANDI;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genandi();
#endif
}

static void RORI()
{
    dst->ops = ORI;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genori();
#endif
}

static void RXORI()
{
    dst->ops = XORI;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genxori();
#endif
}

static void RLUI()
{
    dst->ops = LUI;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlui();
#endif
}

static void RCOP0()
{
    recomp_cop0[((src >> 21) & 0x1F)]();
}

static void RCOP1()
{
    recomp_cop1[((src >> 21) & 0x1F)]();
}

static void RBEQL()
{
    uint32_t target;
    dst->ops = BEQL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BEQL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbeql_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbeql();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BEQL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbeql_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbeql();
#endif
}

static void RBNEL()
{
    uint32_t target;
    dst->ops = BNEL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BNEL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbnel_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbnel();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BNEL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbnel_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbnel();
#endif
}

static void RBLEZL()
{
    uint32_t target;
    dst->ops = BLEZL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BLEZL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genblezl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genblezl();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BLEZL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genblezl_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genblezl();
#endif
}

static void RBGTZL()
{
    uint32_t target;
    dst->ops = BGTZL;
    recompile_standard_i_type();
    target = dst->addr + dst->f.i.immediate * 4 + 4;
    if (target == dst->addr)
    {
        if (check_nop)
        {
            dst->ops = BGTZL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgtzl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgtzl();
#endif
    }
    else if (!g_r4300.interpcore &&
             (target < dst_block->start || target >= dst_block->end || dst->addr == (dst_block->end - 4)))
    {
        dst->ops = BGTZL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbgtzl_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbgtzl();
#endif
}

static void RDADDI()
{
    dst->ops = DADDI;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendaddi();
#endif
}

static void RDADDIU()
{
    dst->ops = DADDIU;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendaddiu();
#endif
}

static void RLDL()
{
    dst->ops = LDL;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genldl();
#endif
}

static void RLDR()
{
    dst->ops = LDR;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genldr();
#endif
}

static void RLB()
{
    dst->ops = LB;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlb();
#endif
}

static void RLH()
{
    dst->ops = LH;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlh();
#endif
}

static void RLWL()
{
    dst->ops = LWL;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlwl();
#endif
}

static void RLW()
{
    dst->ops = LW;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlw();
#endif
}

static void RLBU()
{
    dst->ops = LBU;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlbu();
#endif
}

static void RLHU()
{
    dst->ops = LHU;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlhu();
#endif
}

static void RLWR()
{
    dst->ops = LWR;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlwr();
#endif
}

static void RLWU()
{
    dst->ops = LWU;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlwu();
#endif
}

static void RSB()
{
    dst->ops = SB;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensb();
#endif
}

static void RSH()
{
    dst->ops = SH;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensh();
#endif
}

static void RSWL()
{
    dst->ops = SWL;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genswl();
#endif
}

static void RSW()
{
    dst->ops = SW;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensw();
#endif
}

static void RSDL()
{
    dst->ops = SDL;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensdl();
#endif
}

static void RSDR()
{
    dst->ops = SDR;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensdr();
#endif
}

static void RSWR()
{
    dst->ops = SWR;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genswr();
#endif
}

static void RCACHE()
{
    dst->ops = CACHE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencache();
#endif
}

static void RLL()
{
    dst->ops = LL;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genll();
#endif
}

static void RLWC1()
{
    dst->ops = LWC1;
    recompile_standard_lf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genlwc1();
#endif
}

static void RLLD()
{
    dst->ops = NI;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RLDC1()
{
    dst->ops = LDC1;
    recompile_standard_lf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genldc1();
#endif
}

static void RLD()
{
    dst->ops = LD;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genld();
#endif
}

static void RSC()
{
    dst->ops = SC;
    recompile_standard_i_type();
    if (dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensc();
#endif
}

static void RSWC1()
{
    dst->ops = SWC1;
    recompile_standard_lf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genswc1();
#endif
}

static void RSCD()
{
    dst->ops = NI;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RSDC1()
{
    dst->ops = SDC1;
    recompile_standard_lf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensdc1();
#endif
}

static void RSD()
{
    dst->ops = SD;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensd();
#endif
}

static void (*recomp_ops[64])(void) = {RSPECIAL, RREGIMM, RJ, RJAL, RBEQ, RBNE, RBLEZ, RBGTZ, RADDI, RADDIU, RSLTI,
    RSLTIU, RANDI, RORI, RXORI, RLUI, RCOP0, RCOP1, RSV, RSV, RBEQL, RBNEL, RBLEZL, RBGTZL, RDADDI, RDADDIU, RLDL, RLDR,
    RSV, RSV, RSV, RSV, RLB, RLH, RLWL, RLW, RLBU, RLHU, RLWR, RLWU, RSB, RSH, RSWL, RSW, RSDL, RSDR, RSWR, RCACHE, RLL,
    RLWC1, RSV, RSV, RLLD, RLDC1, RSV, RLD, RSC, RSWC1, RSV, RSV, RSCD, RSDC1, RSV, RSD};

/**********************************************************************
 ******************** initialize an empty block ***********************
 **********************************************************************/
void init_block(int32_t *source, precomp_block *block)
{
    int32_t i, length, already_exist = 1;
#if !defined(MUPEN64RR_ENABLE_DYNAREC) || (!defined(_M_X64) && !defined(__x86_64__))
    static int32_t init_length;
#endif
    int32_t stub_size = 0;

    length = (block->end - block->start) / 4;

    if (!block->block)
    {
        block->block = (precomp_instr *)malloc_exec(((length + 1) + (length >> 2)) * sizeof(precomp_instr));
        already_exist = 0;
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        if (!block->code)
        {
            block->code = alloc_dynarec_code(CODE_BLOCK_SIZE);
            if (!block->code)
            {
                g_core->log_error(
                    std::format("[Dynarec] Failed to allocate code buffer for block {:#010x}", block->start));
                std::abort();
            }
            max_code_length = CODE_BLOCK_SIZE;
        }
        else
            max_code_length = block->max_code_length;
        code_length = 0;
        inst_pointer = &block->code;

        if (block->jumps_table)
        {
            free(block->jumps_table);
            block->jumps_table = NULL;
        }
        init_assembler(NULL, 0);
        init_cache(block->block);
#if defined(_M_X64) || defined(__x86_64__)
        stub_size = gen_not_compiled_stubs(block->block, length);
#endif
    }
#endif

#if !defined(MUPEN64RR_ENABLE_DYNAREC) || (!defined(_M_X64) && !defined(__x86_64__))
    if (already_exist)
    {
        code_length = init_length;
        stub_size = length ? code_length / length : 0;
    }
#endif
    for (i = 0; i < length; i++)
    {
        dst = block->block + i;
        if (!already_exist) dst->addr = block->start + i * 4;
        dst->reg_cache_infos.need_map = 0;
        dst->ops = NOTCOMPILED;
        dst->local_addr = i * stub_size;
#if defined(MUPEN64RR_ENABLE_DYNAREC) && (defined(_M_IX86) || defined(__i386__))
        if (g_r4300.dynacore && !already_exist) gennotcompiled();
#endif
    }
#if !defined(MUPEN64RR_ENABLE_DYNAREC) || (!defined(_M_X64) && !defined(__x86_64__))
    if (!already_exist) init_length = code_length;
#endif
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        free_all_registers();
        // passe2(block->block, 0, i, block);
        block->code_length = code_length;
        block->max_code_length = max_code_length;
        free_assembler(&block->jumps_table, &block->jumps_number);
        g_core->log_trace(std::format("[Dynarec] stubs block={:#010x} guest_slots={} code_bytes={} capacity_bytes={}",
            block->start, length, block->code_length, block->max_code_length));
    }
#endif

    /* here we're marking the block as a valid code even if it's not compiled
     * yet as the game should have already set up the code correctly.
     */
    g_r4300.invalid_code[block->start >> 12] = 0;

    // The recursive init_block calls below overwrite the emitter globals code_length,
    // max_code_length and inst_pointer, so save them for the emission that follows
    // (none for the initial block, but jump_to_func re-enters init_block at runtime).
    //
    // inst_pointer itself must be saved and restored, not just *inst_pointer: the
    // recursive call repoints it at the child's &childblock->code, so restoring through
    // it would write into the child's code field and corrupt it.
    //
    // Dynarec-only; the interpreters never set inst_pointer, so dereferencing it faults.
    int32_t saved_code_length = 0;
    int32_t saved_max_code_length = 0;
    unsigned char **saved_inst_pointer = NULL;
    unsigned char *saved_code_ptr = NULL;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        saved_code_length = code_length;
        saved_max_code_length = max_code_length;
        saved_inst_pointer = inst_pointer;
        saved_code_ptr = *inst_pointer;
    }
#endif

    if (block->end < 0x80000000 || block->start >= 0xc0000000)
    {
        uint32_t paddr;

        paddr = virtual_to_physical_address(block->start, 2);
        g_r4300.invalid_code[paddr >> 12] = 0;
        if (!g_r4300.blocks[paddr >> 12])
        {
            g_r4300.blocks[paddr >> 12] = (precomp_block *)malloc(sizeof(precomp_block));
            g_r4300.blocks[paddr >> 12]->code = NULL;
            g_r4300.blocks[paddr >> 12]->block = NULL;
            g_r4300.blocks[paddr >> 12]->jumps_table = NULL;
            g_r4300.blocks[paddr >> 12]->start = paddr & ~0xFFF;
            g_r4300.blocks[paddr >> 12]->end = (paddr & ~0xFFF) + 0x1000;
        }
        init_block(0, g_r4300.blocks[paddr >> 12]);

        paddr += block->end - block->start - 4;
        g_r4300.invalid_code[paddr >> 12] = 0;
        if (!g_r4300.blocks[paddr >> 12])
        {
            g_r4300.blocks[paddr >> 12] = (precomp_block *)malloc(sizeof(precomp_block));
            g_r4300.blocks[paddr >> 12]->code = NULL;
            g_r4300.blocks[paddr >> 12]->block = NULL;
            g_r4300.blocks[paddr >> 12]->jumps_table = NULL;
            g_r4300.blocks[paddr >> 12]->start = paddr & ~0xFFF;
            g_r4300.blocks[paddr >> 12]->end = (paddr & ~0xFFF) + 0x1000;
        }
        init_block(0, g_r4300.blocks[paddr >> 12]);
    }
    else
    {
        if (block->start >= 0x80000000 && block->end < 0xa0000000 &&
            g_r4300.invalid_code[(block->start + 0x20000000) >> 12])
        {
            if (!g_r4300.blocks[(block->start + 0x20000000) >> 12])
            {
                g_r4300.blocks[(block->start + 0x20000000) >> 12] = (precomp_block *)malloc(sizeof(precomp_block));
                g_r4300.blocks[(block->start + 0x20000000) >> 12]->code = NULL;
                g_r4300.blocks[(block->start + 0x20000000) >> 12]->block = NULL;
                g_r4300.blocks[(block->start + 0x20000000) >> 12]->jumps_table = NULL;
                g_r4300.blocks[(block->start + 0x20000000) >> 12]->start = (block->start + 0x20000000) & ~0xFFF;
                g_r4300.blocks[(block->start + 0x20000000) >> 12]->end =
                    ((block->start + 0x20000000) & ~0xFFF) + 0x1000;
            }
            init_block(0, g_r4300.blocks[(block->start + 0x20000000) >> 12]);
        }
        if (block->start >= 0xa0000000 && block->end < 0xc0000000 &&
            g_r4300.invalid_code[(block->start - 0x20000000) >> 12])
        {
            if (!g_r4300.blocks[(block->start - 0x20000000) >> 12])
            {
                g_r4300.blocks[(block->start - 0x20000000) >> 12] = (precomp_block *)malloc(sizeof(precomp_block));
                g_r4300.blocks[(block->start - 0x20000000) >> 12]->code = NULL;
                g_r4300.blocks[(block->start - 0x20000000) >> 12]->block = NULL;
                g_r4300.blocks[(block->start - 0x20000000) >> 12]->jumps_table = NULL;
                g_r4300.blocks[(block->start - 0x20000000) >> 12]->start = (block->start - 0x20000000) & ~0xFFF;
                g_r4300.blocks[(block->start - 0x20000000) >> 12]->end =
                    ((block->start - 0x20000000) & ~0xFFF) + 0x1000;
            }
            init_block(0, g_r4300.blocks[(block->start - 0x20000000) >> 12]);
        }
    }

    // Restore emitter state so this block's code_length/max_code_length
    // reflect its own code buffer, not the recursive child's. Dynarec-only
    // (see the matching guarded save above).
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        code_length = saved_code_length;
        max_code_length = saved_max_code_length;
        inst_pointer = saved_inst_pointer;
        *inst_pointer = saved_code_ptr;
    }
#endif
}

/**********************************************************************
 ********************* recompile a block of code **********************
 **********************************************************************/
void recompile_block(int32_t *source, precomp_block *block, uint32_t func)
{
    int32_t i, length, finished = 0;
    const int32_t start = (func & 0xFFF) / 4;
    length = (block->end - block->start) / 4;
    dst_block = block;

    block->hash = 0;

#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        code_length = block->code_length;
        max_code_length = block->max_code_length;
        inst_pointer = &block->code;
        init_assembler(block->jumps_table, block->jumps_number);
        init_cache(block->block + start);
    }
#endif

    for (i = start; /*i<length &&*/ finished != 2; i++)
    {
        if (block->start < 0x80000000 || block->start >= 0xc0000000)
        {
            uint32_t address2 = virtual_to_physical_address(block->start + i * 4, 0);
            if (g_r4300.blocks[address2 >> 12]->block[(address2 & 0xFFF) / 4].ops == NOTCOMPILED)
                g_r4300.blocks[address2 >> 12]->block[(address2 & 0xFFF) / 4].ops = NOTCOMPILED2;
        }

        SRC = source + i;
        src = source[i];
        if (!source[i + 1])
            check_nop = 1;
        else
            check_nop = 0;
        dst = block->block + i;
        dst->addr = block->start + i * 4;
        dst->reg_cache_infos.need_map = 0;
        dst->local_addr = code_length;
        recomp_ops[((src >> 26) & 0x3F)]();
        if (g_ctx.tl_active())
        {
            dst->s_ops = dst->ops;
            dst->ops = tracelog_log_interp_ops;
            dst->src = src;
        }
        dst = block->block + i;
        /*if ((dst+1)->ops != NOTCOMPILED && !delay_slot_compiled &&
            i < length)
          {
             #ifdef MUPEN64RR_ENABLE_DYNAREC
if (dynacore) genlink_subblock();
#endif
             finished = 2;
          }*/
        if (delay_slot_compiled)
        {
            delay_slot_compiled--;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            free_all_registers();
#endif
        }

        if (i >= length - 2 + (length >> 2)) finished = 2;
        if (i >= (length - 1) && (block->start == 0xa4000000 || block->start >= 0xc0000000 || block->end < 0x80000000))
            finished = 2;
        if (dst->ops == ERET || finished == 1) finished = 2;
        if (/*i >= length &&*/
            (dst->ops == J || dst->ops == J_OUT || dst->ops == JR) &&
            !(i >= (length - 1) && (block->start >= 0xc0000000 || block->end < 0x80000000)))
            finished = 1;
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    const int32_t guest_slots = i - start;
#endif
    if (i >= length)
    {
        dst = block->block + i;
        dst->addr = block->start + i * 4;
        dst->reg_cache_infos.need_map = 0;
        dst->local_addr = code_length;
        RFIN_BLOCK();
        i++;
        if (i < length - 1 + (length >> 2)) // useful when last opcode is a jump
        {
            dst = block->block + i;
            dst->addr = block->start + i * 4;
            dst->reg_cache_infos.need_map = 0;
            dst->local_addr = code_length;
            RFIN_BLOCK();
            i++;
        }
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlink_subblock();
    if (g_r4300.dynacore)
    {
        free_all_registers();
        const auto previous_length = block->code_length;
        const auto body_end = code_length;
        passe2(block->block, start, i, block);
        block->code_length = code_length;
        block->max_code_length = max_code_length;
        free_assembler(&block->jumps_table, &block->jumps_number);
        g_core->log_trace(
            std::format("[Dynarec] compiled block={:#010x} entry={:#010x} guest_slots={} appended_bytes={} "
                        "body_bytes={} finalization_bytes={} code_bytes={} capacity_bytes={}",
                block->start, func, guest_slots, block->code_length - previous_length, body_end - previous_length,
                code_length - body_end, block->code_length, block->max_code_length));
    }
#endif
}

int32_t is_jump()
{
    int32_t dyn = 0;
    int32_t jump = 0;
    if (g_r4300.dynacore) dyn = 1;
    if (dyn) g_r4300.dynacore = 0;
    recomp_ops[((src >> 26) & 0x3F)]();
    if (dst->ops == J || dst->ops == J_OUT || dst->ops == J_IDLE || dst->ops == JAL || dst->ops == JAL_OUT ||
        dst->ops == JAL_IDLE || dst->ops == BEQ || dst->ops == BEQ_OUT || dst->ops == BEQ_IDLE || dst->ops == BNE ||
        dst->ops == BNE_OUT || dst->ops == BNE_IDLE || dst->ops == BLEZ || dst->ops == BLEZ_OUT ||
        dst->ops == BLEZ_IDLE || dst->ops == BGTZ || dst->ops == BGTZ_OUT || dst->ops == BGTZ_IDLE ||
        dst->ops == BEQL || dst->ops == BEQL_OUT || dst->ops == BEQL_IDLE || dst->ops == BNEL || dst->ops == BNEL_OUT ||
        dst->ops == BNEL_IDLE || dst->ops == BLEZL || dst->ops == BLEZL_OUT || dst->ops == BLEZL_IDLE ||
        dst->ops == BGTZL || dst->ops == BGTZL_OUT || dst->ops == BGTZL_IDLE || dst->ops == JR || dst->ops == JALR ||
        dst->ops == BLTZ || dst->ops == BLTZ_OUT || dst->ops == BLTZ_IDLE || dst->ops == BGEZ || dst->ops == BGEZ_OUT ||
        dst->ops == BGEZ_IDLE || dst->ops == BLTZL || dst->ops == BLTZL_OUT || dst->ops == BLTZL_IDLE ||
        dst->ops == BGEZL || dst->ops == BGEZL_OUT || dst->ops == BGEZL_IDLE || dst->ops == BLTZAL ||
        dst->ops == BLTZAL_OUT || dst->ops == BLTZAL_IDLE || dst->ops == BGEZAL || dst->ops == BGEZAL_OUT ||
        dst->ops == BGEZAL_IDLE || dst->ops == BLTZALL || dst->ops == BLTZALL_OUT || dst->ops == BLTZALL_IDLE ||
        dst->ops == BGEZALL || dst->ops == BGEZALL_OUT || dst->ops == BGEZALL_IDLE || dst->ops == BC1F ||
        dst->ops == BC1F_OUT || dst->ops == BC1F_IDLE || dst->ops == BC1T || dst->ops == BC1T_OUT ||
        dst->ops == BC1T_IDLE || dst->ops == BC1FL || dst->ops == BC1FL_OUT || dst->ops == BC1FL_IDLE ||
        dst->ops == BC1TL || dst->ops == BC1TL_OUT || dst->ops == BC1TL_IDLE)
        jump = 1;
    if (dyn) g_r4300.dynacore = 1;
    return jump;
}

/**********************************************************************
 ************ recompile only one opcode (use for delay slot) **********
 **********************************************************************/
bool delay_slot_is_nop()
{
    return check_nop != 0;
}

void recompile_opcode()
{
    SRC++;
    src = *SRC;
    dst++;
    dst->addr = (dst - 1)->addr + 4;
    dst->reg_cache_infos.need_map = 0;
    if (!is_jump())
        recomp_ops[((src >> 26) & 0x3F)]();
    else
        RNOP();
    delay_slot_compiled = 2;
}

/**********************************************************************
 ************** decode one opcode (for the interpreter) ***************
 **********************************************************************/
void prefetch_opcode(uint32_t op)
{
    dst = g_r4300.PC;
    src = op;
    recomp_ops[((src >> 26) & 0x3F)]();
}

uint32_t PAddr(uint32_t addr)
{
    if (addr >= 0x80000000 && addr < 0xC0000000)
    {
        return addr;
    }
    else
    {
        return virtual_to_physical_address(addr, 2);
    }
}

void vr_recompile(uint32_t addr)
{
    if (addr == UINT32_MAX)
    {
        g_core->log_info("core_vr_recompile all blocks");
        memset(g_r4300.invalid_code, 1, 0x100000);
        return;
    }

    if (addr >> 16 == 0xa400)
    {
        recompile_block((int32_t *)g_r4300.SP_DMEM, g_r4300.blocks[0xa4000000 >> 12], addr);
    }
    else
    {
        if (!g_r4300.blocks[addr >> 12])
        {
            return;
        }

        uint32_t paddr = PAddr(addr);
        if (paddr)
        {
            if ((paddr & 0x1FFFFFFF) >= 0x10000000)
            {
                auto ptr = (int32_t *)g_r4300.rom.data +
                           ((((paddr - (addr - g_r4300.blocks[addr >> 12]->start)) & 0x1FFFFFFF) - 0x10000000) >> 2);
                recompile_block(ptr, g_r4300.blocks[addr >> 12], addr);
            }
            else
            {
                auto ptr = (int32_t *)(g_r4300.rdram +
                                       (((paddr - (addr - g_r4300.blocks[addr >> 12]->start)) & 0x1FFFFFFF) >> 2));
                recompile_block(ptr, g_r4300.blocks[addr >> 12], addr);
            }
        }
    }
}
