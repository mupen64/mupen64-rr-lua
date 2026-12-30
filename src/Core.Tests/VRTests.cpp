/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.hpp"
#include "Core/API.hpp"
#include "Core/Types.hpp"

#include <Core/Cheats.hpp>
#include <Core/R4300/VCR.hpp>
#include <Core/R4300/R4300.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>

static Core::CoreCfg g_cfg{};
static Core::CoreParams g_core_params{};
static Core::CoreCtx *g_core_ctx = nullptr;

struct VrFixture
{
    VrFixture()
    {
        Core::VCR::g_state = {};
        g_cfg = {};
        g_core_params = {};
        g_core_params.cfg = &g_cfg;
        g_core_params.input_get_keys = [](int32_t, Core::CoreButtons *) {};
        g_core_params.input_set_keys = [](int32_t, Core::CoreButtons) {};
        g_core_params.callbacks = {};
        Core::create(&g_core_params, &g_core_ctx);

        Core::R4300::g_state.desired_speed_mode.store(Core::CoreSpeedMode::Normal);
        Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::Normal);
        Core::R4300::g_state.frame_advance_outstanding.store(0);
    }
};

TEST_CASE_METHOD(VrFixture, "cheat serialization follows the effective override stack", "cht_serialize")
{
    Core::CoreCheat host{};
    host.name = "Host";
    host.code = "80000000 0001";
    g_core_ctx->cht_set_list({host});
    REQUIRE(Core::Cheats::serialize() == "--Host\n80000000 0001\n");

    Core::CoreCheat override_cheat{};
    override_cheat.name = "Override";
    override_cheat.code = "80000000 0002";
    Core::Cheats::layer_push({override_cheat});
    struct PopOverride
    {
        ~PopOverride() { Core::Cheats::layer_pop(); }
    } pop_override;
    REQUIRE(Core::Cheats::serialize() == "--Host\n80000000 0001\n");
    REQUIRE(g_core_ctx->cht_serialize(true) == "--Override\n80000000 0002\n");

    Core::Cheats::layer_push({});
    PopOverride pop_empty_override;
    REQUIRE(g_core_ctx->cht_serialize(true).empty());
    REQUIRE(Core::Cheats::serialize() == "--Host\n80000000 0001\n");
}

TEST_CASE_METHOD(VrFixture,
    "frame_advance_outstanding_over_one_uses_ultra_fast_forward_when_ultra_fast_forward_allowed",
    "vr_update_effective_speed_mode")
{
    Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 1;
    Core::R4300::g_state.frame_advance_outstanding.store(2);

    Core::R4300::update_effective_speed_mode();

    REQUIRE(Core::R4300::g_state.effective_speed_mode.load() == Core::CoreSpeedMode::UltraFastForward);
}

TEST_CASE_METHOD(VrFixture, "frame_advance_outstanding_over_one_uses_fast_forward_when_ultra_fast_forward_disallowed",
    "vr_update_effective_speed_mode")
{
    Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 0;
    Core::R4300::g_state.frame_advance_outstanding.store(2);

    Core::R4300::update_effective_speed_mode();

    REQUIRE(Core::R4300::g_state.effective_speed_mode.load() == Core::CoreSpeedMode::FastForward);
}

TEST_CASE_METHOD(VrFixture, "seek_to_frame_uses_ultra_fast_forward_when_ultra_fast_forward_allowed",
    "vr_update_effective_speed_mode")
{
    Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 1;
    Core::VCR::g_state.seek_to_frame = 7;

    Core::R4300::update_effective_speed_mode();

    REQUIRE(Core::R4300::g_state.effective_speed_mode.load() == Core::CoreSpeedMode::UltraFastForward);
}

TEST_CASE_METHOD(
    VrFixture, "seek_to_frame_uses_fast_forward_when_ultra_fast_forward_disallowed", "vr_update_effective_speed_mode")
{
    Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 0;
    Core::VCR::g_state.seek_to_frame = 7;

    Core::R4300::update_effective_speed_mode();

    REQUIRE(Core::R4300::g_state.effective_speed_mode.load() == Core::CoreSpeedMode::FastForward);
}

TEST_CASE_METHOD(VrFixture, "desired_speed_mode_uses_requested_value_when_not_normal", "vr_update_effective_speed_mode")
{
    Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 1;
    Core::R4300::g_state.desired_speed_mode.store(Core::CoreSpeedMode::FastForward);

    Core::R4300::update_effective_speed_mode();

    REQUIRE(Core::R4300::g_state.effective_speed_mode.load() == Core::CoreSpeedMode::FastForward);
}

TEST_CASE_METHOD(VrFixture, "desired_speed_mode_ultra_fast_forward_downgraded_when_ultra_fast_forward_disallowed",
    "vr_update_effective_speed_mode")
{
    Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 0;
    Core::R4300::g_state.desired_speed_mode.store(Core::CoreSpeedMode::UltraFastForward);

    Core::R4300::update_effective_speed_mode();

    REQUIRE(Core::R4300::g_state.effective_speed_mode.load() == Core::CoreSpeedMode::FastForward);
}

TEST_CASE_METHOD(VrFixture, "desired_speed_mode_ultra_fast_forward_preserved_when_ultra_fast_forward_allowed",
    "vr_update_effective_speed_mode")
{
    Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 1;
    Core::R4300::g_state.desired_speed_mode.store(Core::CoreSpeedMode::UltraFastForward);

    Core::R4300::update_effective_speed_mode();

    REQUIRE(Core::R4300::g_state.effective_speed_mode.load() == Core::CoreSpeedMode::UltraFastForward);
}

TEST_CASE_METHOD(VrFixture, "normal_makes_normal", "vr_update_effective_speed_mode")
{
    Core::R4300::g_state.effective_speed_mode.store(Core::CoreSpeedMode::FastForward);
    Core::R4300::g_state.desired_speed_mode.store(Core::CoreSpeedMode::Normal);

    Core::R4300::update_effective_speed_mode();

    REQUIRE(Core::R4300::g_state.effective_speed_mode.load() == Core::CoreSpeedMode::Normal);
}

TEST_CASE_METHOD(VrFixture, "recompile_unallocated_page_does_not_crash", "vr_recompile")
{
    constexpr uint32_t unallocated_addr = 0x80480100;
    REQUIRE(Core::R4300::g_state.blocks[unallocated_addr >> 12] == nullptr);

    REQUIRE_NOTHROW(g_core_ctx->vr_recompile(unallocated_addr));
}

TEST_CASE_METHOD(VrFixture, "recompile_all_blocks_does_not_crash", "vr_recompile")
{
    REQUIRE_NOTHROW(g_core_ctx->vr_recompile(UINT32_MAX));
}
