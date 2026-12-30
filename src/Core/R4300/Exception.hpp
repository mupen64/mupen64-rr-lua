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
void TLB_invalid_exception();
void TLB_refill_exception(uint32_t addresse, int32_t w);
void TLB_mod_exception();
void integer_overflow_exception();
void coprocessor_unusable_exception();

void exception_general();
} // namespace Core::Exception
