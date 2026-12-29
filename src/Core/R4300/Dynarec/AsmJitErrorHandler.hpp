/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <asmjit/x86.h>

namespace Core::Dynarec
{
/// Logs the message AsmJit reports for a failed emit, then aborts.
class AsmJitErrorHandler : public asmjit::ErrorHandler
{
  public:
    // AsmJit renamed this callback, so only one of the two overrides the base in any given version.
    void handle_error(asmjit::Error error, const char *message, asmjit::BaseEmitter *origin);
    void handleError(asmjit::Error error, const char *message, asmjit::BaseEmitter *origin);
};

/// Initializes `code` for `arch`, installs the shared error handler and attaches `assembler`.
/// Debug builds also validate x86_64 instruction operands.
/// @note CodeHolder::reset() drops the handler, so call this again after every reset.
void init_code_holder(asmjit::CodeHolder &code, asmjit::x86::Assembler &assembler, asmjit::Arch arch);
} // namespace Core::Dynarec
