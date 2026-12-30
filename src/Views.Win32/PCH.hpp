/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

// Precompiled header for the Win32 frontend, where nearly every source file needs the Windows headers.

#include <Common/CommonPCH.hpp>

#include <Common.Win32/Common.hpp>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <lua.hpp>
#pragma warning(pop)
