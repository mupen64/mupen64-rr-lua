/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <filesystem>
#include <stack>
#include <string_view>
#include <vector>

#include <Core/API.hpp>

namespace Core::Cheats
{
void execute();

bool compile(std::string_view code, CoreCheat &cheat);
void get_override_stack(std::stack<std::vector<CoreCheat>> &stack);
void get_list(std::vector<CoreCheat> &list);
bool has_active();
bool has_override();
void set_list(const std::vector<CoreCheat> &list);

/**
 * \brief Pushes the specified cheat collection layer onto the execution stack.
 * This overrides the current execution list with the one provided until the cht_layer_pop function is called; the
 * topmost layer is always used.
 */
void layer_push(const std::vector<CoreCheat> &);

/**
 * \brief Pops the current cheat collection layer from the execution stack. If the stack is empty, the host-provided
 * cheat collection is used.
 */
void layer_pop();

bool read_from_file(const std::filesystem::path &path, std::vector<CoreCheat> &cheats);

std::string serialize(bool include_core_cheats = false);
} // namespace Core::Cheats
