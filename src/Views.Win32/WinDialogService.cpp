/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/App.hpp>
#include "Main.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <windows.h>
#include <commctrl.h>

#include <Common/IOUtils.hpp>
#include <Common/Assert.hpp>
#include <Core/API.hpp>
#include <Core/Types.hpp>
#include <WinDarkMode.h>

#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>

#include <components/Toasts.hpp>

namespace
{
const std::vector<std::string> ALWAYS_LOUD_IDS = {
    VIEW_DLG_RAMSTART, VIEW_DLG_CONFIRM_SETTINGS_DISCARD, VIEW_DLG_RESET_ALL_SETTINGS, VIEW_DLG_ABOUT};
const std::vector<std::string> NO_DONT_ASK_AGAIN_IDS = {VIEW_DLG_RAMSTART, VIEW_DLG_RESET_ALL_SETTINGS, VIEW_DLG_ABOUT};

// Holds emulation while a dialog is open, without changing the pause state.
class EmulationHold
{
  public:
    EmulationHold()
    {
        if (m_core) m_core->vr_wait_increment();
    }

    ~EmulationHold()
    {
        if (m_core) m_core->vr_wait_decrement();
    }

    EmulationHold(const EmulationHold &) = delete;
    EmulationHold &operator=(const EmulationHold &) = delete;

  private:
    Core::CoreCtx *const m_core = g_main_ctx.core_ctx;
};
} // namespace

namespace DialogService
{
size_t show_multiple_choice_dialog(std::string_view id, const std::vector<std::string> &choices, std::string_view str,
    std::optional<std::string_view> title, Core::CoreMessageTone type, void *hwnd,
    std::optional<std::string_view> details)
{
    const auto wstr = IOUtils::to_wide_string(str);
    const auto wtitle = title ? std::make_optional(IOUtils::to_wide_string(*title)) : std::nullopt;
    const auto wdetails = details ? std::make_optional(IOUtils::to_wide_string(*details)) : std::nullopt;
    std::vector<std::wstring> wchoices;
    for (const auto &choice : choices) wchoices.push_back(IOUtils::to_wide_string(choice));

    const auto silenced = std::ranges::find(ALWAYS_LOUD_IDS, id) == ALWAYS_LOUD_IDS.end() && g_config.silent_mode;

    if (silenced)
    {
        need(g_config.silent_mode_dialog_choices.contains(std::string(id)),
            std::format("Expected silent mode dialog choice for '{}'", id));
        const auto default_index = g_config.silent_mode_dialog_choices[std::string(id)];
        g_view_logger->trace(
            "[FrontendService] show_multiple_choice_dialog: '{}', silent mode answer: {}", str, default_index);
        return std::stoi(default_index);
    }

    auto &dialog_choices = g_config.dont_ask_again_dialog_choices;
    const auto result = dialog_choices.find(id);
    if (result != dialog_choices.end() && result->second < wchoices.size())
    {
        const auto answer = result->second;
        g_view_logger->trace(
            L"[FrontendService] show_multiple_choice_dialog: '{}', dont show again answer: {}", wstr, answer);
        return answer;
    }

    std::vector<TASKDIALOG_BUTTON> buttons;

    buttons.reserve(wchoices.size());
    for (int i = 0; i < wchoices.size(); ++i)
    {
        buttons.push_back({i, wchoices[i].c_str()});
    }

    auto icon = TD_ERROR_ICON;
    switch (type)
    {
    case Core::CoreMessageTone::Error:
        icon = TD_ERROR_ICON;
        break;
    case Core::CoreMessageTone::Warn:
        icon = TD_WARNING_ICON;
        break;
    case Core::CoreMessageTone::Info:
        icon = TD_INFORMATION_ICON;
        break;
    }

    TASKDIALOGCONFIG task_dialog_config = {
        .cbSize = sizeof(TASKDIALOGCONFIG),
        .hwndParent = static_cast<HWND>(hwnd ? hwnd : g_main_ctx.hwnd),
        .pszWindowTitle = wtitle ? wtitle->c_str() : L"Information",
        .pszMainIcon = icon,
        .pszContent = wstr.c_str(),
        .cButtons = (UINT)buttons.size(),
        .pButtons = buttons.data(),
    };

    if (std::ranges::find(NO_DONT_ASK_AGAIN_IDS, id) == NO_DONT_ASK_AGAIN_IDS.end())
    {
        task_dialog_config.pszVerificationText = L"Don't show again";
    }

    if (wdetails)
    {
        task_dialog_config.dwFlags |= TDF_EXPAND_FOOTER_AREA;
        task_dialog_config.pszExpandedInformation = wdetails->c_str();
        task_dialog_config.pszExpandedControlText = L"Show details";
        task_dialog_config.pszCollapsedControlText = L"Hide details";
    }

    int pressed_button = -1;
    BOOL dont_show_again = false;
    const EmulationHold hold;
    const auto dialog_result =
        WinDarkMode::task_dialog_indirect(&task_dialog_config, &pressed_button, nullptr, &dont_show_again);
    const auto valid_choice =
        SUCCEEDED(dialog_result) && pressed_button >= 0 && static_cast<size_t>(pressed_button) < wchoices.size();

    if (valid_choice && dont_show_again && task_dialog_config.pszVerificationText)
    {
        dialog_choices.insert_or_assign(std::string(id), static_cast<size_t>(pressed_button));
        if (AppConfig::is_persistent_dialog_choice(id)) AppConfig::save();
    }

    g_view_logger->trace(L"[FrontendService] show_multiple_choice_dialog: '{}', manual answer: {}, dont show again: {}",
        wstr, valid_choice ? wchoices[pressed_button] : L"?", dont_show_again);

    return valid_choice ? static_cast<size_t>(pressed_button) : static_cast<size_t>(-1);
}

bool show_ask_dialog(
    std::string_view id, std::string_view str, std::optional<std::string_view> title, bool warning, void *hwnd)
{
    return show_multiple_choice_dialog(id, {"Yes", "No"}, str, title,
               warning ? Core::CoreMessageTone::Warn : Core::CoreMessageTone::Info, hwnd) == 0;
}

void show_dialog(std::string_view str, std::optional<std::string_view> title, Core::CoreMessageTone type, void *hwnd)
{
    int icon = 0;

    switch (type)
    {
    case Core::CoreMessageTone::Error:
        g_view_logger->error("[FrontendService] {}", str);
        icon = MB_ICONERROR;
        break;
    case Core::CoreMessageTone::Warn:
        g_view_logger->warn("[FrontendService] {}", str);
        icon = MB_ICONWARNING;
        break;
    case Core::CoreMessageTone::Info:
        g_view_logger->info("[FrontendService] {}", str);
        icon = MB_ICONINFORMATION;
        break;
    default:
        assert(false);
    }

    if (!g_config.silent_mode)
    {
        const EmulationHold hold;
        MessageBox(static_cast<HWND>(hwnd ? hwnd : g_main_ctx.hwnd), std::string(str).c_str(),
            title ? std::string(*title).c_str() : nullptr, icon);
    }
}

void show_notification(std::string_view id, std::string str, std::optional<std::string> title,
    Core::CoreMessageTone type, std::optional<std::string> subtitle)
{
    Toasts::show({.id = std::string(id),
        .content = std::move(str),
        .title = std::move(title),
        .tone = type,
        .subtitle = std::move(subtitle)});
}
} // namespace DialogService
