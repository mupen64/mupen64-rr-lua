/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include "WinDarkMode.h"
#include <Common.Views/IDialogService.hpp>
#include <components/Cheats.hpp>
#include <components/FilePicker.hpp>
#include <algorithm>
#include <fstream>
#include <stack>
#include <vector>

namespace
{
struct Row
{
    HWND toggle{}, heading{}, remove{}, name_label{}, name{}, code_label{}, code{};
    bool expanded = false;
};

struct DialogState
{
    std::vector<Row> rows;
    HWND add{}, apply{}, export_button{}, import_button{}, status{};
    wil::unique_hicon power_icon, delete_icon, add_icon, down_icon, up_icon;
    HIMAGELIST down_images{}, up_images{};

    ~DialogState()
    {
        if (down_images) ImageList_Destroy(down_images);
        if (up_images) ImageList_Destroy(up_images);
    }
    int scroll = 0;
};

int units(HWND hwnd, int value, bool vertical = false)
{
    RECT rect{0, 0, vertical ? 0 : value, vertical ? value : 0};
    MapDialogRect(hwnd, &rect);
    return vertical ? rect.bottom : rect.right;
}

HWND control(HWND parent, const char *type, const char *text, DWORD style, DWORD ex_style = 0)
{
    auto hwnd = CreateWindowEx(
        ex_style, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, parent, nullptr, g_main_ctx.hinst, nullptr);
    SendMessage(hwnd, WM_SETFONT, SendMessage(parent, WM_GETFONT, 0, 0), TRUE);
    return hwnd;
}

void set_heading_icon(const Row &row, const DialogState &state)
{
    BUTTON_IMAGELIST image{};
    image.himl = row.expanded ? state.up_images : state.down_images;
    image.uAlign = BUTTON_IMAGELIST_ALIGN_LEFT;
    image.margin.left = 4;
    image.margin.right = 4;
    SendMessage(row.heading, BCM_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(&image));
}

void refresh_icons(HWND hwnd, DialogState &state)
{
    const int size = MulDiv(16, GetDpiForWindow(hwnd), 96);
    const auto color = WinDarkMode::theme_data().text_1_color;
    auto power = load_tinted_png_icon(g_main_ctx.hinst, 29008, {size, size}, color);
    auto remove = load_tinted_png_icon(g_main_ctx.hinst, 29018, {size, size}, color);
    auto add = load_tinted_png_icon(g_main_ctx.hinst, 29019, {size, size}, color);
    auto down = load_tinted_png_icon(g_main_ctx.hinst, 29020, {size, size}, color);
    auto up = load_tinted_png_icon(g_main_ctx.hinst, 29021, {size, size}, color);
    auto down_images = ImageList_Create(size, size, ILC_COLOR32 | ILC_MASK, 1, 0);
    auto up_images = ImageList_Create(size, size, ILC_COLOR32 | ILC_MASK, 1, 0);
    if (down_images && down) ImageList_AddIcon(down_images, down.get());
    if (up_images && up) ImageList_AddIcon(up_images, up.get());
    const auto old_down = state.down_images;
    const auto old_up = state.up_images;
    state.down_images = down_images;
    state.up_images = up_images;
    for (const auto &row : state.rows)
    {
        SendMessage(row.toggle, BM_SETIMAGE, IMAGE_ICON, reinterpret_cast<LPARAM>(power.get()));
        SendMessage(row.remove, BM_SETIMAGE, IMAGE_ICON, reinterpret_cast<LPARAM>(remove.get()));
        set_heading_icon(row, state);
    }
    if (state.add) SendMessage(state.add, BM_SETIMAGE, IMAGE_ICON, reinterpret_cast<LPARAM>(add.get()));
    state.power_icon = std::move(power);
    state.delete_icon = std::move(remove);
    state.add_icon = std::move(add);
    state.down_icon = std::move(down);
    state.up_icon = std::move(up);
    if (old_down) ImageList_Destroy(old_down);
    if (old_up) ImageList_Destroy(old_up);
}

void layout(HWND hwnd, DialogState &state)
{
    RECT client{};
    GetClientRect(hwnd, &client);
    const int margin = units(hwnd, 7), gap = units(hwnd, 3, true);
    const int height = MulDiv(23, GetDpiForWindow(hwnd), 96);
    const int button = height;
    const int toggle_gap = units(hwnd, 1);
    const int width = std::max(1, static_cast<int>(client.right) - 2 * margin);
    const int details = 2 * units(hwnd, 10, true) + height + units(hwnd, 30, true) + 2 * gap;
    int status_height = 0;
    if (state.status)
    {
        const int padding = units(hwnd, 5);
        const int icon_size = MulDiv(16, GetDpiForWindow(hwnd), 96);
        RECT text_rect{0, 0, std::max(1, width - 3 * padding - icon_size), 0};
        const auto dc = GetDC(hwnd);
        const auto font = reinterpret_cast<HFONT>(SendMessage(hwnd, WM_GETFONT, 0, 0));
        const auto old_font = SelectObject(dc, font);
        const auto text = get_window_text(state.status).value_or("");
        DrawText(dc, text.c_str(), -1, &text_rect, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old_font);
        ReleaseDC(hwnd, dc);
        status_height = std::max(height, std::max(icon_size, static_cast<int>(text_rect.bottom)) + 2 * gap);
    }
    int total = margin + (state.status ? status_height + gap : 0) + 2 * height + gap + margin;
    for (const auto &row : state.rows) total += height + gap + (row.expanded ? details : 0);
    SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL};
    info.nMin = 0;
    info.nMax = std::max(0, total - 1);
    info.nPage = client.bottom;
    state.scroll = std::clamp(state.scroll, 0, std::max(0, total - static_cast<int>(client.bottom)));
    info.nPos = state.scroll;
    SetScrollInfo(hwnd, SB_VERT, &info, TRUE);
    int y = margin - state.scroll;
    // Moving overlapping child windows can copy pixels from other controls. Repaint the
    // finished layout together instead of preserving the old contents of each window.
    auto place = [](HWND child, int x, int top, int w, int h) {
        SetWindowPos(
            child, nullptr, x, top, std::max(1, w), h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | SWP_NOREDRAW);
    };
    if (state.status)
    {
        place(state.status, margin, y, width, status_height);
        y += status_height + gap;
    }
    for (auto &row : state.rows)
    {
        place(row.toggle, margin, y, button, height);
        place(row.heading, margin + button + toggle_gap, y, width - 2 * button - toggle_gap - gap, height);
        place(row.remove, margin + width - button, y, button, height);
        y += height + gap;
        for (auto child : {row.name_label, row.name, row.code_label, row.code})
            ShowWindow(child, row.expanded ? SW_SHOWNA : SW_HIDE);
        if (row.expanded)
        {
            const int label_height = units(hwnd, 10, true);
            place(row.name_label, margin, y, width, label_height);
            y += label_height;
            place(row.name, margin, y, width, height);
            y += height + gap;
            place(row.code_label, margin, y, width, label_height);
            y += label_height;
            const int code_height = units(hwnd, 30, true);
            place(row.code, margin, y, width, code_height);
            y += code_height + gap;
        }
    }
    place(state.add, margin, y, width, height);
    y += height + gap;
    place(state.apply, margin + width - units(hwnd, 50), y, units(hwnd, 50), height);
    place(state.import_button, margin + width - units(hwnd, 100) - gap, y, units(hwnd, 50), height);
    place(state.export_button, margin + width - units(hwnd, 150) - 2 * gap, y, units(hwnd, 50), height);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void add_row(HWND hwnd, DialogState &state, const Core::CoreCheat &cheat, bool expanded)
{
    Row row;
    row.expanded = expanded;
    row.toggle = control(hwnd, "BUTTON", "", BS_AUTOCHECKBOX | BS_PUSHLIKE | BS_ICON | WS_TABSTOP);
    row.heading = control(hwnd, "BUTTON", cheat.name.c_str(), BS_PUSHBUTTON | BS_LEFT | BS_VCENTER | WS_TABSTOP);
    row.remove = control(hwnd, "BUTTON", "", BS_PUSHBUTTON | BS_ICON | WS_TABSTOP);
    row.name_label = control(hwnd, "STATIC", "Name", 0);
    row.name = control(hwnd, "EDIT", cheat.name.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE);
    row.code_label = control(hwnd, "STATIC", "Cheat code", 0);
    row.code = control(hwnd, "EDIT", cheat.code.c_str(),
        ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE);
    SendMessage(row.toggle, BM_SETIMAGE, IMAGE_ICON, reinterpret_cast<LPARAM>(state.power_icon.get()));
    SendMessage(row.remove, BM_SETIMAGE, IMAGE_ICON, reinterpret_cast<LPARAM>(state.delete_icon.get()));
    SendMessage(row.toggle, BM_SETCHECK, cheat.active ? BST_CHECKED : BST_UNCHECKED, 0);
    if (state.status)
    {
        EnableWindow(row.toggle, FALSE);
        EnableWindow(row.remove, FALSE);
        SendMessage(row.name, EM_SETREADONLY, TRUE, 0);
        SendMessage(row.code, EM_SETREADONLY, TRUE, 0);
    }
    set_heading_icon(row, state);
    state.rows.push_back(row);
}

void destroy_row(const Row &row)
{
    for (auto child : {row.toggle, row.heading, row.remove, row.name_label, row.name, row.code_label, row.code})
        DestroyWindow(child);
}

INT_PTR CALLBACK dlgproc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto state = reinterpret_cast<DialogState *>(GetWindowLongPtr(hwnd, DWLP_USER));
    switch (message)
    {
    case WM_INITDIALOG: {
        state = new DialogState;
        SetWindowLongPtr(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        WinDarkMode::attach(hwnd);
        std::stack<std::vector<Core::CoreCheat>> overrides;
        g_main_ctx.core_ctx->cht_get_override_stack(overrides);
        if (!overrides.empty())
            state->status = control(hwnd, "STATIC", "Read-only: Cheats are overridden by the core.", SS_OWNERDRAW);
        std::vector<Core::CoreCheat> cheats;
        g_main_ctx.core_ctx->cht_get_list(cheats);
        for (const auto &cheat : cheats) add_row(hwnd, *state, cheat, false);
        state->add = control(hwnd, "BUTTON", "", BS_PUSHBUTTON | BS_ICON | WS_TABSTOP);
        SendMessage(state->add, BM_SETIMAGE, IMAGE_ICON, reinterpret_cast<LPARAM>(state->add_icon.get()));
        state->apply = control(hwnd, "BUTTON", "Apply", BS_PUSHBUTTON | WS_TABSTOP);
        state->export_button = control(hwnd, "BUTTON", "Export", BS_PUSHBUTTON | WS_TABSTOP);
        state->import_button = control(hwnd, "BUTTON", "Import", BS_PUSHBUTTON | WS_TABSTOP);
        if (state->status)
        {
            EnableWindow(state->add, FALSE);
            EnableWindow(state->apply, FALSE);
            EnableWindow(state->import_button, FALSE);
        }
        refresh_icons(hwnd, *state);
        layout(hwnd, *state);
        return TRUE;
    }
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        if (state && state->add) refresh_icons(hwnd, *state);
        break;
    case WM_DRAWITEM: {
        const auto item = reinterpret_cast<DRAWITEMSTRUCT *>(lParam);
        if (!state || !item || item->hwndItem != state->status) break;
        const auto &theme = WinDarkMode::theme_data();
        const auto blend = [](BYTE background, BYTE foreground) { return (3 * background + foreground) / 4; };
        const auto border_color = RGB(blend(GetRValue(theme.bg_color), GetRValue(theme.text_1_color)),
            blend(GetGValue(theme.bg_color), GetGValue(theme.text_1_color)),
            blend(GetBValue(theme.bg_color), GetBValue(theme.text_1_color)));
        const auto border = CreateSolidBrush(border_color);
        FillRect(item->hDC, &item->rcItem, theme.bg_brush);
        FrameRect(item->hDC, &item->rcItem, border);
        DeleteObject(border);
        const int padding = units(hwnd, 5);
        const int icon_size = MulDiv(16, GetDpiForWindow(hwnd), 96);
        const auto icon =
            reinterpret_cast<HICON>(LoadImage(nullptr, IDI_WARNING, IMAGE_ICON, icon_size, icon_size, LR_SHARED));
        DrawIconEx(item->hDC, item->rcItem.left + padding,
            item->rcItem.top + (item->rcItem.bottom - item->rcItem.top - icon_size) / 2, icon, icon_size, icon_size, 0,
            nullptr, DI_NORMAL);
        auto text_rect = item->rcItem;
        text_rect.left += 2 * padding + icon_size;
        text_rect.right -= padding;
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, theme.text_1_color);
        const auto font = reinterpret_cast<HFONT>(SendMessage(hwnd, WM_GETFONT, 0, 0));
        const auto old_font = SelectObject(item->hDC, font);
        const auto text = get_window_text(state->status).value_or("");
        auto measured = text_rect;
        DrawText(item->hDC, text.c_str(), -1, &measured, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        text_rect.top += (text_rect.bottom - text_rect.top - (measured.bottom - measured.top)) / 2;
        DrawText(item->hDC, text.c_str(), -1, &text_rect, DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(item->hDC, old_font);
        return TRUE;
    }
    case WM_SIZE:
        if (state) layout(hwnd, *state);
        return TRUE;
    case WM_VSCROLL:
        if (state)
        {
            SCROLLINFO info{sizeof(info), SIF_ALL};
            GetScrollInfo(hwnd, SB_VERT, &info);
            switch (LOWORD(wParam))
            {
            case SB_LINEUP:
                state->scroll -= units(hwnd, 18, true);
                break;
            case SB_LINEDOWN:
                state->scroll += units(hwnd, 18, true);
                break;
            case SB_PAGEUP:
                state->scroll -= info.nPage;
                break;
            case SB_PAGEDOWN:
                state->scroll += info.nPage;
                break;
            case SB_THUMBTRACK:
                state->scroll = info.nTrackPos;
                break;
            default:
                break;
            }
            layout(hwnd, *state);
        }
        return TRUE;
    case WM_MOUSEWHEEL:
        if (state)
        {
            state->scroll -= GET_WHEEL_DELTA_WPARAM(wParam) * units(hwnd, 54, true) / WHEEL_DELTA;
            layout(hwnd, *state);
        }
        return TRUE;
    case WM_COMMAND: {
        if (!state) break;
        if (LOWORD(wParam) == IDCANCEL && !lParam)
        {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        const auto source = reinterpret_cast<HWND>(lParam);
        if (HIWORD(wParam) == EN_CHANGE)
        {
            for (const auto &row : state->rows)
                if (source == row.name) SetWindowText(row.heading, get_window_text(row.name).value_or("").c_str());
            break;
        }
        if (HIWORD(wParam) != BN_CLICKED) break;
        if (source == state->import_button)
        {
            const auto path = FilePicker::show_open_dialog("o_cheats", hwnd, "*.cht");
            if (path.empty()) return TRUE;
            std::vector<Core::CoreCheat> imported;
            if (Cheats::import_file(path, &imported))
            {
                for (const auto &cheat : imported) add_row(hwnd, *state, cheat, false);
                layout(hwnd, *state);
            }
            return TRUE;
        }
        if (source == state->export_button)
        {
            const auto path = FilePicker::show_save_dialog("s_cheats", hwnd, "*.cht");
            if (path.empty()) return TRUE;
            std::ofstream file(path, std::ios::binary);
            file << g_main_ctx.core_ctx->cht_serialize(true);
            file.close();
            if (!file)
                DialogService::show_dialog("Could not write the cheat file.", "Cheats", Core::CoreMessageTone::Error);
            return TRUE;
        }
        if (source == state->add)
        {
            Core::CoreCheat cheat;
            add_row(hwnd, *state, cheat, true);
            state->scroll = INT_MAX;
            layout(hwnd, *state);
            SetFocus(state->rows.back().name);
            return TRUE;
        }
        if (source == state->apply)
        {
            std::vector<Core::CoreCheat> cheats;
            for (auto &row : state->rows)
            {
                Core::CoreCheat compiled;
                if (!g_main_ctx.core_ctx->cht_compile(get_window_text(row.code).value_or(""), compiled))
                {
                    row.expanded = true;
                    set_heading_icon(row, *state);
                    layout(hwnd, *state);
                    DialogService::show_dialog("Cheat code could not be compiled.\r\nVerify that the syntax is correct",
                        "Cheats", Core::CoreMessageTone::Error);
                    SetFocus(row.code);
                    return TRUE;
                }
                compiled.name = get_window_text(row.name).value_or("");
                compiled.active = SendMessage(row.toggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
                cheats.push_back(std::move(compiled));
            }
            g_main_ctx.core_ctx->cht_set_list(cheats);
            return TRUE;
        }
        for (size_t i = 0; i < state->rows.size(); ++i)
        {
            auto &row = state->rows[i];
            if (source == row.heading)
            {
                row.expanded = !row.expanded;
                set_heading_icon(row, *state);
                layout(hwnd, *state);
                return TRUE;
            }
            if (source == row.remove)
            {
                destroy_row(row);
                state->rows.erase(state->rows.begin() + i);
                layout(hwnd, *state);
                return TRUE;
            }
        }
        break;
    }
    case WM_CLOSE:
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    case WM_DESTROY:
        delete state;
        SetWindowLongPtr(hwnd, DWLP_USER, 0);
        return TRUE;
    default:
        break;
    }
    return FALSE;
}
} // namespace

void Cheats::show()
{
    DialogBox(g_main_ctx.hinst, MAKEINTRESOURCE(IDD_CHEATS), g_main_ctx.hwnd, dlgproc);
}

bool Cheats::import_file(const std::filesystem::path &path, std::vector<Core::CoreCheat> *imported)
{
    auto *core = g_main_ctx.core_ctx;
    if (core->cht_has_override())
    {
        DialogService::show_dialog(
            "Cheats cannot be changed while they are overridden by the core.", "Cheats", Core::CoreMessageTone::Error);
        return false;
    }
    std::vector<Core::CoreCheat> loaded;
    if (!core->cht_read_from_file(path, loaded))
    {
        DialogService::show_dialog("Could not read the cheat file.", "Cheats", Core::CoreMessageTone::Error);
        return false;
    }
    std::vector<Core::CoreCheat> cheats;
    core->cht_get_list(cheats);
    cheats.insert(cheats.end(), loaded.begin(), loaded.end());
    core->cht_set_list(cheats);
    if (imported) *imported = std::move(loaded);
    return true;
}
