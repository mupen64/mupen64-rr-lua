/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <string_view>

/**
 * @brief Compiled-in resources used by Lua scripts.
 */
namespace LuaResources
{
/**
 * @brief `sandbox.lua`: sandboxes a Lua environment, preventing it from executing any dangerous operations.
 */
std::string_view sandbox();
/**
 * @brief `api.lua`: API stubs and shims for Mupen64.
 */
std::string_view api();
/**
 * @brief `inspect.lua`: a library for pretty-printing Lua values.
 */
std::string_view inspect();
} // namespace LuaResources
