/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::Exception
{
void address_error_exception(uint32_t address, int32_t w);
void TLB_refill_exception(uint32_t addresse, int32_t w);
void integer_overflow_exception();

/// Raises a general exception with the given Cause.ExcCode and, for coprocessor unusable exceptions, Cause.CE.
void raise_code(uint32_t exc_code, uint32_t coprocessor = 0);

void exception_general();
} // namespace Core::Exception
