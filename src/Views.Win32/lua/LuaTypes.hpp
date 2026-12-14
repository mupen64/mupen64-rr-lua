/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common.Views/ActionManager.hpp>
#include <Common.Views/LuaEventArgs.hpp>
#include <lua/presenters/Presenter.hpp>

struct ActionParamMeta
{
    uintptr_t *validator{};
    uintptr_t *get_initial_value{};
    uintptr_t *get_hints{};
};

inline const std::string LUA_HINT_RESTART_WITH_EMU = "restart_with_emu";
inline const std::unordered_map<std::string, std::pair<std::string, std::vector<std::string>>> LUA_HINTS = {
    {LUA_HINT_RESTART_WITH_EMU, {"1", {"0", "1"}}},
};
