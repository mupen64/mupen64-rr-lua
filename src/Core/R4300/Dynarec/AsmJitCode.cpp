/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AsmJitCode.hpp"

#include <R4300/Dynarec/AsmJitCompat.hpp>
#include <R4300/Dynarec/AsmJitErrorHandler.hpp>
#include <R4300/Dynarec/Codegen.hpp>

#include <cassert>
#include <optional>

namespace Core::Dynarec
{
namespace Inst = asmjit::x86::Inst;

namespace
{
#if defined(_M_X64) || defined(__x86_64__)
constexpr asmjit::Arch host_arch = asmjit::Arch::kX64;
#else
constexpr asmjit::Arch host_arch = asmjit::Arch::kX86;
#endif

AsmJitCode *g_active_code{};
std::optional<AsmJitCode> g_block_code;
} // namespace

AsmJitCode::AsmJitCode()
{
    activate();
}

AsmJitCode::~AsmJitCode()
{
    deactivate();
}

void AsmJitCode::activate()
{
    assert(!m_active);
    m_previous = g_active_code;
    m_output = g_state.assembler.inst_pointer;
    m_start = g_state.assembler.code_length;
    m_slow_section = nullptr;
    m_code.reset(asmjit::ResetPolicy::kSoft);
    init_code_holder(m_code, m_assembler, host_arch);
    // AsmJit 1.25 keeps the previous fragment's size across a soft reset, which would pad this one.
    clear_virtual_size(text_section(m_code));
    g_active_code = this;
    m_active = true;
}

void AsmJitCode::deactivate()
{
    if (!m_active) return;
    assert(g_active_code == this);
    g_active_code = m_previous;
    m_previous = nullptr;
    m_active = false;
}

AsmJitCode *AsmJitCode::active()
{
    return g_active_code && g_active_code->m_output == g_state.assembler.inst_pointer ? g_active_code : nullptr;
}

asmjit::Section *AsmJitCode::slow_section()
{
    if (!m_slow_section) m_slow_section = new_slow_section(m_code);
    return m_slow_section;
}

int32_t AsmJitCode::code_length() const
{
    const auto base = m_slow_section && current_section(m_assembler) == m_slow_section ? 0 : m_start;
    return static_cast<int32_t>(base + m_assembler.offset());
}

asmjit::Label AsmJitCode::label_at(uint32_t offset)
{
    assert(static_cast<int32_t>(offset) >= m_start);
    const auto label = new_label(m_assembler);
    bind_text_label(m_code, label, offset - m_start);
    return label;
}

void AsmJitCode::finish()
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
    g_state.assembler.code_length = static_cast<int32_t>(end);
}

asmjit::x86::Assembler *active_assembler()
{
    auto *code = AsmJitCode::active();
    return code ? &code->assembler() : nullptr;
}

int32_t current_code_length()
{
    if (auto *code = AsmJitCode::active()) return code->code_length();
    return g_state.assembler.code_length;
}

void begin_asmjit_block()
{
    if (!g_block_code)
        g_block_code.emplace();
    else
        g_block_code->activate();
}

void end_asmjit_block()
{
    g_block_code->finish();
    g_block_code->deactivate();
}

asmjit::Label code_label()
{
    return new_label(*active_assembler());
}

void bind(const asmjit::Label &label)
{
    check_asmjit(active_assembler()->bind(label));
}

void emit_short(asmjit::InstId id, const asmjit::Label &target)
{
    active_assembler()->short_();
    emit(id, target);
}

SlowPath::SlowPath(const asmjit::Label &entry)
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

SlowPath::~SlowPath()
{
    emit(Inst::kIdJmp, m_continuation);
    check_asmjit(active_assembler()->section(m_hot_section));
    g_state.assembler.code_length = m_hot_length;
}
} // namespace Core::Dynarec
