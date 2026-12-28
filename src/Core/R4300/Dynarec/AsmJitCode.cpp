/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AsmJitCode.hpp"

#include <R4300/Dynarec/Codegen.hpp>

#include <cassert>
#include <cstdlib>
#include <optional>

namespace Inst = asmjit::x86::Inst;

namespace
{
#if defined(_M_X64) || defined(__x86_64__)
constexpr asmjit::Arch host_arch = asmjit::Arch::kX64;
#else
constexpr asmjit::Arch host_arch = asmjit::Arch::kX86;
#endif

dynarec::AsmJitCode *g_active_code{};
std::optional<dynarec::AsmJitCode> g_block_code;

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
        dynarec::check_asmjit(create(&Code::new_section));
    }
    else
        dynarec::check_asmjit(code.newSection(&section, ".slow", SIZE_MAX, flags));
    return section;
}

template <typename Code> size_t flatten_code(Code &code)
{
    dynarec::check_asmjit(code.flatten());
    if constexpr (requires { code.resolve_cross_section_fixups(); })
    {
        dynarec::check_asmjit(code.resolve_cross_section_fixups());
        if (code.has_unresolved_fixups()) std::abort();
        return code.code_size();
    }
    else
    {
        dynarec::check_asmjit(code.resolveUnresolvedLinks());
        if (code.hasUnresolvedLinks()) std::abort();
        return code.codeSize();
    }
}

template <typename Code> void copy_code(Code &code, unsigned char *destination, size_t size)
{
    if constexpr (requires { code.copy_flattened_data(destination, size); })
        dynarec::check_asmjit(code.copy_flattened_data(destination, size));
    else
        dynarec::check_asmjit(code.copyFlattenedData(destination, size));
}
} // namespace

dynarec::AsmJitCode::AsmJitCode()
{
    activate();
}

dynarec::AsmJitCode::~AsmJitCode()
{
    deactivate();
}

void dynarec::AsmJitCode::activate()
{
    assert(!m_active);
    m_previous = g_active_code;
    m_output = g_dynarec.assembler.inst_pointer;
    m_start = g_dynarec.assembler.code_length;
    m_slow_section = nullptr;
    m_code.reset(asmjit::ResetPolicy::kSoft);
    check_asmjit(m_code.init(asmjit::Environment(host_arch)));
    check_asmjit(m_code.attach(&m_assembler));
    g_active_code = this;
    m_active = true;
}

void dynarec::AsmJitCode::deactivate()
{
    if (!m_active) return;
    assert(g_active_code == this);
    g_active_code = m_previous;
    m_previous = nullptr;
    m_active = false;
}

dynarec::AsmJitCode *dynarec::AsmJitCode::active()
{
    return g_active_code && g_active_code->m_output == g_dynarec.assembler.inst_pointer ? g_active_code : nullptr;
}

asmjit::Section *dynarec::AsmJitCode::slow_section()
{
    if (!m_slow_section) m_slow_section = new_slow_section(m_code);
    return m_slow_section;
}

int32_t dynarec::AsmJitCode::code_length() const
{
    const auto base = m_slow_section && current_section(m_assembler) == m_slow_section ? 0 : m_start;
    return static_cast<int32_t>(base + m_assembler.offset());
}

void dynarec::AsmJitCode::finish()
{
    assert(current_section(m_assembler) == text_section(m_code));
    if (m_slow_section)
    {
        // Guard the end of the main body against falling into a cold entry.
        emit(Inst::kIdUd2);
    }

    const auto size = flatten_code(m_code);
    const auto end = m_start + size;
    reserve_code_buffer(end);
    copy_code(m_code, *m_output + m_start, size);
    g_dynarec.assembler.code_length = static_cast<int32_t>(end);
}

asmjit::x86::Assembler *dynarec::active_assembler()
{
    auto *code = AsmJitCode::active();
    return code ? &code->assembler() : nullptr;
}

int32_t dynarec::current_code_length()
{
    if (auto *code = AsmJitCode::active()) return code->code_length();
    return g_dynarec.assembler.code_length;
}

void dynarec::begin_asmjit_block()
{
    if (!g_block_code)
        g_block_code.emplace();
    else
        g_block_code->activate();
}

asmjit::Label dynarec::code_label()
{
    return new_label(*active_assembler());
}

void dynarec::bind(const asmjit::Label &label)
{
    check_asmjit(active_assembler()->bind(label));
}

void dynarec::emit_short(asmjit::InstId id, const asmjit::Label &target)
{
    active_assembler()->short_();
    emit(id, target);
}

dynarec::SlowPath::SlowPath(const asmjit::Label &entry)
    : m_hot_section(current_section(*active_assembler())), m_hot_length(current_code_length()),
      m_continuation(code_label())
{
    bind(m_continuation);
    auto &code = *AsmJitCode::active();
    auto *section = code.slow_section();
    assert(m_hot_section != section);
    check_asmjit(code.assembler().section(section));
    if (code.assembler().offset() == 0) check_asmjit(code.assembler().align(asmjit::AlignMode::kCode, 16));
    bind(entry);
}

dynarec::SlowPath::~SlowPath()
{
    emit(Inst::kIdJmp, m_continuation);
    check_asmjit(active_assembler()->section(m_hot_section));
    g_dynarec.assembler.code_length = m_hot_length;
}
