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

namespace Core::Dynarec
{
asmjit::x86::Mem state_mem(const void *addr, uint32_t size);

asmjit::x86::Assembler *active_assembler();
int32_t current_code_length();

template <typename... Operands> void emit(asmjit::InstId id, const Operands &...operands)
{
    auto *assembler = active_assembler();
    assert(assembler);
    check_asmjit(assembler->emit(id, operands...));
}
} // namespace Core::Dynarec
