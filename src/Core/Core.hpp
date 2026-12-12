/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/API.hpp>
#include <atomic>

namespace CoreNotificationId
{
inline constexpr auto vcr_seek_savestate_failed = "vcr_seek_savestate_failed";
inline constexpr auto vcr_raw_input = "vcr_raw_input";
inline constexpr auto vcr_extra_controller = "vcr_extra_controller";
inline constexpr auto vcr_missing_mempak = "vcr_missing_mempak";
inline constexpr auto vcr_missing_rumblepak = "vcr_missing_rumblepak";
inline constexpr auto vcr_extra_controller_pak = "vcr_extra_controller_pak";
inline constexpr auto vcr_newer_movie_format = "vcr_newer_movie_format";
inline constexpr auto vcr_unexpected_extended_flags = "vcr_unexpected_extended_flags";
inline constexpr auto vcr_sync_settings_applied = "vcr_sync_settings_applied";
inline constexpr auto vcr_sync_settings_mismatch = "vcr_sync_settings_mismatch";
inline constexpr auto vcr_cheat_load_failed = "vcr_cheat_load_failed";
} // namespace CoreNotificationId

extern CoreParams *g_core;
extern CoreCtx g_ctx;
extern std::atomic<int32_t> g_wait_counter;
