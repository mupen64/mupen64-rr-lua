/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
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
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>

#include <Common/IOUtils.hpp>
#include <Core/Memory/Savestates.hpp>
#include <Core/R4300/VCR.hpp>
#include <Core/R4300/R4300.hpp>
#include <vector>

static Core::CoreCfg g_cfg{};
static std::string g_last_notification_id{};
static std::string g_last_notification_message{};
static std::string g_last_notification_title{};
static Core::CoreMessageTone g_last_notification_tone{};
static Core::CoreParams g_core_params{};
static Core::CoreCtx *g_core_ctx = nullptr;

struct VcrFixture
{
    VcrFixture()
    {
        g_core_params.callbacks = {};
        Core::VCR::stop_all();

        std::filesystem::remove("test.m64");
        std::filesystem::remove("test.st");
        std::filesystem::remove("test.cht");

        Core::VCR::g_state = {};
        g_cfg = {};
        g_core_params.cfg = &g_cfg;
        for (auto &control : g_core_params.controls) control = {};
        g_core_params.input_get_keys = [](int32_t, Core::CoreButtons *) {};
        g_core_params.input_set_keys = [](int32_t, Core::CoreButtons) {};
        g_core_params.callbacks = {};
        Core::create(&g_core_params, &g_core_ctx);
        g_core_ctx->cht_set_list({});
    }

    ~VcrFixture()
    {
        // Other tests reset the VCR state without stopping the movie, which would leave its cheats active.
        g_core_params.callbacks = {};
        Core::VCR::stop_all();
    }
};

static void set_historical_flag(Core::CoreVCRMovieHeader &header, uint8_t mask, bool value)
{
    header.extended_flags.data = value ? header.extended_flags.data | mask : header.extended_flags.data & ~mask;
}

static void set_timing(Core::CoreVCRMovieHeader &header, double cpu_cf, double rcp_lag_factor)
{
    header.extended_data.cpu_cf = cpu_cf;
    header.extended_data.rcp_lag_factor = rcp_lag_factor;
}

static bool is_vcr_lock_held()
{
    bool unlocked;
    std::thread([&] {
        unlocked = Core::VCR::g_mutex.try_lock();
        if (unlocked)
        {
            Core::VCR::g_mutex.unlock();
        }
    }).join();
    return !unlocked;
}

#pragma region Integration

TEST_CASE_METHOD(VcrFixture, "reset_pending_returns_unmodified_input", "vcr_on_controller_poll")
{
    const auto INPUT_VALUE = 0xDEAD;

    Core::VCR::g_state.reset_pending = true;

    Core::CoreButtons input = {INPUT_VALUE};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(input.value == INPUT_VALUE);
}

TEST_CASE_METHOD(VcrFixture, "seek_savestate_loading_returns_unmodified_input", "vcr_on_controller_poll")
{
    const auto INPUT_VALUE = 0xDEAD;

    Core::VCR::g_state.seek_savestate_loading = true;

    Core::CoreButtons input = {INPUT_VALUE};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(input.value == INPUT_VALUE);
}

TEST_CASE_METHOD(VcrFixture, "idle_task_returns_input_from_getkeys", "vcr_on_controller_poll")
{
    const auto INPUT_VALUE = 0xDEAD;

    g_core_params.input_get_keys = [](int32_t index, Core::CoreButtons *input) { *input = {INPUT_VALUE}; };

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(input.value == INPUT_VALUE);
}

TEST_CASE_METHOD(VcrFixture, "playback_returns_correct_input", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 2;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(input.value == inputs[2].value);
}

/*
 * Tests that vcr_on_controller_poll returns the correct input for multiple controllers during playback.
 */
TEST_CASE_METHOD(VcrFixture, "playback_returns_correct_input_2", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<Core::CoreButtons>{
        {0},
        {0},
        {1},
        {1},
        {2},
        {2},
    };

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0) | Core::controller_present_mask(1);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 0;

    Core::CoreButtons input{};

    Core::VCR::on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[0].value);

    Core::VCR::on_controller_poll(1, &input);
    REQUIRE(input.value == inputs[1].value);

    Core::VCR::on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[2].value);

    Core::VCR::on_controller_poll(1, &input);
    REQUIRE(input.value == inputs[3].value);

    Core::VCR::on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[4].value);

    Core::VCR::on_controller_poll(1, &input);
    REQUIRE(input.value == inputs[5].value);
}

/*
 * Tests that vcr_on_controller_poll returns the correct input for multiple sparse controllers during playback.
 */
TEST_CASE_METHOD(VcrFixture, "playback_returns_correct_input_3", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<Core::CoreButtons>{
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

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags =
        Core::controller_present_mask(0) | Core::controller_present_mask(2) | Core::controller_present_mask(3);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 0;

    Core::CoreButtons input{};

    Core::VCR::on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[0].value);

    Core::VCR::on_controller_poll(2, &input);
    REQUIRE(input.value == inputs[1].value);

    Core::VCR::on_controller_poll(3, &input);
    REQUIRE(input.value == inputs[2].value);

    Core::VCR::on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[3].value);

    Core::VCR::on_controller_poll(2, &input);
    REQUIRE(input.value == inputs[4].value);

    Core::VCR::on_controller_poll(3, &input);
    REQUIRE(input.value == inputs[5].value);

    Core::VCR::on_controller_poll(0, &input);
    REQUIRE(input.value == inputs[6].value);

    Core::VCR::on_controller_poll(2, &input);
    REQUIRE(input.value == inputs[7].value);

    Core::VCR::on_controller_poll(3, &input);
    REQUIRE(input.value == inputs[8].value);
}

TEST_CASE_METHOD(
    VcrFixture, "controller_index_for_sample_returns_contiguous_controller", "vcr_controller_index_for_sample")
{
    Core::VCR::g_state.inputs.resize(8);
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0) | Core::controller_present_mask(1);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;

    REQUIRE(Core::VCR::controller_index_for_sample(0) == 0);
    REQUIRE(Core::VCR::controller_index_for_sample(1) == 1);
    REQUIRE(Core::VCR::controller_index_for_sample(2) == 0);
    REQUIRE(Core::VCR::controller_index_for_sample(7) == 1);
}

TEST_CASE_METHOD(VcrFixture, "controller_index_for_sample_returns_sparse_controller", "vcr_controller_index_for_sample")
{
    Core::VCR::g_state.inputs.resize(8);
    Core::VCR::g_state.hdr.controller_flags =
        Core::controller_present_mask(0) | Core::controller_present_mask(2) | Core::controller_present_mask(3);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;

    REQUIRE(Core::VCR::controller_index_for_sample(0) == 0);
    REQUIRE(Core::VCR::controller_index_for_sample(1) == 2);
    REQUIRE(Core::VCR::controller_index_for_sample(2) == 3);
    REQUIRE(Core::VCR::controller_index_for_sample(3) == 0);
    REQUIRE(Core::VCR::controller_index_for_sample(7) == 2);
}

TEST_CASE_METHOD(VcrFixture, "controller_index_for_sample_works_while_recording", "vcr_controller_index_for_sample")
{
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(1) | Core::controller_present_mask(3);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;

    REQUIRE(Core::VCR::controller_index_for_sample(0) == 1);
    REQUIRE(Core::VCR::controller_index_for_sample(1) == 3);
    REQUIRE(Core::VCR::controller_index_for_sample(2) == 1);
}

TEST_CASE_METHOD(VcrFixture, "controller_index_for_sample_returns_no_controller_when_movie_has_none",
    "vcr_controller_index_for_sample")
{
    Core::VCR::g_state.inputs.resize(1);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;

    REQUIRE(Core::VCR::controller_index_for_sample(0) == -1);
}

TEST_CASE_METHOD(
    VcrFixture, "controller_index_for_sample_returns_no_controller_when_idle", "vcr_controller_index_for_sample")
{
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);

    REQUIRE(Core::VCR::controller_index_for_sample(0) == -1);
}

TEST_CASE_METHOD(VcrFixture, "record_appends_input", "vcr_on_controller_poll")
{
    g_cfg.vcr_overwrite_in_place = GENERATE(false, true);
    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 4;

    Core::CoreButtons input{0xDEAD};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(Core::VCR::g_state.inputs.back().value == 0xDEAD);
}

TEST_CASE_METHOD(VcrFixture, "recording_overwrites_only_the_current_input_sample", "vcr_on_controller_poll")
{
    g_cfg.vcr_overwrite_in_place = true;
    g_core_params.input_get_keys = [](int32_t, Core::CoreButtons *input) { input->value = 0x10; };
    g_core_params.callbacks.input = [](Core::CoreButtons *input, int32_t) { input->value |= 0x20; };

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 1;
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}};
    Core::VCR::g_state.hdr.length_samples = Core::VCR::g_state.inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0) | Core::controller_present_mask(2);
    Core::VCR::g_state.seek_savestates = {{0, {}}, {1, {}}, {3, {}}};

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(2, &input);

    REQUIRE(input.value == 0x30);
    REQUIRE(Core::VCR::g_state.current_sample == 2);
    REQUIRE(Core::VCR::g_state.inputs.size() == 4);
    REQUIRE(Core::VCR::g_state.hdr.length_samples == 4);
    CHECK(Core::VCR::g_state.inputs[0].value == 1);
    CHECK(Core::VCR::g_state.inputs[1].value == 0x30);
    CHECK(Core::VCR::g_state.inputs[2].value == 3);
    CHECK(Core::VCR::g_state.inputs[3].value == 4);
    REQUIRE(Core::VCR::g_state.seek_savestates.size() == 1);
    CHECK(Core::VCR::g_state.seek_savestates.contains(0));
}

TEST_CASE_METHOD(VcrFixture, "recording_replays_existing_input_when_overwrite_is_blocked", "vcr_on_controller_poll")
{
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 1;
    Core::VCR::g_state.inputs = {{1}, {2}, {3}};
    Core::VCR::g_state.hdr.length_samples = Core::VCR::g_state.inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    g_core_params.input_get_keys = [](int32_t, Core::CoreButtons *input) { input->value = 0x10; };
    g_core_params.callbacks.input = [](Core::CoreButtons *input, int32_t) { input->value = 0x20; };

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
        Core::VCR::g_state.seek_to_frame = 2;
    }

    SECTION("Completing a seek")
    {
        g_cfg.vcr_overwrite_in_place = true;
        Core::VCR::g_state.seek_to_frame = 1;
    }

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(input.value == 2);
    CHECK(Core::VCR::g_state.inputs[1].value == 2);
}

TEST_CASE_METHOD(VcrFixture, "seek_continues_when_end_not_reached", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 1;
    Core::VCR::g_state.seek_to_frame = std::make_optional(3);

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(Core::VCR::g_state.seek_to_frame.has_value());
}

TEST_CASE_METHOD(VcrFixture, "seek_stops_when_end_reached", "vcr_on_controller_poll")
{
    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 3;
    Core::VCR::g_state.seek_to_frame = std::make_optional(3);

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(!Core::VCR::g_state.seek_to_frame.has_value());
}

TEST_CASE_METHOD(VcrFixture, "seek_savestate_eviction_uses_the_oldest_eligible_sample", "[vcr_on_controller_poll]")
{
    g_cfg.seek_savestate_interval = 1;
    g_cfg.seek_savestate_max_count = 2;
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.inputs.resize(10'000);
    Core::VCR::g_state.hdr.length_samples = Core::VCR::g_state.inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.current_sample = 9'900;
    Core::VCR::g_state.seek_savestates = {{0, {0}}, {10'000, {1}}, {10'001, {2}}};

    std::vector<size_t> expected_evictions;
    SECTION("Evicts the oldest of multiple eligible checkpoints")
    {
        Core::VCR::g_state.seek_savestates[9'600] = {3};
        Core::VCR::g_state.seek_savestates[4'800] = {4};
        expected_evictions = {4'800};
    }
    SECTION("Keeps sample zero and checkpoints at or beyond the movie end")
    {
    }

    auto expected_savestates = Core::VCR::g_state.seek_savestates;
    for (const auto sample : expected_evictions) expected_savestates.erase(sample);

    std::vector<size_t> evicted_samples;
    g_core_params.callbacks.seek_savestate_changed = [&](size_t sample) {
        CHECK_FALSE(is_vcr_lock_held());
        evicted_samples.push_back(sample);
    };
    // Savestates are only queued while the core is executing.
    Core::R4300::g_state.core_executing = true;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    Core::R4300::g_state.core_executing = false;
    Core::Savestates::on_core_stop();
    g_core_params.callbacks = {};
    CHECK(Core::VCR::g_state.seek_savestates == expected_savestates);
    CHECK(evicted_samples == expected_evictions);
}

TEST_CASE_METHOD(VcrFixture, "produces_correct_paths_with_start_type_from_start", "vcr_get_generated_file_info")
{
    Core::CoreVCRGeneratedFileInfo info =
        Core::VCR::get_generated_file_info("test.m64", Core::MOVIE_START_FROM_NOTHING);

    REQUIRE(info.movie_path == "test.m64");
    REQUIRE(info.st_path.empty());
    REQUIRE(info.cht_path.empty());
}

TEST_CASE_METHOD(VcrFixture, "produces_correct_paths_with_start_type_from_savestate", "vcr_get_generated_file_info")
{
    Core::CoreVCRGeneratedFileInfo info =
        Core::VCR::get_generated_file_info("test.m64", Core::MOVIE_START_FROM_SNAPSHOT);

    REQUIRE(info.movie_path == "test.m64");
    REQUIRE(info.st_path == "test.st");
    REQUIRE(info.cht_path.empty());
}

TEST_CASE_METHOD(VcrFixture, "produces_correct_paths_with_start_type_from_eeprom", "vcr_get_generated_file_info")
{
    Core::CoreVCRGeneratedFileInfo info = Core::VCR::get_generated_file_info("test.m64", Core::MOVIE_START_FROM_EEPROM);

    REQUIRE(info.movie_path == "test.m64");
    REQUIRE(info.st_path.empty());
    REQUIRE(info.cht_path.empty());
}

TEST_CASE_METHOD(VcrFixture, "produces_correct_paths_with_cheats", "vcr_get_generated_file_info")
{
    Core::CoreCheat cheat{};
    g_core_ctx->cht_set_list({cheat});

    Core::CoreVCRGeneratedFileInfo info = Core::VCR::get_generated_file_info("test.m64", Core::MOVIE_START_FROM_EEPROM);

    REQUIRE(info.movie_path == "test.m64");
    REQUIRE(info.st_path.empty());
    REQUIRE(info.cht_path == "test.cht");
}

TEST_CASE_METHOD(VcrFixture, "writes_zero_extended_header_when_extended_format_is_disabled", "vcr_start_record")
{
    g_cfg.vcr_write_extended_format = false;
    g_cfg.cpu_cf = 1.0;
    g_core_params.input_get_keys = [](int32_t, Core::CoreButtons *input) { input->value = 1; };

    const auto start_result =
        Core::VCR::start_record("test.m64", Core::MOVIE_START_FROM_NOTHING, "author", "description");
    REQUIRE(start_result == Core::CoreResult::Res_Ok);

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);
    REQUIRE(Core::VCR::g_state.hdr.length_samples == 1);

    const auto stop_result = Core::VCR::stop_all();
    REQUIRE(stop_result == Core::CoreResult::Res_Ok);

    const auto bytes = IOUtils::read_entire_file("test.m64");
    REQUIRE(bytes.size() >= sizeof(Core::CoreVCRMovieHeader));

    Core::CoreVCRMovieHeader written_header{};
    std::memcpy(&written_header, bytes.data(), sizeof(written_header));
    REQUIRE(written_header.extended_version == 0);
    REQUIRE(written_header.extended_flags.data == 0);

    const auto extended_data_offset = offsetof(Core::CoreVCRMovieHeader, extended_data);
    for (size_t i = 0; i < sizeof(written_header.extended_data); ++i)
    {
        REQUIRE(bytes[extended_data_offset + i] == 0);
    }
}

TEST_CASE_METHOD(VcrFixture, "records_sync_settings_in_the_current_extended_format", "vcr_start_record")
{
    const auto modern = GENERATE(false, true);
    const auto wii_vc = GENERATE(false, true);
    const auto rcp_lag = GENERATE(false, true);
    g_cfg.accuracy_mode = modern;
    g_cfg.wii_vc_emulation = wii_vc;
    g_cfg.cpu_cf = 1.5;
    g_cfg.rcp_lag_emulation = rcp_lag;
    g_cfg.rcp_lag_factor = 2.5;
    const auto result = Core::VCR::start_record("test.m64", Core::MOVIE_START_FROM_NOTHING, "author", "description");
    REQUIRE(result == Core::CoreResult::Res_Ok);
    const auto &hdr = Core::VCR::g_state.hdr;
    REQUIRE(hdr.extended_version == 5);
    REQUIRE(hdr.extended_flags.data == ((wii_vc ? 0x01 : 0) | (modern ? 0x02 : 0)));
    REQUIRE(hdr.extended_data.cpu_cf == 1.5);
    REQUIRE(hdr.extended_data.rcp_lag_factor == (rcp_lag ? 2.5 : 0.0));
    REQUIRE(hdr.extended_data.unused_3 == 0);
    const auto sync = Core::VCR::get_sync_data_from_header(hdr);
    REQUIRE(sync.has_value());
    const auto user = Core::VCR::extract_sync_params(g_cfg);
    REQUIRE(sync->wii_vc == user.wii_vc_emulation);
    REQUIRE(sync->c_eq_s_accurate == user.c_eq_s_nan_accurate);
    REQUIRE(sync->accurate_rdp_completion == user.accurate_rdp_completion);
    REQUIRE(sync->cpu_cf == user.cpu_cf);
    REQUIRE(sync->rcp_lag_factor == user.rcp_lag_factor);
}

TEST_CASE_METHOD(VcrFixture, "plays_movies_with_future_extended_format_version", "vcr_start_playback")
{
    Core::CoreVCRMovieHeader header{};
    header.magic = 0x1a34364d;
    header.version = 3;
    header.extended_version = Core::CoreVCRMovieHeader{}.extended_version + 1;
    std::memcpy(header.rom_name, Core::R4300::g_state.rom.header.nom, sizeof(Core::R4300::g_state.rom.header.nom));
    header.rom_crc1 = Core::R4300::g_state.rom.header.CRC1;
    header.rom_country = Core::R4300::g_state.rom.header.Country_code;

    std::ofstream movie("test.m64", std::ios::binary);
    REQUIRE(movie.good());
    movie.write(reinterpret_cast<const char *>(&header), sizeof(header));
    movie.close();
    REQUIRE(movie.good());

    g_last_notification_id.clear();
    g_last_notification_message.clear();
    g_last_notification_title.clear();
    g_core_params.show_notification = [](std::string_view id, const Core::LocalizedText &message,
                                          const Core::LocalizedText &title, Core::CoreMessageTone tone) {
        g_last_notification_id = id;
        g_last_notification_message = message.key;
        g_last_notification_title = title.key;
        g_last_notification_tone = tone;
    };

    const auto previous_core_executing = Core::R4300::g_state.core_executing;
    Core::R4300::g_state.core_executing = true;
    const auto result = Core::VCR::start_playback("test.m64");
    Core::R4300::g_state.core_executing = previous_core_executing;
    g_core_params.show_notification = [](const auto &...) {};

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE_FALSE(Core::VCR::g_state.sync_config.has_value());
    REQUIRE(g_last_notification_id == "vcr_newer_movie_format");
    REQUIRE(g_last_notification_message == Core::TextKey::vcr_newer_movie_format_warning);
    REQUIRE(g_last_notification_title == Core::TextKey::title_vcr);
    REQUIRE(g_last_notification_tone == Core::CoreMessageTone::Warn);
}

TEST_CASE_METHOD(VcrFixture, "playback_uses_recorded_settings_without_changing_preferences", "vcr_start_playback")
{
    const auto version = GENERATE(0, 1, 2, 3, 4, 5);
    const auto accurate = GENERATE(false, true);
    const auto adjust_settings_for_sync = GENERATE(false, true);
    CAPTURE(version, accurate, adjust_settings_for_sync);
    Core::CoreVCRMovieHeader header{};
    header.magic = 0x1a34364d;
    header.version = 3;
    header.extended_version = version;
    set_historical_flag(header, 0x01, true);
    set_historical_flag(header, 0x02, accurate);
    set_historical_flag(header, 0x04, !accurate);
    set_timing(header, 2.5, 1.75);
    if (version == 5) header.extended_flags.data = accurate ? 0x03 : 0x01;
    std::memcpy(header.rom_name, Core::R4300::g_state.rom.header.nom, sizeof(Core::R4300::g_state.rom.header.nom));
    header.rom_crc1 = Core::R4300::g_state.rom.header.CRC1;
    header.rom_country = Core::R4300::g_state.rom.header.Country_code;

    std::ofstream movie("test.m64", std::ios::binary);
    movie.write(reinterpret_cast<const char *>(&header), sizeof(header));
    movie.close();
    REQUIRE(movie.good());

    g_cfg.vcr_adjust_settings_for_sync = adjust_settings_for_sync;
    g_cfg.core_type = 1;
    g_cfg.accuracy_mode = 1;
    g_cfg.cpu_cf = 1.5;
    g_cfg.rcp_lag_emulation = true;
    g_cfg.rcp_lag_factor = 3.0;

    static std::vector<std::string> notification_ids;
    notification_ids.clear();
    g_core_params.show_notification = [](std::string_view id, const Core::LocalizedText &, const Core::LocalizedText &,
                                          Core::CoreMessageTone) { notification_ids.emplace_back(id); };
    const auto previous_core_executing = Core::R4300::g_state.core_executing;
    Core::R4300::g_state.core_executing = true;
    const auto result = Core::VCR::start_playback("test.m64");
    Core::R4300::g_state.core_executing = previous_core_executing;
    g_core_params.show_notification = [](const auto &...) {};
    REQUIRE(result == Core::CoreResult::Res_Ok);
    for (const auto &id : notification_ids) REQUIRE(id == "vcr_unexpected_extended_flags");
    REQUIRE(Core::VCR::g_state.sync_config.has_value());
    const Core::CoreVCRSyncParams recorded{
        .wii_vc_emulation = version >= 1,
        .c_eq_s_nan_accurate = version >= 2 && accurate,
        .accurate_rdp_completion = version == 5 ? accurate : version >= 3 && !accurate,
        .cpu_cf = version >= 4 ? 2.5 : 1.0,
        .rcp_lag_factor = version >= 4 ? 1.75 : 0.0,
    };
    REQUIRE(g_core_ctx->vcr_has_sync_override());
    REQUIRE(g_core_ctx->vcr_get_sync_params() == recorded);

    // The settings don't change until the ROM restarts.
    REQUIRE(Core::R4300::get_sync_config() == Core::VCR::extract_sync_params(g_cfg));
    REQUIRE(Core::VCR::needs_sync_restart() == adjust_settings_for_sync);
    Core::VCR::apply_sync_config();
    REQUIRE_FALSE(Core::VCR::needs_sync_restart());
    REQUIRE(Core::R4300::get_sync_config() ==
            (adjust_settings_for_sync ? recorded : Core::VCR::extract_sync_params(g_cfg)));

    REQUIRE(g_cfg.wii_vc_emulation == false);
    REQUIRE(g_cfg.accuracy_mode == 1);
    REQUIRE(g_cfg.cpu_cf == 1.5);
    REQUIRE(g_cfg.rcp_lag_factor == 3.0);

    bool rerecord = false;
    SECTION("stop playback")
    {
    }
    SECTION("continue recording upgrades to the mode format")
    {
        REQUIRE(Core::VCR::continue_recording() == Core::CoreResult::Res_Ok);
        rerecord = true;
    }
    SECTION("read-write savestate load upgrades to the mode format")
    {
        Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
        Core::VCR::freeze_info freeze;
        REQUIRE(Core::VCR::freeze(freeze));
        g_cfg.vcr_readonly = false;
        REQUIRE(Core::VCR::unfreeze(freeze) == Core::CoreResult::Res_Ok);
        rerecord = true;
    }
    if (rerecord)
    {
        REQUIRE(Core::VCR::g_state.sync_config.has_value());
        REQUIRE(Core::VCR::g_state.hdr.extended_version == 5);
        REQUIRE(Core::VCR::g_state.hdr.extended_flags.data == 0x02);
        REQUIRE(Core::VCR::g_state.hdr.extended_data.cpu_cf == 1.5);
        REQUIRE(Core::VCR::g_state.hdr.extended_data.rcp_lag_factor == 3.0);
        REQUIRE(Core::VCR::needs_sync_restart() == adjust_settings_for_sync);
        Core::VCR::apply_sync_config();
        REQUIRE(Core::R4300::get_sync_config().wii_vc_emulation == false);
        REQUIRE(Core::R4300::get_sync_config().c_eq_s_nan_accurate == true);
        REQUIRE(Core::R4300::get_sync_config().accurate_rdp_completion == true);
        REQUIRE(Core::R4300::get_sync_config().cpu_cf == 1.5);
        REQUIRE(Core::R4300::get_sync_config().rcp_lag_factor == 3.0);
        REQUIRE_FALSE(g_core_ctx->vcr_has_sync_override());
        REQUIRE(g_core_ctx->vcr_get_sync_params() == Core::VCR::extract_sync_params(g_cfg));
    }
    REQUIRE(Core::VCR::stop_all() == Core::CoreResult::Res_Ok);
    REQUIRE_FALSE(Core::VCR::g_state.sync_config.has_value());
    REQUIRE_FALSE(Core::VCR::g_state.owns_cheat_layer);

    // The ROM keeps using the movie's settings until it restarts.
    const bool uses_movie_settings = adjust_settings_for_sync && !rerecord;
    REQUIRE(g_core_ctx->vcr_has_sync_override() == uses_movie_settings);
    REQUIRE(g_core_ctx->vcr_get_sync_params().has_value() == adjust_settings_for_sync);
    REQUIRE(Core::VCR::needs_sync_restart() == uses_movie_settings);
    Core::VCR::apply_sync_config();
    REQUIRE_FALSE(g_core_ctx->vcr_has_sync_override());
    REQUIRE_FALSE(g_core_ctx->vcr_get_sync_params().has_value());
    REQUIRE(Core::R4300::get_sync_config() == Core::VCR::extract_sync_params(g_cfg));
    REQUIRE(Core::R4300::get_sync_config().c_eq_s_nan_accurate == true);
    REQUIRE(Core::R4300::get_sync_config().accurate_rdp_completion == true);
    REQUIRE(Core::R4300::get_sync_config().cpu_cf == 1.5);
    REQUIRE(Core::R4300::get_sync_config().rcp_lag_factor == 3.0);
}

TEST_CASE_METHOD(VcrFixture, "missing_snapshot_does_not_override_settings", "vcr_start_playback")
{
    Core::CoreVCRMovieHeader header{};
    header.magic = 0x1a34364d;
    header.version = 3;
    header.start_flags = Core::MOVIE_START_FROM_SNAPSHOT;
    std::memcpy(header.rom_name, Core::R4300::g_state.rom.header.nom, sizeof(Core::R4300::g_state.rom.header.nom));
    header.rom_crc1 = Core::R4300::g_state.rom.header.CRC1;
    header.rom_country = Core::R4300::g_state.rom.header.Country_code;
    std::ofstream movie("test.m64", std::ios::binary);
    movie.write(reinterpret_cast<const char *>(&header), sizeof(header));
    movie.close();
    REQUIRE(movie.good());

    const auto previous_core_executing = Core::R4300::g_state.core_executing;
    Core::R4300::g_state.core_executing = true;
    const auto result = Core::VCR::start_playback("test.m64");
    Core::R4300::g_state.core_executing = previous_core_executing;
    REQUIRE(result == Core::CoreResult::VCR_InvalidSavestate);
    REQUIRE_FALSE(Core::VCR::g_state.sync_config.has_value());
    REQUIRE_FALSE(Core::VCR::g_state.owns_cheat_layer);
    REQUIRE(Core::R4300::get_sync_config() == Core::VCR::extract_sync_params(g_cfg));
}

#pragma endregion

#pragma region Unit

// ee2a0e4
TEST_CASE_METHOD(VcrFixture, "input_callback_called_when_using_input_buffer_during_recording", "vcr_on_controller_poll")
{
    static bool called = false;
    g_core_params.callbacks.input = [](Core::CoreButtons *input, int index) { called = true; };

    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 2;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(called);
}

// 94e3d9d
TEST_CASE_METHOD(VcrFixture, "sample_length_gets_clamped_to_buffer_max", "read_movie_header")
{
    Core::CoreVCRMovieHeader hdr{};
    hdr.magic = 0x1a34364d;
    hdr.version = 3;
    hdr.length_samples = 3;

    std::vector<uint8_t> bytes(sizeof(hdr));
    std::memcpy(bytes.data(), &hdr, sizeof(hdr));
    bytes.insert(bytes.end(), {0, 0, 0, 0});
    bytes.insert(bytes.end(), {0, 0, 0, 0});

    Core::CoreVCRMovieHeader out_hdr{};
    Core::VCR::read_movie_header(bytes, &out_hdr);

    REQUIRE(out_hdr.length_samples == 2);
}

/*
 * Tests that overriding inputs when idle using the `input` callback causes the correct overriden sample to be inputted.
 */
TEST_CASE_METHOD(VcrFixture, "input_callback_override_works_when_idle", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [](Core::CoreButtons *input, int index) { *input = {0xDEAD}; };
    Core::VCR::g_state.task = Core::CoreVCRTask::Idle;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(input.value == 0xDEAD);
}

TEST_CASE_METHOD(VcrFixture, "input_callback_called_on_last_frame_of_movie", "vcr_on_controller_poll")
{
    static bool called = false;
    g_core_params.callbacks.input = [](Core::CoreButtons *input, int index) { called = true; };

    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 4;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(called);
}

/*
 * Tests that overriding inputs during recording using the `input` callback causes the correct overriden sample to be
 * inputted.
 */
TEST_CASE_METHOD(VcrFixture, "input_callback_override_works_when_recording", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [](Core::CoreButtons *input, int index) { *input = {0xDEAD}; };
    Core::VCR::g_state.inputs = {};
    Core::VCR::g_state.hdr.length_samples = 0;
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 0;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(input.value == 0xDEAD);
}

/*
 * Tests that overriding inputs during playback using the `input` callback causes the correct overriden sample to be
 * inputted.
 */
TEST_CASE_METHOD(VcrFixture, "input_callback_override_works_when_playback", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [](Core::CoreButtons *input, int index) { *input = {0xDEAD}; };
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}};
    Core::VCR::g_state.hdr.length_samples = Core::VCR::g_state.inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 1;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(input.value == 0xDEAD);
}

/*
 * Tests that overriding inputs during recording using the `input` callback causes the correct overriden sample to be
 * appended to the inputs.
 */
TEST_CASE_METHOD(
    VcrFixture, "correct_sample_appended_by_input_callback_override_during_recording", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [](Core::CoreButtons *input, int index) { *input = {0xDEAD}; };
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}};
    Core::VCR::g_state.hdr.length_samples = Core::VCR::g_state.inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = Core::VCR::g_state.hdr.length_samples;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(Core::VCR::g_state.inputs.back().value == 0xDEAD);
}

TEST_CASE_METHOD(VcrFixture, "seek_stops_at_expected_frame", "seek")
{
    struct seek_test_params
    {
        Core::VCR::VCRState vcr{};
        std::string str{};
        size_t expected_frame{};
    };

    const auto param = GENERATE(
        seek_test_params{
            .vcr =
                {
                    .task = Core::CoreVCRTask::Playback,
                    .hdr =
                        {
                            .magic = 0x1a34364d,
                            .version = 3,
                            .length_samples = 5,
                            .controller_flags = Core::controller_present_mask(0),
                        },
                    .inputs =
                        {
                            Core::CoreButtons{0x01},
                            Core::CoreButtons{0x02},
                            Core::CoreButtons{0x03},
                            Core::CoreButtons{0x04},
                            Core::CoreButtons{0x05},
                        },
                    .current_sample = 0,
                },
            .str = "3",
            .expected_frame = 3,
        },

        seek_test_params{
            .vcr =
                {
                    .task = Core::CoreVCRTask::Playback,
                    .hdr =
                        {
                            .magic = 0x1a34364d,
                            .version = 3,
                            .length_samples = 5,
                            .controller_flags = Core::controller_present_mask(0),
                        },
                    .inputs =
                        {
                            Core::CoreButtons{0x01},
                            Core::CoreButtons{0x02},
                            Core::CoreButtons{0x03},
                            Core::CoreButtons{0x04},
                            Core::CoreButtons{0x05},
                        },
                    .current_sample = 3,
                },
            .str = "+1",
            .expected_frame = 4,
        },

        seek_test_params{
            .vcr =
                {
                    .task = Core::CoreVCRTask::Playback,
                    .hdr =
                        {
                            .magic = 0x1a34364d,
                            .version = 3,
                            .length_samples = 5,
                            .controller_flags = Core::controller_present_mask(0),
                        },
                    .inputs =
                        {
                            Core::CoreButtons{0x01},
                            Core::CoreButtons{0x02},
                            Core::CoreButtons{0x03},
                            Core::CoreButtons{0x04},
                            Core::CoreButtons{0x05},
                        },
                    .current_sample = 3,
                },
            .str = "-1",
            .expected_frame = 2,
        },

        seek_test_params{
            .vcr =
                {
                    .task = Core::CoreVCRTask::Playback,
                    .hdr =
                        {
                            .magic = 0x1a34364d,
                            .version = 3,
                            .length_samples = 5,
                            .controller_flags = Core::controller_present_mask(0),
                        },
                    .inputs =
                        {
                            Core::CoreButtons{0x01},
                            Core::CoreButtons{0x02},
                            Core::CoreButtons{0x03},
                            Core::CoreButtons{0x04},
                            Core::CoreButtons{0x05},
                        },
                    .current_sample = 3,
                },
            .str = "^1",
            .expected_frame = 4,
        });

    Core::VCR::g_state = param.vcr;

    bool seek_completed = false;
    g_core_params.callbacks.seek_completed = [&] { seek_completed = true; };

    g_core_ctx->vr_start_rom = [](std::filesystem::path path) {
        Core::R4300::g_state.emu_launched = true;
        Core::R4300::g_state.core_executing = true;
        return Core::CoreResult::Res_Ok;
    };

    g_core_ctx->vcr_start_playback = [](std::filesystem::path path) {
        Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
        Core::VCR::g_state.current_sample = 0;
        return Core::CoreResult::Res_Ok;
    };

    const auto result = g_core_ctx->vcr_begin_seek(param.str, false);
    REQUIRE(result == Core::CoreResult::Res_Ok);

    while (!seek_completed)
    {
        Core::CoreButtons input{};
        Core::VCR::on_controller_poll(0, &input);
    }

    REQUIRE(Core::VCR::g_state.current_sample == param.expected_frame + 1);
}

/*
 * Tests that the vcr_freeze function returns false when idle.
 */
TEST_CASE_METHOD(VcrFixture, "returns_false_when_idle", "vcr_freeze")
{
    Core::VCR::freeze_info freeze{};
    const auto result = Core::VCR::freeze(freeze);

    REQUIRE(!result);
}

/*
 * Tests that the vcr_freeze function produces the correct freeze buffer for a predefined set of VCR states.
 */
TEST_CASE_METHOD(VcrFixture, "out_freeze_is_correct", "vcr_freeze")
{
    struct freeze_test_params
    {
        Core::VCR::VCRState vcr{};
        Core::VCR::freeze_info expected_freeze{};
    };

    const auto param = GENERATE(freeze_test_params{
        .vcr =
            {
                .task = Core::CoreVCRTask::Playback,
                .hdr =
                    {
                        .uid = 0xDEAD,
                        .length_samples = 5,
                        .controller_flags = Core::controller_present_mask(0),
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

    Core::VCR::g_state = param.vcr;

    Core::VCR::freeze_info freeze{};
    const auto result = Core::VCR::freeze(freeze);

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
    Core::VCR::freeze_info freeze{};
    const auto result = Core::VCR::unfreeze(freeze);

    REQUIRE(result == Core::CoreResult::VCR_NeedsPlaybackOrRecording);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_InvalidFormat when the freeze buffer's size field is categorically
 * too small.
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_size_too_small", "vcr_unfreeze")
{
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;

    Core::VCR::freeze_info freeze{
        .size = 15,
    };
    const auto result = Core::VCR::unfreeze(freeze);

    REQUIRE(result == Core::CoreResult::VCR_InvalidFormat);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_NotFromThisMovie when the freeze buffer's uid field doesn't match
 * the current movie's uid.
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_uid_incompatible", "vcr_unfreeze")
{
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.hdr.uid = 0xBEEF;

    Core::VCR::freeze_info freeze{
        .size = 16,
        .uid = 0xDEAD,
    };
    const auto result = Core::VCR::unfreeze(freeze);

    REQUIRE(result == Core::CoreResult::VCR_NotFromThisMovie);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_InvalidFrame when the freeze buffer is from a future sample of the
 * current movie, but the VCR is in read-only mode (which would cause a desync due to the input buffer not being updated
 * and therefore mismatched).
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_desync_risk", "vcr_unfreeze")
{
    g_cfg.vcr_readonly = true;

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.hdr.uid = 0xDEAD;

    Core::VCR::freeze_info freeze{
        .size = 16,
        .uid = 0xDEAD,
        .current_sample = 10,
        .length_samples = 5,
    };
    const auto result = Core::VCR::unfreeze(freeze);

    REQUIRE(result == Core::CoreResult::VCR_InvalidFrame);
}

/*
 * Tests that vcr_unfreeze fails with CoreResult::VCR_InvalidFormat when the freeze buffer's size field is smaller than
 * the expected size for the given input buffer.
 */
TEST_CASE_METHOD(VcrFixture, "fails_when_malformed_input_size", "vcr_unfreeze")
{
    g_cfg.vcr_readonly = false;

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.hdr.uid = 0xDEAD;

    Core::VCR::freeze_info freeze{
        .size = 16 + sizeof(Core::CoreButtons) * 1,
        .uid = 0xDEAD,
        .current_sample = 10,
        .length_samples = 5,
        .input_buffer = {{1}, {2}},
    };
    const auto result = Core::VCR::unfreeze(freeze);

    REQUIRE(result == Core::CoreResult::VCR_InvalidFormat);
}

/*
 * Tests that vcr_unfreeze succeeds and updates the current sample but not the input buffer when unfreezing while
 * seeking and recording.
 */
TEST_CASE_METHOD(VcrFixture, "input_buffer_doesnt_change_if_seeking_while_recording", "vcr_unfreeze")
{
    g_cfg.vcr_readonly = false;

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.hdr.uid = 0xDEAD;
    Core::VCR::g_state.seek_to_frame = std::make_optional(1);
    Core::VCR::g_state.current_sample = 2;
    Core::VCR::g_state.inputs = {{0xDEAD}, {0xBEEF}, {0xCAFE}};

    Core::VCR::freeze_info freeze{
        .size = 16 + sizeof(Core::CoreButtons) * 2,
        .uid = 0xDEAD,
        .current_sample = 0,
        .length_samples = 5,
        .input_buffer = {{1}, {2}},
    };
    const auto result = Core::VCR::unfreeze(freeze);

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE(Core::VCR::g_state.inputs.size() == 3);
    REQUIRE(Core::VCR::g_state.inputs[0].value == 0xDEAD);
    REQUIRE(Core::VCR::g_state.inputs[1].value == 0xBEEF);
    REQUIRE(Core::VCR::g_state.inputs[2].value == 0xCAFE);
    REQUIRE(Core::VCR::g_state.current_sample == 0);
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
        Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
        Core::VCR::g_state.movie_path = test_directory / "test.m64";
        Core::VCR::g_state.hdr.magic = 0x1a34364d;
        Core::VCR::g_state.hdr.version = 3;
        Core::VCR::g_state.hdr.uid = 1;
        Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    }

    ~VcrBackupFixture()
    {
        g_core_params.get_backups_directory = [] { return std::filesystem::path{}; };
        Core::VCR::g_state.task = Core::CoreVCRTask::Idle;
        std::error_code error;
        std::filesystem::remove_all(test_directory, error);
    }
};

TEST_CASE_METHOD(VcrBackupFixture, "read_write_load_preserves_the_full_previous_movie_in_its_backup", "[vcr_unfreeze]")
{
    const std::vector<Core::CoreButtons> previous_inputs{{1}, {2}, {3}, {4}, {5}};
    Core::VCR::g_state.inputs = previous_inputs;
    Core::VCR::g_state.hdr.length_samples = previous_inputs.size();
    Core::VCR::g_state.hdr.length_vis = 10;
    Core::VCR::g_state.hdr.rerecord_count = 7;
    Core::VCR::g_state.current_sample = Core::VCR::g_state.hdr.length_samples;
    Core::VCR::g_state.current_vi = Core::VCR::g_state.hdr.length_vis;

    const auto restored_inputs = GENERATE(
        std::vector<Core::CoreButtons>{{9}, {8}}, std::vector<Core::CoreButtons>{{9}, {8}, {7}, {6}, {5}, {4}});
    const auto restored_sample_count = static_cast<uint32_t>(restored_inputs.size());
    Core::VCR::freeze_info freeze{
        .size = 16 + static_cast<uint32_t>(sizeof(Core::CoreButtons)) * (restored_sample_count + 1),
        .uid = Core::VCR::g_state.hdr.uid,
        .current_sample = restored_sample_count,
        .current_vi = restored_sample_count * 2,
        .length_samples = restored_sample_count,
        .input_buffer = restored_inputs,
    };
    freeze.input_buffer.emplace_back();
    REQUIRE(Core::VCR::unfreeze(freeze) == Core::CoreResult::Res_Ok);

    auto backup = std::filesystem::directory_iterator(backup_directory);
    REQUIRE(backup != std::filesystem::directory_iterator{});
    const auto previous_backup_path = backup->path();
    Core::CoreVCRMovieHeader backup_header{};
    REQUIRE(Core::VCR::parse_header(previous_backup_path, &backup_header) == Core::CoreResult::Res_Ok);
    REQUIRE(backup_header.length_samples == previous_inputs.size());
    REQUIRE(backup_header.length_vis == 10);
    REQUIRE(backup_header.rerecord_count == 7);

    std::vector<Core::CoreButtons> written_inputs;
    REQUIRE(Core::VCR::read_movie_inputs(previous_backup_path, written_inputs) == Core::CoreResult::Res_Ok);
    REQUIRE(written_inputs == previous_inputs);
    REQUIRE(++backup == std::filesystem::directory_iterator{});

    REQUIRE(Core::VCR::read_movie_inputs(Core::VCR::g_state.movie_path, written_inputs) == Core::CoreResult::Res_Ok);
    REQUIRE(written_inputs == restored_inputs);
    REQUIRE(Core::VCR::g_state.hdr.rerecord_count == 8);

    REQUIRE(Core::VCR::write_backup() == Core::CoreResult::Res_Ok);
    size_t backup_count = 0;
    for (const auto &entry : std::filesystem::directory_iterator(backup_directory))
    {
        REQUIRE(Core::VCR::read_movie_inputs(entry.path(), written_inputs) == Core::CoreResult::Res_Ok);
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
    g_core_params.callbacks.input = [&](Core::CoreButtons *input, int index) { REQUIRE(!is_vcr_lock_held()); };

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the input callback when recording (standard appending
 * path). This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads
 * that also try to lock the VCR mutex.
 */
TEST_CASE_METHOD(VcrFixture, "mutex_unlocked_during_input_callback_called_while_recording_1", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](Core::CoreButtons *input, int index) { REQUIRE(!is_vcr_lock_held()); };

    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 4;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the input callback when recording (pseudo-playback
 * path). This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads
 * that also try to lock the VCR mutex.
 */
TEST_CASE_METHOD(VcrFixture, "mutex_unlocked_during_input_callback_called_while_recording_2", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](Core::CoreButtons *input, int index) { REQUIRE(!is_vcr_lock_held()); };

    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 2;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);
}

/*
 * Tests that vcr_on_controller_poll unlocks the VCR mutex during the input callback when playing back.
 * This is important to avoid deadlocks when the input callback dispatches synchronous calls to other threads that also
 * try to lock the VCR mutex.
 */
TEST_CASE_METHOD(VcrFixture, "mutex_unlocked_during_input_callback_called_while_playback", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](Core::CoreButtons *input, int index) { REQUIRE(!is_vcr_lock_held()); };

    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 3;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);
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

    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    g_cfg.wait_at_movie_end = true;
    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.current_sample = 3;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(called);
}

/*
 * Tests that stopping the VCR during an input callback while recording does not perform any recording work.
 */
TEST_CASE_METHOD(
    VcrFixture, "stopping_vcr_during_input_callback_while_recording_doesnt_do_recording_work", "vcr_on_controller_poll")
{
    g_core_params.callbacks.input = [&](Core::CoreButtons *input, int index) { Core::VCR::stop_all(); };

    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}, {4}};

    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 4;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(Core::VCR::g_state.task == Core::CoreVCRTask::Idle);
    REQUIRE(Core::VCR::g_state.hdr.length_samples == inputs.size());
    REQUIRE(Core::VCR::g_state.current_sample == 4);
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

    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;

    Core::VCR::stop_all();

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

    const auto inputs = std::vector<Core::CoreButtons>{{1}, {2}, {3}};
    Core::VCR::g_state.inputs = inputs;
    Core::VCR::g_state.hdr.length_samples = inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 1;
    Core::VCR::g_state.seek_start_sample = 0;
    Core::VCR::g_state.seek_to_frame = std::make_optional(1);
    Core::VCR::g_state.seek_pause_at_end = true;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(called);
}

TEST_CASE_METHOD(VcrFixture, "seek_overshoot_dialog_runs_without_vcr_lock", "vcr_on_controller_poll")
{
    bool dialog_called{};
    g_core_params.show_dialog = [&](const Core::LocalizedText &, const Core::LocalizedText &, Core::CoreMessageTone) {
        dialog_called = true;
        REQUIRE(!is_vcr_lock_held());
        CHECK(g_core_ctx->vcr_get_seek_info().seek_target_sample == SIZE_MAX);
    };

    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}};
    Core::VCR::g_state.hdr.length_samples = Core::VCR::g_state.inputs.size();
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 2;
    Core::VCR::g_state.seek_to_frame = 1;
    Core::VCR::g_state.seek_pause_at_end = true;

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    REQUIRE(dialog_called);
    CHECK_FALSE(Core::VCR::g_state.seek_to_frame.has_value());
}

TEST_CASE_METHOD(VcrFixture, "rom_mismatch_dialog_runs_without_vcr_lock", "vcr_start_playback")
{
    Core::CoreVCRMovieHeader header{};
    header.magic = 0x1a34364d;
    header.version = 3;
    std::strcpy(header.rom_name, "Another ROM");
    std::ofstream("test.m64", std::ios::binary).write(reinterpret_cast<const char *>(&header), sizeof(header));

    bool dialog_called{};
    g_core_params.show_multiple_choice_dialog = [&](std::string_view, const auto &...) -> size_t {
        dialog_called = true;
        REQUIRE(!is_vcr_lock_held());
        return 2;
    };

    const auto previous_core_executing = Core::R4300::g_state.core_executing;
    Core::R4300::g_state.core_executing = true;
    const auto result = Core::VCR::start_playback("test.m64");
    Core::R4300::g_state.core_executing = previous_core_executing;
    g_core_params.show_multiple_choice_dialog = [](const auto &...) -> size_t { return 0; };

    CHECK(result == Core::CoreResult::Res_Cancelled);
    REQUIRE(dialog_called);
}

struct VcrCheatFixture : VcrFixture
{
    const std::filesystem::path test_directory = "vcr-cheat-test";
    const bool previous_core_executing = Core::R4300::g_state.core_executing;

    VcrCheatFixture()
    {
        std::filesystem::create_directories(test_directory);
        g_core_params.get_plugin_names = [](char *, char *, char *, char *) {};
        g_cfg.vcr_backups = false;
        Core::R4300::g_state.core_executing = true;
    }

    ~VcrCheatFixture()
    {
        Core::VCR::stop_all();
        Core::R4300::g_state.core_executing = previous_core_executing;
        std::error_code error;
        std::filesystem::remove_all(test_directory, error);
    }

    std::filesystem::path create_movie(std::string_view name, std::string_view cheats) const
    {
        Core::CoreVCRMovieHeader header{};
        header.magic = 0x1a34364d;
        header.version = 3;
        header.start_flags = Core::MOVIE_START_FROM_NOTHING;
        std::memcpy(header.rom_name, Core::R4300::g_state.rom.header.nom, sizeof(Core::R4300::g_state.rom.header.nom));
        header.rom_crc1 = Core::R4300::g_state.rom.header.CRC1;
        header.rom_country = Core::R4300::g_state.rom.header.Country_code;

        auto path = test_directory / name;
        std::ofstream(path.replace_extension(".cht"), std::ios::binary) << cheats;
        std::ofstream(path.replace_extension(".m64"), std::ios::binary)
            .write(reinterpret_cast<const char *>(&header), sizeof(header));
        return path;
    }

    static std::string active_cheat()
    {
        std::vector<Core::CoreCheat> cheats;
        g_core_ctx->cht_get_list(cheats);
        return cheats.size() == 1 ? cheats[0].name : "";
    }
};

TEST_CASE_METHOD(VcrCheatFixture, "uses_the_cheats_of_the_new_movie_when_another_one_is_playing", "vcr_start_playback")
{
    const auto first = create_movie("first", "--First\n80000000 0001\n");
    const auto second = create_movie("second", "--Second\n80000000 0002\n");

    REQUIRE(Core::VCR::start_playback(first) == Core::CoreResult::Res_Ok);
    CHECK(active_cheat() == "First");
    REQUIRE(Core::VCR::start_playback(second) == Core::CoreResult::Res_Ok);
    CHECK(active_cheat() == "Second");

    REQUIRE(Core::VCR::stop_all() == Core::CoreResult::Res_Ok);
    CHECK_FALSE(g_core_ctx->cht_has_override());
}

TEST_CASE_METHOD(VcrCheatFixture, "removes_the_cheats_of_the_movie_after_continuing_its_recording", "vcr_stop_all")
{
    const auto movie = create_movie("movie", "--Movie\n80000000 0001\n");
    REQUIRE(Core::VCR::start_playback(movie) == Core::CoreResult::Res_Ok);

    REQUIRE(Core::VCR::continue_recording() == Core::CoreResult::Res_Ok);
    CHECK(active_cheat() == "Movie");

    REQUIRE(Core::VCR::stop_all() == Core::CoreResult::Res_Ok);
    CHECK_FALSE(g_core_ctx->cht_has_override());
}

TEST_CASE_METHOD(VcrFixture, "fails_when_not_playback", "vcr_continue_recording")
{
    Core::VCR::g_state.task = Core::CoreVCRTask::Idle;
    const auto result = Core::VCR::continue_recording();
    REQUIRE(result == Core::CoreResult::VCR_NeedsPlayback);
}

TEST_CASE_METHOD(VcrFixture, "changes_task_and_header_and_inputs", "vcr_continue_recording")
{
    g_core_params.get_plugin_names = [](char *video, char *audio, char *input, char *rsp) {};

    g_cfg.vcr_backups = false;

    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.hdr.length_samples = 5;
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}, {5}};
    Core::VCR::g_state.current_sample = 2;

    const auto result = Core::VCR::continue_recording();

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE(Core::VCR::g_state.task == Core::CoreVCRTask::Recording);
    REQUIRE(Core::VCR::g_state.hdr.length_samples == 2);
    REQUIRE(Core::VCR::g_state.inputs.size() == 2);
    REQUIRE(Core::VCR::g_state.inputs[0].value == 1);
    REQUIRE(Core::VCR::g_state.inputs[1].value == 2);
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

    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.hdr.length_samples = 5;
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}, {5}};
    Core::VCR::g_state.current_sample = 2;

    const auto result = Core::VCR::continue_recording();

    REQUIRE(called);
}

TEST_CASE("follows_naming_rule", "vcr_get_branch_path")
{
    const auto [original, expected] = GENERATE(table<std::string, std::string>({
        {"movie.m64", "movie.1.m64"},
        {"movie.1.m64", "movie.2.m64"},
        {"movie.9.m64", "movie.10.m64"},
        {"movie.1.1.m64", "movie.1.2.m64"},
        {"movie.1.2.2.m64", "movie.1.2.3.m64"},
        {"movie.1.99.m64", "movie.1.100.m64"},
        {"movie.4294967296.m64", "movie.4294967297.m64"},
        {"movie.1a.m64", "movie.1a.1.m64"},
        {"movie 2.m64", "movie 2.1.m64"},
        {"120.m64", "120.1.m64"},
        {"folder.1/movie.m64", "folder.1/movie.1.m64"},
    }));

    CAPTURE(original);
    CHECK(Core::VCR::get_branch_path(original) == std::filesystem::path(expected));
}

struct VcrBranchFixture : VcrFixture
{
    const std::filesystem::path test_directory = "vcr-branch-test";
    const std::vector<Core::CoreButtons> original_inputs{{1}, {2}, {3}, {4}, {5}};

    VcrBranchFixture()
    {
        remove_test_directory();
        std::filesystem::create_directories(test_directory);
        g_core_params.get_plugin_names = [](char *, char *, char *, char *) {};
        g_core_params.get_backups_directory = [this] { return test_directory; };
        g_cfg.vcr_backups = true;
    }

    ~VcrBranchFixture()
    {
        Core::VCR::stop_all();
        g_core_params.get_backups_directory = [] { return std::filesystem::path{}; };
        remove_test_directory();
    }

    void remove_test_directory() const
    {
        std::error_code error;
        std::filesystem::remove_all(test_directory, error);
    }

    void write_file(std::string_view name, std::string_view contents) const
    {
        std::ofstream(test_directory / name, std::ios::binary) << contents;
    }

    std::string read_file(std::string_view name) const
    {
        const auto buf = IOUtils::read_entire_file(test_directory / name);
        return {buf.begin(), buf.end()};
    }

    /** Sets up a movie that is at its third sample. */
    void set_up_movie(Core::CoreVCRTask task, std::string_view name = "movie.m64",
        uint16_t start_flags = Core::MOVIE_START_FROM_NOTHING) const
    {
        auto &state = Core::VCR::g_state;
        state.movie_path = test_directory / name;
        state.task = task;
        state.hdr.magic = 0x1a34364d;
        state.hdr.version = 3;
        state.hdr.uid = 1234;
        state.hdr.start_flags = start_flags;
        state.hdr.controller_flags = Core::controller_present_mask(0);
        state.hdr.length_samples = original_inputs.size();
        state.hdr.length_vis = 10;
        state.inputs = original_inputs;
        state.current_sample = 2;
        state.current_vi = 4;
        write_file(name, "original");
    }

    std::vector<Core::CoreButtons> read_inputs(std::string_view name) const
    {
        std::vector<Core::CoreButtons> inputs;
        REQUIRE(Core::VCR::read_movie_inputs(test_directory / name, inputs) == Core::CoreResult::Res_Ok);
        return inputs;
    }

    size_t file_count() const
    {
        return std::distance(
            std::filesystem::directory_iterator(test_directory), std::filesystem::directory_iterator{});
    }
};

TEST_CASE_METHOD(VcrBranchFixture, "fails_when_not_playing_or_recording", "vcr_branch_movie")
{
    set_up_movie(GENERATE(Core::CoreVCRTask::Idle, Core::CoreVCRTask::StartRecordingFromReset,
        Core::CoreVCRTask::StartRecordingFromSnapshot, Core::CoreVCRTask::StartPlaybackFromReset,
        Core::CoreVCRTask::StartPlaybackFromSnapshot));

    CHECK(Core::VCR::branch_movie() == Core::CoreResult::VCR_NeedsPlaybackOrRecording);
    CHECK(file_count() == 1);
    CHECK(Core::VCR::g_state.movie_path.filename() == "movie.m64");
    Core::VCR::g_state.task = Core::CoreVCRTask::Idle;
}

TEST_CASE_METHOD(VcrBranchFixture, "records_truncated_copy_of_played_movie", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Playback);

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    const std::vector<Core::CoreButtons> expected{{1}, {2}};
    CHECK(Core::VCR::g_state.task == Core::CoreVCRTask::Recording);
    CHECK(Core::VCR::get_path() == test_directory / "movie.1.m64");
    CHECK(Core::VCR::g_state.inputs == expected);
    CHECK(Core::VCR::g_state.hdr.length_samples == 2);
    CHECK(Core::VCR::g_state.hdr.length_vis == 4);
    CHECK(read_inputs("movie.1.m64") == expected);

    // The original isn't changed, so it doesn't need a backup either.
    CHECK(read_file("movie.m64") == "original");
    CHECK(file_count() == 2);
}

TEST_CASE_METHOD(VcrBranchFixture, "marks_branch_of_played_movie_with_user_settings", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Playback);
    Core::VCR::g_state.hdr.extended_version = 4;
    set_historical_flag(Core::VCR::g_state.hdr, 0x01, true);
    set_timing(Core::VCR::g_state.hdr, 2.5, 1.75);
    Core::VCR::g_state.sync_config = Core::CoreVCRSyncParams{.wii_vc_emulation = true, .cpu_cf = 2.5};
    g_cfg.accuracy_mode = GENERATE(0, 1);

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    CHECK(Core::VCR::g_state.sync_config == Core::VCR::extract_sync_params(g_cfg));
    Core::CoreVCRMovieHeader header{};
    REQUIRE(Core::VCR::parse_header(test_directory / "movie.1.m64", &header) == Core::CoreResult::Res_Ok);
    CHECK(header.extended_version == 5);
    CHECK(header.extended_flags.data == (g_cfg.accuracy_mode ? 0x02 : 0));
    const auto user = Core::VCR::extract_sync_params(g_cfg);
    CHECK(header.extended_data.cpu_cf == user.cpu_cf);
    CHECK(header.extended_data.rcp_lag_factor == user.rcp_lag_factor);
    CHECK(read_file("movie.m64") == "original");
}

TEST_CASE_METHOD(VcrBranchFixture, "keeps_settings_when_branch_cant_be_created", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Playback);
    Core::VCR::g_state.hdr.extended_version = 4;
    const Core::CoreVCRSyncParams movie_settings{.wii_vc_emulation = true};
    Core::VCR::g_state.sync_config = movie_settings;
    remove_test_directory();

    CHECK(Core::VCR::branch_movie() == Core::CoreResult::VCR_BadFile);
    CHECK(Core::VCR::g_state.sync_config == movie_settings);
    CHECK(Core::VCR::g_state.hdr.extended_version == 4);
}

TEST_CASE_METHOD(VcrBranchFixture, "fails_while_rom_is_restarting_for_sync", "vcr_branch_movie")
{
    set_up_movie(GENERATE(Core::CoreVCRTask::Playback, Core::CoreVCRTask::Recording));
    Core::VCR::g_state.sync_restarting = true;

    CHECK(Core::VCR::branch_movie() == Core::CoreResult::VCR_NeedsPlaybackOrRecording);
    CHECK(file_count() == 1);
}

TEST_CASE_METHOD(VcrBranchFixture, "saves_whole_original_when_recording", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Recording);

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    CHECK(Core::VCR::g_state.task == Core::CoreVCRTask::Recording);
    CHECK(read_inputs("movie.m64") == original_inputs);
    CHECK(read_inputs("movie.1.m64") == std::vector<Core::CoreButtons>{{1}, {2}});
    CHECK(file_count() == 2);
}

TEST_CASE_METHOD(VcrBranchFixture, "records_new_inputs_to_branch", "vcr_branch_movie")
{
    set_up_movie(GENERATE(Core::CoreVCRTask::Playback, Core::CoreVCRTask::Recording));
    g_core_params.input_get_keys = [](int32_t, Core::CoreButtons *input) { *input = {42}; };

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);
    const auto original = read_file("movie.m64");

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);
    REQUIRE(Core::VCR::stop_all() == Core::CoreResult::Res_Ok);

    CHECK(input.value == 42);
    CHECK(read_inputs("movie.1.m64") == std::vector<Core::CoreButtons>{{1}, {2}, {42}});
    CHECK(read_file("movie.m64") == original);
}

TEST_CASE_METHOD(VcrBranchFixture, "skips_names_of_existing_movies", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Playback);
    write_file("movie.1.m64", "first");
    write_file("movie.2.m64", "second");

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    CHECK(Core::VCR::get_path().filename() == "movie.3.m64");
    CHECK(read_file("movie.1.m64") == "first");
    CHECK(read_file("movie.2.m64") == "second");
}

TEST_CASE_METHOD(VcrBranchFixture, "shares_savestate_and_cheats_when_possible", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Playback, "movie.1.m64", Core::MOVIE_START_FROM_SNAPSHOT);
    write_file("movie.st", "state");
    write_file("movie.cht", "cheats");

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    CHECK(Core::VCR::get_path().filename() == "movie.2.m64");
    CHECK(file_count() == 4);
}

TEST_CASE_METHOD(VcrBranchFixture, "copies_savestate_and_cheats_that_cant_be_shared", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Playback, "movie.1.m64", Core::MOVIE_START_FROM_SNAPSHOT);
    write_file("movie.1.savestate", "state");
    write_file("movie.1.cht", "cheats");
    // These would be used by movie.2.m64 and movie.3.m64.
    write_file("movie.2.st", "other state");
    write_file("movie.3.cht", "other cheats");

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    CHECK(Core::VCR::get_path().filename() == "movie.4.m64");
    CHECK(read_file("movie.4.savestate") == "state");
    CHECK(read_file("movie.4.cht") == "cheats");
    CHECK(read_file("movie.2.st") == "other state");
    CHECK(read_file("movie.3.cht") == "other cheats");
}

TEST_CASE_METHOD(VcrBranchFixture, "keeps_current_movie_when_branch_cant_be_created", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Playback);
    const auto path = test_directory / "missing" / "movie.m64";
    Core::VCR::g_state.movie_path = path;

    CHECK(Core::VCR::branch_movie() == Core::CoreResult::VCR_BadFile);

    CHECK(Core::VCR::g_state.task == Core::CoreVCRTask::Playback);
    CHECK(Core::VCR::g_state.movie_path == path);
    CHECK(Core::VCR::g_state.inputs == original_inputs);
    CHECK(Core::VCR::g_state.hdr.length_samples == original_inputs.size());
}

TEST_CASE_METHOD(VcrBranchFixture, "invokes_callbacks_without_lock", "vcr_branch_movie")
{
    set_up_movie(GENERATE(Core::CoreVCRTask::Playback, Core::CoreVCRTask::Recording));
    bool task_changed{};
    bool sample_changed{};
    g_core_params.callbacks.task_changed = [&](const auto &task) {
        task_changed = true;
        CHECK_FALSE(is_vcr_lock_held());
        CHECK(task == Core::CoreVCRTask::Recording);
        CHECK(Core::VCR::get_path().filename() == "movie.1.m64");
    };
    g_core_params.callbacks.current_sample_changed = [&](const auto &) {
        sample_changed = true;
        CHECK_FALSE(is_vcr_lock_held());
    };

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    CHECK(task_changed);
    CHECK(sample_changed);
    g_core_params.callbacks = {};
}

TEST_CASE_METHOD(VcrBranchFixture, "ends_seek", "vcr_branch_movie")
{
    set_up_movie(GENERATE(Core::CoreVCRTask::Playback, Core::CoreVCRTask::Recording));
    Core::VCR::g_state.seek_to_frame = 4;

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    CHECK_FALSE(Core::VCR::is_seeking());
    CHECK(read_inputs("movie.1.m64").size() == 2);
}

TEST_CASE_METHOD(VcrBranchFixture, "fails_while_seek_savestate_is_loading", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Recording);
    Core::VCR::g_state.seek_to_frame = 4;
    Core::VCR::g_state.seek_savestate_loading = true;

    CHECK(Core::VCR::branch_movie() == Core::CoreResult::VCR_NeedsPlaybackOrRecording);

    CHECK(Core::VCR::is_seeking());
    CHECK(file_count() == 1);
}

TEST_CASE_METHOD(VcrBranchFixture, "removes_seek_savestates_after_current_sample", "vcr_branch_movie")
{
    set_up_movie(Core::CoreVCRTask::Playback);
    Core::VCR::g_state.seek_savestates = {{0, {}}, {2, {}}, {4, {}}};

    REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok);

    std::unordered_map<size_t, bool> frames;
    Core::VCR::get_seek_savestate_frames(frames);
    CHECK(frames == std::unordered_map<size_t, bool>{{0, true}, {2, true}});
}

/*
 * Tests that the input that's being polled isn't lost when a script branches the movie from the input callback.
 */
TEST_CASE_METHOD(VcrBranchFixture, "keeps_polled_input_when_called_from_input_callback", "vcr_branch_movie")
{
    set_up_movie(GENERATE(Core::CoreVCRTask::Playback, Core::CoreVCRTask::Recording));
    g_core_params.callbacks.input = [](auto &&...) { REQUIRE(Core::VCR::branch_movie() == Core::CoreResult::Res_Ok); };

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    CHECK(input.value == 3);
    CHECK(Core::VCR::g_state.inputs == std::vector<Core::CoreButtons>{{1}, {2}, {3}});
    CHECK(Core::VCR::g_state.hdr.length_samples == 3);
    CHECK(Core::VCR::g_state.current_sample == 3);
    g_core_params.callbacks = {};
}

TEST_CASE_METHOD(VcrFixture, "doesnt_deadlock", "vcr_begin_warp_modify")
{
    g_cfg.vcr_backups = false;
    g_cfg.seek_savestate_interval = 100;

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.hdr.length_samples = 5;
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}, {5}};
    Core::VCR::g_state.current_sample = 4;

    const auto result = Core::VCR::begin_warp_modify({{0}, {0}, {0}, {0}});

    REQUIRE(result == Core::CoreResult::Res_Ok);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_0", "vcr_get_sync_data_from_header")
{
    Core::CoreVCRMovieHeader header{};
    header.extended_version = 0;
    set_historical_flag(header, 0x01, true);
    set_historical_flag(header, 0x02, true);
    set_historical_flag(header, 0x04, true);
    set_timing(header, 2.0, 1.5);

    const auto sync_data = Core::VCR::get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == false);
    REQUIRE(sync_data->c_eq_s_accurate == false);
    REQUIRE(sync_data->accurate_rdp_completion == false);
    REQUIRE(sync_data->cpu_cf == 1.0);
    REQUIRE(sync_data->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_1", "vcr_get_sync_data_from_header")
{
    Core::CoreVCRMovieHeader header{};
    header.extended_version = 1;
    set_historical_flag(header, 0x01, true);

    const auto sync_data = Core::VCR::get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == true);
    REQUIRE(sync_data->c_eq_s_accurate == false);
    REQUIRE(sync_data->accurate_rdp_completion == false);
    REQUIRE(sync_data->cpu_cf == 1.0);
    REQUIRE(sync_data->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_2", "vcr_get_sync_data_from_header")
{
    Core::CoreVCRMovieHeader header{};
    header.extended_version = 2;
    set_historical_flag(header, 0x01, true);
    set_historical_flag(header, 0x02, true);

    const auto sync_data = Core::VCR::get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == true);
    REQUIRE(sync_data->c_eq_s_accurate == true);
    REQUIRE(sync_data->accurate_rdp_completion == false);
    REQUIRE(sync_data->cpu_cf == 1.0);
    REQUIRE(sync_data->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_3", "vcr_get_sync_data_from_header")
{
    Core::CoreVCRMovieHeader header{};
    header.extended_version = 3;
    set_historical_flag(header, 0x01, false);
    set_historical_flag(header, 0x02, true);
    set_historical_flag(header, 0x04, true);

    const auto sync_data = Core::VCR::get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == false);
    REQUIRE(sync_data->c_eq_s_accurate == true);
    REQUIRE(sync_data->accurate_rdp_completion == true);
    REQUIRE(sync_data->cpu_cf == 1.0);
    REQUIRE(sync_data->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_4", "vcr_get_sync_data_from_header")
{
    Core::CoreVCRMovieHeader header{};
    header.extended_version = 4;
    set_historical_flag(header, 0x01, true);
    set_historical_flag(header, 0x02, false);
    set_historical_flag(header, 0x04, true);
    set_timing(header, 2.0, 1.5);

    const auto sync_data = Core::VCR::get_sync_data_from_header(header);

    REQUIRE(sync_data.has_value());
    REQUIRE(sync_data->wii_vc == true);
    REQUIRE(sync_data->c_eq_s_accurate == false);
    REQUIRE(sync_data->accurate_rdp_completion == true);
    REQUIRE(sync_data->cpu_cf == 2.0);
    REQUIRE(sync_data->rcp_lag_factor == 1.5);
}

TEST_CASE_METHOD(VcrFixture, "ignores_invalid_factors", "vcr_get_sync_data_from_header")
{
    const auto cpu_cf =
        GENERATE(0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN());
    Core::CoreVCRMovieHeader header{};
    header.extended_version = GENERATE(4, 5);
    set_timing(header, cpu_cf, 1.5);
    const auto sync = Core::VCR::get_sync_data_from_header(header);
    REQUIRE(sync.has_value());
    REQUIRE(sync->cpu_cf == 1.0);
    REQUIRE(sync->rcp_lag_factor == 0.0);
}

TEST_CASE_METHOD(VcrFixture, "returns_correct_sync_data_for_extended_version_5", "vcr_get_sync_data_from_header")
{
    const auto modern = GENERATE(false, true);
    const auto wii_vc = GENERATE(false, true);
    Core::CoreVCRMovieHeader header{};
    header.extended_flags.modern = modern;
    header.extended_flags.wii_vc = wii_vc;
    set_timing(header, 2.0, 1.5);

    const auto sync = Core::VCR::get_sync_data_from_header(header);

    REQUIRE(sync.has_value());
    REQUIRE(sync->wii_vc == wii_vc);
    REQUIRE(sync->c_eq_s_accurate == modern);
    REQUIRE(sync->accurate_rdp_completion == modern);
    REQUIRE(sync->cpu_cf == 2.0);
    REQUIRE(sync->rcp_lag_factor == 1.5);
}

TEST_CASE_METHOD(VcrFixture, "returns_nullopt_for_invalid_extended_version", "vcr_get_sync_data_from_header")
{
    Core::CoreVCRMovieHeader header{};
    header.extended_version = 6;

    const auto sync_data = Core::VCR::get_sync_data_from_header(header);

    REQUIRE(!sync_data.has_value());
}

TEST_CASE_METHOD(VcrFixture, "returns_no_difference_when_settings_match", "vcr_has_sync_difference")
{
    Core::CoreCfg chosen{};
    chosen.wii_vc_emulation = true;
    chosen.core_type = 1;
    chosen.accuracy_mode = 1;
    chosen.cpu_cf = 2.0;
    chosen.rcp_lag_factor = 1.5;
    chosen.rcp_lag_emulation = true;
    Core::CoreCfg movie = chosen;
    movie.vcr_adjust_settings_for_sync = !chosen.vcr_adjust_settings_for_sync;

    const auto movie_params = Core::VCR::extract_sync_params(movie);
    REQUIRE(movie_params == Core::VCR::extract_sync_params(chosen));
    REQUIRE_FALSE(Core::VCR::has_sync_difference(movie_params, chosen));
}

TEST_CASE_METHOD(VcrFixture, "returns_difference_when_bool_flags_mismatch", "vcr_has_sync_difference")
{
    Core::CoreCfg chosen{};
    chosen.wii_vc_emulation = false;
    chosen.core_type = 1;
    chosen.accuracy_mode = 1;
    const auto base = Core::VCR::extract_sync_params(chosen);

    auto wii_vc = base;
    wii_vc.wii_vc_emulation = true;
    REQUIRE(Core::VCR::has_sync_difference(wii_vc, chosen));

    auto ceqs = base;
    ceqs.c_eq_s_nan_accurate = false;
    REQUIRE(Core::VCR::has_sync_difference(ceqs, chosen));

    auto rdp = base;
    rdp.accurate_rdp_completion = false;
    REQUIRE(Core::VCR::has_sync_difference(rdp, chosen));
}

TEST_CASE_METHOD(VcrFixture, "reports_ceqs_differences_on_all_cores", "vcr_has_sync_difference")
{
    Core::CoreCfg chosen{};
    chosen.core_type = GENERATE(0, 1, 2);
    chosen.accuracy_mode = GENERATE(0, 1);
    auto movie = Core::VCR::extract_sync_params(chosen);
    movie.c_eq_s_nan_accurate = GENERATE(false, true);
    CAPTURE(chosen.core_type, chosen.accuracy_mode, movie.c_eq_s_nan_accurate);

    REQUIRE(
        Core::VCR::has_sync_difference(movie, chosen) == (movie.c_eq_s_nan_accurate != (chosen.accuracy_mode != 0)));
}

TEST_CASE_METHOD(VcrFixture, "returns_difference_when_double_values_mismatch", "vcr_has_sync_difference")
{
    Core::CoreCfg chosen{};
    chosen.core_type = 1;
    chosen.cpu_cf = 2.5;
    chosen.rcp_lag_factor = 1.5;
    chosen.rcp_lag_emulation = true;
    const auto base = Core::VCR::extract_sync_params(chosen);

    auto cpu_cf = base;
    cpu_cf.cpu_cf = 1.5;
    REQUIRE(Core::VCR::has_sync_difference(cpu_cf, chosen));

    auto rcp_lag = base;
    rcp_lag.rcp_lag_factor = 0.5;
    REQUIRE(Core::VCR::has_sync_difference(rcp_lag, chosen));
}

TEST_CASE_METHOD(VcrFixture, "ignores_rcp_lag_factor_when_lag_emulation_is_disabled", "vcr_has_sync_difference")
{
    Core::CoreCfg chosen{};
    chosen.core_type = 1;
    chosen.rcp_lag_factor = 2.0;
    chosen.rcp_lag_emulation = false;
    Core::CoreCfg movie = chosen;
    movie.rcp_lag_factor = 0.0;

    REQUIRE(Core::VCR::extract_sync_params(chosen).rcp_lag_factor == 0.0);
    REQUIRE_FALSE(Core::VCR::has_sync_difference(Core::VCR::extract_sync_params(movie), chosen));

    movie.rcp_lag_emulation = true;
    movie.rcp_lag_factor = 0.5;
    REQUIRE(Core::VCR::extract_sync_params(movie).rcp_lag_factor == 0.5);
    REQUIRE(Core::VCR::has_sync_difference(Core::VCR::extract_sync_params(movie), chosen));
}

namespace
{
constexpr auto replace_movie_path = "test_replace_author.m64";

void create_test_movie(const std::string &author, const std::string &description)
{
    Core::CoreVCRMovieHeader hdr{};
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

    const auto result = Core::VCR::replace_author_info(replace_movie_path, std::string("new author"), std::nullopt);

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "new author");
    REQUIRE(read_movie_description() == "old description");
}

TEST_CASE_METHOD(VcrFixture, "replaces_description_only_keeps_author", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result =
        Core::VCR::replace_author_info(replace_movie_path, std::nullopt, std::string("new description"));

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "old author");
    REQUIRE(read_movie_description() == "new description");
}

TEST_CASE_METHOD(VcrFixture, "replaces_author_and_description", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result =
        Core::VCR::replace_author_info(replace_movie_path, std::string("new author"), std::string("new description"));

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "new author");
    REQUIRE(read_movie_description() == "new description");
}

TEST_CASE_METHOD(VcrFixture, "nullopt_fields_leave_movie_unchanged", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result = Core::VCR::replace_author_info(replace_movie_path, std::nullopt, std::nullopt);

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "old author");
    REQUIRE(read_movie_description() == "old description");
}

TEST_CASE_METHOD(VcrFixture, "identical_values_leave_movie_unchanged", "vcr_replace_author_info")
{
    create_test_movie("same author", "same description");

    const auto result =
        Core::VCR::replace_author_info(replace_movie_path, std::string("same author"), std::string("same description"));

    REQUIRE(result == Core::CoreResult::Res_Ok);
    REQUIRE(read_movie_author() == "same author");
    REQUIRE(read_movie_description() == "same description");
}

TEST_CASE_METHOD(VcrFixture, "author_longer_than_222_returns_invalid_format", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result = Core::VCR::replace_author_info(replace_movie_path, std::string(223, 'a'), std::nullopt);

    REQUIRE(result == Core::CoreResult::VCR_InvalidFormat);
    REQUIRE(read_movie_author() == "old author");
}

TEST_CASE_METHOD(VcrFixture, "description_longer_than_256_returns_invalid_format", "vcr_replace_author_info")
{
    create_test_movie("old author", "old description");

    const auto result = Core::VCR::replace_author_info(replace_movie_path, std::nullopt, std::string(257, 'b'));

    REQUIRE(result == Core::CoreResult::VCR_InvalidFormat);
    REQUIRE(read_movie_description() == "old description");
}

TEST_CASE_METHOD(VcrFixture, "missing_file_returns_bad_file", "vcr_replace_author_info")
{
    std::filesystem::remove(replace_movie_path);

    const auto result = Core::VCR::replace_author_info(replace_movie_path, std::string("new author"), std::nullopt);

    REQUIRE(result == Core::CoreResult::VCR_BadFile);
}

TEST_CASE_METHOD(VcrFixture, "rewinds_from_start_savestate_with_seek_savestates_disabled", "vcr_begin_seek")
{
    g_cfg.seek_savestate_interval = 0;
    g_cfg.vcr_readonly = false;
    g_core_params.submit_task = [](const std::function<void()> &) {};
    g_core_params.callbacks.seek_status_changed = [] {};

    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}, {5}};
    Core::VCR::g_state.hdr.length_samples = 5;
    Core::VCR::g_state.current_sample = 4;
    Core::VCR::g_state.seek_savestates = {{0, {0}}};

    const auto result = Core::VCR::begin_seek("2", false);

    REQUIRE(result == Core::CoreResult::Res_Ok);
    CHECK(Core::VCR::g_state.seek_savestate_loading);
    CHECK(Core::VCR::g_state.task == Core::CoreVCRTask::Playback);
    CHECK(Core::VCR::g_state.seek_start_sample == 0);
    CHECK_FALSE(g_cfg.vcr_readonly);
}

TEST_CASE_METHOD(VcrFixture, "rewinds_recording_from_start_savestate_with_seek_savestates_disabled", "vcr_begin_seek")
{
    g_cfg.seek_savestate_interval = 0;
    g_cfg.vcr_readonly = GENERATE(false, true);
    g_core_params.submit_task = [](const std::function<void()> &) {};
    g_core_params.callbacks.seek_status_changed = [] {};

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}, {5}};
    Core::VCR::g_state.hdr.length_samples = 5;
    Core::VCR::g_state.current_sample = 4;
    Core::VCR::g_state.seek_savestates = {{0, {0}}};

    const auto result = Core::VCR::begin_seek("2", false);

    REQUIRE(result == Core::CoreResult::Res_Ok);
    CHECK(Core::VCR::g_state.seek_savestate_loading);
    CHECK(Core::VCR::g_state.task == Core::CoreVCRTask::Recording);
    CHECK(Core::VCR::g_state.seek_start_sample == 0);
    CHECK(Core::VCR::g_state.hdr.length_samples == 5);
    CHECK(Core::VCR::g_state.seek_savestates.contains(0));
}

TEST_CASE_METHOD(VcrFixture, "keeps_the_start_savestate_when_the_first_sample_changes", "vcr_begin_warp_modify")
{
    g_cfg.vcr_backups = false;
    g_cfg.vcr_readonly = false;
    g_cfg.seek_savestate_interval = 0;
    g_core_params.submit_task = [](const std::function<void()> &) {};

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.inputs = {{1}, {2}, {3}, {4}, {5}};
    Core::VCR::g_state.hdr.length_samples = 5;
    Core::VCR::g_state.current_sample = 4;
    Core::VCR::g_state.seek_savestates = {{0, {0}}};

    REQUIRE(Core::VCR::begin_warp_modify({{0}, {0}, {0}}) == Core::CoreResult::Res_Ok);
    CHECK(Core::VCR::g_state.seek_savestate_loading);
    CHECK(Core::VCR::g_state.seek_savestates.contains(0));
}

TEST_CASE_METHOD(VcrFixture, "recording_repeats_a_recorded_reset", "vcr_on_controller_poll")
{
    bool reset_submitted{};
    const auto previous_submit_task = g_core_params.submit_task;
    g_core_params.submit_task = [&](const std::function<void()> &) { reset_submitted = true; };

    Core::VCR::g_state.task = Core::CoreVCRTask::Recording;
    Core::VCR::g_state.current_sample = 1;
    Core::VCR::g_state.inputs = {{1}, {0xC000}, {3}};
    Core::VCR::g_state.hdr.length_samples = 3;
    Core::VCR::g_state.hdr.controller_flags = Core::controller_present_mask(0);

    Core::CoreButtons input{};
    Core::VCR::on_controller_poll(0, &input);

    // The fixture doesn't reset this one, and it mustn't keep referencing the local.
    g_core_params.submit_task = previous_submit_task;

    CHECK(reset_submitted);
    CHECK(Core::VCR::g_state.reset_pending);
    CHECK(Core::VCR::g_state.current_sample == 2);
    CHECK(Core::VCR::g_state.inputs.size() == 3);
}

TEST_CASE_METHOD(VcrFixture, "keeps_playing_back_when_rewinding_without_read_only_mode", "vcr_unfreeze")
{
    g_cfg.vcr_readonly = false;

    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;
    Core::VCR::g_state.seek_savestate_loading = true;
    Core::VCR::g_state.hdr.uid = 0xDEAD;
    Core::VCR::g_state.hdr.length_samples = 3;
    Core::VCR::g_state.current_sample = 2;
    Core::VCR::g_state.inputs = {{1}, {2}, {3}};

    const Core::VCR::freeze_info freeze{
        .size = 16 + sizeof(Core::CoreButtons) * 4,
        .uid = 0xDEAD,
        .current_sample = 1,
        .length_samples = 3,
        .input_buffer = {{1}, {2}, {3}, {0}},
    };

    REQUIRE(Core::VCR::unfreeze(freeze) == Core::CoreResult::Res_Ok);
    CHECK(Core::VCR::g_state.task == Core::CoreVCRTask::Playback);
    CHECK(Core::VCR::g_state.hdr.length_samples == 3);
    CHECK(Core::VCR::g_state.current_sample == 1);
}

TEST_CASE_METHOD(VcrFixture, "doesnt_report_idle_when_replacing_a_movie", "vcr_start_playback")
{
    Core::CoreVCRMovieHeader header{.magic = 0x1a34364d, .version = 3};
    header.controller_flags = Core::controller_present_mask(0);
    {
        std::ofstream file("test.m64", std::ios::binary);
        file.write(reinterpret_cast<const char *>(&header), sizeof(header));
    }

    static std::vector<Core::CoreVCRTask> tasks;
    tasks.clear();
    g_core_params.controls[0].present = true;
    g_core_params.callbacks.task_changed = [](Core::CoreVCRTask task) { tasks.push_back(task); };
    Core::VCR::g_state.task = Core::CoreVCRTask::Playback;

    const bool previous_core_executing = Core::R4300::g_state.core_executing;
    Core::R4300::g_state.core_executing = true;
    const auto result = Core::VCR::start_playback("test.m64");
    Core::R4300::g_state.core_executing = previous_core_executing;

    REQUIRE(result == Core::CoreResult::Res_Ok);
    CHECK(tasks == std::vector{Core::CoreVCRTask::StartPlaybackFromReset});
    g_core_params.callbacks = {};
}

#pragma endregion
