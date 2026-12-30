/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/API.hpp>

namespace Core::Savestates
{
/**
 * \brief Does the pending savestate work.
 * \warning This function must only be called from the emulation thread. Other callers must use the
 * <c>savestates_do_x</c> family.
 */
void do_work();

/**
 * Clears the work queue and the undo savestate.
 */
void on_core_stop();

bool do_file(const std::filesystem::path &path, CoreSTJob job, const CoreSTCallback &callback, bool ignore_warnings);
bool do_memory(const std::vector<uint8_t> &buffer, CoreSTJob job, const CoreSTCallback &callback, bool ignore_warnings);
bool do_memory_save_move(std::vector<uint8_t> &&reusable_buffer, bool include_screenshot,
    std::function<void(CoreResult result, std::vector<uint8_t> &&buffer)> callback);
void get_undo_savestate(std::vector<uint8_t> &buffer);
bool sync_hash(const std::function<void(uint64_t hash)> &callback);
} // namespace Core::Savestates
