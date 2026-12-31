/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Views/OptionItem.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Common/IOUtils.hpp"
#include "Common/StrUtils.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include "WinDarkMode.h"
#include <Common.Views/ActionManager.hpp>
#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>
#include <Common.Views/Messages.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <plugin/Plugin.hpp>
#include <CaptureManager.hpp>
#include <Common.Win32/SettingsListView.hpp>
#include <components/ConfigDialog.hpp>
#include <Common.Views/Hotkey.hpp>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#define WM_PLUGIN_DISCOVERY_FINISHED (WM_USER + 22)

PluginDiscoveryResult plugin_discovery_result;
std::vector<OptionGroup> g_option_groups;
std::vector<OptionItem> g_option_items;
static std::vector<OptionGroup> g_static_option_groups;
Config g_prev_config;

std::thread g_plugin_discovery_thread;

// Whether a plugin rescan is needed. Set when modifying the plugin path.
bool g_plugin_discovery_rescan = false;

struct TabContext
{
    size_t tab_index;

    // The groups to show in this tab.
    std::vector<std::string> groups;

    HWND hwnd;
    HWND lv_hwnd;
    HWND edit_hwnd;
    size_t edit_option_item_index;
    std::unordered_map<size_t, size_t> item_index_map;
};

static constexpr auto ROM_OPEN_REASON = "The ROM needs to be closed before changing this option";

static std::optional<std::string> readonly_when_emu_running()
{
    if (g_main_ctx.core_ctx->vr_get_core_executing()) return ROM_OPEN_REASON;
    return std::nullopt;
}

static std::optional<std::string> readonly_when_vcr_active()
{
    if (g_main_ctx.core_ctx->vcr_get_task() != Core::CoreVCRTask::Idle)
        return "The movie needs to be stopped before changing this option";
    return std::nullopt;
}

static std::optional<std::string> readonly_when_capturing()
{
    if (CaptureManager::is_capturing()) return "The capture needs to be stopped before changing this option";
    return std::nullopt;
}

INT_PTR CALLBACK plugin_discovery_dlgproc(HWND hwnd, UINT msg, WPARAM w_param, LPARAM l_param)
{
    static HWND g_pldlv_hwnd;

    switch (msg)
    {
    case WM_INITDIALOG: {
        RECT rect{};
        GetClientRect(hwnd, &rect);

        g_pldlv_hwnd = CreateWindowEx(WS_EX_CLIENTEDGE, WC_LISTVIEW, NULL,
            WS_TABSTOP | WS_VISIBLE | WS_CHILD | LVS_SINGLESEL | LVS_REPORT | LVS_SHOWSELALWAYS, rect.left, rect.top,
            rect.right - rect.left, rect.bottom - rect.top, hwnd, nullptr, g_main_ctx.hinst, NULL);

        ListView_SetExtendedListViewStyle(g_pldlv_hwnd, LVS_EX_GRIDLINES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

        LVCOLUMN lv_column = {0};
        lv_column.mask = LVCF_FMT | LVCF_DEFAULTWIDTH | LVCF_TEXT | LVCF_SUBITEM;

        lv_column.pszText = const_cast<LPSTR>("Plugin");
        ListView_InsertColumn(g_pldlv_hwnd, 0, &lv_column);
        lv_column.pszText = const_cast<LPSTR>("Error");
        ListView_InsertColumn(g_pldlv_hwnd, 1, &lv_column);

        LV_ITEM lv_item = {0};
        lv_item.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        lv_item.pszText = LPSTR_TEXTCALLBACK;

        size_t i = 0;
        for (const auto &pair : plugin_discovery_result.results)
        {
            if (!pair.second.empty())
            {
                lv_item.lParam = (int)i;
                lv_item.iItem = (int)i;
                ListView_InsertItem(g_pldlv_hwnd, &lv_item);
            }

            i++;
        }

        ListView_SetColumnWidth(g_pldlv_hwnd, 0, LVSCW_AUTOSIZE_USEHEADER);
        ListView_SetColumnWidth(g_pldlv_hwnd, 1, LVSCW_AUTOSIZE_USEHEADER);

        WinDarkMode::attach(hwnd);
        return TRUE;
    }
    case WM_NOTIFY: {
        switch (((LPNMHDR)l_param)->code)
        {
        case LVN_GETDISPINFOA:
        case LVN_GETDISPINFOW: {
            auto fill = [&](auto *plvdi) {
                const auto pair = plugin_discovery_result.results[plvdi->item.lParam];
                std::string text;
                switch (plvdi->item.iSubItem)
                {
                case 0:
                    text = pair.first.filename().string();
                    break;
                case 1:
                    text = pair.second;
                    break;
                default:
                    return;
                }
                copy_listview_text(plvdi->item.pszText, plvdi->item.cchTextMax, text);
            };

            if (((LPNMHDR)l_param)->code == LVN_GETDISPINFOA)
                fill(reinterpret_cast<NMLVDISPINFOA *>(l_param));
            else
                fill(reinterpret_cast<NMLVDISPINFOW *>(l_param));
            break;
        }
        default:
            break;
        }

        break;
    }
    case WM_DESTROY:
        EndDialog(hwnd, LOWORD(w_param));
        return TRUE;
    case WM_CLOSE:
        EndDialog(hwnd, IDOK);
        break;
    default:
        return FALSE;
    }
    return TRUE;
}

void update_plugin_selection(const HWND hwnd, const int32_t id, const std::filesystem::path &path)
{
    for (int i = 0; i < SendDlgItemMessage(hwnd, id, CB_GETCOUNT, 0, 0); ++i)
    {
        if (const auto plugin = (Plugin *)SendDlgItemMessage(hwnd, id, CB_GETITEMDATA, i, 0); plugin->path() == path)
        {
            ComboBox_SetCurSel(GetDlgItem(hwnd, id), i);
            break;
        }
    }
    SendMessage(hwnd, WM_COMMAND, MAKEWPARAM(id, 0), 0);
}

Plugin *get_selected_plugin(const HWND hwnd, const int id)
{
    const int i = SendDlgItemMessage(hwnd, id, CB_GETCURSEL, 0, 0);
    const auto res = SendDlgItemMessage(hwnd, id, CB_GETITEMDATA, i, 0);
    return res == CB_ERR ? nullptr : (Plugin *)res;
}

static void start_plugin_discovery(const HWND hwnd)
{
    g_view_logger->trace("[ConfigDialog] start_plugin_discovery");
    plugin_discovery_result = PluginUtil::discover_plugins(AppConfig::plugin_directory());

    PostMessage(hwnd, WM_PLUGIN_DISCOVERY_FINISHED, 0, 0);
}

static void refresh_plugins_page(const HWND hwnd)
{
    g_view_logger->trace("[ConfigDialog] refresh_plugins_page");

    plugin_discovery_result = {};

    SetDlgItemText(hwnd, IDC_PLUGIN_WARNING, "Discovering plugins...");

    if (g_plugin_discovery_thread.joinable())
    {
        g_plugin_discovery_thread.join();
    }

    g_plugin_discovery_thread = std::thread([=] { start_plugin_discovery(hwnd); });
}

static void update_plugin_buttons_enabled_state(HWND hwnd)
{
    auto combobox_has_selection = [](HWND hwnd) {
        return ComboBox_GetItemData(hwnd, ComboBox_GetCurSel(hwnd)) && ComboBox_GetCurSel(hwnd) != CB_ERR;
    };

    const auto has_video_plugin_selection = combobox_has_selection(GetDlgItem(hwnd, IDC_COMBO_GFX));
    const auto has_audio_plugin_selection = combobox_has_selection(GetDlgItem(hwnd, IDC_COMBO_SOUND));
    const auto has_input_plugin_selection = combobox_has_selection(GetDlgItem(hwnd, IDC_COMBO_INPUT));
    const auto has_rsp_plugin_selection = combobox_has_selection(GetDlgItem(hwnd, IDC_COMBO_RSP));

    EnableWindow(GetDlgItem(hwnd, IDM_VIDEO_SETTINGS), has_video_plugin_selection);
    EnableWindow(GetDlgItem(hwnd, IDGFXTEST), has_video_plugin_selection);
    EnableWindow(GetDlgItem(hwnd, IDGFXABOUT), has_video_plugin_selection);

    EnableWindow(GetDlgItem(hwnd, IDM_AUDIO_SETTINGS), has_audio_plugin_selection);
    EnableWindow(GetDlgItem(hwnd, IDSOUNDTEST), has_audio_plugin_selection);
    EnableWindow(GetDlgItem(hwnd, IDSOUNDABOUT), has_audio_plugin_selection);

    EnableWindow(GetDlgItem(hwnd, IDM_INPUT_SETTINGS), has_input_plugin_selection);
    EnableWindow(GetDlgItem(hwnd, IDINPUTTEST), has_input_plugin_selection);
    EnableWindow(GetDlgItem(hwnd, IDINPUTABOUT), has_input_plugin_selection);

    EnableWindow(GetDlgItem(hwnd, IDM_RSP_SETTINGS), has_rsp_plugin_selection);
    EnableWindow(GetDlgItem(hwnd, IDRSPTEST), has_rsp_plugin_selection);
    EnableWindow(GetDlgItem(hwnd, IDRSPABOUT), has_rsp_plugin_selection);
}

// Compares two configs, ignoring the settings_tab field because it's changed while in the settings dialog.
static bool weak_compare(const Config &a, const Config &b)
{
    Config lhs = a;
    Config rhs = b;

    lhs.settings_tab = 0;
    rhs.settings_tab = 0;

    lhs.core.total_frames = 0;
    rhs.core.total_frames = 0;

    lhs.core.total_rerecords = 0;
    rhs.core.total_rerecords = 0;

    lhs.silenced_notifications.clear();
    rhs.silenced_notifications.clear();

    lhs.dont_ask_again_dialog_choices.clear();
    rhs.dont_ask_again_dialog_choices.clear();

    return lhs == rhs;
}

static INT_PTR CALLBACK base_pageproc(const HWND hwnd, const UINT message, const WPARAM w_param, const LPARAM l_param)
{
    if (message == WM_NOTIFY)
    {
        const auto lpnmhdr = reinterpret_cast<LPNMHDR>(l_param);
        if (lpnmhdr->code == PSN_QUERYCANCEL)
        {
            if (!weak_compare(g_config, g_prev_config))
            {
                const auto result = DialogService::show_ask_dialog(VIEW_DLG_CONFIRM_SETTINGS_DISCARD,
                    "You have unsaved changes. Are you sure you want to discard the changes?", "Settings", true, hwnd);

                if (!result)
                {
                    SetWindowLongPtr(hwnd, DWLP_MSGRESULT, 1);
                    return 1;
                }
            }
        }
    }
    return FALSE;
}

INT_PTR CALLBACK plugins_cfg(const HWND hwnd, const UINT message, const WPARAM w_param, const LPARAM l_param)
{
    const auto lpnmhdr = reinterpret_cast<LPNMHDR>(l_param);

    [[maybe_unused]] char path_buffer[_MAX_PATH];

    const auto base_result = base_pageproc(hwnd, message, w_param, l_param);
    if (base_result) return base_result;

    switch (message)
    {
    case WM_CLOSE:
        EndDialog(hwnd, IDOK);
        break;
    case WM_DESTROY:
        if (g_plugin_discovery_thread.joinable())
        {
            g_plugin_discovery_thread.join();
        }
        break;
    case WM_DRAWITEM: {
        const auto dis = reinterpret_cast<DRAWITEMSTRUCT *>(l_param);
        static constexpr std::array plugin_icon_ids = {IDB_DISPLAY, IDB_CONTROL, IDB_SOUND, IDB_RSP};
        if (dis->CtlType == ODT_STATIC && std::ranges::contains(plugin_icon_ids, static_cast<int>(dis->CtlID)))
        {
            draw_bitmap_transparent(dis->hDC, dis->rcItem, g_main_ctx.hinst, static_cast<int>(dis->CtlID),
                WinDarkMode::effective_theme() == WinDarkMode::EffectiveTheme::Dark);
            return TRUE;
        }
        return FALSE;
    }
    case WM_INITDIALOG: {
        refresh_plugins_page(hwnd);

        WinDarkMode::attach(hwnd);
        return TRUE;
    }
    case WM_PLUGIN_DISCOVERY_FINISHED: {
        std::vector<std::pair<std::filesystem::path, std::string>> broken_plugins;

        std::ranges::copy_if(plugin_discovery_result.results, std::back_inserter(broken_plugins),
            [](const auto &pair) { return !pair.second.empty(); });

        if (broken_plugins.empty())
        {
            SetDlgItemText(hwnd, IDC_PLUGIN_WARNING, "");
        }
        else
        {
            SetDlgItemText(hwnd, IDC_PLUGIN_WARNING,
                std::format("Not all discovered plugins shown. {} plugin(s) failed to load.", broken_plugins.size())
                    .c_str());
        }

        ShowWindow(GetDlgItem(hwnd, IDC_PLUGIN_DISCOVERY_INFO), !broken_plugins.empty() ? SW_SHOW : SW_HIDE);

        ComboBox_ResetContent(GetDlgItem(hwnd, IDC_COMBO_GFX));
        ComboBox_ResetContent(GetDlgItem(hwnd, IDC_COMBO_SOUND));
        ComboBox_ResetContent(GetDlgItem(hwnd, IDC_COMBO_INPUT));
        ComboBox_ResetContent(GetDlgItem(hwnd, IDC_COMBO_RSP));

        for (const auto &plugin : plugin_discovery_result.plugins)
        {
            int32_t id = 0;
            switch (plugin->type())
            {
            case Plugin::Type::Video:
                id = IDC_COMBO_GFX;
                break;
            case Plugin::Type::Audio:
                id = IDC_COMBO_SOUND;
                break;
            case Plugin::Type::Input:
                id = IDC_COMBO_INPUT;
                break;
            case Plugin::Type::RSP:
                id = IDC_COMBO_RSP;
                break;
            default:
                assert(false);
                break;
            }
            // we add the string and associate a pointer to the plugin with the item
            const int i = SendDlgItemMessage(hwnd, id, CB_GETCOUNT, 0, 0);
            SendDlgItemMessage(hwnd, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(plugin->name().c_str()));
            SendDlgItemMessage(hwnd, id, CB_SETITEMDATA, i, (LPARAM)plugin.get());
        }

        update_plugin_selection(hwnd, IDC_COMBO_GFX, g_config.selected_video_plugin);
        update_plugin_selection(hwnd, IDC_COMBO_SOUND, g_config.selected_audio_plugin);
        update_plugin_selection(hwnd, IDC_COMBO_INPUT, g_config.selected_input_plugin);
        update_plugin_selection(hwnd, IDC_COMBO_RSP, g_config.selected_rsp_plugin);

        const auto ids_to_enable = {
            IDM_VIDEO_SETTINGS,
            IDM_AUDIO_SETTINGS,
            IDM_INPUT_SETTINGS,
            IDM_RSP_SETTINGS,
            IDGFXTEST,
            IDSOUNDTEST,
            IDINPUTTEST,
            IDRSPTEST,
            IDGFXABOUT,
            IDSOUNDABOUT,
            IDINPUTABOUT,
            IDRSPABOUT,
        };

        EnableWindow(GetDlgItem(hwnd, IDC_COMBO_GFX), !g_main_ctx.core_ctx->vr_get_launched());
        EnableWindow(GetDlgItem(hwnd, IDC_COMBO_INPUT), !g_main_ctx.core_ctx->vr_get_launched());
        EnableWindow(GetDlgItem(hwnd, IDC_COMBO_SOUND), !g_main_ctx.core_ctx->vr_get_launched());
        EnableWindow(GetDlgItem(hwnd, IDC_COMBO_RSP), !g_main_ctx.core_ctx->vr_get_launched());

        for (const auto &id : ids_to_enable)
        {
            EnableWindow(GetDlgItem(hwnd, id), true);
        }

        update_plugin_buttons_enabled_state(hwnd);

        break;
    }
    case WM_COMMAND:
        switch (LOWORD(w_param))
        {
        case IDC_COMBO_GFX:
        case IDC_COMBO_SOUND:
        case IDC_COMBO_INPUT:
        case IDC_COMBO_RSP:
            update_plugin_buttons_enabled_state(hwnd);
            break;
        case IDM_VIDEO_SETTINGS:
            get_selected_plugin(hwnd, IDC_COMBO_GFX)->config(hwnd);
            break;
        case IDGFXTEST:
            get_selected_plugin(hwnd, IDC_COMBO_GFX)->test(hwnd);
            break;
        case IDGFXABOUT:
            get_selected_plugin(hwnd, IDC_COMBO_GFX)->about(hwnd);
            break;
        case IDM_INPUT_SETTINGS:
            get_selected_plugin(hwnd, IDC_COMBO_INPUT)->config(hwnd);
            break;
        case IDINPUTTEST:
            get_selected_plugin(hwnd, IDC_COMBO_INPUT)->test(hwnd);
            break;
        case IDINPUTABOUT:
            get_selected_plugin(hwnd, IDC_COMBO_INPUT)->about(hwnd);
            break;
        case IDM_AUDIO_SETTINGS:
            get_selected_plugin(hwnd, IDC_COMBO_SOUND)->config(hwnd);
            break;
        case IDSOUNDTEST:
            get_selected_plugin(hwnd, IDC_COMBO_SOUND)->test(hwnd);
            break;
        case IDSOUNDABOUT:
            get_selected_plugin(hwnd, IDC_COMBO_SOUND)->about(hwnd);
            break;
        case IDM_RSP_SETTINGS:
            get_selected_plugin(hwnd, IDC_COMBO_RSP)->config(hwnd);
            break;
        case IDRSPTEST:
            get_selected_plugin(hwnd, IDC_COMBO_RSP)->test(hwnd);
            break;
        case IDRSPABOUT:
            get_selected_plugin(hwnd, IDC_COMBO_RSP)->about(hwnd);
            break;
        case IDC_PLUGIN_DISCOVERY_INFO:
            DialogBox(g_main_ctx.hinst, MAKEINTRESOURCE(IDD_PLUGIN_DISCOVERY_RESULTS), hwnd, plugin_discovery_dlgproc);
            break;
        default:
            break;
        }
        break;
    case WM_NOTIFY:
        if (lpnmhdr->code == PSN_SETACTIVE)
        {
            g_config.settings_tab = 0;

            if (g_plugin_discovery_rescan)
            {
                refresh_plugins_page(hwnd);
                g_plugin_discovery_rescan = false;
            }
        }

        if (lpnmhdr->code == PSN_APPLY)
        {
            if (const auto plugin = get_selected_plugin(hwnd, IDC_COMBO_GFX); plugin != nullptr)
            {
                g_config.selected_video_plugin = plugin->path();
            }
            if (const auto plugin = get_selected_plugin(hwnd, IDC_COMBO_SOUND); plugin != nullptr)
            {
                g_config.selected_audio_plugin = plugin->path();
            }
            if (const auto plugin = get_selected_plugin(hwnd, IDC_COMBO_INPUT); plugin != nullptr)
            {
                g_config.selected_input_plugin = plugin->path();
            }
            if (const auto plugin = get_selected_plugin(hwnd, IDC_COMBO_RSP); plugin != nullptr)
            {
                g_config.selected_rsp_plugin = plugin->path();
            }
        }
        break;
    default:
        return FALSE;
    }
    return TRUE;
}

std::vector<OptionGroup> get_static_option_groups()
{
    size_t id = 0;

    OptionGroup folders_group = {.id = id++, .name = "Folders"};

    OptionGroup interface_group = {.id = id++, .name = "Interface"};

    OptionGroup statusbar_group = {.id = id++, .name = "Statusbar"};

    OptionGroup piano_roll_group = {.id = id++, .name = "Piano Roll"};

    OptionGroup seek_group = {.id = id++, .name = "Seek"};

    OptionGroup capture_group = {.id = id++, .name = "Capture"};

    OptionGroup core_group = {.id = id++, .name = "Core"};

    OptionGroup vcr_group = {.id = id++, .name = "VCR"};

    OptionGroup debug_group = {.id = id++, .name = "Debug"};

#define RPROP(T, x) OptionItem::ReadableProp([] { return static_cast<T>(AppConfig::default_config().x); })

#define RWPROP(T, x, c)                                                                                                \
    OptionItem::WritableProp([] { return static_cast<T>(g_config.x); },                                                \
        [](const OptionItem::DataVariant &value) {                                                                     \
            g_config.x = static_cast<decltype(g_config.x)>(std::get<T>(value));                                        \
            do                                                                                                         \
            {                                                                                                          \
                c                                                                                                      \
            } while (0);                                                                                               \
        })

#define GENPROPS(T, x, ...) .current_value = RWPROP(T, x, __VA_ARGS__), .default_value = RPROP(T, x)

    folders_group.items.push_back({.type = OptionItem::Type::Folder,
        .group_id = folders_group.id,
        .name = "ROMs",
        .tooltip = "The path to the ROM folder.",
        GENPROPS(std::filesystem::path, rom_directory)});
    folders_group.items.push_back({.type = OptionItem::Type::Folder,
        .group_id = folders_group.id,
        .name = "Plugins",
        .tooltip = "The path to the plugin folder.",
        GENPROPS(std::filesystem::path, plugins_directory, { g_plugin_discovery_rescan = true; })});
    folders_group.items.push_back({.type = OptionItem::Type::Folder,
        .group_id = folders_group.id,
        .name = "Save Data",
        .tooltip = "The path to the save data folder.",
        GENPROPS(std::filesystem::path, saves_directory),
        .get_readonly_reason = readonly_when_emu_running});
    folders_group.items.push_back({.type = OptionItem::Type::Folder,
        .group_id = folders_group.id,
        .name = "Screenshots",
        .tooltip = "The path to the screenshot folder.",
        GENPROPS(std::filesystem::path, screenshots_directory)});
    folders_group.items.push_back({.type = OptionItem::Type::Folder,
        .group_id = folders_group.id,
        .name = "Backup Folder",
        .tooltip = "The path to the movie backup folder.",
        GENPROPS(std::filesystem::path, backups_directory)});

    interface_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Enum,
        .group_id = interface_group.id,
        .name = "Theme",
        .tooltip = "The UI theme to use.",
        GENPROPS(int32_t, theme),
        .possible_values = {
            std::make_pair("Light", static_cast<int32_t>(Config::Theme::Light)),
            std::make_pair("Dark", static_cast<int32_t>(Config::Theme::Dark)),
            std::make_pair("System", static_cast<int32_t>(Config::Theme::System)),
        }});
    interface_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = interface_group.id,
        .name = "Pause When Unfocused",
        .tooltip = "Pause emulation when the main window isn't in focus.",
        GENPROPS(bool, is_unfocused_pause_enabled)});
    interface_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = interface_group.id,
        .name = "Automatic Update Checking",
        .tooltip = "Enables automatic update checking. Requires an internet connection.",
        GENPROPS(bool, automatic_update_checking)});
    interface_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = interface_group.id,
        .name = "Silent Mode",
        .tooltip = "Suppresses all dialogs and chooses reasonable defaults for multiple-choice dialogs.\nCan cause "
                   "data loss during normal usage; only enable in automation scenarios!",
        GENPROPS(bool, silent_mode)});
    interface_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Enum,
        .group_id = interface_group.id,
        .name = "Toast Mode",
        .tooltip = "The way toasts are displayed.\nWindow - Toasts are shown in non-modal windows.\n"
                   "Dialog - Toasts are shown in modal dialogs.",
        GENPROPS(int32_t, toast_mode),
        .possible_values = {
            std::make_pair("Window", static_cast<int32_t>(Config::ToastMode::Window)),
            std::make_pair("Dialog", static_cast<int32_t>(Config::ToastMode::Dialog)),
        }});
    interface_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = interface_group.id,
        .name = "Keep Working Directory",
        .tooltip = "Keep the working directory specified by the caller program at startup.\nWhen "
                   "disabled, mupen changes the working directory to its current path.",
        GENPROPS(bool, keep_default_working_directory)});
    interface_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = interface_group.id,
        .name = "Auto-increment Slot",
        .tooltip = "Automatically increment the save slot upon saving a state.",
        GENPROPS(bool, increment_slot)});

    statusbar_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = statusbar_group.id,
        .name = "Legacy Statusbar",
        .tooltip = "Use the legacy text-only statusbar instead of the default one.",
        GENPROPS(bool, use_legacy_statusbar)});
    statusbar_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = statusbar_group.id,
        .name = "Show Movie VIs",
        .tooltip = "Show vertical interrupts in addition to input samples in the statusbar's movie segment.\n"
                   "Can also be toggled by clicking the segment.",
        GENPROPS(bool, statusbar_show_movie_vis)});
    statusbar_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = statusbar_group.id,
        .name = "Zero-index",
        .tooltip = "Show indicies in the statusbar, such as VCR frame counts, relative to 0 instead of 1.",
        GENPROPS(bool, vcr_0_index)});
    statusbar_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = statusbar_group.id,
        .name = "Scale Down to Fit Window",
        .tooltip = "Whether the statusbar is allowed to scale its segments down.",
        GENPROPS(bool, statusbar_scale_down)});
    statusbar_group.items.emplace_back(OptionItem{.type = OptionItem::Type::Bool,
        .group_id = statusbar_group.id,
        .name = "Scale Up to Fill Window",
        .tooltip = "Whether the statusbar is allowed to scale its segments up.",
        GENPROPS(bool, statusbar_scale_up)});
    piano_roll_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = piano_roll_group.id,
        .name = "Constrain Edit to Column",
        .tooltip = "Whether piano roll edits are constrained to the column they started on.",
        GENPROPS(bool, piano_roll_constrain_edit_to_column),
    });
    piano_roll_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Number,
        .group_id = piano_roll_group.id,
        .name = "History Size",
        .tooltip = "Maximum size of the history list.",
        GENPROPS(int32_t, piano_roll_undo_stack_size),
    });
    piano_roll_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = piano_roll_group.id,
        .name = "Keep Selection Visible",
        .tooltip = "Whether the piano roll will try to keep the selection visible.",
        GENPROPS(bool, piano_roll_keep_selection_visible),
    });
    piano_roll_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = piano_roll_group.id,
        .name = "Keep Playhead Visible",
        .tooltip = "Whether the piano roll will try to keep the playhead visible.",
        GENPROPS(bool, piano_roll_keep_playhead_visible),
    });

    seek_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Number,
        .group_id = seek_group.id,
        .name = "Savestate Interval",
        .tooltip = "The interval at which to create savestates for seeking. Piano Roll is exclusively read-only if "
                   "this value is 0.\nHigher numbers will reduce the seek duration at cost of emulator performance, a "
                   "value of 1 is not allowed.\n0 - Seek savestate generation disabled\nRecommended: 100",
        GENPROPS(int32_t, core.seek_savestate_interval),
        .get_readonly_reason = readonly_when_vcr_active,
    });
    seek_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Number,
        .group_id = seek_group.id,
        .name = "Savestate Max Count",
        .tooltip = "The maximum amount of savestates to keep in memory for seeking.\nHigher numbers might cause an "
                   "out of memory exception.",
        GENPROPS(int32_t, core.seek_savestate_max_count),
    });

    capture_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Number,
        .group_id = capture_group.id,
        .name = "Delay",
        .tooltip = "Miliseconds to wait before capturing a frame. Useful for syncing with external programs.",
        GENPROPS(int32_t, capture_delay),
    });
    capture_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Enum,
        .group_id = capture_group.id,
        .name = "Encoder",
        .tooltip = "The encoder to use for capturing.",
        GENPROPS(int32_t, encoder_type),
        .possible_values =
            {
                std::make_pair("VFW", static_cast<int32_t>(Config::EncoderType::VFW)),
                std::make_pair("FFmpeg", static_cast<int32_t>(Config::EncoderType::FFmpeg)),
            },
        .get_readonly_reason = readonly_when_capturing,
    });
    capture_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Enum,
        .group_id = capture_group.id,
        .name = "Mode",
        .tooltip = "The video source to use for capturing video frames.\nPlugin - Captures frames solely from the "
                   "video plugin\nWindow - Captures frames from the main window\nScreen - Captures screenshots of the "
                   "current display and crops them to Mupen\nHybrid - Combines video plugin capture and internal Lua "
                   "composition (recommended)",
        GENPROPS(int32_t, capture_mode),
        .possible_values =
            {
                std::make_pair("Plugin", static_cast<int32_t>(Config::CaptureMode::Plugin)),
                std::make_pair("Window", static_cast<int32_t>(Config::CaptureMode::Window)),
                std::make_pair("Screen", static_cast<int32_t>(Config::CaptureMode::Screen)),
                std::make_pair("Hybrid", static_cast<int32_t>(Config::CaptureMode::Hybrid)),
            },
        .get_readonly_reason = readonly_when_capturing,
    });
    capture_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = capture_group.id,
        .name = "Stop at Movie End",
        .tooltip = "Whether capturing is automatically stopped when a movie ends.",
        GENPROPS(bool, stop_capture_at_movie_end),
    });
    capture_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Path,
        .group_id = capture_group.id,
        .name = "FFmpeg Path",
        .tooltip = "The path to the FFmpeg executable to use for capturing.",
        GENPROPS(std::filesystem::path, ffmpeg_path),
        .get_readonly_reason = readonly_when_capturing,
    });
    capture_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::String,
        .group_id = capture_group.id,
        .name = "FFmpeg Arguments",
        .tooltip = "FFmpeg arguments to be passed to FFmpeg when capturing.",
        GENPROPS(std::string, ffmpeg_options),
        .get_readonly_reason = readonly_when_capturing,
    });

    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Enum,
        .group_id = core_group.id,
        .name = "Type",
        .tooltip = "The core type to utilize for emulation.\nInterpreter - Slow and relatively accurate\n"
#ifdef MUPEN64RR_ENABLE_DYNAREC
                   "Dynamic Recompiler - Fast, possibly less accurate\n"
#endif
                   "Pure Interpreter - Very slow and accurate",
        GENPROPS(int32_t, core.core_type),
        .possible_values =
            {
                std::make_pair("Interpreter", 0),
#ifdef MUPEN64RR_ENABLE_DYNAREC
                std::make_pair("Dynamic Recompiler", 1),
#endif
                std::make_pair("Pure Interpreter", 2),
            },
        .get_readonly_reason = readonly_when_emu_running,
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Enum,
        .group_id = core_group.id,
        .name = "Accuracy Mode",
        .tooltip = "Legacy preserves emulation behavior for movies dating back to Mupen64 0.5.\n"
                   "Modern enables the latest accuracy improvements and may change between releases. Its behavior can "
                   "change between releases, so movies recorded in Modern mode are not guaranteed to sync when played "
                   "back on older versions of Mupen64.\n"
                   "Playback automatically uses the movie's recorded sync settings without changing your preferences.",
        .current_value = OptionItem::WritableProp(
            [] { return int32_t(g_config.core.c_eq_s_nan_accurate || g_config.core.accurate_rdp_completion); },
            [](const OptionItem::DataVariant &value) {
                const auto modern = std::get<int32_t>(value) != 0;
                g_config.core.c_eq_s_nan_accurate = modern;
                g_config.core.accurate_rdp_completion = modern;
            }),
        .default_value = OptionItem::ReadableProp([] {
            const auto &cfg = AppConfig::default_config().core;
            return int32_t(cfg.c_eq_s_nan_accurate || cfg.accurate_rdp_completion);
        }),
        .possible_values = {{"Legacy", 0}, {"Modern", 1}},
        .get_readonly_reason = readonly_when_emu_running,
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = core_group.id,
        .name = "Undo Savestate Load",
        .tooltip = "Whether undo savestate load functionality is enabled.",
        GENPROPS(bool, core.st_undo_load),
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Number,
        .group_id = core_group.id,
        .name = "Max Lag Frames",
        .tooltip = "The maximum amount of lag frames before the core emits a warning\n0 - Disabled",
        GENPROPS(int32_t, core.max_lag),
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = core_group.id,
        .name = "WiiVC Mode",
        .tooltip = "Enables WiiVC emulation.",
        GENPROPS(bool, core.wii_vc_emulation),
        .get_readonly_reason = readonly_when_emu_running,
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = core_group.id,
        .name = "Emulate RCP Lag",
        .tooltip = "Enables RCP lag emulation, which is a more accurate emulation of lag frames.",
        GENPROPS(bool, core.rcp_lag_emulation),
        .get_readonly_reason = readonly_when_vcr_active,
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Number,
        .group_id = core_group.id,
        .name = "CPU Counter Factor",
        .tooltip = "The CPU counter factor. Higher values reduce effective lag.",
        GENPROPS(double, core.cpu_cf),
        .get_readonly_reason = readonly_when_vcr_active,
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Number,
        .group_id = core_group.id,
        .name = "RCP Lag Factor",
        .tooltip = "The RCP lag factor. Lower values reduce effective lag, higher values increase it.",
        GENPROPS(double, core.rcp_lag_factor),
        .get_readonly_reason = readonly_when_vcr_active,
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = core_group.id,
        .name = "Emulate Float Crashes",
        .tooltip = "Emulate float operation-related crashes which would also crash on real hardware",
        GENPROPS(bool, core.float_exception_emulation),
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = core_group.id,
        .name = "Emulate SD Card",
        .tooltip =
            "Enable SD card emulation.\nRequires a VHD-formatted SD card file named card.vhd in the save data folder.",
        GENPROPS(bool, core.use_summercart),
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = core_group.id,
        .name = "Instant Savestate Update",
        .tooltip = "Saves and loads game graphics to savestates to allow instant graphics updates when loading "
                   "savestates.\nGreatly increases savestate saving and loading time.",
        GENPROPS(bool, core.st_screenshot),
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = core_group.id,
        .name = "Fast Savestates",
        .tooltip = "Compress savestates using LZ4, faster than GZip.\nDisable to create savestates that are "
                   "compatible with older Mupen versions.",
        GENPROPS(bool, core.st_lz4),
    });
    core_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Number,
        .group_id = core_group.id,
        .name = "ROM Cache Size",
        .tooltip = "Size of the ROM cache.\nImproves ROM loading performance at the cost of data staleness and high "
                   "memory usage.\n0 - Disabled\nn - Maximum of n ROMs kept in cache",
        GENPROPS(int32_t, core.rom_cache_size),
    });

    vcr_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = vcr_group.id,
        .name = "Adjust Settings for Sync",
        .tooltip = "Automatically adjust emulation settings during playback to try to synchronize movies. The ROM is "
                   "restarted if that's needed to apply them.\n"
                   "Turn this off to keep your chosen settings, which may cause movies to desynchronize.",
        GENPROPS(bool, core.vcr_adjust_settings_for_sync),
        .get_readonly_reason = readonly_when_vcr_active,
    });
    vcr_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = vcr_group.id,
        .name = "Movie Backups",
        .tooltip = "Generate a backup of the currently recorded movie when loading a savestate.\nBackups are saved in "
                   "the backups folder.",
        GENPROPS(bool, core.vcr_backups),
    });
    vcr_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = vcr_group.id,
        .name = "Extended Movie Format",
        .tooltip = "Whether movies are written using the new extended format.\nUseful when opening movies in external "
                   "programs which don't handle the new format correctly.\nIf disabled, the extended format sections "
                   "are set to 0.",
        GENPROPS(bool, core.vcr_write_extended_format),
    });
    vcr_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = vcr_group.id,
        .name = "Record Resets",
        .tooltip = "Record manually performed resets to the current movie.\nThese resets will be repeated when the "
                   "movie is played back.",
        GENPROPS(bool, core.is_reset_recording_enabled),
    });

    debug_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = debug_group.id,
        .name = "Audio Delay",
        .tooltip = "Whether to delay audio interrupts.",
        GENPROPS(bool, core.is_audio_delay_enabled),
    });
#ifdef MUPEN64RR_ENABLE_DYNAREC
    debug_group.items.emplace_back(OptionItem{
        .type = OptionItem::Type::Bool,
        .group_id = debug_group.id,
        .name = "Compiled Jump",
        .tooltip = "Whether the Dynamic Recompiler core compiles jumps.",
        GENPROPS(bool, core.is_compiled_jump_enabled),
    });
#endif

    return {folders_group, interface_group, statusbar_group, piano_roll_group, seek_group, capture_group, core_group,
        vcr_group, debug_group};
}

static void position_inline_edit(const TabContext &ctx)
{
    if (!ctx.edit_hwnd) return;

    RECT cell{};
    if (!ListView_GetSubItemRect(ctx.lv_hwnd, ctx.edit_option_item_index, 1, LVIR_BOUNDS, &cell)) return;

    SetWindowPos(ctx.edit_hwnd, nullptr, cell.left, cell.top, cell.right - cell.left, cell.bottom - cell.top,
        SWP_NOACTIVATE | SWP_NOZORDER);
}

static void finish_inline_edit(TabContext &ctx, bool commit)
{
    const auto editor = std::exchange(ctx.edit_hwnd, nullptr);
    if (!editor) return;

    const auto index = ctx.edit_option_item_index;
    if (commit)
    {
        const auto &item = g_option_items[ctx.item_index_map.at(index)];
        if (const auto text = get_window_text(editor); text && !item.get_readonly_reason().has_value())
        {
            try
            {
                item.current_value.set(OptionUtils::parse_number_value(*text, item.current_value.get()));
            }
            catch (...)
            {
            }
        }
    }

    DestroyWindow(editor);
    ListView_Update(ctx.lv_hwnd, index);
}

static LRESULT CALLBACK inline_edit_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR ref_data)
{
    auto &ctx = *reinterpret_cast<TabContext *>(ref_data);
    switch (msg)
    {
    case WM_GETDLGCODE:
        if (wparam == VK_RETURN || wparam == VK_ESCAPE)
            return DefSubclassProc(hwnd, msg, wparam, lparam) | DLGC_WANTMESSAGE;
        break;
    case WM_CHAR:
        if (wparam == VK_RETURN || wparam == VK_ESCAPE)
        {
            finish_inline_edit(ctx, wparam == VK_RETURN);
            SetFocus(ctx.lv_hwnd);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        return SendMessage(ctx.lv_hwnd, msg, wparam, lparam);
    case WM_KILLFOCUS: {
        const auto result = DefSubclassProc(hwnd, msg, wparam, lparam);
        if (ctx.edit_hwnd == hwnd) finish_inline_edit(ctx, true);
        return result;
    }
    case WM_NCDESTROY:
        if (ctx.edit_hwnd == hwnd) ctx.edit_hwnd = nullptr;
        RemoveWindowSubclass(hwnd, inline_edit_subclass_proc, id);
        break;
    default:
        break;
    }

    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

static LRESULT CALLBACK settings_list_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR ref_data)
{
    auto &ctx = *reinterpret_cast<TabContext *>(ref_data);
    switch (msg)
    {
    case WM_CTLCOLOREDIT:
        if (reinterpret_cast<HWND>(lparam) == ctx.edit_hwnd) return SendMessage(ctx.hwnd, msg, wparam, lparam);
        break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
    case WM_VSCROLL:
    case WM_HSCROLL:
    case LVM_SCROLL:
    case WM_WINDOWPOSCHANGED: {
        const auto result = DefSubclassProc(hwnd, msg, wparam, lparam);
        position_inline_edit(ctx);
        return result;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, settings_list_subclass_proc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

/**
 * Advances a listview's selection by one.
 */
void advance_listview_selection(HWND lvhwnd)
{
    int32_t i = ListView_GetNextItem(lvhwnd, -1, LVNI_SELECTED);
    if (i == -1) return;
    ListView_SetItemState(lvhwnd, i, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(lvhwnd, i + 1, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(lvhwnd, i + 1, false);
}

static void draw_option_checkbox(HWND lv_hwnd, const NMCUSTOMDRAW &draw, bool checked, bool readonly)
{
    RECT cell{};
    if (!ListView_GetSubItemRect(lv_hwnd, draw.dwItemSpec, 1, LVIR_BOUNDS, &cell)) return;

    const auto dpi = GetDpiForWindow(lv_hwnd);
    const auto theme = OpenThemeData(GetParent(lv_hwnd), L"BUTTON");
    const auto state = readonly ? (checked ? CBS_CHECKEDDISABLED : CBS_UNCHECKEDDISABLED)
                                : (checked ? CBS_CHECKEDNORMAL : CBS_UNCHECKEDNORMAL);

    SIZE size{};
    if (!theme || FAILED(GetThemePartSize(theme, draw.hdc, BP_CHECKBOX, state, nullptr, TS_TRUE, &size)))
    {
        size = {GetSystemMetricsForDpi(SM_CXMENUCHECK, dpi), GetSystemMetricsForDpi(SM_CYMENUCHECK, dpi)};
    }

    const auto left = cell.left + MulDiv(6, dpi, 96);
    const auto top = cell.top + (cell.bottom - cell.top - size.cy) / 2;
    RECT glyph{left, top, left + size.cx, top + size.cy};
    if (glyph.right <= cell.right && glyph.top >= cell.top)
    {
        if (!theme || FAILED(DrawThemeBackground(theme, draw.hdc, BP_CHECKBOX, state, &glyph, &cell)))
        {
            const auto flags = DFCS_BUTTONCHECK | (checked ? DFCS_CHECKED : 0) | (readonly ? DFCS_INACTIVE : 0);
            DrawFrameControl(draw.hdc, &glyph, DFC_BUTTON, flags);
        }
    }
    if (theme) CloseThemeData(theme);
}

INT_PTR CALLBACK generic_tab_proc(const HWND hwnd, const UINT message, const WPARAM w_param, const LPARAM l_param)
{
    const auto lpnmhdr = reinterpret_cast<LPNMHDR>(l_param);
    auto ctx = (TabContext *)GetProp(hwnd, "tab_context");

    const auto base_result = base_pageproc(hwnd, message, w_param, l_param);
    if (base_result) return base_result;

    switch (message)
    {
    case WM_INITDIALOG: {
        const auto ps = (PROPSHEETPAGE *)l_param;
        SetProp(hwnd, "tab_context", (HANDLE)ps->lParam);

        ctx = (TabContext *)GetProp(hwnd, "tab_context");
        ctx->hwnd = hwnd;
        WinDarkMode::attach(hwnd);
        return TRUE;
    }
    case WM_CONTEXTMENU: {
        int32_t i = ListView_GetNextItem(ctx->lv_hwnd, -1, LVNI_SELECTED);
        if (i == -1) break;

        LVITEM item = {0};
        item.mask = LVIF_PARAM;
        item.iItem = i;
        ListView_GetItem(ctx->lv_hwnd, &item);

        auto &option_item = g_option_items[ctx->item_index_map.at(item.lParam)];

        auto readonly = option_item.get_readonly_reason().has_value();

        HMENU h_menu = CreatePopupMenu();
        AppendMenu(h_menu, MF_STRING | (readonly ? MF_DISABLED : MF_ENABLED), 1, "Reset to default");
        AppendMenu(h_menu, MF_STRING, 2, "More info...");
        switch (option_item.type)
        {
        case OptionItem::Type::Hotkey:
            AppendMenu(h_menu, MF_SEPARATOR, 100, "");
            AppendMenu(h_menu, MF_STRING, 4, "Clear");
            break;
        case OptionItem::Type::Folder:
            AppendMenu(h_menu, MF_SEPARATOR, 100, "");
            AppendMenu(h_menu, MF_STRING, 5, "Show in Explorer");
            break;
        default:
            break;
        }

        const int offset = TrackPopupMenuEx(
            h_menu, TPM_RETURNCMD | TPM_NONOTIFY, GET_X_LPARAM(l_param), GET_Y_LPARAM(l_param), hwnd, 0);

        if (offset < 0)
        {
            break;
        }

        switch (offset)
        {
        case 1:
            option_item.reset_to_default();
            ListView_Update(ctx->lv_hwnd, i);
            break;
        case 2:
            DialogService::show_dialog(
                option_item.get_friendly_info(), option_item.name, Core::CoreMessageTone::Info, hwnd);
            break;
        case 4:
            option_item.current_value.set(Hotkey::make_empty());
            ListView_Update(ctx->lv_hwnd, i);
            break;
        case 5: {
            const auto path = std::get<std::filesystem::path>(option_item.current_value.get());
            ShellExecuteW(hwnd, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        default:
            break;
        }

        DestroyMenu(h_menu);
    }
    break;
    case WM_NCDESTROY:
        RemoveProp(hwnd, "tab_context");
        delete ctx;
        ctx = nullptr;
        break;
    case WM_DESTROY:
        if (ctx) finish_inline_edit(*ctx, true);
        break;
    case WM_NOTIFY: {
        if (lpnmhdr->code == LVN_ENDSCROLL && ctx && lpnmhdr->hwndFrom == ctx->lv_hwnd)
        {
            position_inline_edit(*ctx);
            return FALSE;
        }

        if (lpnmhdr->code == NM_CUSTOMDRAW && ctx && lpnmhdr->hwndFrom == ctx->lv_hwnd)
        {
            const auto draw = reinterpret_cast<NMLVCUSTOMDRAW *>(l_param);
            LRESULT result = CDRF_DODEFAULT;

            if (draw->nmcd.dwDrawStage == CDDS_PREPAINT)
            {
                result = CDRF_NOTIFYITEMDRAW;
            }
            else if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT && draw->dwItemType == LVCDI_ITEM)
            {
                const auto &item = g_option_items[ctx->item_index_map.at(draw->nmcd.lItemlParam)];
                if (item.get_readonly_reason().has_value())
                {
                    draw->clrText = GetSysColor(COLOR_GRAYTEXT);
                    result = CDRF_NEWFONT;
                }
                if (item.type == OptionItem::Type::Bool) result |= CDRF_NOTIFYPOSTPAINT;
            }
            else if (draw->nmcd.dwDrawStage == CDDS_ITEMPOSTPAINT && draw->dwItemType == LVCDI_ITEM)
            {
                const auto &item = g_option_items[ctx->item_index_map.at(draw->nmcd.lItemlParam)];
                if (item.type == OptionItem::Type::Bool)
                {
                    draw_option_checkbox(ctx->lv_hwnd, draw->nmcd, std::get<bool>(item.current_value.get()),
                        item.get_readonly_reason().has_value());
                }
            }

            SetWindowLongPtr(hwnd, DWLP_MSGRESULT, result);
            return TRUE;
        }

        if (lpnmhdr->code == PSN_SETACTIVE)
        {
            g_config.settings_tab = ctx->tab_index;

            RECT grid_rect{};
            GetClientRect(hwnd, &grid_rect);

            std::vector<SettingsListView::Group> groups;
            for (const auto &wanted_group : ctx->groups)
            {
                auto it = std::find_if(g_option_groups.begin(), g_option_groups.end(),
                    [&](const OptionGroup &group) { return group.name == wanted_group; });
                if (it != g_option_groups.end())
                {
                    groups.emplace_back(it->id, it->name);
                }
            }

            std::vector<SettingsListView::Item> items;
            for (size_t i = 0; i < g_option_items.size(); ++i)
            {
                const auto &item = g_option_items[i];

                if (std::find(ctx->groups.begin(), ctx->groups.end(), g_option_groups[item.group_id].name) ==
                    ctx->groups.end())
                {
                    continue;
                }

                ctx->item_index_map[items.size()] = i;
                items.emplace_back(item.group_id, item.get_name());
            }

            auto get_item_tooltip = [=](size_t i) -> std::string {
                const auto &global_item = g_option_items[ctx->item_index_map.at(i)];
                std::string tooltip;
                if (global_item.get_readonly_reason().has_value())
                    tooltip += std::format("⚠️ - {}\n\n", global_item.get_readonly_reason().value());
                tooltip += global_item.tooltip;
                return tooltip;
            };

            auto edit_start = [=](size_t i) {
                auto &global_item = g_option_items[ctx->item_index_map.at(i)];

                if (global_item.get_readonly_reason().has_value())
                {
                    return false;
                }

                // We use the default detached editing, except for numbers, which are edited inline.
                if (global_item.type != OptionItem::Type::Number)
                {
                    (void)global_item.edit(ctx->hwnd);
                    ListView_RedrawItems(ctx->lv_hwnd, 0, ListView_GetItemCount(ctx->lv_hwnd));
                    return true;
                }

                finish_inline_edit(*ctx, true);
                ListView_EnsureVisible(ctx->lv_hwnd, i, FALSE);
                ctx->edit_option_item_index = i;

                const auto value = global_item.current_value.get();
                const auto text = OptionUtils::to_str_default(OptionUtils::get_number_value(value));
                const auto editor =
                    CreateWindowEx(WS_EX_CLIENTEDGE, "EDIT", text.c_str(), WS_CHILD | WS_CLIPSIBLINGS | ES_AUTOHSCROLL,
                        0, 0, 0, 0, ctx->lv_hwnd, nullptr, g_main_ctx.hinst, nullptr);
                if (!editor) return false;
                if (!SetWindowSubclass(editor, inline_edit_subclass_proc, 0, reinterpret_cast<DWORD_PTR>(ctx)))
                {
                    DestroyWindow(editor);
                    return false;
                }

                ctx->edit_hwnd = editor;
                SendMessage(editor, WM_SETFONT, SendMessage(ctx->lv_hwnd, WM_GETFONT, 0, 0), FALSE);
                WinDarkMode::attach(editor);
                position_inline_edit(*ctx);
                SetWindowPos(
                    editor, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                SetFocus(editor);
                Edit_SetSel(editor, 0, -1);
                return true;
            };

            auto get_item_image = [=](size_t i) {
                const auto &global_item = g_option_items[ctx->item_index_map.at(i)];
                if (global_item.initial_value.get() == global_item.current_value.get()) return I_IMAGENONE;
                return WinDarkMode::effective_theme() == WinDarkMode::EffectiveTheme::Dark ? 0 : 1;
            };

            auto get_item_text = [=](size_t i, size_t subitem) {
                const auto &global_item = g_option_items[ctx->item_index_map.at(i)];

                if (subitem == 0)
                {
                    return global_item.get_name();
                }

                return global_item.type == OptionItem::Type::Bool ? std::string{} : global_item.get_value_name();
            };

            ctx->lv_hwnd = SettingsListView::create({
                .hinstance = g_main_ctx.hinst,
                .dlg_hwnd = hwnd,
                .rect = grid_rect,
                .on_edit_start = edit_start,
                .groups = groups,
                .items = items,
                .get_item_tooltip = get_item_tooltip,
                .get_item_text = get_item_text,
                .get_item_image = get_item_image,
            });
            SetWindowSubclass(ctx->lv_hwnd, settings_list_subclass_proc, 0, reinterpret_cast<DWORD_PTR>(ctx));
        }

        if (lpnmhdr->code == PSN_KILLACTIVE)
        {
            finish_inline_edit(*ctx, true);
            if (ctx->lv_hwnd) DestroyWindow(ctx->lv_hwnd);
            ctx->lv_hwnd = nullptr;
        }

        return SettingsListView::notify(hwnd, ctx->lv_hwnd, l_param, w_param);
    }
    default:
        return FALSE;
    }
    return TRUE;
}

/**
 * \brief Generate option groups with names based on the path segments
 * e.g.:
 * Mupen64 > File > Load ROM... is grouped under "Mupen64 > File"
 * Mupen64 > Emulation > Pause is grouped under "Mupen64 > Emulation"
 * Mupen64 > Emulation > Frame Advance is grouped under "Mupen64 > Emulation"
 * SM64Lua > Match Yaw is grouped under "SM64Lua"
 */
static std::vector<OptionGroup> generate_hotkey_groups(size_t base_id)
{
    std::vector<std::string> unique_group_names;
    const auto all_actions = ActionManager::get_actions_matching_filter("*");

    for (const auto &path : all_actions)
    {
        std::vector<std::string> segments = ActionManager::get_segments(path);

        if (segments.size() <= 1)
        {
            continue;
        }

        segments.pop_back();

        std::string group_name;
        for (size_t i = 0; i < segments.size(); ++i)
        {
            if (i > 0)
            {
                group_name += ActionManager::SEGMENT_SEPARATOR;
            }
            group_name += segments[i];
        }

        if (std::ranges::find(unique_group_names, group_name) == unique_group_names.end())
        {
            unique_group_names.emplace_back(group_name);
        }
    }

    std::vector<OptionGroup> groups;
    groups.reserve(unique_group_names.size());

    for (const auto &name : unique_group_names)
    {
        groups.emplace_back(OptionGroup{.id = base_id++, .name = name});
    }

    return groups;
}

static void reset_all_settings(const HWND sheet)
{
    std::vector<std::string> reasons;
    const auto add_reason = [&](const std::optional<std::string> &reason) {
        if (reason && !std::ranges::contains(reasons, *reason)) reasons.push_back(*reason);
    };

    for (const auto &item : g_option_items)
    {
        add_reason(item.get_readonly_reason());
    }

    if (g_main_ctx.core_ctx->vr_get_launched()) add_reason(ROM_OPEN_REASON);

    if (!reasons.empty())
    {
        std::string message = "The settings can't be reset:\n";
        for (const auto &reason : reasons)
        {
            message += std::format("\n- {}", reason);
        }
        DialogService::show_dialog(message, "Reset all settings", Core::CoreMessageTone::Warn, sheet);
        return;
    }

    const auto result = DialogService::show_ask_dialog(VIEW_DLG_RESET_ALL_SETTINGS,
        "Reset all settings to their default values?\nThis includes hotkeys, plugin selections, recent files and "
        "trusted Lua scripts. It can't be undone.",
        "Reset all settings", true, sheet);

    if (!result)
    {
        return;
    }

    Config config = AppConfig::default_config();

    config.hotkeys = g_config.inital_hotkeys;
    config.inital_hotkeys = g_config.inital_hotkeys;

    g_config = std::move(config);
    g_prev_config = g_config;

    PropSheet_PressButton(sheet, PSBTN_CANCEL);
}

static void reset_dont_show_again()
{
    g_config.silenced_notifications.clear();
    g_config.dont_ask_again_dialog_choices.clear();
    AppConfig::save();
}

static void show_more_menu(const HWND sheet)
{
    constexpr int OPEN_CONFIG_FOLDER = 1;
    constexpr int RESET_ALL = 2;
    constexpr int RESET_DONT_SHOW_AGAIN = 3;

    RECT rect{};
    GetWindowRect(GetDlgItem(sheet, IDC_SETTINGS_MORE), &rect);

    const HMENU h_menu = CreatePopupMenu();
    AppendMenu(h_menu, MF_STRING, OPEN_CONFIG_FOLDER, "Open config folder");
    AppendMenu(h_menu, MF_STRING, RESET_DONT_SHOW_AGAIN, "Reset \"Don't show again\" choices");
    AppendMenu(h_menu, MF_STRING, RESET_ALL, "Reset all settings");

    const int choice = TrackPopupMenuEx(h_menu, TPM_RETURNCMD | TPM_NONOTIFY, rect.left, rect.bottom, sheet, nullptr);

    DestroyMenu(h_menu);

    switch (choice)
    {
    case OPEN_CONFIG_FOLDER:
        ShellExecuteW(sheet, L"open", IOUtils::config_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case RESET_DONT_SHOW_AGAIN:
        reset_dont_show_again();
        break;
    case RESET_ALL:
        reset_all_settings(sheet);
        break;
    default:
        break;
    }
}

static LRESULT CALLBACK prop_sheet_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR ref_data)
{
    switch (msg)
    {
    case WM_COMMAND:
        if (LOWORD(wparam) == IDC_SETTINGS_MORE)
        {
            show_more_menu(hwnd);
            return 0;
        }
        break;
    case WM_NOTIFY: {
        const auto header = reinterpret_cast<LPNMHDR>(lparam);
        if (header->idFrom == IDC_SETTINGS_MORE && header->code == BCN_DROPDOWN)
        {
            show_more_menu(hwnd);
            return 0;
        }
        break;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, prop_sheet_subclass_proc, id);
        break;
    default:
        break;
    }

    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

static void create_prop_sheet_buttons(const HWND sheet)
{
    RECT ok_rect{};
    GetWindowRect(GetDlgItem(sheet, IDOK), &ok_rect);
    MapWindowPoints(HWND_DESKTOP, sheet, reinterpret_cast<LPPOINT>(&ok_rect), 2);

    RECT tab_rect{};
    GetWindowRect(PropSheet_GetTabControl(sheet), &tab_rect);
    MapWindowPoints(HWND_DESKTOP, sheet, reinterpret_cast<LPPOINT>(&tab_rect), 2);

    const auto button = CreateWindowEx(0, WC_BUTTON, "More...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_SPLITBUTTON,
        tab_rect.left, ok_rect.top, ok_rect.right - ok_rect.left, ok_rect.bottom - ok_rect.top, sheet,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_MORE)), g_main_ctx.hinst, nullptr);
    SendMessage(button, WM_SETFONT, SendMessage(GetDlgItem(sheet, IDOK), WM_GETFONT, 0, 0), FALSE);

    SetWindowSubclass(sheet, prop_sheet_subclass_proc, 0, 0);
}

static int CALLBACK prop_sheet_callback(HWND hwnd, UINT msg, LPARAM lparam)
{
    switch (msg)
    {
    case PSCB_INITIALIZED: {
        create_prop_sheet_buttons(hwnd);
        WinDarkMode::attach(hwnd);
        break;
    }
    }
    return 0;
}

void ConfigDialog::show_app_settings()
{
    const auto groups = get_option_groups();
    g_option_groups = groups;
    g_option_items.clear();
    for (const auto &group : groups)
    {
        for (const auto &item : group.items)
        {
            g_option_items.emplace_back(item);
        }
    }

    std::vector<PROPSHEETPAGE> psp;

    psp.push_back({
        .pszTemplate = MAKEINTRESOURCE(IDD_SETTINGS_PLUGINS),
        .pszTitle = "Plugins",
        .pfnDlgProc = plugins_cfg,
    });

    psp.push_back({
        .pszTemplate = MAKEINTRESOURCE(IDD_SETTINGS_GENERAL),
        .pszTitle = "Folders",
        .pfnDlgProc = generic_tab_proc,
        .lParam = (LPARAM) new TabContext({.tab_index = psp.size(), .groups = {"Folders"}}),
    });

    psp.push_back({
        .pszTemplate = MAKEINTRESOURCE(IDD_SETTINGS_GENERAL),
        .pszTitle = "Visual",
        .pfnDlgProc = generic_tab_proc,
        .lParam =
            (LPARAM) new TabContext({.tab_index = psp.size(), .groups = {"Interface", "Statusbar", "Piano Roll"}}),
    });

    psp.push_back({
        .pszTemplate = MAKEINTRESOURCE(IDD_SETTINGS_GENERAL),
        .pszTitle = "Emulation",
        .pfnDlgProc = generic_tab_proc,
        .lParam = (LPARAM) new TabContext({.tab_index = psp.size(), .groups = {"Core", "VCR", "Seek", "Debug"}}),
    });

    psp.push_back({
        .pszTemplate = MAKEINTRESOURCE(IDD_SETTINGS_GENERAL),
        .pszTitle = "Capture",
        .pfnDlgProc = generic_tab_proc,
        .lParam = (LPARAM) new TabContext({.tab_index = psp.size(), .groups = {"Capture"}}),
    });

    std::vector<std::string> hotkey_groups;
    for (size_t i = g_static_option_groups.size(); i < g_option_groups.size(); ++i)
        hotkey_groups.emplace_back(g_option_groups[i].name);
    psp.push_back({
        .pszTemplate = MAKEINTRESOURCE(IDD_SETTINGS_GENERAL),
        .pszTitle = "Hotkeys",
        .pfnDlgProc = generic_tab_proc,
        .lParam = (LPARAM) new TabContext({.tab_index = psp.size(), .groups = hotkey_groups}),
    });

    for (auto &page : psp)
    {
        page.dwSize = sizeof(PROPSHEETPAGE);
        page.dwFlags = PSP_USETITLE;
        page.hInstance = g_main_ctx.hinst;
    }

    PROPSHEETHEADER psh = {0};
    psh.dwSize = sizeof(PROPSHEETHEADER);
    psh.dwFlags = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW | PSH_NOCONTEXTHELP | PSH_USECALLBACK;
    psh.pfnCallback = prop_sheet_callback;
    psh.hwndParent = g_main_ctx.hwnd;
    psh.hInstance = g_main_ctx.hinst;
    psh.pszCaption = "Settings";
    psh.nPages = psp.size();
    psh.nStartPage = g_config.settings_tab;
    psh.ppsp = (LPCPROPSHEETPAGE)psp.data();

    g_prev_config = g_config;

    const bool cancelled = !PropertySheet(&psh);

    if (cancelled)
    {
        g_prev_config.silenced_notifications = std::move(g_config.silenced_notifications);
        g_prev_config.dont_ask_again_dialog_choices = std::move(g_config.dont_ask_again_dialog_choices);
        g_config = g_prev_config;
    }

    AppConfig::apply_and_save();
    Messenger::broadcast<Messenger::Message::ConfigLoaded>();
}

std::vector<OptionGroup> ConfigDialog::get_option_groups()
{
    if (g_static_option_groups.empty())
    {
        g_static_option_groups = get_static_option_groups();
    }

    auto dynamic_option_groups = generate_hotkey_groups(g_static_option_groups.back().id + 1);
    for (auto &group : dynamic_option_groups)
    {
        const auto uname = group.name;
        const auto actions = ActionManager::get_actions_matching_filter(std::format("{}.*", uname));
        group.items.reserve(group.items.size() + actions.size());

        for (const auto &action : actions)
        {
            const auto action_segments = ActionManager::get_segments(action);
            const auto group_segments = ActionManager::get_segments(uname);

            if (action_segments.at(action_segments.size() - 2) != group_segments.back())
            {
                continue;
            }

            const OptionItem item = {
                .type = OptionItem::Type::Hotkey,
                .group_id = group.id,
                .name = action,
                .current_value = OptionItem::WritableProp([=] { return g_config.hotkeys.at(action); },
                    [=](const OptionItem::DataVariant &value) { g_config.hotkeys[action] = std::get<Hotkey>(value); }),
                .default_value = OptionItem::ReadableProp([=] { return g_config.inital_hotkeys.at(action); }),
            };

            group.items.emplace_back(item);
        }
    }

    // We beautify the names here, a bit annoying because we have to reconstruct them
    for (auto &option_group : dynamic_option_groups)
    {
        auto segments = ActionManager::get_segments(option_group.name);
        for (auto &segment : segments)
        {
            segment = ActionManager::get_display_name(segment, true);
        }
        const auto name = StrUtils::join_string(segments, std::format(" {} ", ActionManager::SEGMENT_SEPARATOR));
        option_group.name = name;
    }

    std::vector<OptionGroup> option_groups;
    option_groups.reserve(g_static_option_groups.size() + dynamic_option_groups.size());
    option_groups.insert(option_groups.end(), g_static_option_groups.begin(), g_static_option_groups.end());
    option_groups.insert(option_groups.end(), dynamic_option_groups.begin(), dynamic_option_groups.end());

    // Arm all initial values
    for (auto &option_group : option_groups)
    {
        for (auto &option_item : option_group.items)
        {
            const auto initial_value = option_item.current_value.get();
            option_item.initial_value = OptionItem::ReadableProp([=] { return initial_value; });
        }
    }

    return option_groups;
}
