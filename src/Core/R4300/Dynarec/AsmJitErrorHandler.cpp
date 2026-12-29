/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AsmJitErrorHandler.hpp"

#include <Core.hpp>
#include <R4300/Dynarec/AsmJitEncoder.hpp>

#include <cstdint>
#include <cstdlib>
#include <format>

namespace Core::Dynarec
{
namespace
{
AsmJitErrorHandler g_error_handler;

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
} // namespace

void AsmJitErrorHandler::handle_error(
    asmjit::Error error, const char *message, [[maybe_unused]] asmjit::BaseEmitter *origin)
{
    g_params->log_error(std::format("[Dynarec] AsmJit error {}: {}", static_cast<uint32_t>(error), message));
    std::abort();
}

void AsmJitErrorHandler::handleError(asmjit::Error error, const char *message, asmjit::BaseEmitter *origin)
{
    handle_error(error, message, origin);
}

void init_code_holder(asmjit::CodeHolder &code, asmjit::x86::Assembler &assembler, asmjit::Arch arch)
{
    check_asmjit(code.init(asmjit::Environment(arch)));
    set_error_handler(code, g_error_handler);
    check_asmjit(code.attach(&assembler));
#ifndef NDEBUG
    if (arch == asmjit::Arch::kX64) enable_validation(assembler);
#endif
}
} // namespace Core::Dynarec
