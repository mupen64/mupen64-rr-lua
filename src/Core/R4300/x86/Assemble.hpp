/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once
#include <R4300/Dynarec/AsmJitEncoder.hpp>

#include <cstdint>

#define EAX 0
#define ECX 1
#define EDX 2
#define EBX 3
#define ESP 4
#define EBP 5
#define ESI 6
#define EDI 7

#define AX 0
#define CX 1
#define DX 2
#define BX 3
#define SP 4
#define BP 5
#define SI 6
#define DI 7

#define AL 0
#define CL 1
#define DL 2
#define BL 3
#define AH 4
#define CH 5
#define DH 6
#define BH 7

void debug();

int32_t jne_rj(unsigned char saut = 0);
void rj_patch(int32_t disp_pos);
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

namespace dynarec
{
class AsmJitCode
{
  public:
    AsmJitCode();
    ~AsmJitCode();

    AsmJitCode(const AsmJitCode &) = delete;
    AsmJitCode &operator=(const AsmJitCode &) = delete;

    [[nodiscard]] static AsmJitCode *active();
    [[nodiscard]] asmjit::x86::Assembler &assembler() { return m_assembler; }
    [[nodiscard]] int32_t code_length() const;
    void activate();
    void deactivate();
    void finish();

  private:
    AsmJitCode *m_previous{};
    bool m_active{};
    unsigned char **m_output{};
    int32_t m_start{};
    asmjit::CodeHolder m_code;
    asmjit::x86::Assembler m_assembler;
};

void begin_asmjit_block();
asmjit::Label code_label();
void bind(const asmjit::Label &label);
void emit_short(asmjit::InstId id, const asmjit::Label &target);

inline asmjit::x86::Gpb byte_reg(int32_t id)
{
    // IDs 4 through 7 select the legacy high-byte registers in this backend.
    return id < 4 ? asmjit::x86::Gpb(asmjit::x86::gpb(id)) : asmjit::x86::Gpb(asmjit::x86::gpb_hi(id - 4));
}
} // namespace dynarec
