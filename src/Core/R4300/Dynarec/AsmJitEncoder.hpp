/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Dynarec/AsmJitCompat.hpp>
#include <R4300/Dynarec/AsmJitErrorHandler.hpp>

#include <asmjit/x86.h>

#include <cassert>
#include <cstdint>
#include <cstring>
#include <span>

namespace Core::Dynarec
{
class AsmJitEncoder
{
  public:
    explicit AsmJitEncoder(asmjit::Arch arch)
    {
        init_code_holder(m_code, m_assembler, arch);
        m_origin = new_label(m_assembler);
        check_asmjit(m_assembler.bind(m_origin));
    }

    asmjit::x86::Assembler &begin()
    {
        rewind_encoder(m_assembler);
        return m_assembler;
    }

    std::span<unsigned char> bytes() { return {encoder_data(m_assembler), m_assembler.offset()}; }

    template <typename... Operands>
    std::span<const unsigned char> encode(asmjit::InstId id, const Operands &...operands)
    {
        check_asmjit(begin().emit(id, operands...));
        return bytes();
    }

    template <typename Displacement>
    std::span<const unsigned char> encode_relative(asmjit::InstId id, Displacement displacement)
    {
        auto &assembler = begin();
        if constexpr (sizeof(Displacement) == 1)
            assembler.short_();
        else
            assembler.long_();

        check_asmjit(assembler.emit(id, m_origin));
        auto code = bytes();
        std::memcpy(code.data() + code.size() - sizeof(displacement), &displacement, sizeof(displacement));
        return code;
    }

  private:
    asmjit::CodeHolder m_code;
    asmjit::x86::Assembler m_assembler;
    asmjit::Label m_origin;
};
#if defined(_M_IX86) || defined(__i386__)
AsmJitEncoder &instruction_encoder();
void append_code(std::span<const unsigned char> bytes);
#endif
asmjit::x86::Mem state_mem(const void *addr, uint32_t size);

asmjit::x86::Assembler *active_assembler();
int32_t current_code_length();

template <typename... Operands> void emit(asmjit::InstId id, const Operands &...operands)
{
    auto *assembler = active_assembler();
#if defined(_M_X64) || defined(__x86_64__)
    assert(assembler);
#else
    if (!assembler)
    {
        append_code(instruction_encoder().encode(id, operands...));
        return;
    }
#endif
    check_asmjit(assembler->emit(id, operands...));
}
} // namespace Core::Dynarec
