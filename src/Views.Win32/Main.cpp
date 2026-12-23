/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Views/Hotkey.hpp"
#include "Common.Win32/JoystickControl.hpp"
#include "Common.hpp"
#include "Common/Assert.hpp"
#include "Common/IOUtils.hpp"
#include "Common/MiscHelpers.hpp"
#include "Common/VersionNameHelpers.hpp"
#include "Core/API.hpp"
#include "Core/Types.hpp"
#include "Loggers.hpp"
#include "WinDarkMode.h"
#include "lua/LuaTypes.hpp"
#include <Main.hpp>

#include <Common/I18n.hpp>
#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>
#include <Common.Views/Messages.hpp>
#include <Common.Views/SavestateSlots.hpp>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <clocale>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <format>
#include <imm.h>
#include <iterator>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <plugin/Plugin.hpp>
#include <ThreadPool.hpp>
#include <CaptureManager.hpp>
#include <components/CoreUtils.hpp>
#include <action/ActionMenu.hpp>
#include <action/AppActions.hpp>
#include <components/CLI.hpp>
#include <components/Cheats.hpp>
#include <components/CommandPalette.hpp>
#include <components/ParameterPalette.hpp>
#include <components/Toasts.hpp>
#include <Common.Win32/DropTarget.hpp>
#include <components/CrashManager.hpp>
#include <components/Dispatcher.hpp>
#include <components/HotkeyTracker.hpp>
#include <components/MGECompositor.hpp>
#include <components/PianoRoll.hpp>
#include <components/RecentItems.hpp>
#include <components/RomBrowser.hpp>
#include <components/Seeker.hpp>
#include <components/Statusbar.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>

#include <lua/LuaRendererManager.hpp>
#include <lua/LuaDialog.hpp>
#include <HotkeyUtils.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// Throwaway actions which can be spammed get keys as to not clog up the async executor queue
#define ASYNC_KEY_CLOSE_ROM (1)
#define ASYNC_KEY_START_ROM (2)
#define ASYNC_KEY_RESET_ROM (3)
#define ASYNC_KEY_PLAY_MOVIE (4)

MainContext g_main_ctx{};

static bool g_sdl_initialized = false;

constexpr UINT_PTR sdl_timer_id = 1;
constexpr UINT render_stopped_message = WM_USER + 27;
constexpr UINT default_refresh_rate = 60;
std::jthread g_render_thread;
static std::atomic_bool g_refresh_rate_invalidated{true};
bool g_paused_before_focus;
bool g_vis_since_input_poll_warning_dismissed;
DWORD g_ui_thread_id{};
static std::unordered_map<HWND, std::array<bool, 3>> awaiting_triple_click;
ULONG_PTR gdi_plus_token;

// See App.hpp
HWND g_main_hwnd;

constexpr auto wnd_class = L"myWindowClass";
constexpr UINT_PTR triple_click_timer_base = 0x4D00;

static void CALLBACK clear_triple_click_timer(HWND hwnd, UINT, UINT_PTR timer_id, DWORD)
{
    const auto button = timer_id - triple_click_timer_base;
    KillTimer(hwnd, timer_id);
    const auto it = awaiting_triple_click.find(hwnd);
    if (it != awaiting_triple_click.end() && button < it->second.size()) it->second[button] = false;
}

BetterEmulationLock::BetterEmulationLock()
{
    if (g_main_ctx.in_menu_loop)
    {
        was_paused = g_main_ctx.paused_before_menu;

        // This fires before WM_EXITMENULOOP (which restores the paused_before_menu state), so we need to trick it...
        g_main_ctx.paused_before_menu = true;
    }
    else
    {
        was_paused = g_main_ctx.core_ctx->vr_get_paused();
        g_main_ctx.core_ctx->vr_pause_emu();
    }
}

BetterEmulationLock::~BetterEmulationLock()
{
    if (was_paused)
    {
        g_main_ctx.core_ctx->vr_pause_emu();
    }
    else
    {
        g_main_ctx.core_ctx->vr_resume_emu();
    }
}

std::string get_mupen_name(bool simple)
{
#ifdef _DEBUG
#define BUILD_TARGET_INFO "-debug"
#else
#define BUILD_TARGET_INFO ""
#endif

#ifdef _M_X64
#define ARCH_INFO ""
#else
#define ARCH_INFO "-x86"
#endif

#define BASE_NAME "Mupen 64 "

    if (simple)
    {
        return BASE_NAME MUPEN64RR_DISPLAY_VERSION;
    }

    return BASE_NAME MUPEN64RR_DISPLAY_VERSION ARCH_INFO BUILD_TARGET_INFO;
}

std::filesystem::path get_summercart_path()
{
    return AppConfig::save_directory() / "card.vhd";
}

std::filesystem::path get_st_with_slot_path(const size_t slot)
{
    return AppConfig::save_directory() / SavestateSlots::filename_for_slot(*g_main_ctx.core_ctx, slot);
}

void st_callback_wrapper(const CoreSTCallbackInfo &info, const std::vector<uint8_t> &)
{
    if (info.medium == CoreSTMedium::Memory)
    {
        return;
    }

    if (info.medium == CoreSTMedium::Path)
    {
        if (const auto slot =
                SavestateSlots::slot_from_extension(MiscHelpers::to_lower(info.params.path.extension().string())))
        {
            switch (info.result)
            {
            case CoreResult::Res_Ok:
            case CoreResult::Res_Cancelled:
                break;
            default: {
                const bool saving = info.job == CoreSTJob::Save;
                DialogService::show_notification(saving ? ViewNotificationId::savestate_slot_save_failed
                                                        : ViewNotificationId::savestate_slot_load_failed,
                    std::format("Failed to {} slot {}", saving ? "save" : "load", *slot + 1), std::nullopt,
                    CoreMessageTone::Error);
                break;
            }
            }
            return;
        }

        switch (info.result)
        {
        case CoreResult::Res_Ok:
        case CoreResult::Res_Cancelled:
            break;
        default: {
            const auto message =
                std::format("Failed to {} {} (error code {}).\nVerify that the savestate is valid and accessible.",
                    info.job == CoreSTJob::Save ? "save" : "load", info.params.path.filename().string(),
                    (int32_t)info.result);
            DialogService::show_dialog(message, "Savestate", CoreMessageTone::Error);
            break;
        }
        }
    }
}

static std::string get_titlebar_text()
{
    auto text = get_mupen_name();

    if (g_main_ctx.core_ctx->vr_get_launched())
        text += std::format(" - {}", IOUtils::rom_name_to_string(g_main_ctx.core_ctx->vr_get_rom_header()->nom));

    if (g_main_ctx.core_ctx->vcr_get_task() != CoreVCRTask::Idle)
    {
        auto vcr_filename = g_main_ctx.core_ctx->vcr_get_path().filename();
        text += std::format(" - {}", vcr_filename.string());
    }

    if (CaptureManager::is_capturing())
        text += std::format(" - {}", CaptureManager::get_current_path().filename().string());

    return text;
}

static void update_titlebar()
{
    g_main_ctx.dispatcher->invoke([] {
        const auto text = get_titlebar_text();
        SetWindowText(g_main_ctx.hwnd, text.c_str());
    });
}

#pragma region Change notifications

void on_script_started(std::filesystem::path value)
{
    g_main_ctx.dispatcher->invoke([=] {
        RecentMenu::add(
            AppActions::RECENT_SCRIPTS, g_config.recent_lua_script_paths, value, g_config.is_recent_scripts_frozen);
    });
}

void on_task_changed(CoreVCRTask value)
{
    g_main_ctx.dispatcher->invoke([=] {
        static auto previous_value = value;

        if ((vcr_is_task_recording(value) && !vcr_is_task_recording(previous_value)) ||
            task_is_playback(value) && !task_is_playback(previous_value) &&
                !g_main_ctx.core_ctx->vcr_get_path().empty())
        {
            RecentMenu::add(AppActions::RECENT_MOVIES, g_config.recent_movie_paths, g_main_ctx.core_ctx->vcr_get_path(),
                g_config.is_recent_movie_paths_frozen);
        }

        update_titlebar();
        previous_value = value;
    });
}

void on_emu_stopping()
{
    LuaDialog::store_and_stop_all();
}

void on_emu_launched_changed(bool value)
{
    g_main_ctx.dispatcher->invoke([=] {
        static auto previous_value = value;

        const auto window_style = GetWindowLong(g_main_ctx.hwnd, GWL_STYLE);
        if (value)
        {
            SetWindowLong(g_main_ctx.hwnd, GWL_STYLE, window_style & ~(WS_THICKFRAME | WS_MAXIMIZEBOX));
        }
        else
        {
            SetWindowLong(g_main_ctx.hwnd, GWL_STYLE, window_style | WS_THICKFRAME | WS_MAXIMIZEBOX);
        }

        SetWindowPos(g_main_ctx.hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

        update_titlebar();
        // Some menu items, like movie ones, depend on both this and vcr task
        on_task_changed(g_main_ctx.core_ctx->vcr_get_task());

        // Reset and restore view stuff when emulation starts
        if (value)
        {
            g_vis_since_input_poll_warning_dismissed = false;

            const auto rom_path = g_main_ctx.core_ctx->vr_get_rom_path();
            if (!rom_path.empty())
            {
                RecentMenu::add(
                    AppActions::RECENT_ROMS, g_config.recent_rom_paths, rom_path, g_config.is_recent_rom_paths_frozen);
            }

            LuaDialog::restore();
        }

        if (!value && previous_value)
        {
            g_view_logger->info(
                "[View] Restoring window size to {}x{}...", g_config.window_width, g_config.window_height);
            SetWindowPos(g_main_ctx.hwnd, nullptr, 0, 0, g_config.window_width, g_config.window_height, SWP_NOMOVE);
        }

        RedrawWindow(g_main_ctx.hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASE | RDW_ALLCHILDREN);

        previous_value = value;
    });
    if (value && !is_on_gui_thread()) LuaThread::invoke([] {});
}

void on_capturing_changed(bool value)
{
    g_main_ctx.dispatcher->invoke([=] {
        if (value)
        {
            SetWindowLong(g_main_ctx.hwnd, GWL_STYLE, GetWindowLong(g_main_ctx.hwnd, GWL_STYLE) & ~WS_MINIMIZEBOX);
            // NOTE: WS_EX_LAYERED fixes BitBlt'ing from the window when its off-screen, as it wouldnt redraw otherwise
            // (relevant for Window capture mode)
            SetWindowLong(g_main_ctx.hwnd, GWL_EXSTYLE, GetWindowLong(g_main_ctx.hwnd, GWL_EXSTYLE) | WS_EX_LAYERED);
        }
        else
        {
            SetWindowPos(g_main_ctx.hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetWindowLong(g_main_ctx.hwnd, GWL_STYLE, GetWindowLong(g_main_ctx.hwnd, GWL_STYLE) | WS_MINIMIZEBOX);
            SetWindowLong(g_main_ctx.hwnd, GWL_EXSTYLE, GetWindowLong(g_main_ctx.hwnd, GWL_EXSTYLE) & ~WS_EX_LAYERED);
        }

        SetWindowPos(g_main_ctx.hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

        update_titlebar();
    });
}

void on_vis_since_input_poll_exceeded()
{
    if (g_vis_since_input_poll_warning_dismissed)
    {
        return;
    }

    if (g_config.silent_mode || DialogService::show_ask_dialog(VIEW_DLG_LAG_EXCEEDED,
                                    "An unusual execution pattern was detected. Continuing might leave the "
                                    "emulator in an unusable state.\r\nWould you like to terminate emulation?",
                                    "Warning", true))
    {
        ThreadPool::submit_task([] {
            const auto result = g_main_ctx.core_ctx->vr_close_rom(true);
            CoreUtils::show_error_dialog_for_result(result);
        });
    }
    g_vis_since_input_poll_warning_dismissed = true;
}

void on_config_loaded()
{
    RomBrowser::build();

    WinDarkMode::Theme theme = WinDarkMode::Theme::System;
    if (g_config.theme == Config::Theme::Light)
        theme = WinDarkMode::Theme::Light;
    else if (g_config.theme == Config::Theme::Dark)
        theme = WinDarkMode::Theme::Dark;

    if (g_main_ctx.wine)
    {
        g_view_logger->info("Falling back to light theme for Wine compatibility");
        theme = WinDarkMode::Theme::Light;
    }

    WinDarkMode::set(theme);
}

void on_seek_completed()
{
    LuaRealmManager::instance().call_seek_completed();
}

void on_warp_modify_status_changed(bool value)
{
    LuaRealmManager::instance().call_warp_modify_status_changed(value);
}

WindowInfo get_window_info()
{
    WindowInfo info;

    RECT client_rect = {};
    GetClientRect(g_main_ctx.hwnd, &client_rect);

    // full client dimensions including statusbar
    info.width = client_rect.right - client_rect.left;
    info.height = client_rect.bottom - client_rect.top;

    RECT statusbar_rect = {0};
    if (Statusbar::hwnd()) GetClientRect(Statusbar::hwnd(), &statusbar_rect);
    info.statusbar_height = statusbar_rect.bottom - statusbar_rect.top;

    // subtract size of toolbar and statusbar from buffer dimensions
    // if video plugin knows about this, whole game screen should be captured. Most of the plugins do.
    info.height -= info.statusbar_height;
    return info;
}

#pragma endregion

bool is_on_gui_thread()
{
    return GetCurrentThreadId() == g_ui_thread_id;
}

void open_console()
{
    AllocConsole();
    FILE *f = 0;
    freopen_s(&f, "CONIN$", "r", stdin);
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}

static LuaKeyEventArgs get_base_key_event_args()
{
    LuaKeyEventArgs args;
    args.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    args.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    args.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    args.meta = (GetKeyState(VK_LWIN) & 0x8000) != 0 || (GetKeyState(VK_RWIN) & 0x8000) != 0;
    return args;
}

static void CALLBACK sdl_timer_proc(HWND, UINT, UINT_PTR, DWORD)
{
    if (!g_sdl_initialized) return;

    SDL_Event e{};
    while (SDL_PollEvent(&e));
}

static void handle_mouse_events(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg)
    {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        POINT cursor_pos{};
        GetCursorPos(&cursor_pos);
        ScreenToClient(hwnd, &cursor_pos);

        LuaMouseEventArgs args{};
        args.x = cursor_pos.x;
        args.y = cursor_pos.y;
        if (msg == WM_MOUSEHWHEEL)
            args.x_wheel = std::make_optional(static_cast<int32_t>(GET_WHEEL_DELTA_WPARAM(wparam)));
        if (msg == WM_MOUSEWHEEL)
            args.y_wheel = std::make_optional(static_cast<int32_t>(GET_WHEEL_DELTA_WPARAM(wparam)));
        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK) args.button = 0;
        if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_RBUTTONDBLCLK) args.button = 1;
        if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP || msg == WM_MBUTTONDBLCLK) args.button = 2;
        if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN) args.pressed = true;
        if (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP) args.pressed = false;
        if (msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDBLCLK || msg == WM_MBUTTONDBLCLK)
        {
            args.double_click = true;
            const auto button = *args.button;
            const auto timer_id = triple_click_timer_base + button;
            KillTimer(hwnd, timer_id);
            awaiting_triple_click[hwnd][button] =
                SetTimer(hwnd, timer_id, GetDoubleClickTime(), clear_triple_click_timer) != 0;
        }
        else if (args.pressed.value_or(false) && args.button && awaiting_triple_click[hwnd][*args.button])
        {
            const auto button = *args.button;
            KillTimer(hwnd, triple_click_timer_base + button);
            awaiting_triple_click[hwnd][button] = false;
            args.triple_click = true;
        }
        args.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        args.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        args.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        args.meta = (GetKeyState(VK_LWIN) & 0x8000) != 0 || (GetKeyState(VK_RWIN) & 0x8000) != 0;

        LuaRealmManager::instance().call_atmouse(args, hwnd);
        break;
    }
    }
}

static HWND ime_composition_window{};
static std::unordered_map<HWND, wchar_t> pending_high_surrogates;

static void dispatch_lua_text(HWND hwnd, std::wstring_view text, bool repeat = false)
{
    auto utf8 = IOUtils::to_utf8_string(text);
    if (utf8.empty()) return;

    auto args = get_base_key_event_args();
    args.text = std::move(utf8);
    args.repeat = repeat;
    LuaRealmManager::instance().call_atkey(args, hwnd);
}

static std::optional<std::wstring> get_ime_result(HWND hwnd)
{
    const auto context = ImmGetContext(hwnd);
    if (!context) return std::nullopt;

    const auto bytes = ImmGetCompositionStringW(context, GCS_RESULTSTR, nullptr, 0);
    std::wstring result;
    LONG read = bytes;
    if (bytes > 0 && bytes % sizeof(wchar_t) == 0)
    {
        result.resize(bytes / sizeof(wchar_t));
        read = ImmGetCompositionStringW(context, GCS_RESULTSTR, result.data(), bytes);
    }
    ImmReleaseContext(hwnd, context);

    if (bytes < 0 || bytes % sizeof(wchar_t) != 0 || read != bytes) return std::nullopt;
    return result;
}

bool handle_lua_text_input(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg)
    {
    case WM_IME_STARTCOMPOSITION:
        ime_composition_window = hwnd;
        pending_high_surrogates.erase(hwnd);
        break;
    case WM_IME_ENDCOMPOSITION:
    case WM_KILLFOCUS:
    case WM_NCDESTROY:
        if (ime_composition_window == hwnd) ime_composition_window = nullptr;
        pending_high_surrogates.erase(hwnd);
        break;
    case WM_IME_COMPOSITION:
        if (lparam & GCS_RESULTSTR)
        {
            const auto result = get_ime_result(hwnd);
            if (!result) break;

            dispatch_lua_text(hwnd, *result);

            constexpr LPARAM result_flags = GCS_RESULTSTR | GCS_RESULTCLAUSE | GCS_RESULTREADSTR | GCS_RESULTREADCLAUSE;
            if (const auto composition_flags = lparam & ~result_flags; composition_flags != 0)
                DefWindowProcW(hwnd, msg, wparam, composition_flags);
            return true;
        }
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        return wparam == VK_PROCESSKEY || ime_composition_window == hwnd;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        return wparam == VK_PROCESSKEY;
    case WM_CHAR: {
        const auto unit = static_cast<wchar_t>(wparam);
        if (IS_HIGH_SURROGATE(unit))
        {
            pending_high_surrogates[hwnd] = unit;
            return true;
        }

        const auto lead = pending_high_surrogates.extract(hwnd);
        const bool repeat = (HIWORD(lparam) & KF_REPEAT) == KF_REPEAT;
        if (IS_LOW_SURROGATE(unit))
        {
            if (!lead.empty())
            {
                const wchar_t pair[] = {lead.mapped(), unit};
                dispatch_lua_text(hwnd, std::wstring_view(pair, 2), repeat);
            }
        }
        else if (!std::iswcntrl(unit))
        {
            dispatch_lua_text(hwnd, std::wstring_view(&unit, 1), repeat);
        }
        return true;
    }
    default:
        break;
    }
    return false;
}

void handle_lua_window_events(HWND hwnd, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (Message == WM_NCDESTROY)
    {
        awaiting_triple_click.erase(hwnd);
        return;
    }
    switch (Message)
    {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        const bool repeat = (HIWORD(lParam) & KF_REPEAT) == KF_REPEAT;

        LuaKeyEventArgs args = get_base_key_event_args();
        args.keycode = wParam;
        if (const auto keycode = HotkeyUtils::message_to_keycode(wParam, lParam); keycode.has_value())
            args.keycode2 = keycode;
        args.pressed = true;
        args.repeat = repeat;

        LuaRealmManager::instance().call_atkey(args, hwnd);
        break;
    }
    case WM_SYSKEYUP:
    case WM_KEYUP: {
        LuaKeyEventArgs args = get_base_key_event_args();
        args.keycode = wParam;
        if (const auto keycode = HotkeyUtils::message_to_keycode(wParam, lParam); keycode.has_value())
            args.keycode2 = keycode;
        args.pressed = false;
        args.repeat = false;

        LuaRealmManager::instance().call_atkey(args, hwnd);
        break;
    }
    default:
        handle_mouse_events(hwnd, Message, wParam, lParam);
        break;
    }
}

namespace
{
enum class DroppedFileType
{
    Unsupported,
    Rom,
    Movie,
    Savestate,
    Lua,
    Cheats,
};

DroppedFileType dropped_file_type(const std::filesystem::path &path)
{
    const auto extension = MiscHelpers::to_lower(IOUtils::to_utf8_string(path.extension().wstring()));
    if (extension == ".n64" || extension == ".z64" || extension == ".v64" || extension == ".rom")
        return DroppedFileType::Rom;
    if (extension == ".m64") return DroppedFileType::Movie;
    if (extension == ".st" || extension == ".savestate" || SavestateSlots::slot_from_extension(extension))
        return DroppedFileType::Savestate;
    if (extension == ".lua") return DroppedFileType::Lua;
    if (extension == ".cht") return DroppedFileType::Cheats;
    return DroppedFileType::Unsupported;
}

void load_dropped_file(const std::filesystem::path &path)
{
    switch (dropped_file_type(path))
    {
    case DroppedFileType::Rom:
        AppActions::load_rom_from_path(path);
        break;
    case DroppedFileType::Movie:
        AppActions::set_movie_readonly(true);
        ThreadPool::submit_task([path] {
            auto result = g_main_ctx.core_ctx->vcr_start_playback(path);
            CoreUtils::show_error_dialog_for_result(result);
        });
        break;
    case DroppedFileType::Savestate:
        if (!g_main_ctx.core_ctx->vr_get_launched()) break;
        g_main_ctx.core_ctx->vr_wait_increment();
        ThreadPool::submit_task([path] {
            g_main_ctx.core_ctx->vr_wait_decrement();
            g_main_ctx.core_ctx->st_do_file(path, CoreSTJob::Load, nullptr, false);
        });
        break;
    case DroppedFileType::Lua:
        LuaDialog::start_and_add_if_needed(path);
        break;
    case DroppedFileType::Cheats:
        Cheats::import_file(path);
        break;
    case DroppedFileType::Unsupported:
        break;
    }
}
} // namespace

LRESULT CALLBACK WndProc(HWND hwnd, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (handle_lua_text_input(hwnd, Message, wParam, lParam)) return 0;

    switch (Message)
    {
    case WM_KEYDOWN:
        handle_lua_window_events(hwnd, Message, wParam, lParam);
        PluginUtil::key_down(wParam, lParam);
        break;
    case WM_SYSKEYDOWN:
        handle_lua_window_events(hwnd, Message, wParam, lParam);
        PluginUtil::key_down(wParam, lParam);
        return DefWindowProcW(hwnd, Message, wParam, lParam);
    case WM_KEYUP:
        handle_lua_window_events(hwnd, Message, wParam, lParam);
        PluginUtil::key_up(wParam, lParam);
        break;
    case WM_SYSKEYUP:
        handle_lua_window_events(hwnd, Message, wParam, lParam);
        PluginUtil::key_up(wParam, lParam);
        return DefWindowProcW(hwnd, Message, wParam, lParam);
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
        handle_mouse_events(hwnd, Message, wParam, lParam);
        break;
    case WM_MOUSEWHEEL:
        g_main_ctx.last_wheel_delta = GET_WHEEL_DELTA_WPARAM(wParam);
        handle_mouse_events(hwnd, Message, wParam, lParam);

        // https://github.com/mupen64/mupen64-rr-lua/issues/190
        LuaRealmManager::instance().call_window_message(hwnd, Message, wParam, lParam);
        break;
    case WM_MOUSEHWHEEL:
        handle_mouse_events(hwnd, Message, wParam, lParam);
        break;
    case WM_NOTIFY: {
        if (wParam == IDC_ROMLIST)
        {
            return RomBrowser::notify(lParam);
        }
        return 0;
    }
    case WM_MOVE: {
        g_refresh_rate_invalidated = true;
        PluginUtil::move_screen(wParam, lParam);

        if (IsIconic(g_main_ctx.hwnd))
        {
            // GetWindowRect values are nonsense when minimized
            break;
        }

        RECT rect = {0};
        GetWindowRect(g_main_ctx.hwnd, &rect);
        g_config.window_x = rect.left;
        g_config.window_y = rect.top;

        Messenger::broadcast<Messenger::Message::MainWindowMoved>();
        Toasts::relayout();
        DropTarget::relayout(hwnd);

        break;
    }
    case WM_SIZE: {
        g_refresh_rate_invalidated = true;
        SendMessage(Statusbar::hwnd(), WM_SIZE, 0, 0);
        Toasts::relayout();
        DropTarget::relayout(hwnd);
        RECT rect{};
        GetClientRect(g_main_ctx.hwnd, &rect);
        Messenger::broadcast<Messenger::Message::SizeChanged>(
            std::make_pair(rect.right - rect.left, rect.bottom - rect.top));

        if (g_main_ctx.core_ctx->vr_get_launched())
        {
            // We don't need to remember the dimensions set by gfx plugin
            break;
        }

        if (IsIconic(g_main_ctx.hwnd))
        {
            // GetWindowRect values are nonsense when minimized
            break;
        }

        // Window creation expects the size with nc area, so it's easiest to just use the window rect here
        GetWindowRect(hwnd, &rect);
        g_config.window_width = rect.right - rect.left;
        g_config.window_height = rect.bottom - rect.top;

        break;
    }
    case WM_DISPLAYCHANGE:
        g_refresh_rate_invalidated = true;
        return DefWindowProcW(hwnd, Message, wParam, lParam);
    case WM_FOCUS_MAIN_WINDOW:
        SetFocus(g_main_ctx.hwnd);
        break;
    case Dispatcher::message_id:
        g_main_ctx.dispatcher->execute(lParam);
        return 0;
    case WM_NCCREATE:
        g_main_ctx.hwnd = hwnd;
        g_main_hwnd = hwnd;
        return DefWindowProcW(hwnd, Message, wParam, lParam);
    case WM_CREATE:
        g_ui_thread_id = GetCurrentThreadId();
        g_main_ctx.dispatcher = std::make_shared<Dispatcher>(hwnd);

        JoystickControl::register_class(g_main_ctx.hinst, JOYSTICK_CLASS);
        ActionMenu::init();

        ActionMenu::add_managed_menu(hwnd, std::nullopt, PianoRoll::BASE + ".*");
        AppActions::add();
        HotkeyTracker::attach(hwnd);

        MGECompositor::create(hwnd);
        PianoRoll::init();
        LuaThread::start();
        LuaDialog::init();
        LuaRendererManager::instance().init();
        SetTimer(hwnd, sdl_timer_id, 1000 / 60, sdl_timer_proc);
        return 0;
    case WM_DESTROY:
        g_config.silenced_notifications.clear();
        KillTimer(hwnd, sdl_timer_id);
        PostQuitMessage(0);
        return 0;
    case WM_PREDESTROY: {
        LuaRendererManager::instance().stop();
        LuaThread::stop_async(
            [] {
                const auto realms = LuaRealmManager::instance().realms();
                for (const auto &realm : realms)
                {
                    if (realm->main_window && !realm->main_window->close()) realm->stop();
                }
                for (const auto &realm : realms) realm->stop();
            },
            [] { g_render_thread.request_stop(); });
        return 0;
    }
    case render_stopped_message:
        DestroyWindow(hwnd);
        return 0;
    case WM_CLOSE:
        if (g_main_ctx.exiting || !confirm_user_exit()) return 0;

        g_main_ctx.exiting = true;
        AppConfig::save();

        ThreadPool::submit_task([=] {
            g_main_ctx.core_ctx->vr_close_rom(true);

            PostMessage(hwnd, WM_PREDESTROY, 0, 0);
        });
        break;
    case WM_WINDOWPOSCHANGING: // allow gfx plugin to set arbitrary size
        return 0;
    case WM_GETMINMAXINFO: {
        LPMINMAXINFO lpMMI = (LPMINMAXINFO)lParam;
        lpMMI->ptMinTrackSize.x = 100;
        lpMMI->ptMinTrackSize.y = 100;
        // this might break small res with gfx plugin!!!
    }
    break;
    case WM_ENTERMENULOOP:
        g_main_ctx.in_menu_loop = true;
        g_main_ctx.paused_before_menu = g_main_ctx.core_ctx->vr_get_paused();
        g_main_ctx.core_ctx->vr_pause_emu();
        break;
    case WM_EXITMENULOOP:
        // This message is sent when we escape the blocking menu loop, including situations where the clicked menu
        // spawns a dialog. In those situations, we would unpause the game here (since this message is sent first), and
        // then pause it again in the menu item message handler. It's almost guaranteed that a game frame will pass
        // between those messages, so we need to wait a bit on another thread before unpausing.
        std::thread([] {
            Sleep(60);
            g_main_ctx.in_menu_loop = false;
            if (g_main_ctx.paused_before_menu)
            {
                g_main_ctx.core_ctx->vr_pause_emu();
            }
            else
            {
                g_main_ctx.core_ctx->vr_resume_emu();
            }
        }).detach();
        break;
    case WM_ACTIVATE:
        UpdateWindow(hwnd);

        if (g_config.is_unfocused_pause_enabled)
        {
            switch (LOWORD(wParam))
            {
            case WA_ACTIVE:
            case WA_CLICKACTIVE:
                if (!g_paused_before_focus)
                {
                    g_main_ctx.core_ctx->vr_resume_emu();
                }
                break;
            case WA_INACTIVE:
                g_paused_before_focus = g_main_ctx.core_ctx->vr_get_paused();
                g_main_ctx.core_ctx->vr_pause_emu();
                break;
            default:
                break;
            }
        }

        return DefWindowProcW(hwnd, Message, wParam, lParam);
    default:
        return DefWindowProcW(hwnd, Message, wParam, lParam);
    }

    return 0;
}

UINT Main::screen_refresh_rate()
{
    static std::mutex mutex;
    static UINT refresh_rate = default_refresh_rate;
    const std::lock_guard lock(mutex);
    if (!g_refresh_rate_invalidated.exchange(false)) return refresh_rate;

    const HMONITOR monitor = MonitorFromWindow(g_main_ctx.hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEX monitor_info{};
    monitor_info.cbSize = sizeof(monitor_info);
    DEVMODE display_mode{};
    display_mode.dmSize = sizeof(display_mode);

    refresh_rate = default_refresh_rate;
    if (monitor && GetMonitorInfo(monitor, &monitor_info) &&
        EnumDisplaySettings(monitor_info.szDevice, ENUM_CURRENT_SETTINGS, &display_mode) &&
        display_mode.dmDisplayFrequency > 1)
        refresh_rate = display_mode.dmDisplayFrequency;

    return refresh_rate;
}

static void render_thread_proc(const std::stop_token &stop)
{
    using clock = std::chrono::steady_clock;

    auto next = clock::now();
    while (!stop.stop_requested())
    {
        PluginUtil::refresh_screen();
        const auto layers = LuaRendererManager::instance().schedule(next);
        MGECompositor::present(layers);

        const auto refresh_rate = Main::screen_refresh_rate();
        next += std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / refresh_rate));
        next = std::max(next, clock::now());
        std::this_thread::sleep_until(next);
    }

    MGECompositor::release_render_resources();
    PostMessage(g_main_ctx.hwnd, render_stopped_message, 0, 0);
}

static CoreResult init_core()
{
    g_main_ctx.core.cfg = &g_config.core;
    // g_main_ctx.core.io_service = &g_main_ctx.io_service;
    g_main_ctx.core.callbacks = {};
    g_main_ctx.core.callbacks.vi = [](const auto &...) {
        PluginUtil::update_screen();
        LuaRealmManager::instance().call_interval();
        LuaRealmManager::instance().call_vi();
        if (CaptureManager::is_capturing()) CaptureManager::vi();
    };
    g_main_ctx.core.callbacks.input = [](CoreButtons *input, int index) {
        LuaRealmManager::instance().call_input(input, index);
        if (CaptureManager::is_capturing()) CaptureManager::input();
    };
    g_main_ctx.core.callbacks.interval = [] { LuaRealmManager::instance().call_interval(); };
    g_main_ctx.core.callbacks.new_audio_available = CaptureManager::new_audio_available;
    g_main_ctx.core.callbacks.play_movie = [] { LuaRealmManager::instance().call_play_movie(); };
    g_main_ctx.core.callbacks.stop_movie = [] {
        LuaRealmManager::instance().call_stop_movie();
        if (g_config.stop_capture_at_movie_end && CaptureManager::is_capturing()) CaptureManager::stop_capture();
    };
    g_main_ctx.core.callbacks.loop_movie = [] {
        if (g_config.stop_capture_at_movie_end && CaptureManager::is_capturing()) CaptureManager::stop_capture();
    };
    g_main_ctx.core.callbacks.save_state = [] { LuaRealmManager::instance().call_save_state(); };
    g_main_ctx.core.callbacks.load_state = [] {
        CaptureManager::discard_pending_audio();
        LuaRealmManager::instance().call_load_state();
    };
    g_main_ctx.core.callbacks.reset = [] { LuaRealmManager::instance().call_reset(); };
    g_main_ctx.core.callbacks.seek_completed = [] {
        Messenger::broadcast<Messenger::Message::SeekCompleted>();
        LuaRealmManager::instance().call_seek_completed();
    };
    g_main_ctx.core.callbacks.frame_advance_completed = [] {
        if (PluginUtil::video_reads_on_demand()) PluginUtil::update_screen();
    };
    g_main_ctx.core.callbacks.core_executing_changed = [](bool value) {
        Messenger::broadcast<Messenger::Message::CoreExecutingChanged>(value);
    };
    g_main_ctx.core.callbacks.emu_paused_changed = [](bool value) {
        Messenger::broadcast<Messenger::Message::EmuPausedChanged>(value);
    };
    g_main_ctx.core.callbacks.emu_launched_changed = [](bool value) {
        Messenger::broadcast<Messenger::Message::EmuLaunchedChanged>(value);
    };
    g_main_ctx.core.callbacks.emu_starting_changed = [](bool value) {
        Messenger::broadcast<Messenger::Message::EmuStartingChanged>(value);
    };
    g_main_ctx.core.callbacks.emu_starting = [] { PluginUtil::start_plugins(); };
    g_main_ctx.core.callbacks.emu_stopped = [] { PluginUtil::stop_plugins(); };
    g_main_ctx.core.callbacks.emu_stopping = []() { Messenger::broadcast<Messenger::Message::EmuStopping>(); };
    g_main_ctx.core.callbacks.reset_completed = []() { Messenger::broadcast<Messenger::Message::ResetCompleted>(); };
    g_main_ctx.core.callbacks.speed_modifier_changed = [](int32_t value) {
        Messenger::broadcast<Messenger::Message::SpeedModifierChanged>(value);
    };
    g_main_ctx.core.callbacks.warp_modify_status_changed = [](bool value) {
        Messenger::broadcast<Messenger::Message::WarpModifyStatusChanged>(value);
    };
    g_main_ctx.core.callbacks.current_sample_changed = [](int32_t value) {
        Messenger::broadcast<Messenger::Message::CurrentSampleChanged>(value);
    };
    g_main_ctx.core.callbacks.task_changed = [](CoreVCRTask value) {
        Messenger::broadcast<Messenger::Message::TaskChanged>(value);
    };
    g_main_ctx.core.callbacks.rerecords_changed = [](uint64_t value) {
        Messenger::broadcast<Messenger::Message::RerecordsChanged>(value);
    };
    g_main_ctx.core.callbacks.unfreeze_completed = []() {
        Messenger::broadcast<Messenger::Message::UnfreezeCompleted>();
    };
    g_main_ctx.core.callbacks.seek_savestate_changed = [](size_t value) {
        Messenger::broadcast<Messenger::Message::SeekSavestateChanged>(value);
    };
    g_main_ctx.core.callbacks.readonly_changed = [](bool value) {
        Messenger::broadcast<Messenger::Message::ReadonlyChanged>(value);
    };
    g_main_ctx.core.callbacks.dacrate_changed = [](CoreSystemType value) {
        Messenger::broadcast<Messenger::Message::DacrateChanged>(value);
    };

    g_main_ctx.core.callbacks.lag_limit_exceeded = []() {
        Messenger::broadcast<Messenger::Message::LagLimitExceeded>();
    };
    g_main_ctx.core.callbacks.seek_status_changed = []() {
        Messenger::broadcast<Messenger::Message::SeekStatusChanged>();
    };
    g_main_ctx.core.log_trace = [](std::string_view str) { g_core_logger->trace(str); };
    g_main_ctx.core.log_info = [](std::string_view str) { g_core_logger->info(str); };
    g_main_ctx.core.log_warn = [](std::string_view str) { g_core_logger->warn(str); };
    g_main_ctx.core.log_error = [](std::string_view str) { g_core_logger->error(str); };
    g_main_ctx.core.load_plugins = PluginUtil::load_plugins;
    g_main_ctx.core.initiate_plugins = PluginUtil::initiate_plugins;
    g_main_ctx.core.submit_task = [](const auto cb) { ThreadPool::submit_task(cb); };
    g_main_ctx.core.get_saves_directory = AppConfig::save_directory;
    g_main_ctx.core.get_backups_directory = AppConfig::backup_directory;
    g_main_ctx.core.get_summercart_path = get_summercart_path;
    g_main_ctx.core.show_multiple_choice_dialog = [](std::string_view id, const std::vector<std::string> &choices,
                                                      const char *str, const char *title, CoreMessageTone type) {
        return DialogService::show_multiple_choice_dialog(
            id, choices, str, title ? std::make_optional(title) : std::nullopt, type);
    };
    g_main_ctx.core.show_ask_dialog = [](std::string_view id, const char *str, const char *title, bool warning) {
        return DialogService::show_ask_dialog(id, str, title ? std::make_optional(title) : std::nullopt, warning);
    };
    g_main_ctx.core.show_dialog = [](const char *str, const char *title, CoreMessageTone type) {
        DialogService::show_dialog(str, title ? std::make_optional(title) : std::nullopt, type);
    };
    g_main_ctx.core.show_notification = [](std::string_view id, const char *str, const char *title,
                                            CoreMessageTone tone) {
        DialogService::show_notification(id, str, title ? std::make_optional(title) : std::nullopt, tone);
    };
    g_main_ctx.core.copy_video = MGECompositor::copy_video;
    g_main_ctx.core.find_available_rom = RomBrowser::find_available_rom;
    g_main_ctx.core.mge_available = PluginUtil::mge_available;
    g_main_ctx.core.load_screen = MGECompositor::load_screen;
    g_main_ctx.core.st_pre_callback = st_callback_wrapper;
    g_main_ctx.core.get_plugin_names = PluginUtil::get_plugin_names;

    const auto result = core_create(&g_main_ctx.core, &g_main_ctx.core_ctx);

    PluginUtil::init();

    return result;
}

void set_cwd()
{
    if (!g_config.keep_default_working_directory)
    {
        SetCurrentDirectory(IOUtils::exe_path().parent_path().string().c_str());
    }

    char cwd[MAX_PATH] = {0};
    GetCurrentDirectory(sizeof(cwd), cwd);
    g_view_logger->info("cwd: {}", cwd);
}

/**
 * \brief Calls IsDialogMessage for problematic modeless child dialogs with no message loops of their own.
 */
static bool is_dialog_message(MSG *msg)
{
    std::vector<HWND> hwnds = {
        LuaDialog::hwnd(),
        CommandPalette::hwnd(),
        ParameterPalette::hwnd(),
        Seeker::hwnd(),
        PianoRoll::hwnd(),
    };
    const auto plugin_hwnds = PluginUtil::get_all_plugin_windows();
    hwnds.insert(hwnds.end(), plugin_hwnds.begin(), plugin_hwnds.end());

    for (const auto &hwnd : hwnds)
    {
        if (IsWindow(hwnd) && IsDialogMessageW(hwnd, msg))
        {
            return true;
        }
    }

    return false;
}

/**
 * \brief Enables common mitigations.
 */
static void enable_mitigations()
{
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY ext = {0};
    ext.DisableExtensionPoints = 1;
    need(SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy, &ext, sizeof(ext)),
        "Couldn't set process mitigation policy.");

    BOOL bool_false = FALSE;
    SetUserObjectInformation(GetCurrentProcess(), UOI_TIMERPROC_EXCEPTION_SUPPRESSION, &bool_false, sizeof(BOOL));
}

/**
 * \brief Calls `SetErrorMode` to disable miscellaneous error popups.
 */
static void set_error_mode()
{
    const UINT prev_mode = GetErrorMode();
    SetErrorMode(prev_mode | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
}

static bool is_running_under_wine()
{
    HMODULE ntdll = GetModuleHandle("ntdll.dll");
    if (!ntdll) return false;

    return GetProcAddress(ntdll, "wine_get_version") != nullptr;
}

static void prompt_for_movie_association()
{
    if (g_config.silent_mode || g_main_ctx.wine) return;
    if (g_config.dont_ask_again_dialog_choices.contains(DialogService::movie_association_id)) return;

    std::wstring exe_path(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, exe_path.data(), static_cast<DWORD>(exe_path.size()));
    if (size == 0 || size == exe_path.size()) return;
    exe_path.resize(size);

    constexpr FileAssociationRegistration movie_association = {
        .extension = L".m64",
        .prog_id = L"Mupen64RR.Movie",
        .file_type_name = L"Mupen64 Movie",
        .app_name = L"Mupen64",
        .app_description = L"Advanced N64 TASing emulator",
        .capabilities_key = L"Software\\Mupen64RR\\Capabilities",
    };

    if (is_default_file_handler(movie_association.extension, exe_path)) return;
    if (!DialogService::show_ask_dialog(DialogService::movie_association_id,
            "Make Mupen64 the default app for .m64 movie files?\n\n"
            "Choose Mupen64 for .m64 in Windows Default Apps.",
            "Mupen64 Movie Files"))
    {
        return;
    }

    if (!register_file_association(movie_association, exe_path, *g_view_logger))
    {
        DialogService::show_dialog(
            "Could not register Mupen64 for .m64 files.", "Mupen64 Movie Files", CoreMessageTone::Error);
        return;
    }

    if (!open_default_apps_settings(g_main_ctx.hwnd, movie_association.app_name))
    {
        DialogService::show_dialog(
            "Could not open Windows Default Apps. Open it from Windows Settings and choose Mupen64 for .m64.",
            "Mupen64 Movie Files", CoreMessageTone::Error);
    }
}

std::unordered_map<std::string, size_t> get_silent_mode_dialog_choices()
{
    return {
        {VIEW_DLG_MOVIE_OVERWRITE_WARNING, 0},
        {VIEW_DLG_RESET_SETTINGS, 0},
        {VIEW_DLG_RESET_PLUGIN_SETTINGS, 0},
        {VIEW_DLG_LAG_EXCEEDED, 0},
        {VIEW_DLG_CLOSE_ROM_WARNING, 0},
        {VIEW_DLG_HOTKEY_CONFLICT, 0},
        {VIEW_DLG_UPDATE_DIALOG, 3},
        {VIEW_DLG_PLUGIN_LOAD_ERROR, 0},
        {VIEW_DLG_RAMSTART, 0},
        {VIEW_DLG_ABOUT, 1},
    };
}

std::optional<Hotkey> app_json_to_hotkey(const nlohmann::basic_json<> &hotkey_json)
{
    if (!hotkey_json.contains("key")) return std::nullopt;

    const auto key = hotkey_json["key"];
    const auto trigger = HotkeyUtils::vk_to_trigger(key);
    if (!trigger) return std::nullopt;

    Hotkey hotkey;
    hotkey.trigger = *trigger;
    return hotkey;
}

void Main::init_sdl()
{
    if (!g_sdl_initialized)
    {
        g_main_ctx.dispatcher->invoke([] {
            SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
            SDL_SetHint(SDL_HINT_WINDOWS_ENABLE_MESSAGELOOP, "0");
            need(
                SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK), "Failed to init SDL");
        });
        g_sdl_initialized = true;
    }
}

void Main::request_size(uint32_t width, uint32_t height)
{
    const auto statusbar_hwnd = Statusbar::hwnd();

    RECT statusbar_rc{};
    if (IsWindow(statusbar_hwnd)) GetClientRect(statusbar_hwnd, &statusbar_rc);

    RECT wnd_rc{};
    GetClientRect(g_main_ctx.hwnd, &wnd_rc);
    wnd_rc.right = width;
    wnd_rc.bottom = height + statusbar_rc.bottom;

    const auto window_style = GetWindowLong(g_main_ctx.hwnd, GWL_STYLE) & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    AdjustWindowRect(&wnd_rc, window_style, GetMenu(g_main_ctx.hwnd) != NULL);
    SetWindowPos(g_main_ctx.hwnd, NULL, 0, 0, wnd_rc.right - wnd_rc.left, wnd_rc.bottom - wnd_rc.top,
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE | SWP_ASYNCWINDOWPOS);
}

int CALLBACK WinMain(const HINSTANCE hInstance, HINSTANCE, LPSTR, const int nShowCmd)
{
    enable_mitigations();
    set_error_mode();
    setlocale(LC_CTYPE, ".UTF-8");
    setlocale(LC_NUMERIC, "C"); // Lua scripts expect `.` decimal separator
    I18n::get().set_locale("en-us");

    g_main_ctx.wine = is_running_under_wine();

#ifdef _DEBUG
    open_console();
#endif

    std::filesystem::create_directories(AppConfig::logs_directory());

    Loggers::init();

    g_view_logger->info("WinMain");
    g_view_logger->info(get_mupen_name());

    g_main_ctx.hinst = hInstance;
    set_cwd();

    AppConfig::init();
    AppConfig::load();

    std::filesystem::create_directories(AppConfig::rom_directory());
    std::filesystem::create_directories(AppConfig::save_directory());
    std::filesystem::create_directories(AppConfig::screenshot_directory());
    std::filesystem::create_directories(AppConfig::plugin_directory());
    std::filesystem::create_directories(AppConfig::backup_directory());

    const auto init_result = init_core();
    if (init_result != CoreResult::Res_Ok)
    {
        CoreUtils::show_error_dialog_for_result(init_result);
        return 1;
    }

    Gdiplus::GdiplusStartupInput startup_input;
    GdiplusStartup(&gdi_plus_token, &startup_input, NULL);

    const auto hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    need(SUCCEEDED(hr), "Failed to initialize COM.");
    need(SUCCEEDED(OleInitialize(nullptr)), "Failed to initialize OLE drag and drop.");

    WinDarkMode::init();

    CrashManager::init();
    MGECompositor::init();
    CaptureManager::init();
    CLI::init();
    Seeker::init();
    AppActions::init();

    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIcon(g_main_ctx.hinst, MAKEINTRESOURCE(IDI_M64ICONBIG));
    wc.hIconSm = LoadIcon(g_main_ctx.hinst, MAKEINTRESOURCE(IDI_M64ICONSMALL));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = wnd_class;
    wc.lpfnWndProc = WndProc;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&wc);

    g_view_logger->info("[View] Restoring window @ ({}|{}) {}x{}...", g_config.window_x, g_config.window_y,
        g_config.window_width, g_config.window_height);

    CreateWindowExW(0, wnd_class, IOUtils::to_wide_string(get_titlebar_text()).c_str(), WS_OVERLAPPEDWINDOW,
        g_config.window_x, g_config.window_y, g_config.window_width, g_config.window_height, NULL, NULL,
        g_main_ctx.hinst, NULL);
    need(DropTarget::attach(g_main_ctx.hwnd,
             {.title = L"Drop one file at a time to open it.",
                 .caption = L"ROMs (.n64, .z64, .v64, .rom)\n"
                            L"Movies (.m64, read-only playback)\n"
                            L"Savestates (.st, .savestate, .st0-.st99), requires running emulator.\n"
                            L"Lua scripts (.lua)\n"
                            L"Cheats (.cht)\n\n",
                 .filter = L"*.n64;*.z64;*.v64;*.rom;*.m64;*.st;*.savestate;*.st?;*.st??;*.lua;*.cht",
                 .on_drop = load_dropped_file,
                 .can_drop =
                     [](const std::filesystem::path &path) {
                         const auto type = dropped_file_type(path);
                         return type != DroppedFileType::Unsupported &&
                                (type != DroppedFileType::Savestate || g_main_ctx.core_ctx->vr_get_launched());
                     }}),
        "Failed to initialize the file drop target.");
    ShowWindow(g_main_ctx.hwnd, nShowCmd);

    Messenger::subscribe<Messenger::Message::EmuLaunchedChanged>(on_emu_launched_changed);
    Messenger::subscribe<Messenger::Message::EmuStopping>(on_emu_stopping);
    Messenger::subscribe<Messenger::Message::CapturingChanged>(on_capturing_changed);
    Messenger::subscribe<Messenger::Message::TaskChanged>(on_task_changed);
    Messenger::subscribe<Messenger::Message::ScriptStarted>(on_script_started);
    Messenger::subscribe<Messenger::Message::LagLimitExceeded>(on_vis_since_input_poll_exceeded);
    Messenger::subscribe<Messenger::Message::ConfigLoaded>(on_config_loaded);
    Messenger::subscribe<Messenger::Message::SeekCompleted>(on_seek_completed);
    Messenger::subscribe<Messenger::Message::WarpModifyStatusChanged>(on_warp_modify_status_changed);
    Messenger::subscribe<Messenger::Message::FastForwardNeedsUpdate>([] { AppActions::update_core_fast_forward(); });
    Messenger::subscribe<Messenger::Message::SeekStatusChanged>([] { AppActions::update_core_fast_forward(); });

    Statusbar::create();
    RomBrowser::create();
    AppActions::update_core_fast_forward();

    Statusbar::set_visible(g_config.is_statusbar_enabled);
    Messenger::broadcast<Messenger::Message::MovieLoopChanged>((bool)g_config.core.is_movie_loop_enabled);
    Messenger::broadcast<Messenger::Message::ReadonlyChanged>((bool)g_config.core.vcr_readonly);
    Messenger::broadcast<Messenger::Message::EmuLaunchedChanged>(false);
    Messenger::broadcast<Messenger::Message::CoreExecutingChanged>(false);
    Messenger::broadcast<Messenger::Message::CapturingChanged>(false);
    Messenger::broadcast<Messenger::Message::AppReady>();
    Messenger::broadcast<Messenger::Message::ConfigLoaded>();

    timeBeginPeriod(1);
    g_render_thread = std::jthread(render_thread_proc);

    WinDarkMode::attach(g_main_ctx.hwnd);

    prompt_for_movie_association();

    MSG msg{};

    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        const bool ime_input =
            (ime_composition_window && msg.hwnd == ime_composition_window) || msg.wParam == VK_PROCESSKEY;
        if (HotkeyTracker::process_message(msg, ime_input)) continue;
        if (is_dialog_message(&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

quit:
    g_main_ctx.exiting = true;
    LuaDialog::close_all();

    g_render_thread.request_stop();
    g_render_thread.join();
    timeEndPeriod(1);
    Gdiplus::GdiplusShutdown(gdi_plus_token);
    OleUninitialize();
    CoUninitialize();
    if (g_sdl_initialized) SDL_Quit();

    return (int)msg.wParam;
}
