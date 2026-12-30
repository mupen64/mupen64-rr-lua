/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core.hpp>

#include <asmjit/x86.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>

// AsmJit renamed its methods between 1.14 (camelCase) and 1.25 (snake_case). These helpers work with both.

namespace Core::Dynarec
{
/** An SSE register. AsmJit 1.14 has a type for these, while 1.25 uses Vec. */
using Xmm = decltype(asmjit::x86::xmm(0));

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

template <typename Assembler> asmjit::Section *current_section(const Assembler &assembler)
{
    if constexpr (requires { assembler.current_section(); })
        return assembler.current_section();
    else
        return assembler.currentSection();
}

template <typename Code> asmjit::Section *text_section(Code &code)
{
    if constexpr (requires { code.text_section(); })
        return code.text_section();
    else
        return code.textSection();
}

template <typename Code> asmjit::Section *new_slow_section(Code &code)
{
    asmjit::Section *section{};
    constexpr auto flags = asmjit::SectionFlags::kExecutable;
    if constexpr (requires { code.text_section(); })
    {
        const auto create = [&]<typename Out, typename... Args>(asmjit::Error (Code::*method)(Out, Args...) noexcept) {
            return (code.*method)(Out(section), ".slow", SIZE_MAX, flags, 1, 0);
        };
        check_asmjit(create(&Code::new_section));
    }
    else
        check_asmjit(code.newSection(&section, ".slow", SIZE_MAX, flags));
    return section;
}

template <typename Section> void clear_virtual_size(Section *section)
{
    if constexpr (requires { section->set_virtual_size(0); })
        section->set_virtual_size(0);
    else
        section->setVirtualSize(0);
}

template <typename Code> void bind_text_label(Code &code, const asmjit::Label &label, uint64_t offset)
{
    constexpr uint32_t section_id = 0; // .text is always the first section.
    if constexpr (requires { code.bind_label(label, section_id, offset); })
        check_asmjit(code.bind_label(label, section_id, offset));
    else
        check_asmjit(code.bindLabel(label, section_id, offset));
}

template <typename Code> size_t flatten_code(Code &code)
{
    check_asmjit(code.flatten());
    if constexpr (requires { code.resolve_cross_section_fixups(); })
    {
        check_asmjit(code.resolve_cross_section_fixups());
        if (code.has_unresolved_fixups()) std::abort();
        return code.code_size();
    }
    else
    {
        check_asmjit(code.resolveUnresolvedLinks());
        if (code.hasUnresolvedLinks()) std::abort();
        return code.codeSize();
    }
}

template <typename Code> void copy_code(Code &code, unsigned char *destination, size_t size)
{
    if constexpr (requires { code.copy_flattened_data(destination, size); })
        check_asmjit(code.copy_flattened_data(destination, size));
    else
        check_asmjit(code.copyFlattenedData(destination, size));
}

template <typename Code> void set_error_handler(Code &code, asmjit::ErrorHandler &handler)
{
    if constexpr (requires { code.set_error_handler(&handler); })
        code.set_error_handler(&handler);
    else
        code.setErrorHandler(&handler);
}

template <typename Assembler> void enable_validation(Assembler &assembler)
{
    constexpr auto options = asmjit::DiagnosticOptions::kValidateAssembler;
    if constexpr (requires { assembler.add_diagnostic_options(options); })
        assembler.add_diagnostic_options(options);
    else
        assembler.addDiagnosticOptions(options);
}
} // namespace Core::Dynarec
