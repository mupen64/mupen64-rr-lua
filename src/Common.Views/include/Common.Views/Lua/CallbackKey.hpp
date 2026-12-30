/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace LuaCore
{
/**
 * \brief Identifies the events that scripts can subscribe to.
 */
enum CallbackKey : uint8_t
{
    REG_ATUPDATESCREEN,
    REG_ATPAINT,
    REG_ATVI,
    REG_ATINPUT,
    REG_ATSTOP,
    REG_SYNCBREAK,
    REG_READBREAK,
    REG_WRITEBREAK,
    REG_WINDOWMESSAGE,
    REG_ATINTERVAL,
    REG_ATPLAYMOVIE,
    REG_ATSTOPMOVIE,
    REG_ATLOADSTATE,
    REG_ATSAVESTATE,
    REG_ATRESET,
    REG_ATSEEKCOMPLETED,
    REG_ATWARPMODIFYSTATUSCHANGED,
    REG_ATKEY,
    REG_ATMOUSE,
    REG_CLOSED,
    REG_COUNT,
};
} // namespace LuaCore
