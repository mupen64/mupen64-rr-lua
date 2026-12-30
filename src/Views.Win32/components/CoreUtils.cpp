/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/ActionManager.hpp"
#include "Common.Views/App.hpp"
#include "Common.Views/Config.hpp"
#include "Common.Views/IDialogService.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include "CoreUtils.hpp"
#include <algorithm>
#include <cstdint>
#include <format>
#include <plugin/Plugin.hpp>
#include <action/AppActions.hpp>
#include <utility>

// Prompts the user to change their plugin selection.
static void prompt_plugin_change(HWND hwnd)
{
    auto result = DialogService::show_multiple_choice_dialog(VIEW_DLG_PLUGIN_LOAD_ERROR,
        {"Choose Default Plugins", "Change Plugins", "Cancel"},
        "One or more plugins couldn't be loaded.\r\nHow would you like to proceed?", "Core",
        Core::CoreMessageTone::Error, hwnd);

    if (result == 0)
    {
        auto plugin_discovery_result = PluginUtil::discover_plugins(AppConfig::plugin_directory());

        auto first_video_plugin = std::ranges::find_if(
            plugin_discovery_result.plugins, [](const auto &plugin) { return plugin->type() == Plugin::Type::Video; });

        auto first_audio_plugin = std::ranges::find_if(
            plugin_discovery_result.plugins, [](const auto &plugin) { return plugin->type() == Plugin::Type::Audio; });

        auto first_input_plugin = std::ranges::find_if(
            plugin_discovery_result.plugins, [](const auto &plugin) { return plugin->type() == Plugin::Type::Input; });

        auto first_rsp_plugin = std::ranges::find_if(
            plugin_discovery_result.plugins, [](const auto &plugin) { return plugin->type() == Plugin::Type::RSP; });

        if (first_video_plugin != plugin_discovery_result.plugins.end())
        {
            g_config.selected_video_plugin = first_video_plugin->get()->path();
        }

        if (first_audio_plugin != plugin_discovery_result.plugins.end())
        {
            g_config.selected_audio_plugin = first_audio_plugin->get()->path();
        }

        if (first_input_plugin != plugin_discovery_result.plugins.end())
        {
            g_config.selected_input_plugin = first_input_plugin->get()->path();
        }

        if (first_rsp_plugin != plugin_discovery_result.plugins.end())
        {
            g_config.selected_rsp_plugin = first_rsp_plugin->get()->path();
        }

        return;
    }

    if (result == 1)
    {
        g_config.settings_tab = 0;
        ActionManager::invoke(AppActions::SETTINGS);
    }
}

std::pair<std::string, std::string> CoreUtils::get_error_message_for_result(Core::CoreResult result)
{
    if (result == Core::CoreResult::Res_Ok || result == Core::CoreResult::Res_Cancelled ||
        result == Core::CoreResult::VCR_InvalidControllers)
    {
        return {};
    }

    std::string module;
    std::string error;

    switch (result)
    {
#pragma region VCR
    case Core::CoreResult::VCR_InvalidFormat:
        module = "VCR";
        error = "The provided data has an invalid format.";
        break;
    case Core::CoreResult::VCR_BadFile:
        module = "VCR";
        error = "The provided file is inaccessible or does not exist.";
        break;
    case Core::CoreResult::VCR_InvalidSavestate:
        module = "VCR";
        error = "The movie's savestate is missing or invalid.";
        break;
    case Core::CoreResult::VCR_InvalidFrame:
        module = "VCR";
        error = "The resulting frame is outside the bounds of the movie.";
        break;
    case Core::CoreResult::VCR_NoMatchingRom:
        module = "VCR";
        error = "There is no rom which matches this movie.";
        break;
    case Core::CoreResult::VCR_Idle:
        module = "VCR";
        error = "The VCR engine is idle, but must be active to complete this operation.";
        break;
    case Core::CoreResult::VCR_NotFromThisMovie:
        module = "VCR";
        error = "The provided freeze buffer is not from the currently active movie.";
        break;
    case Core::CoreResult::VCR_InvalidVersion:
        module = "VCR";
        error = "The movie's version is invalid.";
        break;
    case Core::CoreResult::VCR_NeedsPlaybackOrRecording:
        module = "VCR";
        error = "The operation requires a playback or recording task.";
        break;
    case Core::CoreResult::VCR_NeedsPlayback:
        module = "VCR";
        error = "The operation requires a playback task.";
        break;
    case Core::CoreResult::VCR_InvalidStartType:
        module = "VCR";
        error = "The provided start type is invalid.";
        break;
    case Core::CoreResult::VCR_WarpModifyAlreadyRunning:
        module = "VCR";
        error = "Another warp modify operation is already running.";
        break;
    case Core::CoreResult::VCR_WarpModifyNeedsRecordingTask:
        module = "VCR";
        error = "Warp modifications can only be performed during recording.";
        break;
    case Core::CoreResult::VCR_WarpModifyEmptyInputBuffer:
        module = "VCR";
        error = "The provided input buffer is empty.";
        break;
    case Core::CoreResult::VCR_SeekSavestateLoadFailed:
        module = "VCR";
        error = "The seek operation could not be initiated due to a savestate not being loaded successfully.";
        break;
    case Core::CoreResult::VCR_SeekSavestateIntervalZero:
        module = "VCR";
        error = "The seek operation can't be initiated because the seek savestate interval is 0.";
        break;
    case Core::CoreResult::VCR_SeekStringMalformed:
        module = "VCR";
        error = "The seek string is malformed.";
        break;
#pragma endregion
#pragma region VR
    case Core::CoreResult::VR_NoMatchingRom:
        module = "Core";
        error = "The ROM couldn't be loaded.\r\nCouldn't find an appropriate ROM.";
        break;
    case Core::CoreResult::VR_PluginError:
        module = "Core";
        error = "One or more plugins couldn't be loaded.\r\nVerify that you have selected all four plugins.";
        break;
    case Core::CoreResult::VR_RomInvalid:
        module = "Core";
        error = "The ROM couldn't be loaded.\r\nVerify that the ROM is a valid N64 ROM.";
        break;
    case Core::CoreResult::VR_FileOpenFailed:
        module = "Core";
        error = "Failed to open streams to core files.\r\nVerify that Mupen is allowed disk access.";
        break;
#pragma endregion
#pragma region Init
    case Core::CoreResult::IN_MissingComponent:
        module = "Core";
        error = "The core params are missing a critical component.";
        break;
#pragma endregion
    default:
        module = "Unknown";
        error = "Unknown error.";
        break;
    }
    return {std::move(module), std::move(error)};
}

bool CoreUtils::show_error_dialog_for_result(Core::CoreResult result, HWND hwnd)
{
    g_view_logger->error(
        "CoreUtils::show_error_dialog_for_result({}, {})", static_cast<int32_t>(result), static_cast<void *>(hwnd));

    const auto [module, error] = get_error_message_for_result(result);
    if (error.empty()) return false;

    if (result == Core::CoreResult::VR_PluginError)
    {
        prompt_plugin_change(hwnd);
        return true;
    }

    const auto title = std::format("{} Error {}", module, static_cast<int32_t>(result));
    DialogService::show_dialog(error, title, Core::CoreMessageTone::Error, hwnd);

    return true;
}
