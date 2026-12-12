/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Main.hpp"
#include <WinDarkMode.h>
#include <components/TextEditDialog.hpp>
#include <optional>

struct TextEditDialogContext
{
    TextEditDialog::Params params{};
};

static TextEditDialogContext g_ctx{};

static INT_PTR CALLBACK about_dlg_proc(const HWND hwnd, const UINT message, const WPARAM w_param, LPARAM)
{
    switch (message)
    {
    case WM_INITDIALOG:
        SetWindowText(hwnd, g_ctx.params.caption.c_str());
        SetWindowText(GetDlgItem(hwnd, IDC_EDIT), g_ctx.params.text.c_str());
        Edit_SetReadOnly(GetDlgItem(hwnd, IDC_EDIT), g_ctx.params.readonly ? TRUE : FALSE);
        SetFocus(GetDlgItem(hwnd, IDC_EDIT));
        WinDarkMode::attach(hwnd, {.is_dialog = true});
        return FALSE;
    case WM_DESTROY:
        g_ctx.params.text = get_window_text(GetDlgItem(hwnd, IDC_EDIT)).value_or("");
        break;
    case WM_CLOSE:
        EndDialog(hwnd, IDCANCEL);
        break;
    case WM_COMMAND:
        switch (LOWORD(w_param))
        {
        case IDOK:
            EndDialog(hwnd, IDOK);
            break;
        case IDCANCEL:
            EndDialog(hwnd, IDCANCEL);
            break;
        default:
            break;
        }
        break;
    default:
        return FALSE;
    }
    return TRUE;
}

std::optional<std::string> TextEditDialog::show(const Params &params)
{
    g_ctx = {};
    g_ctx.params = params;

    const auto result = DialogBox(g_main_ctx.hinst, MAKEINTRESOURCE(IDD_TEXT_EDIT), params.parent_hwnd, about_dlg_proc);

    if (result == IDCANCEL)
    {
        return std::nullopt;
    }

    return g_ctx.params.text;
}
