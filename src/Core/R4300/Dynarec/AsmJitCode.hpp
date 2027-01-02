/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Dynarec/AsmJitEncoder.hpp>

#include <cstdint>

namespace Core::Dynarec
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
    [[nodiscard]] asmjit::Section *slow_section();
    [[nodiscard]] int32_t code_length() const;
    /** Creates a label at an offset in the block's code that this fragment has already emitted. */
    [[nodiscard]] asmjit::Label label_at(uint32_t offset);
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
    asmjit::Section *m_slow_section{};
};

void begin_asmjit_block();
/** Writes the code emitted since begin_asmjit_block() to the block's buffer. */
void end_asmjit_block();
asmjit::Label code_label();
void bind(const asmjit::Label &label);
void emit_short(asmjit::InstId id, const asmjit::Label &target);

class SlowPath
{
  public:
    explicit SlowPath(const asmjit::Label &entry);
    ~SlowPath();

    SlowPath(const SlowPath &) = delete;
    SlowPath &operator=(const SlowPath &) = delete;

    [[nodiscard]] const asmjit::Label &continuation() const { return m_continuation; }

  private:
    asmjit::Section *m_hot_section;
    int32_t m_hot_length;
    asmjit::Label m_continuation;
};

void reserve_code_buffer(size_t required);
} // namespace Core::Dynarec
