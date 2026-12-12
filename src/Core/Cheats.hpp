/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <filesystem>
#include <stack>
#include <string_view>
#include <vector>

#include <Core/API.hpp>

void cht_execute();

bool cht_compile(std::string_view code, CoreCheat &cheat);
void cht_get_override_stack(std::stack<std::vector<CoreCheat>> &stack);
void cht_get_list(std::vector<CoreCheat> &list);
bool cht_has_active();
bool cht_has_override();
void cht_set_list(const std::vector<CoreCheat> &list);

/**
 * \brief Pushes the specified cheat collection layer onto the execution stack.
 * This overrides the current execution list with the one provided until the cht_layer_pop function is called; the
 * topmost layer is always used.
 */
void cht_layer_push(const std::vector<CoreCheat> &);

/**
 * \brief Pops the current cheat collection layer from the execution stack. If the stack is empty, the host-provided
 * cheat collection is used.
 */
void cht_layer_pop();

bool cht_read_from_file(const std::filesystem::path &path, std::vector<CoreCheat> &cheats);

std::string cht_serialize(bool include_core_cheats = false);
