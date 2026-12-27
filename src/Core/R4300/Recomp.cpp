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
#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/x86_64/GCop1.hpp>
#endif
#include <R4300/x86_64/RegCache.hpp>
#elif defined(_M_IX86) || defined(__i386__)
#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/x86/GCop1.hpp>
#endif
#include <R4300/x86/RegCache.hpp>
#elif defined(MUPEN64RR_ENABLE_DYNAREC)
#error "No dynarec backend exists for this architecture; build with MUPEN64RR_ENABLE_DYNAREC=OFF."
#endif
#include <Alloc.hpp>

// global variables :
RecompState g_recomp;
DynarecState g_dynarec;

namespace
{
struct RecompInternal
{
    int32_t *source{};
    int32_t check_nop{};
    int32_t delay_slot_compiled{};
#if !defined(MUPEN64RR_ENABLE_DYNAREC) || (!defined(_M_X64) && !defined(__x86_64__))
    int32_t init_length{};
#endif
};

RecompInternal g_recompi;
} // namespace

static void RSV()
{
    g_recomp.dst->ops = RESERVED;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genreserved();
#endif
}

static void RFIN_BLOCK()
{
    g_recomp.dst->ops = FIN_BLOCK;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfin_block();
#endif
}

static void recompile_standard_i_type()
{
    g_recomp.dst->f.i.rs = g_r4300.reg + ((g_recomp.src >> 21) & 0x1F);
    g_recomp.dst->f.i.rt = g_r4300.reg + ((g_recomp.src >> 16) & 0x1F);
    g_recomp.dst->f.i.immediate = g_recomp.src & 0xFFFF;
}

static void recompile_standard_j_type()
{
    g_recomp.dst->f.j.inst_index = g_recomp.src & 0x3FFFFFF;
}

static void recompile_standard_r_type()
{
    g_recomp.dst->f.r.rs = g_r4300.reg + ((g_recomp.src >> 21) & 0x1F);
    g_recomp.dst->f.r.rt = g_r4300.reg + ((g_recomp.src >> 16) & 0x1F);
    g_recomp.dst->f.r.rd = g_r4300.reg + ((g_recomp.src >> 11) & 0x1F);
    g_recomp.dst->f.r.sa = (g_recomp.src >> 6) & 0x1F;
}

static void recompile_standard_lf_type()
{
    g_recomp.dst->f.lf.base = (g_recomp.src >> 21) & 0x1F;
    g_recomp.dst->f.lf.ft = (g_recomp.src >> 16) & 0x1F;
    g_recomp.dst->f.lf.offset = g_recomp.src & 0xFFFF;
}

static void recompile_standard_cf_type()
{
    g_recomp.dst->f.cf.ft = (g_recomp.src >> 16) & 0x1F;
    g_recomp.dst->f.cf.fs = (g_recomp.src >> 11) & 0x1F;
    g_recomp.dst->f.cf.fd = (g_recomp.src >> 6) & 0x1F;
}

//-------------------------------------------------------------------------
//                                  SPECIAL
//-------------------------------------------------------------------------

static void RNOP()
{
    g_recomp.dst->ops = NOP;
#ifdef MUPEN64RR_ENABLE_DYNAREC
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gennop();
#endif
#endif
}

static void RSLL()
{
    g_recomp.dst->ops = SLL;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();

#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensll();
#endif
}

static void RSRL()
{
    g_recomp.dst->ops = SRL;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensrl();
#endif
}

static void RSRA()
{
    g_recomp.dst->ops = SRA;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensra();
#endif
}

static void RSLLV()
{
    g_recomp.dst->ops = SLLV;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensllv();
#endif
}

static void RSRLV()
{
    g_recomp.dst->ops = SRLV;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensrlv();
#endif
}

static void RSRAV()
{
    g_recomp.dst->ops = SRAV;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensrav();
#endif
}

static void RJR()
{
    g_recomp.dst->ops = JR;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genjr();
#endif
}

static void RJALR()
{
    g_recomp.dst->ops = JALR;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genjalr();
#endif
}

static void RSYSCALL()
{
    g_recomp.dst->ops = SYSCALL;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensyscall();
#endif
}

static void RBREAK()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RSYNC()
{
    g_recomp.dst->ops = SYNC;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensync();
#endif
}

static void RMFHI()
{
    g_recomp.dst->ops = MFHI;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genmfhi();
#endif
}

static void RMTHI()
{
    g_recomp.dst->ops = MTHI;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmthi();
#endif
}

static void RMFLO()
{
    g_recomp.dst->ops = MFLO;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genmflo();
#endif
}

static void RMTLO()
{
    g_recomp.dst->ops = MTLO;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmtlo();
#endif
}

static void RDSLLV()
{
    g_recomp.dst->ops = DSLLV;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsllv();
#endif
}

static void RDSRLV()
{
    g_recomp.dst->ops = DSRLV;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsrlv();
#endif
}

static void RDSRAV()
{
    g_recomp.dst->ops = DSRAV;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsrav();
#endif
}

static void RMULT()
{
    g_recomp.dst->ops = MULT;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmult();
#endif
}

static void RMULTU()
{
    g_recomp.dst->ops = MULTU;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmultu();
#endif
}

static void RDIV()
{
    g_recomp.dst->ops = DIV;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendiv();
#endif
}

static void RDIVU()
{
    g_recomp.dst->ops = DIVU;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendivu();
#endif
}

static void RDMULT()
{
    g_recomp.dst->ops = DMULT;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendmult();
#endif
}

static void RDMULTU()
{
    g_recomp.dst->ops = DMULTU;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendmultu();
#endif
}

static void RDDIV()
{
    g_recomp.dst->ops = DDIV;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genddiv();
#endif
}

static void RDDIVU()
{
    g_recomp.dst->ops = DDIVU;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genddivu();
#endif
}

static void RADD()
{
    g_recomp.dst->ops = ADD;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genadd();
#endif
}

static void RADDU()
{
    g_recomp.dst->ops = ADDU;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genaddu();
#endif
}

static void RSUB()
{
    g_recomp.dst->ops = SUB;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensub();
#endif
}

static void RSUBU()
{
    g_recomp.dst->ops = SUBU;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensubu();
#endif
}

static void RAND()
{
    g_recomp.dst->ops = AND;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genand();
#endif
}

static void ROR()
{
    g_recomp.dst->ops = OR;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genor();
#endif
}

static void RXOR()
{
    g_recomp.dst->ops = XOR;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genxor();
#endif
}

static void RNOR()
{
    g_recomp.dst->ops = NOR;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gennor();
#endif
}

static void RSLT()
{
    g_recomp.dst->ops = SLT;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genslt();
#endif
}

static void RSLTU()
{
    g_recomp.dst->ops = SLTU;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensltu();
#endif
}

static void RDADD()
{
    g_recomp.dst->ops = DADD;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendadd();
#endif
}

static void RDADDU()
{
    g_recomp.dst->ops = DADDU;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendaddu();
#endif
}

static void RDSUB()
{
    g_recomp.dst->ops = DSUB;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsub();
#endif
}

static void RDSUBU()
{
    g_recomp.dst->ops = DSUBU;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsubu();
#endif
}

static void RTGE()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTGEU()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTLT()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTLTU()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTEQ()
{
    g_recomp.dst->ops = TEQ;
    recompile_standard_r_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genteq();
#endif
}

static void RTNE()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RDSLL()
{
    g_recomp.dst->ops = DSLL;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsll();
#endif
}

static void RDSRL()
{
    g_recomp.dst->ops = DSRL;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsrl();
#endif
}

static void RDSRA()
{
    g_recomp.dst->ops = DSRA;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsra();
#endif
}

static void RDSLL32()
{
    g_recomp.dst->ops = DSLL32;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsll32();
#endif
}

static void RDSRL32()
{
    g_recomp.dst->ops = DSRL32;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsrl32();
#endif
}

static void RDSRA32()
{
    g_recomp.dst->ops = DSRA32;
    recompile_standard_r_type();
    if (g_recomp.dst->f.r.rd == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendsra32();
#endif
}

static constexpr void (*recomp_special[64])(void) = {RSLL, RSV, RSRL, RSRA, RSLLV, RSV, RSRLV, RSRAV, RJR, RJALR, RSV,
    RSV, RSYSCALL, RBREAK, RSV, RSYNC, RMFHI, RMTHI, RMFLO, RMTLO, RDSLLV, RSV, RDSRLV, RDSRAV, RMULT, RMULTU, RDIV,
    RDIVU, RDMULT, RDMULTU, RDDIV, RDDIVU, RADD, RADDU, RSUB, RSUBU, RAND, ROR, RXOR, RNOR, RSV, RSV, RSLT, RSLTU,
    RDADD, RDADDU, RDSUB, RDSUBU, RTGE, RTGEU, RTLT, RTLTU, RTEQ, RSV, RTNE, RSV, RDSLL, RSV, RDSRL, RDSRA, RDSLL32,
    RSV, RDSRL32, RDSRA32};

//-------------------------------------------------------------------------
//                                   REGIMM
//-------------------------------------------------------------------------

static void RBLTZ()
{
    uint32_t target;
    g_recomp.dst->ops = BLTZ;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BLTZ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbltz_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbltz();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BLTZ_OUT;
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
    g_recomp.dst->ops = BGEZ;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BGEZ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgez_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgez();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BGEZ_OUT;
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
    g_recomp.dst->ops = BLTZL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BLTZL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbltzl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbltzl();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BLTZL_OUT;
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
    g_recomp.dst->ops = BGEZL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BGEZL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgezl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgezl();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BGEZL_OUT;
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
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTGEIU()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTLTI()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTLTIU()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTEQI()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RTNEI()
{
    g_recomp.dst->ops = NI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RBLTZAL()
{
    uint32_t target;
    g_recomp.dst->ops = BLTZAL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BLTZAL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbltzal_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbltzal();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BLTZAL_OUT;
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
    g_recomp.dst->ops = BGEZAL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BGEZAL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgezal_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgezal();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BGEZAL_OUT;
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
    g_recomp.dst->ops = BLTZALL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BLTZALL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbltzall_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbltzall();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BLTZALL_OUT;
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
    g_recomp.dst->ops = BGEZALL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BGEZALL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgezall_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgezall();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BGEZALL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbgezall_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbgezall();
#endif
}

static constexpr void (*recomp_regimm[32])(void) = {RBLTZ, RBGEZ, RBLTZL, RBGEZL, RSV, RSV, RSV, RSV, RTGEI, RTGEIU,
    RTLTI, RTLTIU, RTEQI, RSV, RTNEI, RSV, RBLTZAL, RBGEZAL, RBLTZALL, RBGEZALL, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                     TLB
//-------------------------------------------------------------------------

static void RTLBR()
{
    g_recomp.dst->ops = TLBR;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentlbr();
#endif
}

static void RTLBWI()
{
    g_recomp.dst->ops = TLBWI;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentlbwi();
#endif
}

static void RTLBWR()
{
    g_recomp.dst->ops = TLBWR;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentlbwr();
#endif
}

static void RTLBP()
{
    g_recomp.dst->ops = TLBP;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentlbp();
#endif
}

static void RERET()
{
    g_recomp.dst->ops = ERET;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) generet();
#endif
}

static constexpr void (*recomp_tlb[64])(void) = {RSV, RTLBR, RTLBWI, RSV, RSV, RSV, RTLBWR, RSV, RTLBP, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RERET, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                    COP0
//-------------------------------------------------------------------------

static void RMFC0()
{
    g_recomp.dst->ops = MFC0;
    recompile_standard_r_type();
    g_recomp.dst->f.r.rd = (int64_t *)(g_r4300.reg_cop0 + ((g_recomp.src >> 11) & 0x1F));
    g_recomp.dst->f.r.nrd = (g_recomp.src >> 11) & 0x1F;
    if (g_recomp.dst->f.r.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genmfc0();
#endif
}

static void RMTC0()
{
    g_recomp.dst->ops = MTC0;
    recompile_standard_r_type();
    g_recomp.dst->f.r.nrd = (g_recomp.src >> 11) & 0x1F;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmtc0();
#endif
}

static void RTLB()
{
    recomp_tlb[(g_recomp.src & 0x3F)]();
}

static constexpr void (*recomp_cop0[32])(void) = {RMFC0, RSV, RSV, RSV, RMTC0, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RTLB, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                     BC
//-------------------------------------------------------------------------

static void RBC1F()
{
    uint32_t target;
    g_recomp.dst->ops = BC1F;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BC1F_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbc1f_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbc1f();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BC1F_OUT;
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
    g_recomp.dst->ops = BC1T;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BC1T_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbc1t_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbc1t();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BC1T_OUT;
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
    g_recomp.dst->ops = BC1FL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BC1FL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbc1fl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbc1fl();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BC1FL_OUT;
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
    g_recomp.dst->ops = BC1TL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BC1TL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbc1tl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbc1tl();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BC1TL_OUT;
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (g_r4300.dynacore) genbc1tl_out();
#endif
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genbc1tl();
#endif
}

static constexpr void (*recomp_bc[4])(void) = {RBC1F, RBC1T, RBC1FL, RBC1TL};

//-------------------------------------------------------------------------
//                                     S
//-------------------------------------------------------------------------

static void RADD_S()
{
    g_recomp.dst->ops = ADD_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genadd_s();
#endif
}

static void RSUB_S()
{
    g_recomp.dst->ops = SUB_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensub_s();
#endif
}

static void RMUL_S()
{
    g_recomp.dst->ops = MUL_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmul_s();
#endif
}

static void RDIV_S()
{
    g_recomp.dst->ops = DIV_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendiv_s();
#endif
}

static void RSQRT_S()
{
    g_recomp.dst->ops = SQRT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensqrt_s();
#endif
}

static void RABS_S()
{
    g_recomp.dst->ops = ABS_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genabs_s();
#endif
}

static void RMOV_S()
{
    g_recomp.dst->ops = MOV_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmov_s();
#endif
}

static void RNEG_S()
{
    g_recomp.dst->ops = NEG_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genneg_s();
#endif
}

static void RROUND_L_S()
{
    g_recomp.dst->ops = ROUND_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genround_l_s();
#endif
}

static void RTRUNC_L_S()
{
    g_recomp.dst->ops = TRUNC_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentrunc_l_s();
#endif
}

static void RCEIL_L_S()
{
    g_recomp.dst->ops = CEIL_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genceil_l_s();
#endif
}

static void RFLOOR_L_S()
{
    g_recomp.dst->ops = FLOOR_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfloor_l_s();
#endif
}

static void RROUND_W_S()
{
    g_recomp.dst->ops = ROUND_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genround_w_s();
#endif
}

static void RTRUNC_W_S()
{
    g_recomp.dst->ops = TRUNC_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentrunc_w_s();
#endif
}

static void RCEIL_W_S()
{
    g_recomp.dst->ops = CEIL_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genceil_w_s();
#endif
}

static void RFLOOR_W_S()
{
    g_recomp.dst->ops = FLOOR_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfloor_w_s();
#endif
}

static void RCVT_D_S()
{
    g_recomp.dst->ops = CVT_D_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_d_s();
#endif
}

static void RCVT_W_S()
{
    g_recomp.dst->ops = CVT_W_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_w_s();
#endif
}

static void RCVT_L_S()
{
    g_recomp.dst->ops = CVT_L_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_l_s();
#endif
}

static void RC_F_S()
{
    g_recomp.dst->ops = C_F_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_f_s();
#endif
}

static void RC_UN_S()
{
    g_recomp.dst->ops = C_UN_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_un_s();
#endif
}

static void RC_EQ_S()
{
    g_recomp.dst->ops = C_EQ_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_eq_s();
#endif
}

static void RC_UEQ_S()
{
    g_recomp.dst->ops = C_UEQ_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ueq_s();
#endif
}

static void RC_OLT_S()
{
    g_recomp.dst->ops = C_OLT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_olt_s();
#endif
}

static void RC_ULT_S()
{
    g_recomp.dst->ops = C_ULT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ult_s();
#endif
}

static void RC_OLE_S()
{
    g_recomp.dst->ops = C_OLE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ole_s();
#endif
}

static void RC_ULE_S()
{
    g_recomp.dst->ops = C_ULE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ule_s();
#endif
}

static void RC_SF_S()
{
    g_recomp.dst->ops = C_SF_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_sf_s();
#endif
}

static void RC_NGLE_S()
{
    g_recomp.dst->ops = C_NGLE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngle_s();
#endif
}

static void RC_SEQ_S()
{
    g_recomp.dst->ops = C_SEQ_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_seq_s();
#endif
}

static void RC_NGL_S()
{
    g_recomp.dst->ops = C_NGL_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngl_s();
#endif
}

static void RC_LT_S()
{
    g_recomp.dst->ops = C_LT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_lt_s();
#endif
}

static void RC_NGE_S()
{
    g_recomp.dst->ops = C_NGE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_nge_s();
#endif
}

static void RC_LE_S()
{
    g_recomp.dst->ops = C_LE_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_le_s();
#endif
}

static void RC_NGT_S()
{
    g_recomp.dst->ops = C_NGT_S;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngt_s();
#endif
}

static constexpr void (*recomp_s[64])(void) = {RADD_S, RSUB_S, RMUL_S, RDIV_S, RSQRT_S, RABS_S, RMOV_S, RNEG_S,
    RROUND_L_S, RTRUNC_L_S, RCEIL_L_S, RFLOOR_L_S, RROUND_W_S, RTRUNC_W_S, RCEIL_W_S, RFLOOR_W_S, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RCVT_D_S, RSV, RSV, RCVT_W_S, RCVT_L_S, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RC_F_S, RC_UN_S, RC_EQ_S, RC_UEQ_S, RC_OLT_S, RC_ULT_S, RC_OLE_S, RC_ULE_S,
    RC_SF_S, RC_NGLE_S, RC_SEQ_S, RC_NGL_S, RC_LT_S, RC_NGE_S, RC_LE_S, RC_NGT_S};

//-------------------------------------------------------------------------
//                                     D
//-------------------------------------------------------------------------

static void RADD_D()
{
    g_recomp.dst->ops = ADD_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genadd_d();
#endif
}

static void RSUB_D()
{
    g_recomp.dst->ops = SUB_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensub_d();
#endif
}

static void RMUL_D()
{
    g_recomp.dst->ops = MUL_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmul_d();
#endif
}

static void RDIV_D()
{
    g_recomp.dst->ops = DIV_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendiv_d();
#endif
}

static void RSQRT_D()
{
    g_recomp.dst->ops = SQRT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensqrt_d();
#endif
}

static void RABS_D()
{
    g_recomp.dst->ops = ABS_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genabs_d();
#endif
}

static void RMOV_D()
{
    g_recomp.dst->ops = MOV_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmov_d();
#endif
}

static void RNEG_D()
{
    g_recomp.dst->ops = NEG_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genneg_d();
#endif
}

static void RROUND_L_D()
{
    g_recomp.dst->ops = ROUND_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genround_l_d();
#endif
}

static void RTRUNC_L_D()
{
    g_recomp.dst->ops = TRUNC_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentrunc_l_d();
#endif
}

static void RCEIL_L_D()
{
    g_recomp.dst->ops = CEIL_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genceil_l_d();
#endif
}

static void RFLOOR_L_D()
{
    g_recomp.dst->ops = FLOOR_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfloor_l_d();
#endif
}

static void RROUND_W_D()
{
    g_recomp.dst->ops = ROUND_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genround_w_d();
#endif
}

static void RTRUNC_W_D()
{
    g_recomp.dst->ops = TRUNC_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gentrunc_w_d();
#endif
}

static void RCEIL_W_D()
{
    g_recomp.dst->ops = CEIL_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genceil_w_d();
#endif
}

static void RFLOOR_W_D()
{
    g_recomp.dst->ops = FLOOR_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genfloor_w_d();
#endif
}

static void RCVT_S_D()
{
    g_recomp.dst->ops = CVT_S_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_s_d();
#endif
}

static void RCVT_W_D()
{
    g_recomp.dst->ops = CVT_W_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_w_d();
#endif
}

static void RCVT_L_D()
{
    g_recomp.dst->ops = CVT_L_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_l_d();
#endif
}

static void RC_F_D()
{
    g_recomp.dst->ops = C_F_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_f_d();
#endif
}

static void RC_UN_D()
{
    g_recomp.dst->ops = C_UN_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_un_d();
#endif
}

static void RC_EQ_D()
{
    g_recomp.dst->ops = C_EQ_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_eq_d();
#endif
}

static void RC_UEQ_D()
{
    g_recomp.dst->ops = C_UEQ_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ueq_d();
#endif
}

static void RC_OLT_D()
{
    g_recomp.dst->ops = C_OLT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_olt_d();
#endif
}

static void RC_ULT_D()
{
    g_recomp.dst->ops = C_ULT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ult_d();
#endif
}

static void RC_OLE_D()
{
    g_recomp.dst->ops = C_OLE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ole_d();
#endif
}

static void RC_ULE_D()
{
    g_recomp.dst->ops = C_ULE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ule_d();
#endif
}

static void RC_SF_D()
{
    g_recomp.dst->ops = C_SF_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_sf_d();
#endif
}

static void RC_NGLE_D()
{
    g_recomp.dst->ops = C_NGLE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngle_d();
#endif
}

static void RC_SEQ_D()
{
    g_recomp.dst->ops = C_SEQ_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_seq_d();
#endif
}

static void RC_NGL_D()
{
    g_recomp.dst->ops = C_NGL_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngl_d();
#endif
}

static void RC_LT_D()
{
    g_recomp.dst->ops = C_LT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_lt_d();
#endif
}

static void RC_NGE_D()
{
    g_recomp.dst->ops = C_NGE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_nge_d();
#endif
}

static void RC_LE_D()
{
    g_recomp.dst->ops = C_LE_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_le_d();
#endif
}

static void RC_NGT_D()
{
    g_recomp.dst->ops = C_NGT_D;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genc_ngt_d();
#endif
}

static constexpr void (*recomp_d[64])(void) = {RADD_D, RSUB_D, RMUL_D, RDIV_D, RSQRT_D, RABS_D, RMOV_D, RNEG_D,
    RROUND_L_D, RTRUNC_L_D, RCEIL_L_D, RFLOOR_L_D, RROUND_W_D, RTRUNC_W_D, RCEIL_W_D, RFLOOR_W_D, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RCVT_S_D, RSV, RSV, RSV, RCVT_W_D, RCVT_L_D, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RC_F_D, RC_UN_D, RC_EQ_D, RC_UEQ_D, RC_OLT_D, RC_ULT_D, RC_OLE_D, RC_ULE_D,
    RC_SF_D, RC_NGLE_D, RC_SEQ_D, RC_NGL_D, RC_LT_D, RC_NGE_D, RC_LE_D, RC_NGT_D};

//-------------------------------------------------------------------------
//                                     W
//-------------------------------------------------------------------------

static void RCVT_S_W()
{
    g_recomp.dst->ops = CVT_S_W;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_s_w();
#endif
}

static void RCVT_D_W()
{
    g_recomp.dst->ops = CVT_D_W;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_d_w();
#endif
}

static constexpr void (*recomp_w[64])(void) = {RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RCVT_S_W, RCVT_D_W, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                     L
//-------------------------------------------------------------------------

static void RCVT_S_L()
{
    g_recomp.dst->ops = CVT_S_L;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_s_l();
#endif
}

static void RCVT_D_L()
{
    g_recomp.dst->ops = CVT_D_L;
    recompile_standard_cf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencvt_d_l();
#endif
}

static constexpr void (*recomp_l[64])(void) = {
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
    g_recomp.dst->ops = MFC1;
    recompile_standard_r_type();
    g_recomp.dst->f.r.nrd = (g_recomp.src >> 11) & 0x1F;
    if (g_recomp.dst->f.r.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genmfc1();
#endif
}

static void RDMFC1()
{
    g_recomp.dst->ops = DMFC1;
    recompile_standard_r_type();
    g_recomp.dst->f.r.nrd = (g_recomp.src >> 11) & 0x1F;
    if (g_recomp.dst->f.r.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendmfc1();
#endif
}

static void RCFC1()
{
    g_recomp.dst->ops = CFC1;
    recompile_standard_r_type();
    g_recomp.dst->f.r.nrd = (g_recomp.src >> 11) & 0x1F;
    if (g_recomp.dst->f.r.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gencfc1();
#endif
}

static void RMTC1()
{
    g_recomp.dst->ops = MTC1;
    recompile_standard_r_type();
    g_recomp.dst->f.r.nrd = (g_recomp.src >> 11) & 0x1F;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genmtc1();
#endif
}

static void RDMTC1()
{
    g_recomp.dst->ops = DMTC1;
    recompile_standard_r_type();
    g_recomp.dst->f.r.nrd = (g_recomp.src >> 11) & 0x1F;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gendmtc1();
#endif
}

static void RCTC1()
{
    g_recomp.dst->ops = CTC1;
    recompile_standard_r_type();
    g_recomp.dst->f.r.nrd = (g_recomp.src >> 11) & 0x1F;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genctc1();
#endif
}

static void RBC()
{
    recomp_bc[((g_recomp.src >> 16) & 3)]();
}

static void RS()
{
    recomp_s[(g_recomp.src & 0x3F)]();
}

static void RD()
{
    recomp_d[(g_recomp.src & 0x3F)]();
}

static void RW()
{
    recomp_w[(g_recomp.src & 0x3F)]();
}

static void RL()
{
    recomp_l[(g_recomp.src & 0x3F)]();
}

static constexpr void (*recomp_cop1[32])(void) = {RMFC1, RDMFC1, RCFC1, RSV, RMTC1, RDMTC1, RCTC1, RSV, RBC, RSV, RSV,
    RSV, RSV, RSV, RSV, RSV, RS, RD, RSV, RSV, RW, RL, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV, RSV};

//-------------------------------------------------------------------------
//                                   R4300
//-------------------------------------------------------------------------

static void RSPECIAL()
{
    recomp_special[(g_recomp.src & 0x3F)]();
}

static void RREGIMM()
{
    recomp_regimm[((g_recomp.src >> 16) & 0x1F)]();
}

static void RJ()
{
    uint32_t target;
    g_recomp.dst->ops = J_OUT;
    recompile_standard_j_type();
    target = (g_recomp.dst->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = J_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genj_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genj();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = J_OUT;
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
    g_recomp.dst->ops = JAL_OUT;
    recompile_standard_j_type();
    target = (g_recomp.dst->f.j.inst_index << 2) | (g_recomp.dst->addr & 0xF0000000);
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = JAL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genjal_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genjal();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = JAL_OUT;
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
    g_recomp.dst->ops = BEQ;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BEQ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbeq_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbeq();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BEQ_OUT;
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
    g_recomp.dst->ops = BNE;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BNE_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbne_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbne();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BNE_OUT;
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
    g_recomp.dst->ops = BLEZ;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BLEZ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genblez_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genblez();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BLEZ_OUT;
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
    g_recomp.dst->ops = BGTZ;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BGTZ_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgtz_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgtz();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BGTZ_OUT;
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
    g_recomp.dst->ops = ADDI;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genaddi();
#endif
}

static void RADDIU()
{
    g_recomp.dst->ops = ADDIU;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genaddiu();
#endif
}

static void RSLTI()
{
    g_recomp.dst->ops = SLTI;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genslti();
#endif
}

static void RSLTIU()
{
    g_recomp.dst->ops = SLTIU;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensltiu();
#endif
}

static void RANDI()
{
    g_recomp.dst->ops = ANDI;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genandi();
#endif
}

static void RORI()
{
    g_recomp.dst->ops = ORI;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genori();
#endif
}

static void RXORI()
{
    g_recomp.dst->ops = XORI;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genxori();
#endif
}

static void RLUI()
{
    g_recomp.dst->ops = LUI;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlui();
#endif
}

static void RCOP0()
{
    recomp_cop0[((g_recomp.src >> 21) & 0x1F)]();
}

static void RCOP1()
{
    recomp_cop1[((g_recomp.src >> 21) & 0x1F)]();
}

static void RBEQL()
{
    uint32_t target;
    g_recomp.dst->ops = BEQL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BEQL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbeql_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbeql();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BEQL_OUT;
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
    g_recomp.dst->ops = BNEL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BNEL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbnel_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbnel();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BNEL_OUT;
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
    g_recomp.dst->ops = BLEZL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BLEZL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genblezl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genblezl();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BLEZL_OUT;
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
    g_recomp.dst->ops = BGTZL;
    recompile_standard_i_type();
    target = g_recomp.dst->addr + g_recomp.dst->f.i.immediate * 4 + 4;
    if (target == g_recomp.dst->addr)
    {
        if (g_recompi.check_nop)
        {
            g_recomp.dst->ops = BGTZL_IDLE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (g_r4300.dynacore) genbgtzl_idle();
#endif
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        else if (g_r4300.dynacore)
            genbgtzl();
#endif
    }
    else if (!g_r4300.interpcore && (target < g_recomp.dst_block->start || target >= g_recomp.dst_block->end ||
                                        g_recomp.dst->addr == (g_recomp.dst_block->end - 4)))
    {
        g_recomp.dst->ops = BGTZL_OUT;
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
    g_recomp.dst->ops = DADDI;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendaddi();
#endif
}

static void RDADDIU()
{
    g_recomp.dst->ops = DADDIU;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gendaddiu();
#endif
}

static void RLDL()
{
    g_recomp.dst->ops = LDL;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genldl();
#endif
}

static void RLDR()
{
    g_recomp.dst->ops = LDR;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genldr();
#endif
}

static void RLB()
{
    g_recomp.dst->ops = LB;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlb();
#endif
}

static void RLH()
{
    g_recomp.dst->ops = LH;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlh();
#endif
}

static void RLWL()
{
    g_recomp.dst->ops = LWL;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlwl();
#endif
}

static void RLW()
{
    g_recomp.dst->ops = LW;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlw();
#endif
}

static void RLBU()
{
    g_recomp.dst->ops = LBU;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlbu();
#endif
}

static void RLHU()
{
    g_recomp.dst->ops = LHU;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlhu();
#endif
}

static void RLWR()
{
    g_recomp.dst->ops = LWR;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlwr();
#endif
}

static void RLWU()
{
    g_recomp.dst->ops = LWU;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genlwu();
#endif
}

static void RSB()
{
    g_recomp.dst->ops = SB;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensb();
#endif
}

static void RSH()
{
    g_recomp.dst->ops = SH;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensh();
#endif
}

static void RSWL()
{
    g_recomp.dst->ops = SWL;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genswl();
#endif
}

static void RSW()
{
    g_recomp.dst->ops = SW;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensw();
#endif
}

static void RSDL()
{
    g_recomp.dst->ops = SDL;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensdl();
#endif
}

static void RSDR()
{
    g_recomp.dst->ops = SDR;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensdr();
#endif
}

static void RSWR()
{
    g_recomp.dst->ops = SWR;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genswr();
#endif
}

static void RCACHE()
{
    g_recomp.dst->ops = CACHE;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gencache();
#endif
}

static void RLL()
{
    g_recomp.dst->ops = LL;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genll();
#endif
}

static void RLWC1()
{
    g_recomp.dst->ops = LWC1;
    recompile_standard_lf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genlwc1();
#endif
}

static void RLLD()
{
    g_recomp.dst->ops = NI;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RLDC1()
{
    g_recomp.dst->ops = LDC1;
    recompile_standard_lf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genldc1();
#endif
}

static void RLD()
{
    g_recomp.dst->ops = LD;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        genld();
#endif
}

static void RSC()
{
    g_recomp.dst->ops = SC;
    recompile_standard_i_type();
    if (g_recomp.dst->f.i.rt == g_r4300.reg) RNOP();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (g_r4300.dynacore)
        gensc();
#endif
}

static void RSWC1()
{
    g_recomp.dst->ops = SWC1;
    recompile_standard_lf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genswc1();
#endif
}

static void RSCD()
{
    g_recomp.dst->ops = NI;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) genni();
#endif
}

static void RSDC1()
{
    g_recomp.dst->ops = SDC1;
    recompile_standard_lf_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensdc1();
#endif
}

static void RSD()
{
    g_recomp.dst->ops = SD;
    recompile_standard_i_type();
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) gensd();
#endif
}

static constexpr void (*recomp_ops[64])(void) = {RSPECIAL, RREGIMM, RJ, RJAL, RBEQ, RBNE, RBLEZ, RBGTZ, RADDI, RADDIU,
    RSLTI, RSLTIU, RANDI, RORI, RXORI, RLUI, RCOP0, RCOP1, RSV, RSV, RBEQL, RBNEL, RBLEZL, RBGTZL, RDADDI, RDADDIU,
    RLDL, RLDR, RSV, RSV, RSV, RSV, RLB, RLH, RLWL, RLW, RLBU, RLHU, RLWR, RLWU, RSB, RSH, RSWL, RSW, RSDL, RSDR, RSWR,
    RCACHE, RLL, RLWC1, RSV, RSV, RLLD, RLDC1, RSV, RLD, RSC, RSWC1, RSV, RSV, RSCD, RSDC1, RSV, RSD};

/**********************************************************************
 ******************** initialize an empty block ***********************
 **********************************************************************/
void init_block(int32_t *source, precomp_block *block)
{
    int32_t i, length, already_exist = 1;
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
            g_dynarec.assembler.max_code_length = CODE_BLOCK_SIZE;
        }
        else
            g_dynarec.assembler.max_code_length = block->max_code_length;
        g_dynarec.assembler.code_length = 0;
        g_dynarec.assembler.inst_pointer = &block->code;

        if (block->jumps_table)
        {
            free(block->jumps_table);
            block->jumps_table = NULL;
        }
        init_assembler(NULL, 0);
        init_cache(block->block);
#if defined(_M_X64) || defined(__x86_64__)
        block->interrupt_delivery_offset = 0;
        stub_size = gen_not_compiled_stubs(block->block, length);
#endif
    }
#endif

#if !defined(MUPEN64RR_ENABLE_DYNAREC) || (!defined(_M_X64) && !defined(__x86_64__))
    if (already_exist)
    {
        g_dynarec.assembler.code_length = g_recompi.init_length;
        stub_size = length ? g_dynarec.assembler.code_length / length : 0;
    }
#endif
    for (i = 0; i < length; i++)
    {
        g_recomp.dst = block->block + i;
        if (!already_exist) g_recomp.dst->addr = block->start + i * 4;
        g_recomp.dst->reg_cache_infos.need_map = 0;
        g_recomp.dst->ops = NOTCOMPILED;
        g_recomp.dst->local_addr = i * stub_size;
#if defined(MUPEN64RR_ENABLE_DYNAREC) && (defined(_M_IX86) || defined(__i386__))
        if (g_r4300.dynacore && !already_exist) gennotcompiled();
#endif
    }
#if !defined(MUPEN64RR_ENABLE_DYNAREC) || (!defined(_M_X64) && !defined(__x86_64__))
    if (!already_exist) g_recompi.init_length = g_dynarec.assembler.code_length;
#endif
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        free_all_registers();
        // passe2(block->block, 0, i, block);
        block->code_length = g_dynarec.assembler.code_length;
        block->max_code_length = g_dynarec.assembler.max_code_length;
        free_assembler(&block->jumps_table, &block->jumps_number);
        g_core->log_trace(std::format("[Dynarec] stubs block={:#010x} guest_slots={} code_bytes={} capacity_bytes={}",
            block->start, length, block->code_length, block->max_code_length));
    }
#endif

    /* here we're marking the block as a valid code even if it's not compiled
     * yet as the game should have already set up the code correctly.
     */
    g_r4300.invalid_code[block->start >> 12] = 0;

    // Recursive init_block calls overwrite the emitter cursor. Save the pointer
    // to this block's code field as well as the code pointer it holds.
#ifdef MUPEN64RR_ENABLE_DYNAREC
    DynarecState::AssemblerState saved_assembler{};
    unsigned char *saved_code_ptr = nullptr;
    if (g_r4300.dynacore)
    {
        saved_assembler = g_dynarec.assembler;
        saved_code_ptr = *g_dynarec.assembler.inst_pointer;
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

#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        g_dynarec.assembler = saved_assembler;
        *g_dynarec.assembler.inst_pointer = saved_code_ptr;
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
    g_recomp.dst_block = block;

    block->hash = 0;

#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore)
    {
        g_dynarec.assembler.code_length = block->code_length;
        g_dynarec.assembler.max_code_length = block->max_code_length;
        g_dynarec.assembler.inst_pointer = &block->code;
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

        g_recompi.source = source + i;
        g_recomp.src = source[i];
        if (!source[i + 1])
            g_recompi.check_nop = 1;
        else
            g_recompi.check_nop = 0;
        g_recomp.dst = block->block + i;
        g_recomp.dst->addr = block->start + i * 4;
        g_recomp.dst->reg_cache_infos.need_map = 0;
        g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
        recomp_ops[((g_recomp.src >> 26) & 0x3F)]();
        if (g_ctx.tl_active())
        {
            g_recomp.dst->s_ops = g_recomp.dst->ops;
            g_recomp.dst->ops = tracelog_log_interp_ops;
            g_recomp.dst->src = g_recomp.src;
        }
        g_recomp.dst = block->block + i;
        /*if ((g_recomp.dst+1)->ops != NOTCOMPILED && !g_recompi.delay_slot_compiled &&
            i < length)
          {
             #ifdef MUPEN64RR_ENABLE_DYNAREC
if (dynacore) genlink_subblock();
#endif
             finished = 2;
          }*/
        if (g_recompi.delay_slot_compiled)
        {
            g_recompi.delay_slot_compiled--;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            free_all_registers();
#endif
        }

        if (i >= length - 2 + (length >> 2)) finished = 2;
        if (i >= (length - 1) && (block->start == 0xa4000000 || block->start >= 0xc0000000 || block->end < 0x80000000))
            finished = 2;
        if (g_recomp.dst->ops == ERET || finished == 1) finished = 2;
        if (/*i >= length &&*/
            (g_recomp.dst->ops == J || g_recomp.dst->ops == J_OUT || g_recomp.dst->ops == JR) &&
            !(i >= (length - 1) && (block->start >= 0xc0000000 || block->end < 0x80000000)))
            finished = 1;
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    const int32_t guest_slots = i - start;
#endif
    if (i >= length)
    {
        g_recomp.dst = block->block + i;
        g_recomp.dst->addr = block->start + i * 4;
        g_recomp.dst->reg_cache_infos.need_map = 0;
        g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
        RFIN_BLOCK();
        i++;
        if (i < length - 1 + (length >> 2)) // useful when last opcode is a jump
        {
            g_recomp.dst = block->block + i;
            g_recomp.dst->addr = block->start + i * 4;
            g_recomp.dst->reg_cache_infos.need_map = 0;
            g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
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
        const auto body_end = g_dynarec.assembler.code_length;
        passe2(block->block, start, i, block);
        block->code_length = g_dynarec.assembler.code_length;
        block->max_code_length = g_dynarec.assembler.max_code_length;
        free_assembler(&block->jumps_table, &block->jumps_number);
        g_core->log_trace(
            std::format("[Dynarec] compiled block={:#010x} entry={:#010x} guest_slots={} appended_bytes={} "
                        "body_bytes={} finalization_bytes={} code_bytes={} capacity_bytes={}",
                block->start, func, guest_slots, block->code_length - previous_length, body_end - previous_length,
                g_dynarec.assembler.code_length - body_end, block->code_length, block->max_code_length));
    }
#endif
}

int32_t is_jump()
{
    int32_t dyn = 0;
    int32_t jump = 0;
    if (g_r4300.dynacore) dyn = 1;
    if (dyn) g_r4300.dynacore = 0;
    recomp_ops[((g_recomp.src >> 26) & 0x3F)]();
    if (g_recomp.dst->ops == J || g_recomp.dst->ops == J_OUT || g_recomp.dst->ops == J_IDLE ||
        g_recomp.dst->ops == JAL || g_recomp.dst->ops == JAL_OUT || g_recomp.dst->ops == JAL_IDLE ||
        g_recomp.dst->ops == BEQ || g_recomp.dst->ops == BEQ_OUT || g_recomp.dst->ops == BEQ_IDLE ||
        g_recomp.dst->ops == BNE || g_recomp.dst->ops == BNE_OUT || g_recomp.dst->ops == BNE_IDLE ||
        g_recomp.dst->ops == BLEZ || g_recomp.dst->ops == BLEZ_OUT || g_recomp.dst->ops == BLEZ_IDLE ||
        g_recomp.dst->ops == BGTZ || g_recomp.dst->ops == BGTZ_OUT || g_recomp.dst->ops == BGTZ_IDLE ||
        g_recomp.dst->ops == BEQL || g_recomp.dst->ops == BEQL_OUT || g_recomp.dst->ops == BEQL_IDLE ||
        g_recomp.dst->ops == BNEL || g_recomp.dst->ops == BNEL_OUT || g_recomp.dst->ops == BNEL_IDLE ||
        g_recomp.dst->ops == BLEZL || g_recomp.dst->ops == BLEZL_OUT || g_recomp.dst->ops == BLEZL_IDLE ||
        g_recomp.dst->ops == BGTZL || g_recomp.dst->ops == BGTZL_OUT || g_recomp.dst->ops == BGTZL_IDLE ||
        g_recomp.dst->ops == JR || g_recomp.dst->ops == JALR || g_recomp.dst->ops == BLTZ ||
        g_recomp.dst->ops == BLTZ_OUT || g_recomp.dst->ops == BLTZ_IDLE || g_recomp.dst->ops == BGEZ ||
        g_recomp.dst->ops == BGEZ_OUT || g_recomp.dst->ops == BGEZ_IDLE || g_recomp.dst->ops == BLTZL ||
        g_recomp.dst->ops == BLTZL_OUT || g_recomp.dst->ops == BLTZL_IDLE || g_recomp.dst->ops == BGEZL ||
        g_recomp.dst->ops == BGEZL_OUT || g_recomp.dst->ops == BGEZL_IDLE || g_recomp.dst->ops == BLTZAL ||
        g_recomp.dst->ops == BLTZAL_OUT || g_recomp.dst->ops == BLTZAL_IDLE || g_recomp.dst->ops == BGEZAL ||
        g_recomp.dst->ops == BGEZAL_OUT || g_recomp.dst->ops == BGEZAL_IDLE || g_recomp.dst->ops == BLTZALL ||
        g_recomp.dst->ops == BLTZALL_OUT || g_recomp.dst->ops == BLTZALL_IDLE || g_recomp.dst->ops == BGEZALL ||
        g_recomp.dst->ops == BGEZALL_OUT || g_recomp.dst->ops == BGEZALL_IDLE || g_recomp.dst->ops == BC1F ||
        g_recomp.dst->ops == BC1F_OUT || g_recomp.dst->ops == BC1F_IDLE || g_recomp.dst->ops == BC1T ||
        g_recomp.dst->ops == BC1T_OUT || g_recomp.dst->ops == BC1T_IDLE || g_recomp.dst->ops == BC1FL ||
        g_recomp.dst->ops == BC1FL_OUT || g_recomp.dst->ops == BC1FL_IDLE || g_recomp.dst->ops == BC1TL ||
        g_recomp.dst->ops == BC1TL_OUT || g_recomp.dst->ops == BC1TL_IDLE)
        jump = 1;
    if (dyn) g_r4300.dynacore = 1;
    return jump;
}

/**********************************************************************
 ************ recompile only one opcode (use for delay slot) **********
 **********************************************************************/
bool delay_slot_is_nop()
{
    return g_recompi.check_nop != 0;
}

void recompile_opcode()
{
    g_recompi.source++;
    g_recomp.src = *g_recompi.source;
    g_recomp.dst++;
    g_recomp.dst->addr = (g_recomp.dst - 1)->addr + 4;
    g_recomp.dst->reg_cache_infos.need_map = 0;
    if (!is_jump())
        recomp_ops[((g_recomp.src >> 26) & 0x3F)]();
    else
        RNOP();
    g_recompi.delay_slot_compiled = 2;
}

/**********************************************************************
 ************** decode one opcode (for the interpreter) ***************
 **********************************************************************/
void prefetch_opcode(uint32_t op)
{
    g_recomp.dst = g_r4300.PC;
    g_recomp.src = op;
    recomp_ops[((g_recomp.src >> 26) & 0x3F)]();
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
