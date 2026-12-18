/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "Core/API.hpp"
#include "Core/Types.hpp"
#include "R4300/Rom.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include <Common/IOUtils.hpp>
#include <Core/R4300/VCR.hpp>
#include <Core/R4300/R4300.hpp>
#include <vector>

static CoreCfg g_cfg{};
static std::string g_last_notification_id{};
static std::string g_last_notification_message{};
static std::string g_last_notification_title{};
static CoreMessageTone g_last_notification_tone{};
static CoreParams g_core_params{};
static CoreCtx *g_core_ctx = nullptr;

struct VcrFixture
{
    VcrFixture()
    {
        g_core_params.callbacks = {};
        vcr_stop_all();

        std::filesystem::remove("test.m64");
        std::filesystem::remove("test.st");
        std::filesystem::remove("test.cht");

        vcr = {};
        g_cfg = {};
        g_core_params.cfg = &g_cfg;
        g_core_params.input_get_keys = [](int32_t, CoreButtons *) {};
        g_core_params.input_set_keys = [](int32_t, CoreButtons) {};
        g_core_params.callbacks = {};
        core_create(&g_core_params, &g_core_ctx);
        g_core_ctx->cht_set_list({});
    }
};

static void set_historical_flag(CoreVCRMovieHeader &header, uint8_t mask, bool value)
{
    header.extended_flags.data = value ? header.extended_flags.data | mask : header.extended_flags.data & ~mask;
}

static void set_historical_timing(CoreVCRMovieHeader &header, double cpu_cf, double rcp_lag_factor)
{
    std::memcpy(header.extended_data.reserved, &cpu_cf, sizeof(cpu_cf));
    std::memcpy(header.extended_data.reserved + sizeof(cpu_cf), &rcp_lag_factor, sizeof(rcp_lag_factor));
}

static bool is_vcr_lock_held()
{
    bool unlocked;
    std::thread([&] {
        unlocked = vcr_mtx.try_lock();
        if (unlocked)
        {
            vcr_mtx.unlock();
        }
    }).join();
    return !unlocked;
}

#pragma region Integration

TEST_CASE_METHOD(VcrFixture, "reset_pending_returns_unmodified_input", "vcr_on_controller_poll")
{
    const auto INPUT_VALUE = 0xDEAD;

    vcr.reset_pending = true;

    CoreButtons input = {INPUT_VALUE};
    vcr_on_controller_poll(0, &input);

    REQUIRE(input.value == INPUT_VALUE);
}

TEST_CASE_METHOD(VcrFixture, "seek_savestate_loading_returns_unmodified_input", "vcr_on_controller_poll")
{
    const auto INPUT_VALUE = 0xDEAD;

    vcr.seek_savestate_loading = true;

    CoreButtons input = {INPUT_VALUE};
    vcr_on_controller_poll(0, &input);

    REQUIRE(input.value == INPUT_VALUE);
}

TEST_CASE_METHOD(VcrFixture, "idle_task_returns_input_from_getkeys", "vcr_on_controller_poll")
{
    const auto INPUT_VALUE = 0xDEAD;

    g_core_params.input_get_keys = [](int32_t index, CoreButtons *input) { *input = {INPUT_VALUE}; };

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(input.value == INPUT_VALUE);
}

TEST_CASE_METHOD(VcrFixture, "playback_returns_correct_input", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 2;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(input.value == inputs[2].value);
}

/*
 * Tests that vcr_on_controller_poll returns the correct input for multiple controllers during playback.
 */
TEST_CASE_METHOD(VcrFixture, "playback_returns_correct_input_2", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<CoreButtons>{
        {0},
        {0},
        {1},
        {1},
        {2},
        {2},
    };

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0) | CONTROLLER_X_PRESENT(1);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 0;

    CoreButtons input{};

    vcr_on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[0].value);

    vcr_on_controller_poll(1, &input);
    REQUIRE(input.value == inputs[1].value);

    vcr_on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[2].value);

    vcr_on_controller_poll(1, &input);
    REQUIRE(input.value == inputs[3].value);

    vcr_on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[4].value);

    vcr_on_controller_poll(1, &input);
    REQUIRE(input.value == inputs[5].value);
}

/*
 * Tests that vcr_on_controller_poll returns the correct input for multiple sparse controllers during playback.
 */
TEST_CASE_METHOD(VcrFixture, "playback_returns_correct_input_3", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<CoreButtons>{
        {0},
        {0},
        {0},
        {1},
        {1},
        {1},
        {2},
        {2},
        {2},
    };

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0) | CONTROLLER_X_PRESENT(2) | CONTROLLER_X_PRESENT(3);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 0;

    CoreButtons input{};

    vcr_on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[0].value);

    vcr_on_controller_poll(2, &input);
    REQUIRE(input.value == inputs[1].value);

    vcr_on_controller_poll(3, &input);
    REQUIRE(input.value == inputs[2].value);

    vcr_on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[3].value);

    vcr_on_controller_poll(2, &input);
    REQUIRE(input.value == inputs[4].value);

    vcr_on_controller_poll(3, &input);
    REQUIRE(input.value == inputs[5].value);

    vcr_on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[6].value);

    vcr_on_controller_poll(2, &input);
    REQUIRE(input.value == inputs[7].value);

    vcr_on_controller_poll(3, &input);
    REQUIRE(input.value == inputs[8].value);
}

TEST_CASE_METHOD(
    VcrFixture, "controller_index_for_sample_returns_contiguous_controller", "vcr_controller_index_for_sample")
{
    vcr.inputs.resize(8);
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0) | CONTROLLER_X_PRESENT(1);
    vcr.task = CoreVCRTask::Playback;

    REQUIRE(vcr_controller_index_for_sample(0) == 0);
    REQUIRE(vcr_controller_index_for_sample(1) == 1);
    REQUIRE(vcr_controller_index_for_sample(2) == 0);
    REQUIRE(vcr_controller_index_for_sample(7) == 1);
}

TEST_CASE_METHOD(VcrFixture, "controller_index_for_sample_returns_sparse_controller", "vcr_controller_index_for_sample")
{
    vcr.inputs.resize(8);
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0) | CONTROLLER_X_PRESENT(2) | CONTROLLER_X_PRESENT(3);
    vcr.task = CoreVCRTask::Playback;

    REQUIRE(vcr_controller_index_for_sample(0) == 0);
    REQUIRE(vcr_controller_index_for_sample(1) == 2);
    REQUIRE(vcr_controller_index_for_sample(2) == 3);
    REQUIRE(vcr_controller_index_for_sample(3) == 0);
    REQUIRE(vcr_controller_index_for_sample(7) == 2);
}

TEST_CASE_METHOD(VcrFixture, "controller_index_for_sample_works_while_recording", "vcr_controller_index_for_sample")
{
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(1) | CONTROLLER_X_PRESENT(3);
    vcr.task = CoreVCRTask::Recording;

    REQUIRE(vcr_controller_index_for_sample(0) == 1);
    REQUIRE(vcr_controller_index_for_sample(1) == 3);
    REQUIRE(vcr_controller_index_for_sample(2) == 1);
}

TEST_CASE_METHOD(VcrFixture, "controller_index_for_sample_returns_no_controller_when_movie_has_none",
    "vcr_controller_index_for_sample")
{
    vcr.inputs.resize(1);
    vcr.task = CoreVCRTask::Playback;

    REQUIRE(vcr_controller_index_for_sample(0) == -1);
}

TEST_CASE_METHOD(
    VcrFixture, "controller_index_for_sample_returns_no_controller_when_idle", "vcr_controller_index_for_sample")
{
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);

    REQUIRE(vcr_controller_index_for_sample(0) == -1);
}

TEST_CASE_METHOD(VcrFixture, "record_appends_input", "vcr_on_controller_poll")
{
    g_cfg.vcr_overwrite_in_place = GENERATE(false, true);
    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 4;

    CoreButtons input{0xDEAD};
    vcr_on_controller_poll(0, &input);

    REQUIRE(vcr.inputs.back().value == 0xDEAD);
}

TEST_CASE_METHOD(VcrFixture, "recording_overwrites_only_the_current_input_sample", "vcr_on_controller_poll")
{
    g_cfg.vcr_overwrite_in_place = true;
    g_core_params.input_get_keys = [](int32_t, CoreButtons *input) { input->value = 0x10; };
    g_core_params.callbacks.input = [](CoreButtons *input, int32_t) { input->value |= 0x20; };

    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 1;
    vcr.inputs = {{1}, {2}, {3}, {4}};
    vcr.hdr.length_samples = vcr.inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0) | CONTROLLER_X_PRESENT(2);
    vcr.seek_savestates = {{0, {}}, {1, {}}, {3, {}}};

    CoreButtons input{};
    vcr_on_controller_poll(2, &input);

    REQUIRE(input.value == 0x30);
    REQUIRE(vcr.current_sample == 2);
    REQUIRE(vcr.inputs.size() == 4);
    REQUIRE(vcr.hdr.length_samples == 4);
    CHECK(vcr.inputs[0].value == 1);
    CHECK(vcr.inputs[1].value == 0x30);
    CHECK(vcr.inputs[2].value == 3);
    CHECK(vcr.inputs[3].value == 4);
    REQUIRE(vcr.seek_savestates.size() == 1);
    CHECK(vcr.seek_savestates.contains(0));
}

TEST_CASE_METHOD(VcrFixture, "recording_replays_existing_input_when_overwrite_is_blocked", "vcr_on_controller_poll")
{
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 1;
    vcr.inputs = {{1}, {2}, {3}};
    vcr.hdr.length_samples = vcr.inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    g_core_params.input_get_keys = [](int32_t, CoreButtons *input) { input->value = 0x10; };
    g_core_params.callbacks.input = [](CoreButtons *input, int32_t) { input->value = 0x20; };

    SECTION("Overwrite is off")
    {
    }

    SECTION("Read-Only is on")
    {
        g_cfg.vcr_overwrite_in_place = true;
        g_cfg.vcr_readonly = true;
    }

    SECTION("Seeking")
    {
        g_cfg.vcr_overwrite_in_place = true;
        vcr.seek_to_frame = 2;
    }

    SECTION("Completing a seek")
    {
        g_cfg.vcr_overwrite_in_place = true;
        vcr.seek_to_frame = 1;
    }

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(input.value == 2);
    CHECK(vcr.inputs[1].value == 2);
}

TEST_CASE_METHOD(VcrFixture, "seek_continues_when_end_not_reached", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 1;
    vcr.seek_to_frame = std::make_optional(3);

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(vcr.seek_to_frame.has_value());
}

TEST_CASE_METHOD(VcrFixture, "seek_stops_when_end_reached", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 3;
    vcr.seek_to_frame = std::make_optional(3);

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(!vcr.seek_to_frame.has_value());
}

TEST_CASE_METHOD(VcrFixture, "seek_savestate_eviction_uses_the_oldest_eligible_sample", "[vcr_on_controller_poll]")
{
    g_cfg.seek_savestate_interval = 1;
    g_cfg.seek_savestate_max_count = 2;
    vcr.task = CoreVCRTask::Playback;
    vcr.inputs.resize(10'000);
    vcr.hdr.length_samples = vcr.inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.current_sample = 9'900;
    vcr.seek_savestates = {{0, {0}}, {10'000, {1}}, {10'001, {2}}};

    std::vector<size_t> expected_evictions;
    SECTION("Evicts the oldest of multiple eligible checkpoints")
    {
        vcr.seek_savestates[9'600] = {3};
        vcr.seek_savestates[4'800] = {4};
        expected_evictions = {4'800};
    }
    SECTION("Keeps sample zero and checkpoints at or beyond the movie end")
    {
    }

    auto expected_savestates = vcr.seek_savestates;
    for (const auto sample : expected_evictions) expected_savestates.erase(sample);

    std::vector<size_t> evicted_samples;
    g_core_params.callbacks.seek_savestate_changed = [&](size_t sample) {
        CHECK_FALSE(is_vcr_lock_held());
        evicted_samples.push_back(sample);
    };
    const auto st_do_memory = g_core_ctx->st_do_memory;
    g_core_ctx->st_do_memory = [](const auto &, CoreSTJob, const auto &, bool) { return true; };

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    g_core_ctx->st_do_memory = st_do_memory;
    g_core_params.callbacks = {};
    CHECK(vcr.seek_savestates == expected_savestates);
    CHECK(evicted_samples == expected_evictions);
}

TEST_CASE_METHOD(VcrFixture, "produces_correct_paths_with_start_type_from_start", "vcr_get_generated_file_info")
{
    CoreVCRGeneratedFileInfo info = vcr_get_generated_file_info("test.m64", MOVIE_START_FROM_NOTHING);

    REQUIRE(info.movie_path == "test.m64");
    REQUIRE(info.st_path.empty());
    REQUIRE(info.cht_path.empty());
}

TEST_CASE_METHOD(VcrFixture, "produces_correct_paths_with_start_type_from_savestate", "vcr_get_generated_file_info")
{
    CoreVCRGeneratedFileInfo info = vcr_get_generated_file_info("test.m64", MOVIE_START_FROM_SNAPSHOT);

    REQUIRE(info.movie_path == "test.m64");
    REQUIRE(info.st_path == "test.st");
    REQUIRE(info.cht_path.empty());
}

TEST_CASE_METHOD(VcrFixture, "produces_correct_paths_with_start_type_from_eeprom", "vcr_get_generated_file_info")
{
    CoreVCRGeneratedFileInfo info = vcr_get_generated_file_info("test.m64", MOVIE_START_FROM_EEPROM);

    REQUIRE(info.movie_path == "test.m64");
    REQUIRE(info.st_path.empty());
    REQUIRE(info.cht_path.empty());
}

TEST_CASE_METHOD(VcrFixture, "produces_correct_paths_with_cheats", "vcr_get_generated_file_info")
{
    CoreCheat cheat{};
    g_core_ctx->cht_set_list({cheat});

    CoreVCRGeneratedFileInfo info = vcr_get_generated_file_info("test.m64", MOVIE_START_FROM_EEPROM);

    REQUIRE(info.movie_path == "test.m64");
    REQUIRE(info.st_path.empty());
    REQUIRE(info.cht_path == "test.cht");
}

TEST_CASE_METHOD(VcrFixture, "writes_zero_extended_header_when_extended_format_is_disabled", "vcr_start_record")
{
    g_cfg.vcr_write_extended_format = false;
    g_cfg.cpu_cf = 1.0;
    g_core_params.input_get_keys = [](int32_t, CoreButtons *input) { input->value = 1; };

    const auto start_result = vcr_start_record("test.m64", MOVIE_START_FROM_NOTHING, "author", "description");
    REQUIRE(start_result == CoreResult::Res_Ok);

    vcr.task = CoreVCRTask::Recording;
    CoreButtons input{};
    vcr_on_controller_poll(0, &input);
    REQUIRE(vcr.hdr.length_samples == 1);

    const auto stop_result = vcr_stop_all();
    REQUIRE(stop_result == CoreResult::Res_Ok);

    const auto bytes = IOUtils::read_entire_file("test.m64");
    REQUIRE(bytes.size() >= sizeof(CoreVCRMovieHeader));

    CoreVCRMovieHeader written_header{};
    std::memcpy(&written_header, bytes.data(), sizeof(written_header));
    REQUIRE(written_header.extended_version == 0);
    REQUIRE(written_header.extended_flags.data == 0);

    const auto extended_data_offset = offsetof(CoreVCRMovieHeader, extended_data);
    for (size_t i = 0; i < sizeof(written_header.extended_data); ++i)
    {
        REQUIRE(bytes[extended_data_offset + i] == 0);
    }
}

TEST_CASE_METHOD(VcrFixture, "records_only_the_mode_in_the_current_extended_format", "vcr_start_record")
{
    const auto modern = GENERATE(false, true);
    g_cfg.c_eq_s_nan_accurate = modern;
    g_cfg.accurate_rdp_completion = modern;
    const auto result = vcr_start_record("test.m64", MOVIE_START_FROM_NOTHING, "author", "description");
    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(vcr.hdr.extended_version == 5);
    REQUIRE(vcr.hdr.extended_flags.data == (modern ? 1 : 0));
    for (const auto byte : vcr.hdr.extended_data.reserved) REQUIRE(byte == 0);
}

TEST_CASE_METHOD(VcrFixture, "plays_movies_with_future_extended_format_version", "vcr_start_playback")
{
    CoreVCRMovieHeader header{};
    header.magic = 0x1a34364d;
    header.version = 3;
    header.extended_version = CoreVCRMovieHeader{}.extended_version + 1;
    std::memcpy(header.rom_name, ROM_HEADER.nom, sizeof(ROM_HEADER.nom));
    header.rom_crc1 = ROM_HEADER.CRC1;
    header.rom_country = ROM_HEADER.Country_code;

    std::ofstream movie("test.m64", std::ios::binary);
    REQUIRE(movie.good());
    movie.write(reinterpret_cast<const char *>(&header), sizeof(header));
    movie.close();
    REQUIRE(movie.good());

    g_last_notification_id.clear();
    g_last_notification_message.clear();
    g_last_notification_title.clear();
    g_core_params.show_notification = [](std::string_view id, const char *message, const char *title,
                                          CoreMessageTone tone) {
        g_last_notification_id = id;
        g_last_notification_message = message;
        g_last_notification_title = title;
        g_last_notification_tone = tone;
    };

    const auto previous_core_executing = core_executing;
    core_executing = true;
    const auto result = vcr_start_playback("test.m64");
    core_executing = previous_core_executing;
    g_core_params.show_notification = [](const auto &...) {};

    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE_FALSE(vcr.sync_config.has_value());
    REQUIRE(g_last_notification_id == "vcr_newer_movie_format");
    REQUIRE(g_last_notification_message == VCR::extended_format_from_future);
    REQUIRE(g_last_notification_title == "VCR");
    REQUIRE(g_last_notification_tone == CoreMessageTone::Warn);
}

TEST_CASE_METHOD(VcrFixture, "playback_uses_recorded_settings_without_changing_preferences", "vcr_start_playback")
{
    const auto version = GENERATE(0, 1, 2, 3, 4, 5);
    const auto accurate = GENERATE(false, true);
    const auto adjust_settings_for_sync = GENERATE(false, true);
    CAPTURE(version, accurate, adjust_settings_for_sync);
    CoreVCRMovieHeader header{};
    header.magic = 0x1a34364d;
    header.version = 3;
    header.extended_version = version;
    set_historical_flag(header, 0x01, true);
    set_historical_flag(header, 0x02, accurate);
    set_historical_flag(header, 0x04, !accurate);
    set_historical_timing(header, 2.5, 1.75);
    if (version == 5)
    {
        header.extended_flags.data = accurate ? 1 : 0;
        std::fill(std::begin(header.extended_data.reserved), std::end(header.extended_data.reserved), 0);
    }
    std::memcpy(header.rom_name, ROM_HEADER.nom, sizeof(ROM_HEADER.nom));
    header.rom_crc1 = ROM_HEADER.CRC1;
    header.rom_country = ROM_HEADER.Country_code;

    std::ofstream movie("test.m64", std::ios::binary);
    movie.write(reinterpret_cast<const char *>(&header), sizeof(header));
    movie.close();
    REQUIRE(movie.good());

    g_cfg.vcr_adjust_settings_for_sync = adjust_settings_for_sync;
    g_cfg.core_type = 1;
    g_cfg.c_eq_s_nan_accurate = true;
    g_cfg.accurate_rdp_completion = true;
    g_cfg.cpu_cf = 1.5;
    g_cfg.rcp_lag_emulation = true;
    g_cfg.rcp_lag_factor = 3.0;

    const auto previous_core_executing = core_executing;
    core_executing = true;
    const auto result = vcr_start_playback("test.m64");
    core_executing = previous_core_executing;
    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(vcr.sync_config.has_value());
    REQUIRE(g_core_ctx->vcr_has_sync_override() == (version < 5 || !accurate));
    if (!adjust_settings_for_sync)
    {
        REQUIRE(&vr_get_sync_config() == &g_cfg);
        REQUIRE(vcr_get_sync_warnings(*vcr_get_sync_data_from_header(header)).empty() == (version == 5 && accurate));
    }
    else
    {
        REQUIRE(vr_get_sync_config().wii_vc_emulation == (version >= 1 && version <= 4));
        REQUIRE(vr_get_sync_config().c_eq_s_nan_accurate == (version >= 2 && accurate));
        REQUIRE(vr_get_sync_config().accurate_rdp_completion == (version == 5 ? accurate : version >= 3 && !accurate));
        REQUIRE(vr_get_sync_config().cpu_cf == (version == 5 ? 1.5 : version == 4 ? 2.5 : 1.0));
        REQUIRE(vr_get_sync_config().rcp_lag_emulation == (version >= 4));
        REQUIRE(vr_get_sync_config().rcp_lag_factor == (version == 5 ? 3.0 : version == 4 ? 1.75 : 0.0));
        REQUIRE(vcr_get_sync_warnings(*vcr_get_sync_data_from_header(header)).empty());
    }

    REQUIRE(g_cfg.wii_vc_emulation == false);
    REQUIRE(g_cfg.c_eq_s_nan_accurate == true);
    REQUIRE(g_cfg.accurate_rdp_completion == true);
    REQUIRE(g_cfg.cpu_cf == 1.5);
    REQUIRE(g_cfg.rcp_lag_factor == 3.0);

    bool rerecord = false;
    SECTION("stop playback")
    {
    }
    SECTION("continue recording upgrades to the mode format")
    {
        REQUIRE(vcr_continue_recording() == CoreResult::Res_Ok);
        rerecord = true;
    }
    SECTION("read-write savestate load upgrades to the mode format")
    {
        vcr.task = CoreVCRTask::Playback;
        vcr_freeze_info freeze;
        REQUIRE(vcr_freeze(freeze));
        g_cfg.vcr_readonly = false;
        REQUIRE(vcr_unfreeze(freeze) == CoreResult::Res_Ok);
        rerecord = true;
    }
    SECTION("changing the adjustment policy during playback updates effective settings")
    {
        vcr.task = CoreVCRTask::Playback;
        vcr.inputs = {{1}, {2}};
        vcr.hdr.length_samples = vcr.inputs.size();
        g_cfg.vcr_adjust_settings_for_sync = !adjust_settings_for_sync;
        invalid_code[17] = 0;
        CoreButtons input{};
        vcr_on_controller_poll(0, &input);
        REQUIRE(invalid_code[17] == 1);
        REQUIRE(vr_get_sync_config().c_eq_s_nan_accurate == (adjust_settings_for_sync || (version >= 2 && accurate)));
        REQUIRE(g_core_ctx->vcr_has_sync_override() == (version < 5 || !accurate));
    }
    if (rerecord)
    {
        REQUIRE(vcr.sync_config.has_value());
        const bool modern = !adjust_settings_for_sync ||
                            (version == 5 ? accurate : (version >= 2 && accurate) || (version >= 3 && !accurate));
        REQUIRE(vcr.hdr.extended_version == 5);
        REQUIRE(vcr.hdr.extended_flags.data == (modern ? 1 : 0));
        REQUIRE(vr_get_sync_config().c_eq_s_nan_accurate == modern);
        REQUIRE(vr_get_sync_config().accurate_rdp_completion == modern);
        for (const auto byte : vcr.hdr.extended_data.reserved) REQUIRE(byte == 0);
        if (!adjust_settings_for_sync) REQUIRE_FALSE(g_core_ctx->vcr_has_sync_override());
    }
    REQUIRE(vcr_stop_all() == CoreResult::Res_Ok);
    REQUIRE_FALSE(vcr.sync_config.has_value());
    REQUIRE_FALSE(vcr.owns_cheat_layer);
    REQUIRE_FALSE(g_core_ctx->vcr_has_sync_override());
    REQUIRE(&vr_get_sync_config() == &g_cfg);
    REQUIRE(vr_get_sync_config().c_eq_s_nan_accurate == true);
    REQUIRE(vr_get_sync_config().accurate_rdp_completion == true);
    REQUIRE(vr_get_sync_config().cpu_cf == 1.5);
    REQUIRE(vr_get_sync_config().rcp_lag_factor == 3.0);

    // Compiled comparisons must be regenerated after returning to the user's mode.
    invalid_code[17] = 0;
    CoreButtons input{};
    vcr_on_controller_poll(0, &input);
    REQUIRE(invalid_code[17] == 1);
}

TEST_CASE_METHOD(VcrFixture, "missing_snapshot_does_not_override_settings", "vcr_start_playback")
{
    CoreVCRMovieHeader header{};
    header.magic = 0x1a34364d;
    header.version = 3;
    header.start_flags = MOVIE_START_FROM_SNAPSHOT;
    std::memcpy(header.rom_name, ROM_HEADER.nom, sizeof(ROM_HEADER.nom));
    header.rom_crc1 = ROM_HEADER.CRC1;
    header.rom_country = ROM_HEADER.Country_code;
    std::ofstream movie("test.m64", std::ios::binary);
    movie.write(reinterpret_cast<const char *>(&header), sizeof(header));
    movie.close();
    REQUIRE(movie.good());

    const auto previous_core_executing = core_executing;
    core_executing = true;
    const auto result = vcr_start_playback("test.m64");
    core_executing = previous_core_executing;
    REQUIRE(result == CoreResult::VCR_InvalidSavestate);
    REQUIRE_FALSE(vcr.sync_config.has_value());
    REQUIRE_FALSE(vcr.owns_cheat_layer);
    REQUIRE(&vr_get_sync_config() == &g_cfg);
}

#pragma endregion

#pragma region Unit

// ee2a0e4
TEST_CASE_METHOD(VcrFixture, "input_callback_called_when_using_input_buffer_during_recording", "vcr_on_controller_poll")
{
    static bool called = false;
    g_core_params.callbacks.input = [](CoreButtons *input, int index) { called = true; };

    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 2;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(called);
}

// 94e3d9d
TEST_CASE_METHOD(VcrFixture, "sample_length_gets_clamped_to_buffer_max", "read_movie_header")
{
    CoreVCRMovieHeader hdr{};
    hdr.magic = 0x1a34364d;
    hdr.version = 3;
    hdr.length_samples = 3;

    std::vector<uint8_t> bytes(sizeof(hdr));
    std::memcpy(bytes.data(), &hdr, sizeof(hdr));
    bytes.insert(bytes.end(), {0, 0, 0, 0});
    bytes.insert(bytes.end(), {0, 0, 0, 0});

    CoreVCRMovieHeader out_hdr{};
    vcr_read_movie_header(bytes, &out_hdr);

    REQUIRE(out_hdr.length_samples == 2);
}

/*
 * Tests that overriding inputs when idle using the `input` callback causes the correct overriden sample to be inputted.
 */
TEST_CASE_METHOD(VcrFixture, "input_callback_override_works_when_idle", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [](CoreButtons *input, int index) { *input = {0xDEAD}; };
    vcr.task = CoreVCRTask::Idle;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(input.value == 0xDEAD);
}

TEST_CASE_METHOD(VcrFixture, "input_callback_called_on_last_frame_of_movie", "vcr_on_controller_poll")
{
    static bool called = false;
    g_core_params.callbacks.input = [](CoreButtons *input, int index) { called = true; };

    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 4;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(called);
}

/*
 * Tests that overriding inputs during recording using the `input` callback causes the correct overriden sample to be
 * inputted.
 */
TEST_CASE_METHOD(VcrFixture, "input_callback_override_works_when_recording", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [](CoreButtons *input, int index) { *input = {0xDEAD}; };
    vcr.inputs = {};
    vcr.hdr.length_samples = 0;
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 0;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(input.value == 0xDEAD);
}

/*
 * Tests that overriding inputs during playback using the `input` callback causes the correct overriden sample to be
 * inputted.
 */
TEST_CASE_METHOD(VcrFixture, "input_callback_override_works_when_playback", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [](CoreButtons *input, int index) { *input = {0xDEAD}; };
    vcr.inputs = {{1}, {2}, {3}, {4}};
    vcr.hdr.length_samples = vcr.inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 1;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(input.value == 0xDEAD);
}

/*
 * Tests that overriding inputs during recording using the `input` callback causes the correct overriden sample to be
 * appended to the inputs.
 */
TEST_CASE_METHOD(
    VcrFixture, "correct_sample_appended_by_input_callback_override_during_recording", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [](CoreButtons *input, int index) { *input = {0xDEAD}; };
    vcr.inputs = {{1}, {2}, {3}, {4}};
    vcr.hdr.length_samples = vcr.inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = vcr.hdr.length_samples;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(vcr.inputs.back().value == 0xDEAD);
}

TEST_CASE_METHOD(VcrFixture, "seek_stops_at_expected_frame", "seek")
{
    struct seek_test_params
    {
        VCRState vcr{};
        std::string str{};
        size_t expected_frame{};
    };

    const auto param = GENERATE(
        seek_test_params{
            .vcr =
                {
                    .task = CoreVCRTask::Playback,
                    .hdr =
                        {
                            .magic = 0x1a34364d,
                            .version = 3,
                            .length_samples = 5,
                            .controller_flags = CONTROLLER_X_PRESENT(0),
                        },
                    .inputs =
                        {
                            CoreButtons{0x01},
                            CoreButtons{0x02},
                            CoreButtons{0x03},
                            CoreButtons{0x04},
                            CoreButtons{0x05},
                        },
                    .current_sample = 0,
                },
            .str = "3",
            .expected_frame = 3,
        },

        seek_test_params{
            .vcr =
                {
                    .task = CoreVCRTask::Playback,
                    .hdr =
                        {
                            .magic = 0x1a34364d,
                            .version = 3,
                            .length_samples = 5,
                            .controller_flags = CONTROLLER_X_PRESENT(0),
                        },
                    .inputs =
                        {
                            CoreButtons{0x01},
                            CoreButtons{0x02},
                            CoreButtons{0x03},
                            CoreButtons{0x04},
                            CoreButtons{0x05},
                        },
                    .current_sample = 3,
                },
            .str = "+1",
            .expected_frame = 4,
        },

        seek_test_params{
            .vcr =
                {
                    .task = CoreVCRTask::Playback,
                    .hdr =
                        {
                            .magic = 0x1a34364d,
                            .version = 3,
                            .length_samples = 5,
                            .controller_flags = CONTROLLER_X_PRESENT(0),
                        },
                    .inputs =
                        {
                            CoreButtons{0x01},
                            CoreButtons{0x02},
                            CoreButtons{0x03},
                            CoreButtons{0x04},
                            CoreButtons{0x05},
                        },
                    .current_sample = 3,
                },
            .str = "-1",
            .expected_frame = 2,
        },

        seek_test_params{
            .vcr =
                {
                    .task = CoreVCRTask::Playback,
                    .hdr =
                        {
                            .magic = 0x1a34364d,
                            .version = 3,
                            .length_samples = 5,
                            .controller_flags = CONTROLLER_X_PRESENT(0),
                        },
                    .inputs =
                        {
                            CoreButtons{0x01},
                            CoreButtons{0x02},
                            CoreButtons{0x03},
                            CoreButtons{0x04},
                            CoreButtons{0x05},
                        },
                    .current_sample = 3,
                },
            .str = "^1",
            .expected_frame = 4,
        });

    vcr = param.vcr;

    bool seek_completed = false;
    g_core_params.callbacks.seek_completed = [&] { seek_completed = true; };

    g_core_ctx->vr_start_rom = [](std::filesystem::path path) {
        emu_launched = true;
        core_executing = true;
        return CoreResult::Res_Ok;
    };

    g_core_ctx->vcr_start_playback = [](std::filesystem::path path) {
        vcr.task = CoreVCRTask::Playback;
        vcr.current_sample = 0;
        return CoreResult::Res_Ok;
    };

    const auto result = g_core_ctx->vcr_begin_seek(param.str, false);
    REQUIRE(result == CoreResult::Res_Ok);

    while (!seek_completed)
    {
        CoreButtons input{};
        vcr_on_controller_poll(0, &input);
    }

    REQUIRE(vcr.current_sample == param.expected_frame + 1);
}

/*
 * Tests that the vcr_freeze function returns false when idle.
 */
TEST_CASE_METHOD(VcrFixture, "returns_false_when_idle", "vcr_freeze")
{
    vcr_freeze_info freeze{};
    const auto result = vcr_freeze(freeze);

    REQUIRE(!result);
}

/*
 * Tests that the vcr_freeze function produces the correct freeze buffer for a predefined set of VCR states.
 */
TEST_CASE_METHOD(VcrFixture, "out_freeze_is_correct", "vcr_freeze")
{
    struct freeze_test_params
    {
        VCRState vcr{};
        vcr_freeze_info expected_freeze{};
    };

    const auto param = GENERATE(freeze_test_params{
        .vcr =
            {
                .task = CoreVCRTask::Playback,
                .hdr =
                    {
                        .uid = 0xDEAD,
                        .length_samples = 5,
                        .controller_flags = CONTROLLER_X_PRESENT(0),
                    },
                .inputs = {{1}, {2}, {3}, {4}, {5}},
                .current_sample = 2,
                .current_vi = 4,
            },
        .expected_freeze = {.size = 16 + 4 * 6,
            .uid = 0xDEAD,
            .current_sample = 2,
            .current_vi = 4,
            .length_samples = 5,
            .input_buffer = {{1}, {2}, {3}, {4}, {5}, {0}}},
    });

    vcr = param.vcr;

    vcr_freeze_info freeze{};
    const auto result = vcr_freeze(freeze);

    REQUIRE(result);
    REQUIRE(freeze.size == param.expected_freeze.size);
    REQUIRE(freeze.uid == param.expected_freeze.uid);
    REQUIRE(freeze.current_sample == param.expected_freeze.current_sample);
    REQUIRE(freeze.current_vi == param.expected_freeze.current_vi);
    REQUIRE(freeze.length_samples == param.expected_freeze.length_samples);
    REQUIRE(freeze.input_buffer == param.expected_freeze.input_buffer);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_NeedsPlaybackOrRecording when called while idle.
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_idle", "vcr_unfreeze")
{
    vcr_freeze_info freeze{};
    const auto result = vcr_unfreeze(freeze);

    REQUIRE(result == CoreResult::VCR_NeedsPlaybackOrRecording);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_InvalidFormat when the freeze buffer's size field is categorically
 * too small.
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_size_too_small", "vcr_unfreeze")
{
    vcr.task = CoreVCRTask::Recording;

    vcr_freeze_info freeze{
        .size = 15,
    };
    const auto result = vcr_unfreeze(freeze);

    REQUIRE(result == CoreResult::VCR_InvalidFormat);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_NotFromThisMovie when the freeze buffer's uid field doesn't match
 * the current movie's uid.
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_uid_incompatible", "vcr_unfreeze")
{
    vcr.task = CoreVCRTask::Recording;
    vcr.hdr.uid = 0xBEEF;

    vcr_freeze_info freeze{
        .size = 16,
        .uid = 0xDEAD,
    };
    const auto result = vcr_unfreeze(freeze);

    REQUIRE(result == CoreResult::VCR_NotFromThisMovie);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_InvalidFrame when the freeze buffer is from a future sample of the
 * current movie, but the VCR is in read-only mode (which would cause a desync due to the input buffer not being updated
 * and therefore mismatched).
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_desync_risk", "vcr_unfreeze")
{
    g_cfg.vcr_readonly = true;

    vcr.task = CoreVCRTask::Recording;
    vcr.hdr.uid = 0xDEAD;

    vcr_freeze_info freeze{
        .size = 16,
        .uid = 0xDEAD,
        .current_sample = 10,
        .length_samples = 5,
    };
    const auto result = vcr_unfreeze(freeze);

    REQUIRE(result == CoreResult::VCR_InvalidFrame);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_InvalidFormat when the freeze buffer's size field is smaller than
 * the expected size for the given input buffer.
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_malformed_input_size", "vcr_unfreeze")
{
    g_cfg.vcr_readonly = false;

    vcr.task = CoreVCRTask::Recording;
    vcr.hdr.uid = 0xDEAD;

    vcr_freeze_info freeze{
        .size = 16 + sizeof(CoreButtons) * 1,
        .uid = 0xDEAD,
        .current_sample = 10,
        .length_samples = 5,
        .input_buffer = {{1}, {2}},
    };
    const auto result = vcr_unfreeze(freeze);

    REQUIRE(result == CoreResult::VCR_InvalidFormat);
}

/*
 * Tests that vcr_unfreeze succeeds and updates the current sample but not the input buffer when unfreezing while
 * seeking and recording.
 */
TEST_CASE_METHOD(VcrFixture, "input_buffer_doesnt_change_if_seeking_while_recording", "vcr_unfreeze")
{
    g_cfg.vcr_readonly = false;

    vcr.task = CoreVCRTask::Recording;
    vcr.hdr.uid = 0xDEAD;
    vcr.seek_to_frame = std::make_optional(1);
    vcr.current_sample = 2;
    vcr.inputs = {{0xDEAD}, {0xBEEF}, {0xCAFE}};

    vcr_freeze_info freeze{
        .size = 16 + sizeof(CoreButtons) * 2,
        .uid = 0xDEAD,
        .current_sample = 0,
        .length_samples = 5,
        .input_buffer = {{1}, {2}},
    };
    const auto result = vcr_unfreeze(freeze);

    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(vcr.inputs.size() == 3);
    REQUIRE(vcr.inputs[0].value == 0xDEAD);
    REQUIRE(vcr.inputs[1].value == 0xBEEF);
    REQUIRE(vcr.inputs[2].value == 0xCAFE);
    REQUIRE(vcr.current_sample == 0);
}

struct VcrBackupFixture : VcrFixture
{
    const std::filesystem::path test_directory = "vcr-backup-test";
    const std::filesystem::path backup_directory = test_directory / "backups";

    VcrBackupFixture()
    {
        REQUIRE(std::filesystem::create_directories(backup_directory));
        g_core_params.get_backups_directory = [this] { return backup_directory; };
        g_cfg.vcr_readonly = false;
        vcr.task = CoreVCRTask::Recording;
        vcr.movie_path = test_directory / "test.m64";
        vcr.hdr.magic = 0x1a34364d;
        vcr.hdr.version = 3;
        vcr.hdr.uid = 1;
        vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    }

    ~VcrBackupFixture()
    {
        g_core_params.get_backups_directory = [] { return std::filesystem::path{}; };
        vcr.task = CoreVCRTask::Idle;
        std::error_code error;
        std::filesystem::remove_all(test_directory, error);
    }
};

TEST_CASE_METHOD(VcrBackupFixture, "read_write_load_preserves_the_full_previous_movie_in_its_backup", "[vcr_unfreeze]")
{
    const std::vector<CoreButtons> previous_inputs{{1}, {2}, {3}, {4}, {5}};
    vcr.inputs = previous_inputs;
    vcr.hdr.length_samples = previous_inputs.size();
    vcr.hdr.length_vis = 10;
    vcr.hdr.rerecord_count = 7;
    vcr.current_sample = vcr.hdr.length_samples;
    vcr.current_vi = vcr.hdr.length_vis;

    const auto restored_inputs =
        GENERATE(std::vector<CoreButtons>{{9}, {8}}, std::vector<CoreButtons>{{9}, {8}, {7}, {6}, {5}, {4}});
    const auto restored_sample_count = static_cast<uint32_t>(restored_inputs.size());
    vcr_freeze_info freeze{
        .size = 16 + static_cast<uint32_t>(sizeof(CoreButtons)) * (restored_sample_count + 1),
        .uid = vcr.hdr.uid,
        .current_sample = restored_sample_count,
        .current_vi = restored_sample_count * 2,
        .length_samples = restored_sample_count,
        .input_buffer = restored_inputs,
    };
    freeze.input_buffer.emplace_back();
    REQUIRE(vcr_unfreeze(freeze) == CoreResult::Res_Ok);

    auto backup = std::filesystem::directory_iterator(backup_directory);
    REQUIRE(backup != std::filesystem::directory_iterator{});
    const auto previous_backup_path = backup->path();
    CoreVCRMovieHeader backup_header{};
    REQUIRE(vcr_parse_header(previous_backup_path, &backup_header) == CoreResult::Res_Ok);
    REQUIRE(backup_header.length_samples == previous_inputs.size());
    REQUIRE(backup_header.length_vis == 10);
    REQUIRE(backup_header.rerecord_count == 7);

    std::vector<CoreButtons> written_inputs;
    REQUIRE(vcr_read_movie_inputs(previous_backup_path, written_inputs) == CoreResult::Res_Ok);
    REQUIRE(written_inputs == previous_inputs);
    REQUIRE(++backup == std::filesystem::directory_iterator{});

    REQUIRE(vcr_read_movie_inputs(vcr.movie_path, written_inputs) == CoreResult::Res_Ok);
    REQUIRE(written_inputs == restored_inputs);
    REQUIRE(vcr.hdr.rerecord_count == 8);

    REQUIRE(vcr_write_backup() == CoreResult::Res_Ok);
    size_t backup_count = 0;
    for (const auto &entry : std::filesystem::directory_iterator(backup_directory))
    {
        REQUIRE(vcr_read_movie_inputs(entry.path(), written_inputs) == CoreResult::Res_Ok);
        REQUIRE(written_inputs == (entry.path() == previous_backup_path ? previous_inputs : restored_inputs));
        ++backup_count;
    }
    REQUIRE(backup_count == 2);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the input callback when idle.
 * This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads that also
 * try to lock the VCR mutex.
 */
TEST_CASE_METHOD(VcrFixture, "mutex_unlocked_during_input_callback_called_while_idle", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](CoreButtons *input, int index) { REQUIRE(!is_vcr_lock_held()); };

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the input callback when recording (standard appending
 * path). This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads
 * that also try to lock the VCR mutex.
 */
TEST_CASE_METHOD(VcrFixture, "mutex_unlocked_during_input_callback_called_while_recording_1", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](CoreButtons *input, int index) { REQUIRE(!is_vcr_lock_held()); };

    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 4;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the input callback when recording (pseudo-playback
 * path). This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads
 * that also try to lock the VCR mutex.
 */
TEST_CASE_METHOD(VcrFixture, "mutex_unlocked_during_input_callback_called_while_recording_2", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](CoreButtons *input, int index) { REQUIRE(!is_vcr_lock_held()); };

    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 2;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the input callback when playing back.
 * This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads that also
 * try to lock the VCR mutex.
 */
TEST_CASE_METHOD(VcrFixture, "mutex_unlocked_during_input_callback_called_while_playback", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](CoreButtons *input, int index) { REQUIRE(!is_vcr_lock_held()); };

    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 3;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the vr_pause_emu call.
 * This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads that also
 * try to lock the VCR mutex.
 */
TEST_CASE_METHOD(VcrFixture,
    "mutex_unlocked_during_emu_pause_changed_callback_called_while_playback_and_waiting_at_end",
    "vcr_on_controller_poll")
{
    bool called{};
    g_core_params.callbacks.emu_paused_changed = [&](const bool &) {
        called = true;
        REQUIRE(!is_vcr_lock_held());
    };

    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    g_cfg.wait_at_movie_end = true;
    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Playback;
    vcr.current_sample = 3;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(called);
}

/*
 * Tests that stopping the VCR during an input callback while recording does not perform any recording work.
 */
TEST_CASE_METHOD(
    VcrFixture, "stopping_vcr_during_input_callback_while_recording_doesnt_do_recording_work", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](CoreButtons *input, int index) { vcr_stop_all(); };

    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}, {4}};

    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 4;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(vcr.task == CoreVCRTask::Idle);
    REQUIRE(vcr.hdr.length_samples == inputs.size());
    REQUIRE(vcr.current_sample == 4);
}

/*
 * Tests that the VCR mutex is unlocked during callbacks invoked when calling vcr_stop_all with playback task.
 */
TEST_CASE_METHOD(VcrFixture, "mutex_unlocked_during_callbacks_with_playback_task", "vcr_stop_all")
{
    bool task_changed_called = false;
    g_core_params.callbacks.task_changed = [&](auto) {
        task_changed_called = true;
        REQUIRE(!is_vcr_lock_held());
    };

    bool stop_movie_called = false;
    g_core_params.callbacks.stop_movie = [&] {
        stop_movie_called = true;
        REQUIRE(!is_vcr_lock_held());
    };

    vcr.task = CoreVCRTask::Playback;

    vcr_stop_all();

    REQUIRE(task_changed_called);
    REQUIRE(stop_movie_called);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the vr_pause_emu call.
 * This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads that also
 * try to lock the VCR mutex.
 */
TEST_CASE_METHOD(
    VcrFixture, "mutex_unlocked_during_emu_paused_changed_callback_when_seek_ends", "vcr_on_controller_poll")
{
    bool called{};
    g_core_params.callbacks.emu_paused_changed = [&](const bool &) {
        called = true;
        REQUIRE(!is_vcr_lock_held());
    };

    const auto inputs = std::vector<CoreButtons>{{1}, {2}, {3}};
    vcr.inputs = inputs;
    vcr.hdr.length_samples = inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 1;
    vcr.seek_start_sample = 0;
    vcr.seek_to_frame = std::make_optional(1);
    vcr.seek_pause_at_end = true;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(called);
}

TEST_CASE_METHOD(VcrFixture, "seek_overshoot_dialog_runs_without_vcr_lock", "vcr_on_controller_poll")
{
    bool dialog_called{};
    g_core_params.show_dialog = [&](const char *, const char *, CoreMessageTone) {
        dialog_called = true;
        REQUIRE(!is_vcr_lock_held());
        CHECK(g_core_ctx->vcr_get_seek_info().seek_target_sample == SIZE_MAX);
    };

    vcr.inputs = {{1}, {2}, {3}, {4}};
    vcr.hdr.length_samples = vcr.inputs.size();
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.task = CoreVCRTask::Recording;
    vcr.current_sample = 2;
    vcr.seek_to_frame = 1;
    vcr.seek_pause_at_end = true;

    CoreButtons input{};
    vcr_on_controller_poll(0, &input);

    REQUIRE(dialog_called);
    CHECK_FALSE(vcr.seek_to_frame.has_value());
}

TEST_CASE_METHOD(VcrFixture, "fails_when_not_playback", "vcr_continue_recording")
{
    vcr.task = CoreVCRTask::Idle;
    const auto result = vcr_continue_recording();
    REQUIRE(result == CoreResult::VCR_NeedsPlayback);
}

TEST_CASE_METHOD(VcrFixture, "changes_task_and_header_and_inputs", "vcr_continue_recording")
{
    g_core_params.get_plugin_names = [](char *video, char *audio, char *input, char *rsp) {};

    g_cfg.vcr_backups = false;

    vcr.task = CoreVCRTask::Playback;
    vcr.hdr.length_samples = 5;
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.inputs = {{1}, {2}, {3}, {4}, {5}};
    vcr.current_sample = 2;

    const auto result = vcr_continue_recording();

    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(vcr.task == CoreVCRTask::Recording);
    REQUIRE(vcr.hdr.length_samples == 2);
    REQUIRE(vcr.inputs.size() == 2);
    REQUIRE(vcr.inputs[0].value == 1);
    REQUIRE(vcr.inputs[1].value == 2);
}

TEST_CASE_METHOD(VcrFixture, "invokes_task_callback_correctly", "vcr_continue_recording")
{
    g_core_params.get_plugin_names = [](char *video, char *audio, char *input, char *rsp) {};
    bool called{};
    g_core_params.callbacks.task_changed = [&](const auto &) {
        called = true;
        REQUIRE(!is_vcr_lock_held());
    };

    g_cfg.vcr_backups = false;

    vcr.task = CoreVCRTask::Playback;
    vcr.hdr.length_samples = 5;
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.inputs = {{1}, {2}, {3}, {4}, {5}};
    vcr.current_sample = 2;

    const auto result = vcr_continue_recording();

    REQUIRE(called);
}

TEST_CASE_METHOD(VcrFixture, "doesnt_deadlock", "vcr_begin_warp_modify")
{
    g_cfg.vcr_backups = false;
    g_cfg.seek_savestate_interval = 100;

    vcr.task = CoreVCRTask::Recording;
    vcr.hdr.length_samples = 5;
    vcr.hdr.controller_flags = CONTROLLER_X_PRESENT(0);
    vcr.inputs = {{1}, {2}, {3}, {4}, {5}};
    vcr.current_sample = 4;

    const auto result = vcr_begin_warp_modify({{0}, {0}, {0}, {0}});

    REQUIRE(result == CoreResult::Res_Ok);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_0", "vcr_get_sync_data_from_header")
{
    CoreVCRMovieHeader header{};
    header.extended_version = 0;
    set_historical_flag(header, 0x01, true);
    set_historical_flag(header, 0x02, true);
    set_historical_flag(header, 0x04, true);
    set_historical_timing(header, 2.0, 1.5);

    const auto sync_data = vcr_get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == false);
    REQUIRE(sync_data->c_eq_s_accurate == false);
    REQUIRE(sync_data->accurate_rdp_completion == false);
    REQUIRE(sync_data->cpu_cf == 1.0);
    REQUIRE(sync_data->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_1", "vcr_get_sync_data_from_header")
{
    CoreVCRMovieHeader header{};
    header.extended_version = 1;
    set_historical_flag(header, 0x01, true);

    const auto sync_data = vcr_get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == true);
    REQUIRE(sync_data->c_eq_s_accurate == false);
    REQUIRE(sync_data->accurate_rdp_completion == false);
    REQUIRE(sync_data->cpu_cf == 1.0);
    REQUIRE(sync_data->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_2", "vcr_get_sync_data_from_header")
{
    CoreVCRMovieHeader header{};
    header.extended_version = 2;
    set_historical_flag(header, 0x01, true);
    set_historical_flag(header, 0x02, true);

    const auto sync_data = vcr_get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == true);
    REQUIRE(sync_data->c_eq_s_accurate == true);
    REQUIRE(sync_data->accurate_rdp_completion == false);
    REQUIRE(sync_data->cpu_cf == 1.0);
    REQUIRE(sync_data->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_3", "vcr_get_sync_data_from_header")
{
    CoreVCRMovieHeader header{};
    header.extended_version = 3;
    set_historical_flag(header, 0x01, false);
    set_historical_flag(header, 0x02, true);
    set_historical_flag(header, 0x04, true);

    const auto sync_data = vcr_get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == false);
    REQUIRE(sync_data->c_eq_s_accurate == true);
    REQUIRE(sync_data->accurate_rdp_completion == true);
    REQUIRE(sync_data->cpu_cf == 1.0);
    REQUIRE(sync_data->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_4", "vcr_get_sync_data_from_header")
{
    CoreVCRMovieHeader header{};
    header.extended_version = 4;
    set_historical_flag(header, 0x01, true);
    set_historical_flag(header, 0x02, false);
    set_historical_flag(header, 0x04, true);
    set_historical_timing(header, 2.0, 1.5);

    const auto sync_data = vcr_get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == true);
    REQUIRE(sync_data->c_eq_s_accurate == false);
    REQUIRE(sync_data->accurate_rdp_completion == true);
    REQUIRE(sync_data->cpu_cf == 2.0);
    REQUIRE(sync_data->rcp_lag_factor == 1.5);
}

TEST_CASE_METHOD(VcrFixture, "decodes_the_mode_bit_without_historical_metadata", "vcr_get_sync_data_from_header")
{
    const auto modern = GENERATE(false, true);
    CoreVCRMovieHeader header{};
    header.extended_flags.modern = modern;
    // These bytes are reserved in version 5, even if they look like historical data.
    set_historical_timing(header, 2.0, 1.5);
    const auto sync = vcr_get_sync_data_from_header(header);
    REQUIRE(sync.has_value());
    REQUIRE(sync->accuracy_mode_only);
    REQUIRE(sync->c_eq_s_accurate == modern);
    REQUIRE(sync->accurate_rdp_completion == modern);
    REQUIRE_FALSE(sync->wii_vc.has_value());
    REQUIRE_FALSE(sync->cpu_cf.has_value());
    REQUIRE_FALSE(sync->rcp_lag_factor.has_value());
}

TEST_CASE_METHOD(VcrFixture, "returns_nullopt_for_invalid_extended_version", "vcr_get_sync_data_from_header")
{
    CoreVCRMovieHeader header{};
    header.extended_version = 6;

    const auto sync_data = vcr_get_sync_data_from_header(header);

    REQUIRE(!sync_data.has_value());
}

TEST_CASE_METHOD(VcrFixture, "returns_no_warnings_when_sync_data_matches_config", "vcr_get_sync_warnings")
{
    g_cfg.wii_vc_emulation = true;
    g_cfg.core_type = 1;
    g_cfg.c_eq_s_nan_accurate = true;
    g_cfg.accurate_rdp_completion = true;
    g_cfg.cpu_cf = 2.0;
    g_cfg.rcp_lag_factor = 1.5;
    g_cfg.rcp_lag_emulation = true;

    SyncData sync_data{
        .wii_vc = true,
        .c_eq_s_accurate = true,
        .accurate_rdp_completion = true,
        .cpu_cf = 2.0,
        .rcp_lag_factor = 1.5,
    };

    const auto warnings = vcr_get_sync_warnings(sync_data);

    REQUIRE(warnings.empty());
}

TEST_CASE_METHOD(VcrFixture, "returns_warnings_for_unspecified_optional_fields", "vcr_get_sync_warnings")
{
    g_cfg.wii_vc_emulation = false;
    g_cfg.accurate_rdp_completion = false;

    SyncData sync_data{
        .wii_vc = false,
        .c_eq_s_accurate = std::nullopt,
        .accurate_rdp_completion = false,
        .cpu_cf = std::nullopt,
        .rcp_lag_factor = std::nullopt,
    };

    const auto warnings = vcr_get_sync_warnings(sync_data);

    REQUIRE(warnings.size() == 3);
    REQUIRE(warnings[0] == "C.EQ.S correctness not specified in movie.");
    REQUIRE(warnings[1] == "CPU counter factor not specified in movie.");
    REQUIRE(warnings[2] == "RCP lag factor not specified in movie.");
}

TEST_CASE_METHOD(VcrFixture, "returns_warnings_when_bool_flags_mismatch_config", "vcr_get_sync_warnings")
{
    g_cfg.wii_vc_emulation = false;
    g_cfg.core_type = GENERATE(0, 1, 2);
    g_cfg.c_eq_s_nan_accurate = g_cfg.core_type == 1;
    g_cfg.accurate_rdp_completion = false;
    g_cfg.cpu_cf = 1.0;
    g_cfg.rcp_lag_factor = 1.0;
    g_cfg.rcp_lag_emulation = true;

    SyncData sync_data{
        .wii_vc = true,
        .c_eq_s_accurate = false,
        .accurate_rdp_completion = true,
        .cpu_cf = 1.0,
        .rcp_lag_factor = 1.0,
    };

    const auto warnings = vcr_get_sync_warnings(sync_data);

    REQUIRE(warnings.size() == 3);
    REQUIRE(warnings[0] == "WiiVC mode enabled in movie, but disabled in emulator.");
    const std::string ceqs_warning = "C.EQ.S correctness disabled in movie, but enabled in emulator.";
    if (g_cfg.core_type == 1)
    {
        REQUIRE(warnings[1] == ceqs_warning);
    }
    else
    {
        REQUIRE(
            warnings[1] ==
            ceqs_warning + " The Interpreter and Pure Interpreter cores always treat C.EQ.S correctness as enabled.");
    }
    REQUIRE(warnings[2] == "RDP completion accuracy enabled in movie, but disabled in emulator.");
}

TEST_CASE_METHOD(VcrFixture, "returns_warnings_when_double_values_mismatch_config", "vcr_get_sync_warnings")
{
    g_cfg.wii_vc_emulation = false;
    g_cfg.core_type = 1;
    g_cfg.c_eq_s_nan_accurate = false;
    g_cfg.accurate_rdp_completion = false;
    g_cfg.cpu_cf = 2.5;
    g_cfg.rcp_lag_factor = 1.5;
    g_cfg.rcp_lag_emulation = true;

    SyncData sync_data{
        .wii_vc = false,
        .c_eq_s_accurate = false,
        .accurate_rdp_completion = false,
        .cpu_cf = 1.5,
        .rcp_lag_factor = 0.5,
    };

    const auto warnings = vcr_get_sync_warnings(sync_data);

    REQUIRE(warnings.size() == 2);
    REQUIRE(warnings[0] == "CPU counter factor 1.5 in movie, but 2.5 in emulator.");
    REQUIRE(warnings[1] == "RCP lag factor 0.5 in movie, but 1.5 in emulator.");
}

TEST_CASE_METHOD(VcrFixture, "returns_no_warnings_when_rcp_lag_factor_mismatch_without_lag_emulation_enabled",
    "vcr_get_sync_warnings")
{
    g_cfg.wii_vc_emulation = false;
    g_cfg.core_type = 1;
    g_cfg.c_eq_s_nan_accurate = false;
    g_cfg.accurate_rdp_completion = false;
    g_cfg.cpu_cf = 1.0;
    g_cfg.rcp_lag_factor = 2.0;
    g_cfg.rcp_lag_emulation = 0;

    SyncData sync_data{
        .wii_vc = false,
        .c_eq_s_accurate = false,
        .accurate_rdp_completion = false,
        .cpu_cf = 1.0,
        .rcp_lag_factor = 0.0,
    };

    const auto warnings = vcr_get_sync_warnings(sync_data);

    REQUIRE(warnings.size() == 0);
}

namespace
{
constexpr auto replace_movie_path = "test_replace_author.m64";

void create_test_movie(const std::string &author, const std::string &description)
{
    CoreVCRMovieHeader hdr{};
    hdr.magic = 0x1a34364d;
    hdr.version = 3;
    hdr.length_samples = 0;

    std::vector<uint8_t> bytes(sizeof(hdr));
    std::memcpy(bytes.data(), &hdr, sizeof(hdr));
    std::memcpy(bytes.data() + 0x222, author.data(), author.size());
    std::memcpy(bytes.data() + 0x300, description.data(), description.size());

    REQUIRE(IOUtils::write_entire_file(replace_movie_path, bytes));
}

std::string read_movie_field(size_t offset, size_t size)
{
    const auto buf = IOUtils::read_entire_file(replace_movie_path);
    REQUIRE(buf.size() >= offset + size);

    std::string out(reinterpret_cast<const char *>(buf.data() + offset), size);
    out.resize(std::strlen(out.c_str()));
    return out;
}

std::string read_movie_author()
{
    return read_movie_field(0x222, 222);
}

std::string read_movie_description()
{
    return read_movie_field(0x300, 256);
}
} // namespace

TEST_CASE_METHOD(VcrFixture, "replaces_author_only_keeps_description", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result = vcr_replace_author_info(replace_movie_path, std::string("new author"), std::nullopt);

    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "new author");
    REQUIRE(read_movie_description() == "old description");
}

TEST_CASE_METHOD(VcrFixture, "replaces_description_only_keeps_author", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result = vcr_replace_author_info(replace_movie_path, std::nullopt, std::string("new description"));

    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "old author");
    REQUIRE(read_movie_description() == "new description");
}

TEST_CASE_METHOD(VcrFixture, "replaces_author_and_description", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result =
        vcr_replace_author_info(replace_movie_path, std::string("new author"), std::string("new description"));

    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "new author");
    REQUIRE(read_movie_description() == "new description");
}

TEST_CASE_METHOD(VcrFixture, "nullopt_fields_leave_movie_unchanged", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result = vcr_replace_author_info(replace_movie_path, std::nullopt, std::nullopt);

    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "old author");
    REQUIRE(read_movie_description() == "old description");
}

TEST_CASE_METHOD(VcrFixture, "identical_values_leave_movie_unchanged", "vcr_replace_author_info")
{
    create_test_movie("same author", "same description");

    const auto result =
        vcr_replace_author_info(replace_movie_path, std::string("same author"), std::string("same description"));

    REQUIRE(result == CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "same author");
    REQUIRE(read_movie_description() == "same description");
}

TEST_CASE_METHOD(VcrFixture, "author_longer_than_222_returns_invalid_format", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result = vcr_replace_author_info(replace_movie_path, std::string(223, 'a'), std::nullopt);

    REQUIRE(result == CoreResult::VCR_InvalidFormat);
    REQUIRE(read_movie_author() == "old author");
}

TEST_CASE_METHOD(VcrFixture, "description_longer_than_256_returns_invalid_format", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result = vcr_replace_author_info(replace_movie_path, std::nullopt, std::string(257, 'b'));

    REQUIRE(result == CoreResult::VCR_InvalidFormat);
    REQUIRE(read_movie_description() == "old description");
}

TEST_CASE_METHOD(VcrFixture, "missing_file_returns_bad_file", "vcr_replace_author_info")
{
    std::filesystem::remove(replace_movie_path);

    const auto result = vcr_replace_author_info(replace_movie_path, std::string("new author"), std::nullopt);

    REQUIRE(result == CoreResult::VCR_BadFile);
}

#pragma endregion
