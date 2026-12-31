/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/API.hpp>
#include <atomic>
#include <components/Dispatcher.hpp>

#define WM_FOCUS_MAIN_WINDOW (WM_USER + 17)
#define WM_PREDESTROY (WM_USER + 26)

#define JOYSTICK_CLASS "MupenJoystick"

#define VIEW_DLG_MOVIE_OVERWRITE_WARNING "VIEW_DLG_MOVIE_OVERWRITE_WARNING"
#define VIEW_DLG_RESET_ALL_SETTINGS "VIEW_DLG_RESET_ALL_SETTINGS"
#define VIEW_DLG_CONFIRM_SETTINGS_DISCARD "VIEW_DLG_CONFIRM_SETTINGS_DISCARD"
#define VIEW_DLG_RESET_PLUGIN_SETTINGS "VIEW_DLG_RESET_PLUGIN_SETTINGS"
#define VIEW_DLG_LAG_EXCEEDED "VIEW_DLG_LAG_EXCEEDED"
#define VIEW_DLG_CLOSE_ROM_WARNING "VIEW_DLG_CLOSE_ROM_WARNING"
#define VIEW_DLG_HOTKEY_CONFLICT "VIEW_DLG_HOTKEY_CONFLICT"
#define VIEW_DLG_UPDATE_DIALOG "VIEW_DLG_UPDATE_DIALOG"
#define VIEW_DLG_PLUGIN_LOAD_ERROR "VIEW_DLG_PLUGIN_LOAD_ERROR"
#define VIEW_DLG_RAMSTART "VIEW_DLG_RAMSTART"
#define VIEW_DLG_ABOUT "VIEW_DLG_ABOUT"

namespace ViewNotificationId
{
inline constexpr auto savestate_slot_save_failed = "savestate_slot_save_failed";
inline constexpr auto savestate_slot_load_failed = "savestate_slot_load_failed";
inline constexpr auto undo_load_unavailable = "undo_load_unavailable";
inline constexpr auto undo_load_failed = "undo_load_failed";
inline constexpr auto update_check_failed = "update_check_failed";
inline constexpr auto update_already_current = "update_already_current";
inline constexpr auto lua_notification = "lua_notification";
inline constexpr auto lua_statusbar_message = "lua_statusbar_message";
} // namespace ViewNotificationId

struct MainContext
{
    Core::CoreParams core{};
    Core::CoreCtx *core_ctx{};
    // PlatformService io_service{};
    bool frame_changed{};
    std::atomic<int> last_wheel_delta{};
    HWND hwnd{};
    HINSTANCE hinst{};
    std::shared_ptr<Dispatcher> dispatcher{};
    bool paused_before_menu{};
    bool in_menu_loop{};
    bool fast_forward{};
    bool exiting{};
    bool wine{};
    std::atomic<Core::CoreButtons> last_controller_data[4]{};
};

std::string resolve_core_text(const Core::LocalizedText &text);

/**
 * \brief Pauses the emulation during the object's lifetime, resuming it if previously paused upon being destroyed
 */
struct BetterEmulationLock
{
  private:
    bool was_paused;

  public:
    BetterEmulationLock();
    ~BetterEmulationLock();
};

struct WindowInfo
{
    long width;
    long height;
    long statusbar_height;
};

extern MainContext g_main_ctx;

static bool task_is_playback(const Core::CoreVCRTask task)
{
    return task == Core::CoreVCRTask::Playback || task == Core::CoreVCRTask::StartPlaybackFromReset ||
           task == Core::CoreVCRTask::StartPlaybackFromSnapshot;
}

static bool vcr_is_task_recording(const Core::CoreVCRTask task)
{
    return task == Core::CoreVCRTask::Recording || task == Core::CoreVCRTask::StartRecordingFromReset ||
           task == Core::CoreVCRTask::StartRecordingFromSnapshot;
}

/**
 * \return The friendly name of the emulator.
 * \param simple If true, returns a simplified name with only the app name and version number.
 */
std::string get_mupen_name(bool simple = false);

/**
 * \return Information about the current window size.
 */
WindowInfo get_window_info();

/**
 * \brief Demands user confirmation for an exit action
 * \return Whether the action is allowed
 * \remarks If the user has chosen to not use modals, this function will return true by default
 */
bool confirm_user_exit();

/**
 * \brief Whether the current execution is on the UI thread
 */
bool is_on_gui_thread();

/**
 * \brief Sets the current working directory to the application path.
 */
void set_cwd();

/**
 * \brief Gets the path for a savestate with the given slot number.
 * \param slot The savestate slot number.
 * \return The path to the savestate file.
 */
std::filesystem::path get_st_with_slot_path(size_t slot);

namespace Main
{

/**
 * \brief Initializes SDL on the GUI thread if necessary.
 */
void init_sdl();

UINT screen_refresh_rate();

void request_size(uint32_t width, uint32_t height);
} // namespace Main
