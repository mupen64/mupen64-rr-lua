/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core.hpp>

#include <asmjit/x86.h>

#include <cstdint>
#include <cstdlib>
#include <format>

namespace Core::Dynarec
{
inline void check_asmjit(asmjit::Error error)
{
    if (error == asmjit::Error::kOk) [[likely]]
        return;

    g_params->log_error(std::format("[Dynarec] AsmJit error {}", static_cast<uint32_t>(error)));
    std::abort();
}

/// Logs the message AsmJit reports for a failed emit, then aborts.
class AsmJitErrorHandler : public asmjit::ErrorHandler
{
  public:
    void handle_error(asmjit::Error error, const char *message, asmjit::BaseEmitter *origin) override;
};

/// Initializes `code` for `arch`, installs the shared error handler and attaches `assembler`.
/// Debug builds also validate x86_64 instruction operands.
/// @note CodeHolder::reset() drops the handler, so call this again after every reset.
void init_code_holder(asmjit::CodeHolder &code, asmjit::x86::Assembler &assembler, asmjit::Arch arch);
} // namespace Core::Dynarec
