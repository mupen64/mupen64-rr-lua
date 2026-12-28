/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Main.hpp"
#include "Config.hpp"
#include "Core/Plugin.hpp"
#include "Core/Types.hpp"
#include "HLE.hpp"
#include "Graphics/Graphics.hpp"
#include <cstdint>
#include <cstring>
#include <exception>
#include <format>

using namespace BuiltinTAS::TASRSP;

#define UCODE_MARIO (1)
#define UCODE_BANJO (2)
#define UCODE_ZELDA (3)

static bool g_rsp_alive = false;
uint32_t inst1;
uint32_t inst2;

static int audio_ucode_detect_type(const OSTask_t *task)
{
    if (*(uint32_t *)(g_plugin->rdram + task->ucode_data + 0) != 0x1)
    {
        if (*(g_plugin->rdram + task->ucode_data + (0 ^ 3 - S8)) == 0xF) return 4;
        return 3;
    }

    if (*(uint32_t *)(g_plugin->rdram + task->ucode_data + 0x30) == 0xF0000F00) return 1;
    return 2;
}

static void (*const *ucode_load(const OSTask_t *task))()
{
    const auto ucode_type = audio_ucode_detect_type(task);

    switch (ucode_type)
    {
    case UCODE_MARIO:
        return ABI1;
    case UCODE_BANJO:
        return ABI2;
    case UCODE_ZELDA:
        return ABI3;
    default:
        g_plugin->log_error(std::format("Unknown audio microcode type {}", ucode_type).c_str());
        return nullptr;
    }
}

bool rsp_alive()
{
    return g_rsp_alive;
}

void on_rom_closed()
{
    memset(g_plugin->dmem, 0, 0x1000);
    memset(g_plugin->imem, 0, 0x1000);
    Graphics_Reset();
    g_rsp_alive = false;
}

uint32_t do_rsp_cycles(uint32_t Cycles)
{
    g_rsp_alive = true;

    const auto task = (OSTask_t *)(g_plugin->dmem + 0xFC0);

    const bool skip_audio = task->type == 2 && g_plugin->get_effective_speed_mode() == CoreSpeedMode::UltraFastForward;

    if (task->type == 1 && task->data_ptr != 0)
    {
        Graphics_Process(g_plugin);

        g_plugin->sp_register->sp_status_reg |= 0x0203;
        if ((g_plugin->sp_register->sp_status_reg & 0x40) != 0) g_plugin->mi_register->mi_intr_reg |= 0x1;

        g_plugin->dpc_register->dpc_status &= ~0x0002;
        return Cycles;
    }

    g_plugin->sp_register->sp_status_reg |= 0x203;
    if ((g_plugin->sp_register->sp_status_reg & 0x40) != 0)
    {
        g_plugin->mi_register->mi_intr_reg |= 0x1;
    }

    if (task->ucode_size > 0x1000)
    {
        uint32_t sum = 0;
        for (uint32_t i = 0; i < 0x1000 / 2; i++) sum += *(g_plugin->imem + i);

        if (sum == 0x9E2)
        {
            // banjo tooie (U) boot code
            memcpy(g_plugin->imem + 0x120, g_plugin->rdram + 0x1e8, 0x1e8);
            for (int j = 0; j < 0xfc; j++)
                for (int i = 0; i < 8; i++)
                    *(g_plugin->rdram + ((0x2fb1f0 + (j * 0xff0) + i) ^ S8)) =
                        *(g_plugin->imem + ((0x120 + (j * 8) + i) ^ S8));
            return Cycles;
        }

        if (sum == 0x9F2)
        {
            // banjo tooie (E) + zelda oot (E) boot code
            memcpy(g_plugin->imem + 0x120, g_plugin->rdram + 0x1e8, 0x1e8);
            for (int j = 0; j < 0xfc; j++)
                for (int i = 0; i < 8; i++)
                    *(g_plugin->rdram + ((0x2fb1f0 + (j * 0xff0) + i) ^ S8)) =
                        *(g_plugin->imem + ((0x120 + (j * 8) + i) ^ S8));
            return Cycles;
        }

        goto unknown_task;
    }

    if (task->type == 2)
    {
        // TODO: Make the skipping optional
        if (skip_audio) return Cycles;

        const auto *abi = ucode_load(task);
        if (!abi) return Cycles;

        const auto p_alist = (uint32_t *)(g_plugin->rdram + task->data_ptr);
        const uint32_t word_count = task->data_size / 4;
        for (uint32_t i = 0; i < word_count; i += 2)
        {
            inst1 = p_alist[i];
            inst2 = p_alist[i + 1];
            const auto opcode = inst1 >> 24;
            abi[opcode]();
        }
        *g_plugin->rcp_counter += (word_count + 1) / 2;

        return Cycles;
    }

    if (task->type == 4)
    {
        constexpr uint64_t rdram_size = 0x800000;
        const uint64_t start = task->ucode;
        const uint64_t count = task->ucode_size / 2;
        if (start >= rdram_size || count > rdram_size - start)
        {
            g_plugin->log_error(
                std::format("RSP task type 4 ucode out of bounds (ucode={:#x}, ucode_size={:#x})", task->ucode,
                    task->ucode_size)
                    .c_str());
            return Cycles;
        }
        uint32_t sum = 0;
        for (uint64_t i = 0; i < count; i++) sum += *(g_plugin->rdram + start + i);

        if (sum == 0x278)
        {
            g_plugin->sp_register->sp_status_reg |= 0x200;
            return Cycles;
        }
        if (sum == 0x2e4fc)
        {
            jpg_uncompress(task);
            return Cycles;
        }
    }

unknown_task:
    g_plugin->log_error(
        std::format("Unknown RSP task type {} (ucode_size={:#x})", task->type, task->ucode_size).c_str());
    return Cycles;
}

namespace BuiltinTAS::TASRSP
{
M64RRSpec::PluginInit *g_plugin;
EXPORT void CALL M64RRGetMetadata(M64RRSpec::PluginMetadata *metadata)
{
    metadata->type = M64RRSpec::PluginType::RSP;

    const auto name = PLUGIN_NAME;
    const auto description = "Built-in plugin for Mupen64."
                             "\n\n"
                             "https://mupen64.com";

    auto result = std::format_to_n(metadata->name, sizeof(metadata->name) - 1, "{}", name);
    metadata->name[result.size] = '\0';

    result = std::format_to_n(metadata->description, sizeof(metadata->description) - 1, "{}", description);
    metadata->description[result.size] = '\0';
}

EXPORT void CALL M64RRProcessEvent(M64RRSpec::Event event)
{
    switch (event.type)
    {
    case M64RRSpec::Event::Type::Initiate:
        g_plugin = event.initiate.init;
        break;
    case M64RRSpec::Event::Type::RomOpened:
        config_load();
        break;
    case M64RRSpec::Event::Type::RomClosed:
        on_rom_closed();
        break;
    default:
        break;
    }
}

EXPORT uint32_t CALL M64RRDoRSPCycles(uint32_t cycles)
{
    return do_rsp_cycles(cycles);
}
} // namespace BuiltinTAS::TASRSP
