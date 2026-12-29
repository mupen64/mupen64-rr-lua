/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once
#include <R4300/Dynarec/AsmJitCode.hpp>
#include <R4300/Dynarec/AsmJitEncoder.hpp>

#include <cstdint>

namespace Core::Dynarec
{
inline constexpr int EAX = 0;
inline constexpr int ECX = 1;
inline constexpr int EDX = 2;
inline constexpr int EBX = 3;
inline constexpr int ESP = 4;
inline constexpr int EBP = 5;
inline constexpr int ESI = 6;
inline constexpr int EDI = 7;

inline constexpr int AX = 0;
inline constexpr int CX = 1;
inline constexpr int DX = 2;
inline constexpr int BX = 3;
inline constexpr int SP = 4;
inline constexpr int BP = 5;
inline constexpr int SI = 6;
inline constexpr int DI = 7;

inline constexpr int AL = 0;
inline constexpr int CL = 1;
inline constexpr int DL = 2;
inline constexpr int BL = 3;
inline constexpr int AH = 4;
inline constexpr int CH = 5;
inline constexpr int DH = 6;
inline constexpr int BH = 7;

void debug();

int32_t jne_rj(unsigned char saut = 0);
void jmp_imm(int32_t saut);
int32_t je_rj(unsigned char saut = 0);
void jmp(uint32_t mi_addr);
void je_near(uint32_t mi_addr);
void jne_near(uint32_t mi_addr);
void jge_near(uint32_t mi_addr);
int32_t jle_rj(unsigned char saut = 0);
int32_t jge_rj(unsigned char saut = 0);
void jle_near(uint32_t mi_addr);
void jne_near_rj(uint32_t saut);
int32_t jl_rj(unsigned char saut = 0);
void jl_near(uint32_t mi_addr);
int32_t jb_rj(unsigned char saut = 0);
int32_t ja_rj(unsigned char saut = 0);
int32_t jg_rj(unsigned char saut = 0);
void mov_reg32_reg32(uint32_t reg1, uint32_t reg2);
void jg_near(uint32_t mi_addr);
void je_near_rj(uint32_t saut);
void jge_near_rj(uint32_t saut);
void jl_near_rj(uint32_t saut);
void jle_near_rj(uint32_t saut);
int32_t jmp_imm_short(char saut = 0);
int32_t jbe_rj(unsigned char saut = 0);
int32_t jp_rj(unsigned char saut = 0);
int32_t jae_rj(unsigned char saut = 0);

inline asmjit::x86::Gpb byte_reg(int32_t id)
{
    // IDs 4 through 7 select the legacy high-byte registers in this backend.
    return id < 4 ? asmjit::x86::Gpb(asmjit::x86::gpb(id)) : asmjit::x86::Gpb(asmjit::x86::gpb_hi(id - 4));
}
} // namespace Core::Dynarec
