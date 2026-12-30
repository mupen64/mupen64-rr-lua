/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Views/Config.hpp"
#include "Common.Views/IDialogService.hpp"
#include "Common.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include "WinDarkMode.h"
#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <vector>
#include "Toasts.hpp"

namespace
{
using namespace Toasts;

constexpr int margin = 12;
constexpr int padding = 14;

constexpr int close_size = 24;
constexpr int close_top_offset = -4;
constexpr int icon_size = 16;
constexpr int gap = 8;
constexpr UINT close_button_id = IDC_TOAST_CLOSE;
constexpr UINT_PTR timer_id = 1;

struct ToastWindow
{
    std::string id;
    std::string title;
    std::string content;
    std::string subtitle;
    HFONT subtitle_font{};
    HICON icon{};
    HWND icon_hwnd{};
    HWND title_hwnd{};
    HWND content_hwnd{};
    HWND subtitle_hwnd{};
    HWND close_hwnd{};
    HWND silence_hwnd{};
    SIZE silence_size{};

    ~ToastWindow()
    {
        if (subtitle_font) DeleteObject(subtitle_font);
    }
};

RECT measure_subtitle(HDC dc, const ToastWindow &toast, int width, bool word_break = true)
{
    if (toast.subtitle.empty()) return {};
    RECT rect{0, 0, word_break ? width : 0, 0};
    const auto old_font = SelectObject(dc, toast.subtitle_font);
    DrawText(dc, toast.subtitle.c_str(), -1, &rect, DT_CALCRECT | DT_NOPREFIX | (word_break ? DT_WORDBREAK : 0));
    SelectObject(dc, old_font);
    return rect;
}

std::vector<HWND> toast_windows;

// TODO: Move this into some util file. There's really no appropriate place in our codebase for this as it stands
HICON icon_for_tone(const Core::CoreMessageTone tone)
{
    switch (tone)
    {
    case Core::CoreMessageTone::Error:
        return LoadIcon(nullptr, IDI_ERROR);
    case Core::CoreMessageTone::Info:
        return LoadIcon(nullptr, IDI_INFORMATION);
    case Core::CoreMessageTone::Warn:
    default:
        return LoadIcon(nullptr, IDI_WARNING);
    }
}

/**
 * \brief Gets the window to insert toasts after so they end up directly above the main window, but below its dialogs.
 */
HWND get_insert_after()
{
    HWND above = GetWindow(g_main_ctx.hwnd, GW_HWNDPREV);
    while (above && std::ranges::contains(toast_windows, above)) above = GetWindow(above, GW_HWNDPREV);

    if (!above) return HWND_TOP;

    // NOTE: If the main window is the highest non-topmost window, HWND_TOP is already the right spot. Don't insert
    // relative to a topmost window, as that could affect the toast's own topmost state.
    const auto is_topmost = [](HWND hwnd) { return (GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    if (is_topmost(above) && !is_topmost(g_main_ctx.hwnd)) return HWND_TOP;

    return above;
}

void relayout_impl()
{
    RECT client{};
    GetClientRect(g_main_ctx.hwnd, &client);

    const int client_width = static_cast<int>(client.right - client.left);
    const int max_width = std::max(1, client_width - 2 * margin);

    POINT origin{0, 0};
    ClientToScreen(g_main_ctx.hwnd, &origin);
    int y = origin.y + margin;

    const HWND insert_after = get_insert_after();

    for (const HWND hwnd : toast_windows)
    {
        if (!IsWindow(hwnd)) continue;

        RECT window_rect{};
        GetWindowRect(hwnd, &window_rect);

        const int width = std::min(static_cast<int>(window_rect.right - window_rect.left), max_width);
        const int height = static_cast<int>(window_rect.bottom - window_rect.top);
        const int x = origin.x + margin;

        SetWindowPos(hwnd, insert_after, x, y, width, height, SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        y += height + margin;
    }
}

void close_oldest_until_it_fits()
{
    RECT client{};
    GetClientRect(g_main_ctx.hwnd, &client);
    const int available_height = std::max(0, static_cast<int>(client.bottom - client.top) - 2 * margin);

    auto total_height = [] {
        int total = 0;
        for (const HWND hwnd : toast_windows)
        {
            RECT rect{};
            GetWindowRect(hwnd, &rect);
            total += rect.bottom - rect.top;
        }
        if (!toast_windows.empty()) total += static_cast<int>(toast_windows.size() - 1) * margin;
        return total;
    };

    while (toast_windows.size() > 1 && total_height() > available_height)
    {
        DestroyWindow(toast_windows.front());
    }
    relayout_impl();
}

INT_PTR CALLBACK toast_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    auto *toast = reinterpret_cast<ToastWindow *>(GetWindowLongPtr(hwnd, GWLP_USERDATA));

    switch (message)
    {
    case WM_INITDIALOG: {
        toast = reinterpret_cast<ToastWindow *>(lparam);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(toast));
        toast->icon_hwnd = GetDlgItem(hwnd, IDC_TOAST_ICON);
        toast->title_hwnd = GetDlgItem(hwnd, IDC_TOAST_TITLE);
        toast->content_hwnd = GetDlgItem(hwnd, IDC_TOAST_CONTENT);
        toast->subtitle_hwnd = GetDlgItem(hwnd, IDC_TOAST_SUBTITLE);
        toast->close_hwnd = GetDlgItem(hwnd, IDC_TOAST_CLOSE);
        toast->silence_hwnd = GetDlgItem(hwnd, IDC_TOAST_SILENCE);
        RECT silence_rect{};
        GetWindowRect(toast->silence_hwnd, &silence_rect);
        toast->silence_size = {silence_rect.right - silence_rect.left, silence_rect.bottom - silence_rect.top};
        SetDlgItemText(hwnd, IDC_TOAST_TITLE, toast->title.c_str());
        SetDlgItemText(hwnd, IDC_TOAST_CONTENT, toast->content.c_str());
        ShowWindow(toast->title_hwnd, toast->title.empty() ? SW_HIDE : SW_SHOW);
        ShowWindow(toast->subtitle_hwnd, toast->subtitle.empty() ? SW_HIDE : SW_SHOW);
        LOGFONT font{};
        GetObject(GetStockObject(DEFAULT_GUI_FONT), sizeof(font), &font);
        font.lfHeight = font.lfHeight * 85 / 100;
        toast->subtitle_font = CreateFontIndirect(&font);
        SendMessage(toast->title_hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        SendMessage(toast->content_hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        WinDarkMode::attach(hwnd, {.is_dialog = true});
        return FALSE;
    }
    case WM_SIZE: {
        if (!toast) break;
        const int width = LOWORD(lparam);
        const int height = HIWORD(lparam);
        const int silence_y = height - padding - toast->silence_size.cy;
        const int text_bottom = silence_y - gap;
        const int text_x = padding + icon_size + gap;
        const int text_width = std::max(1, width - text_x - close_size - padding - gap);
        const int title_height = !toast->title.empty() ? 16 : 0;
        SetWindowPos(toast->icon_hwnd, nullptr, padding, padding, icon_size, icon_size, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(toast->close_hwnd, nullptr, width - close_size - padding, padding + close_top_offset, close_size,
            close_size, SWP_NOZORDER | SWP_NOACTIVATE);
        if (toast->title_hwnd)
            SetWindowPos(
                toast->title_hwnd, nullptr, text_x, padding, text_width, title_height, SWP_NOZORDER | SWP_NOACTIVATE);
        const HDC dc = GetDC(hwnd);
        const int subtitle_height = measure_subtitle(dc, *toast, text_width).bottom;
        ReleaseDC(hwnd, dc);
        const int subtitle_space = subtitle_height ? subtitle_height + gap : 0;
        SetWindowPos(toast->content_hwnd, nullptr, text_x, padding + title_height, text_width,
            std::max(1, text_bottom - padding - title_height - subtitle_space), SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(toast->subtitle_hwnd, nullptr, text_x, text_bottom - subtitle_height, text_width, subtitle_height,
            SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(toast->silence_hwnd, nullptr, text_x, silence_y,
            std::min(static_cast<int>(toast->silence_size.cx), std::max(1, width - text_x - padding)),
            toast->silence_size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        return 0;
    }

    case WM_DRAWITEM: {
        const auto dis = reinterpret_cast<DRAWITEMSTRUCT *>(lparam);
        if (!toast || dis->CtlType != ODT_STATIC) return FALSE;
        if (dis->CtlID == IDC_TOAST_SUBTITLE)
        {
            const int saved_dc = SaveDC(dis->hDC);
            FillRect(dis->hDC, &dis->rcItem, WinDarkMode::theme_data().bg_brush);
            SelectObject(dis->hDC, toast->subtitle_font);
            SetTextColor(dis->hDC, GetSysColor(COLOR_GRAYTEXT));
            SetBkMode(dis->hDC, TRANSPARENT);
            RECT rect = dis->rcItem;
            DrawText(dis->hDC, toast->subtitle.c_str(), -1, &rect, DT_WORDBREAK | DT_NOPREFIX);
            RestoreDC(dis->hDC, saved_dc);
            return TRUE;
        }
        if (dis->CtlID != IDC_TOAST_ICON) return FALSE;

        DrawIconEx(
            dis->hDC, dis->rcItem.left, dis->rcItem.top, toast->icon, icon_size, icon_size, 0, nullptr, DI_NORMAL);
        return TRUE;
    }

    case WM_COMMAND:
        if (LOWORD(wparam) == close_button_id) DestroyWindow(hwnd);
        if (LOWORD(wparam) == IDC_TOAST_SILENCE && HIWORD(wparam) == BN_CLICKED && toast)
        {
            g_config.silenced_notifications[toast->id] = true;
            AppConfig::save();
            DestroyWindow(hwnd);
        }
        return 0;

    case WM_TIMER:
        if (wparam == timer_id) DestroyWindow(hwnd);
        return 0;

    case WM_NCDESTROY:
        KillTimer(hwnd, timer_id);
        std::erase(toast_windows, hwnd);
        delete toast;
        relayout_impl();
        return 0;
    }

    return FALSE;
}

void show_impl(const ToastData &data)
{

    auto toast = std::make_unique<ToastWindow>();
    toast->id = data.id;
    toast->title = data.title.value_or("");
    toast->content = data.content;
    toast->subtitle = data.subtitle.value_or("");
    toast->icon = icon_for_tone(data.tone);

    const HWND hwnd = CreateDialogParam(g_main_ctx.hinst, MAKEINTRESOURCE(IDD_TOAST), g_main_ctx.hwnd, toast_proc,
        reinterpret_cast<LPARAM>(toast.get()));
    if (!hwnd) return;
    toast_windows.push_back(hwnd);
    toast.release();

    RECT client{};
    GetClientRect(g_main_ctx.hwnd, &client);
    const int max_width = std::max(1, static_cast<int>(client.right - client.left) - 2 * margin);
    HDC dc = GetDC(hwnd);
    HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    const auto *created = reinterpret_cast<ToastWindow *>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    SelectObject(dc, font);

    RECT content_measure{};
    DrawText(dc, created->content.c_str(), -1, &content_measure, DT_CALCRECT | DT_NOPREFIX);
    SIZE title_size{};
    GetTextExtentPoint32(dc, created->title.c_str(), static_cast<int>(created->title.size()), &title_size);

    const int text_left_padding = padding + icon_size + gap;
    constexpr int text_right_padding = close_size + padding + gap;
    const auto subtitle_measure = measure_subtitle(dc, *created, 32767, false);
    const int desired_text_width = std::max({static_cast<int>(content_measure.right), static_cast<int>(title_size.cx),
        static_cast<int>(subtitle_measure.right)});
    const int desired_width = desired_text_width + text_left_padding + text_right_padding;
    const int minimum_width =
        text_left_padding + std::max(text_right_padding, static_cast<int>(created->silence_size.cx) + padding);
    const int width = std::min(max_width, std::max(minimum_width, desired_width));
    const int text_width = std::max(1, width - text_left_padding - text_right_padding);
    RECT text_rect{0, 0, text_width, 0};
    DrawText(dc, created->content.c_str(), -1, &text_rect, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    const int subtitle_height = measure_subtitle(dc, *created, text_width).bottom;
    ReleaseDC(hwnd, dc);

    const int title_height = created->title.empty() ? 0 : 16;
    const int subtitle_space = subtitle_height ? subtitle_height + gap : 0;
    const int content_height = std::max(icon_size, title_height + static_cast<int>(text_rect.bottom) + subtitle_space);
    const int height = content_height + gap + created->silence_size.cy + 2 * padding;
    SetWindowPos(hwnd, nullptr, 0, 0, width, height, SWP_NOZORDER | SWP_NOACTIVATE);

    auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(data.ttl).count();
    SetTimer(hwnd, timer_id, static_cast<UINT>(std::clamp<int64_t>(milliseconds, 1, UINT_MAX)), nullptr);
    close_oldest_until_it_fits();
}

} // namespace

namespace Toasts
{
void show(const ToastData &data)
{
    g_view_logger->info("Toast: id={}; title={}; content={}; subtitle={}; tone={}; ttl={}", data.id,
        data.title.value_or(""), data.content, data.subtitle.value_or(""), static_cast<uint8_t>(data.tone),
        data.ttl.count());

    bool show_as_dialog = false;
    g_main_ctx.dispatcher->invoke([&] {
        const auto silenced = g_config.silenced_notifications.find(data.id);
        if (silenced != g_config.silenced_notifications.end() && silenced->second) return;

        switch (g_config.toast_mode)
        {
        case Config::ToastMode::Window:
            show_impl(data);
            break;
        case Config::ToastMode::Dialog:
            show_as_dialog = true;
            break;
        }
    });

    if (show_as_dialog)
    {
        const auto fallback_content = data.subtitle && !data.subtitle->empty()
                                          ? std::format("{}\n\n{}", data.content, *data.subtitle)
                                          : data.content;
        DialogService::show_dialog(fallback_content, data.title, data.tone);
    }
}

void relayout()
{
    relayout_impl();
}
} // namespace Toasts
