/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core.hpp>

#include <asmjit/x86.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <span>

namespace Core::Dynarec
{
inline void check_asmjit(asmjit::Error error)
{
    if (error == asmjit::Error{}) [[likely]]
        return;

    g_params->log_error(std::format("[Dynarec] AsmJit error {}", static_cast<uint32_t>(error)));
    std::abort();
}

template <typename Assembler> asmjit::Label new_label(Assembler &assembler)
{
    if constexpr (requires { assembler.new_label(); })
        return assembler.new_label();
    else
        return assembler.newLabel();
}

template <typename Assembler> void rewind_encoder(Assembler &assembler)
{
    if constexpr (requires { assembler.set_offset(0); })
        check_asmjit(assembler.set_offset(0));
    else
        check_asmjit(assembler.setOffset(0));
}

template <typename Assembler> unsigned char *encoder_data(Assembler &assembler)
{
    if constexpr (requires { assembler.buffer_data(); })
        return assembler.buffer_data();
    else
        return assembler.bufferData();
}

template <typename Assembler> void embed_u64(Assembler &assembler, uint64_t value)
{
    if constexpr (requires { assembler.embed_uint64(value); })
        check_asmjit(assembler.embed_uint64(value));
    else
        check_asmjit(assembler.embedUInt64(value));
}

class AsmJitEncoder
{
  public:
    explicit AsmJitEncoder(asmjit::Arch arch)
    {
        check_asmjit(m_code.init(asmjit::Environment(arch)));
        check_asmjit(m_code.attach(&m_assembler));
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
AsmJitEncoder &instruction_encoder();
void append_code(std::span<const unsigned char> bytes);
asmjit::x86::Mem state_mem(const void *addr, uint32_t size);

asmjit::x86::Assembler *active_assembler();
int32_t current_code_length();

template <typename... Operands> void emit(asmjit::InstId id, const Operands &...operands)
{
    if (auto *assembler = active_assembler())
    {
        check_asmjit(assembler->emit(id, operands...));
        return;
    }
    append_code(instruction_encoder().encode(id, operands...));
}
} // namespace Core::Dynarec
