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

static CoreCfg g_cfg{};
static CoreParams g_core_params{};
static CoreCtx *g_core_ctx = nullptr;

struct VrFixture
{
    VrFixture()
    {
        vcr = {};
        g_cfg = {};
        g_core_params = {};
        g_core_params.cfg = &g_cfg;
        g_core_params.input_get_keys = [](int32_t, CoreButtons *) {};
        g_core_params.input_set_keys = [](int32_t, CoreButtons) {};
        g_core_params.callbacks = {};
        core_create(&g_core_params, &g_core_ctx);

        g_r4300.desired_speed_mode.store(CoreSpeedMode::Normal);
        g_r4300.effective_speed_mode.store(CoreSpeedMode::Normal);
        g_r4300.frame_advance_outstanding.store(0);
    }
};

TEST_CASE_METHOD(VrFixture, "cheat serialization follows the effective override stack", "cht_serialize")
{
    CoreCheat host{};
    host.name = "Host";
    host.code = "80000000 0001";
    g_core_ctx->cht_set_list({host});
    REQUIRE(cht_serialize() == "--Host\n80000000 0001\n");

    CoreCheat override_cheat{};
    override_cheat.name = "Override";
    override_cheat.code = "80000000 0002";
    cht_layer_push({override_cheat});
    struct PopOverride
    {
        ~PopOverride() { cht_layer_pop(); }
    } pop_override;
    REQUIRE(cht_serialize() == "--Host\n80000000 0001\n");
    REQUIRE(g_core_ctx->cht_serialize(true) == "--Override\n80000000 0002\n");

    cht_layer_push({});
    PopOverride pop_empty_override;
    REQUIRE(g_core_ctx->cht_serialize(true).empty());
    REQUIRE(cht_serialize() == "--Host\n80000000 0001\n");
}

TEST_CASE_METHOD(VrFixture,
    "frame_advance_outstanding_over_one_uses_ultra_fast_forward_when_ultra_fast_forward_allowed",
    "vr_update_effective_speed_mode")
{
    g_r4300.effective_speed_mode.store(CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 1;
    g_r4300.frame_advance_outstanding.store(2);

    vr_update_effective_speed_mode();

    REQUIRE(g_r4300.effective_speed_mode.load() == CoreSpeedMode::UltraFastForward);
}

TEST_CASE_METHOD(VrFixture, "frame_advance_outstanding_over_one_uses_fast_forward_when_ultra_fast_forward_disallowed",
    "vr_update_effective_speed_mode")
{
    g_r4300.effective_speed_mode.store(CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 0;
    g_r4300.frame_advance_outstanding.store(2);

    vr_update_effective_speed_mode();

    REQUIRE(g_r4300.effective_speed_mode.load() == CoreSpeedMode::FastForward);
}

TEST_CASE_METHOD(VrFixture, "seek_to_frame_uses_ultra_fast_forward_when_ultra_fast_forward_allowed",
    "vr_update_effective_speed_mode")
{
    g_r4300.effective_speed_mode.store(CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 1;
    vcr.seek_to_frame = 7;

    vr_update_effective_speed_mode();

    REQUIRE(g_r4300.effective_speed_mode.load() == CoreSpeedMode::UltraFastForward);
}

TEST_CASE_METHOD(
    VrFixture, "seek_to_frame_uses_fast_forward_when_ultra_fast_forward_disallowed", "vr_update_effective_speed_mode")
{
    g_r4300.effective_speed_mode.store(CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 0;
    vcr.seek_to_frame = 7;

    vr_update_effective_speed_mode();

    REQUIRE(g_r4300.effective_speed_mode.load() == CoreSpeedMode::FastForward);
}

TEST_CASE_METHOD(VrFixture, "desired_speed_mode_uses_requested_value_when_not_normal", "vr_update_effective_speed_mode")
{
    g_r4300.effective_speed_mode.store(CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 1;
    g_r4300.desired_speed_mode.store(CoreSpeedMode::FastForward);

    vr_update_effective_speed_mode();

    REQUIRE(g_r4300.effective_speed_mode.load() == CoreSpeedMode::FastForward);
}

TEST_CASE_METHOD(VrFixture, "desired_speed_mode_ultra_fast_forward_downgraded_when_ultra_fast_forward_disallowed",
    "vr_update_effective_speed_mode")
{
    g_r4300.effective_speed_mode.store(CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 0;
    g_r4300.desired_speed_mode.store(CoreSpeedMode::UltraFastForward);

    vr_update_effective_speed_mode();

    REQUIRE(g_r4300.effective_speed_mode.load() == CoreSpeedMode::FastForward);
}

TEST_CASE_METHOD(VrFixture, "desired_speed_mode_ultra_fast_forward_preserved_when_ultra_fast_forward_allowed",
    "vr_update_effective_speed_mode")
{
    g_r4300.effective_speed_mode.store(CoreSpeedMode::Normal);
    g_cfg.allow_ultra_fast_forward = 1;
    g_r4300.desired_speed_mode.store(CoreSpeedMode::UltraFastForward);

    vr_update_effective_speed_mode();

    REQUIRE(g_r4300.effective_speed_mode.load() == CoreSpeedMode::UltraFastForward);
}

TEST_CASE_METHOD(VrFixture, "normal_makes_normal", "vr_update_effective_speed_mode")
{
    g_r4300.effective_speed_mode.store(CoreSpeedMode::FastForward);
    g_r4300.desired_speed_mode.store(CoreSpeedMode::Normal);

    vr_update_effective_speed_mode();

    REQUIRE(g_r4300.effective_speed_mode.load() == CoreSpeedMode::Normal);
}

TEST_CASE_METHOD(VrFixture, "recompile_unallocated_page_does_not_crash", "vr_recompile")
{
    constexpr uint32_t unallocated_addr = 0x80480100;
    REQUIRE(g_r4300.blocks[unallocated_addr >> 12] == nullptr);

    REQUIRE_NOTHROW(g_core_ctx->vr_recompile(unallocated_addr));
}

TEST_CASE_METHOD(VrFixture, "recompile_all_blocks_does_not_crash", "vr_recompile")
{
    REQUIRE_NOTHROW(g_core_ctx->vr_recompile(UINT32_MAX));
}
