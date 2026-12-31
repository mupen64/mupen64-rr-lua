/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <Common.Win32/Common.hpp>
#include <Common/IOUtils.hpp>
#include <shobjidl.h>
#include <spdlog/spdlog.h>

// NOTE: Fix for GCC
#if defined(__MINGW32__) && defined(__GNUC__) && !defined(__clang__)
#pragma push_macro("__annotation")
#ifndef __annotation
#define __annotation(...) ((void)0)
#endif
#endif
#include <wil/resource.h>
#if defined(__MINGW32__) && defined(__GNUC__) && !defined(__clang__)
#pragma pop_macro("__annotation")
#endif

#define ComboBox_ResetContentKeepEdit(hwnd)                                                                            \
    do                                                                                                                 \
    {                                                                                                                  \
        while (ComboBox_GetCount(hwnd) > 0) ComboBox_DeleteString(hwnd, 0);                                            \
    } while (0)

struct DWriteTextHitTestResult
{
    BOOL is_trailing_hit{};
    BOOL is_inside{};
    DWRITE_HIT_TEST_METRICS metrics{};
};

// Replacement IDWriteTextLayout::HitTestPoint for wine because it doesn't implement it yet :(
inline HRESULT hit_test_text_layout_point(IDWriteTextLayout *layout, UINT32 text_length, FLOAT x, FLOAT y,
    FLOAT layout_width, FLOAT layout_height, DWriteTextHitTestResult &result)
{
    if (!layout) return E_POINTER;

    result = {};
    result.is_inside = x >= 0 && y >= 0 && x <= layout_width && y <= layout_height;

    if (text_length == 0) return S_OK;

    float best_distance = std::numeric_limits<float>::infinity();
    UINT32 position = 0;
    const auto distance_to_axis = [](float value, float start, float end) {
        if (value < start) return start - value;
        if (value > end) return value - end;
        return 0.0f;
    };
    for (;;)
    {
        FLOAT caret_x = 0;
        FLOAT caret_y = 0;
        DWRITE_HIT_TEST_METRICS candidate{};
        const HRESULT hr = layout->HitTestTextPosition(position, FALSE, &caret_x, &caret_y, &candidate);
        if (FAILED(hr)) return hr;

        const float left = candidate.width > 0 ? candidate.left : caret_x;
        const float top = candidate.height > 0 ? candidate.top : caret_y;
        const float right = left + std::max(0.0f, candidate.width);
        const float bottom = top + std::max(0.0f, candidate.height);
        const float dx = distance_to_axis(x, left, right);
        const float dy = distance_to_axis(y, top, bottom);
        const float distance = (dx * dx) + (dy * dy);
        if (distance < best_distance)
        {
            best_distance = distance;
            result.metrics = candidate;
            const float midpoint = left + (std::max(0.0f, candidate.width) * 0.5f);
            result.is_trailing_hit = (candidate.bidiLevel & 1) ? x < midpoint : x >= midpoint;
        }

        if (position == text_length) break;
        const UINT32 advance = std::max(candidate.length, 1u);
        position += std::min(advance, text_length - position);
    }
    return S_OK;
}

/**
 * \brief Loads a bitmap resource and adds it to an image list using a colour key for transparency, then frees the
 * bitmap handle.
 * \param himl The image list to add the bitmap to.
 * \param hinst The module instance containing the bitmap resource.
 * \param id The resource identifier of the bitmap.
 * \param mask The colour to treat as transparent. Defaults to white.
 * \return The index of the newly added image, or -1 on failure.
 */
inline int ImageList_AddMaskedFromBitmap(HIMAGELIST himl, HINSTANCE hinst, int id, COLORREF mask = RGB(255, 255, 255))
{
    HBITMAP hbmp = LoadBitmap(hinst, MAKEINTRESOURCE(id));
    if (!hbmp) return -1;
    const int index = ImageList_AddMasked(himl, hbmp, mask);
    DeleteObject(hbmp);
    return index;
}

extern "C"
{
    /**
     * \brief The DLGTEMPLATEEX struct not included in the Windows SDK, as per Microsoft (cf.
     * https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgtemplateex).
     */
    struct DLGTEMPLATEEX
    {
        WORD dlgVer;
        WORD signature;
        DWORD helpID;
        DWORD exStyle;
        DWORD style;
        WORD cDlgItems;
        short x;
        short y;
        short cx;
        short cy;
        uint16_t *menu;
        uint16_t *windowClass;
        WCHAR *title;
        WORD pointsize;
        WORD weight;
        BYTE italic;
        BYTE charset;
        WCHAR *typeface;
    };
}

/**
 * \brief Records the execution time of a scope
 */
class ScopeTimer
{
  public:
    ScopeTimer(const std::string &name, spdlog::logger *logger)
    {
        m_name = name;
        m_logger = logger;
        m_start_time = std::chrono::steady_clock::now();
    }

    ~ScopeTimer() { print_duration(); }

    void print_duration() const { m_logger->info("[ScopeTimer] {}: {}ms", m_name.c_str(), momentary_ms()); }

    [[nodiscard]] int momentary_ms() const
    {
        return static_cast<int>((std::chrono::steady_clock::now() - m_start_time).count() / 1'000'000);
    }

  private:
    std::string m_name;
    spdlog::logger *m_logger;
    std::chrono::time_point<std::chrono::steady_clock> m_start_time;
};

/**
 * \brief Disables a window for the lifetime of this object.
 */
class WindowDisabler
{
  public:
    explicit WindowDisabler(const HWND hwnd) : m_hwnd(hwnd)
    {
        if (!IsWindow(hwnd))
        {
            m_hwnd = nullptr;
            return;
        }
        m_prev_enabled = IsWindowEnabled(m_hwnd);
        EnableWindow(hwnd, FALSE);
    }

    ~WindowDisabler()
    {
        if (IsWindow(m_hwnd))
        {
            EnableWindow(m_hwnd, m_prev_enabled);
        }
    }

  private:
    HWND m_hwnd{};
    bool m_prev_enabled{};
};

/**
 * \brief Gets the window to insert an owned popup after so it ends up directly above its owner, but below any other
 * windows that are above the owner.
 * \param popup The popup window handle. Must have an owner.
 * \return A value for the hWndInsertAfter parameter of SetWindowPos.
 */
inline HWND get_insert_after_for_owned_popup(const HWND popup)
{
    const HWND owner = GetWindow(popup, GW_OWNER);
    HWND above = GetWindow(owner, GW_HWNDPREV);
    if (above == popup) above = GetWindow(popup, GW_HWNDPREV);
    if (!above) return HWND_TOP;

    // NOTE: If the owner is the highest non-topmost window, HWND_TOP is already the right spot. Don't insert relative
    // to a topmost window, as that could affect the popup's own topmost state.
    const auto is_topmost = [](HWND hwnd) { return (GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    if (is_topmost(above) && !is_topmost(owner)) return HWND_TOP;

    return above;
}

inline RECT get_window_rect_client_space(HWND parent, HWND child)
{
    RECT offset_client = {0};
    MapWindowRect(child, parent, &offset_client);

    RECT client = {0};
    GetWindowRect(child, &client);

    return {offset_client.left, offset_client.top, offset_client.left + (client.right - client.left),
        offset_client.top + (client.bottom - client.top)};
}

/**
 * \brief Registers hover tooltips during dialog initialization. The dialog owns the tooltip window.
 * \param dialog The dialog window handle.
 * \param tips The UTF-8 tooltip text keyed by dialog item ID.
 * \param show_when_disabled IDs of fixed-position items that also need tooltips while disabled.
 */
inline void set_dlg_item_tooltips(
    HWND dialog, const std::map<int, std::string> &tips, std::initializer_list<int> show_when_disabled = {})
{
    if (tips.empty()) return;

    const auto tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, dialog, nullptr, GetModuleHandle(nullptr), nullptr);
    if (!tooltip) return;

    SendMessageW(tooltip, TTM_SETMAXTIPWIDTH, 0, 360);

    for (const auto &[id, text] : tips)
    {
        const auto control = GetDlgItem(dialog, id);
        if (!control) continue;

        auto wide_text = IOUtils::to_wide_string(text);
        if (wide_text.empty()) continue;

        TOOLINFOW tool{sizeof(tool)};
        tool.hwnd = dialog;
        tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        tool.uId = reinterpret_cast<UINT_PTR>(control);
        tool.lpszText = wide_text.data();
        SendMessageW(tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));

        // Mouse messages over disabled items are delivered to the dialog.
        if (std::find(show_when_disabled.begin(), show_when_disabled.end(), id) != show_when_disabled.end())
        {
            GetWindowRect(control, &tool.rect);
            MapWindowRect(HWND_DESKTOP, dialog, &tool.rect);
            tool.uFlags = TTF_SUBCLASS;
            tool.uId = id;
            SendMessageW(tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
        }
    }
}

/**
 * \brief Sets a statusbar's parts.
 * \param hwnd The statusbar window handle.
 * \param parts The parts to set, as a vector of widths in pixels.
 */
inline void set_statusbar_parts(HWND hwnd, std::vector<int32_t> parts)
{
    auto new_parts = parts;
    auto accumulator = 0;
    for (int i = 0; i < parts.size(); ++i)
    {
        accumulator += parts[i];
        new_parts[i] = accumulator;
    }
    SendMessage(hwnd, SB_SETPARTS, new_parts.size(), (LPARAM)new_parts.data());
}

/**
 * \brief Copies a string to the clipboard
 * \param owner The clipboard content's owner window
 * \param str The string to be copied
 * \param logger The logger used to report a copy failure
 */
inline void copy_to_clipboard(void *owner, const std::string &str, spdlog::logger &logger)
{
    OpenClipboard((HWND)owner);
    EmptyClipboard();
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (str.size() + 1) * sizeof(char));
    if (hg)
    {
        memcpy(GlobalLock(hg), str.c_str(), (str.size() + 1) * sizeof(char));
        GlobalUnlock(hg);
        SetClipboardData(CF_TEXT, hg);
        CloseClipboard();
        GlobalFree(hg);
    }
    else
    {
        logger.info("Failed to copy");
        CloseClipboard();
    }
}

/**
 * Gets the selected indicies of a listview.
 * \param hwnd Handle to a listview.
 * \return A vector containing the selected indicies.
 * \remark
 * https://github.com/dotnet/winforms/blob/c9a58e92a1d0140bb4f91691db8055bcd91524f8/src/System.Windows.Forms/src/System/Windows/Forms/Controls/ListView/ListView.SelectedListViewItemCollection.cs#L33
 */
inline std::vector<size_t> get_listview_selection(const HWND hwnd)
{
    const size_t count = ListView_GetSelectedCount(hwnd);

    std::vector<size_t> indicies(count);

    int display_index = -1;

    for (size_t i = 0; i < count; ++i)
    {
        const int fidx = ListView_GetNextItem(hwnd, display_index, LVNI_SELECTED);

        if (fidx > 0)
        {
            indicies[i] = fidx;
            display_index = fidx;
        }
    }

    return indicies;
}

/**
 * Shifts the listview selection by the specified amount. Retains sparse selections. Selections which fall outside the
 * bounds of the item range after shifting are dropped. \param hwnd Handle to a listview. \param offset The shift
 * amount.
 */
inline void shift_listview_selection(const HWND hwnd, const int32_t offset)
{
    auto raw_selection = get_listview_selection(hwnd);
    std::vector<int64_t> selection(raw_selection.begin(), raw_selection.end());

    for (const auto selected_index : selection)
    {
        ListView_SetItemState(hwnd, selected_index, 0, LVIS_SELECTED);
    }

    for (auto &selected_index : selection)
    {
        selected_index = std::max(selected_index + offset, static_cast<int64_t>(0));
    }

    for (const auto selected_index : selection)
    {
        ListView_SetItemState(hwnd, selected_index, LVIS_SELECTED, LVIS_SELECTED);
    }
}

/**
 * Sets the listview selection based on a vector of indicies.
 * \param hwnd Handle to a listview.
 * \param indicies A vector containing the selected indicies.
 */
inline void set_listview_selection(const HWND hwnd, const std::vector<size_t> indicies)
{
    if (!IsWindow(hwnd))
    {
        return;
    }

    auto selection = get_listview_selection(hwnd);

    for (const auto &idx : selection)
    {
        ListView_SetItemState(hwnd, idx, 0, LVIS_SELECTED);
    }

    for (const auto &idx : indicies)
    {
        ListView_SetItemState(hwnd, idx, LVIS_SELECTED, LVIS_SELECTED);
    }
}

/**
 * \brief Gets the path to the current user's desktop
 */
inline std::filesystem::path get_desktop_path()
{
    char path[MAX_PATH + 1] = {0};
    SHGetSpecialFolderPath(HWND_DESKTOP, path, CSIDL_DESKTOP, FALSE);
    return path;
}

/**
 * \brief Checks whether Windows uses the given executable by default for a file extension. Requires COM.
 */
inline bool is_default_file_handler(const wchar_t *extension, const std::wstring &exe_path)
{
    Microsoft::WRL::ComPtr<IApplicationAssociationRegistration> registration;
    if (FAILED(CoCreateInstance(CLSID_ApplicationAssociationRegistration, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(registration.GetAddressOf()))))
    {
        return false;
    }

    wchar_t *default_prog_id = nullptr;
    const auto result = registration->QueryCurrentDefault(extension, AT_FILEEXTENSION, AL_EFFECTIVE, &default_prog_id);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> prog_id(default_prog_id, CoTaskMemFree);
    if (FAILED(result) || !prog_id) return false;

    constexpr auto flags = static_cast<ASSOCF>(ASSOCF_INIT_FIXED_PROGID | ASSOCF_NOTRUNCATE | ASSOCF_NOFIXUPS);
    DWORD size = 0;
    if (AssocQueryStringW(flags, ASSOCSTR_EXECUTABLE, prog_id.get(), nullptr, nullptr, &size) != S_FALSE || size == 0)
    {
        return false;
    }

    std::wstring handler(size, L'\0');
    return AssocQueryStringW(flags, ASSOCSTR_EXECUTABLE, prog_id.get(), nullptr, handler.data(), &size) == S_OK &&
           CompareStringOrdinal(handler.c_str(), -1, exe_path.c_str(), -1, TRUE) == CSTR_EQUAL;
}

struct FileAssociationRegistration
{
    const wchar_t *extension;
    const wchar_t *prog_id;
    const wchar_t *file_type_name;
    const wchar_t *app_name;
    const wchar_t *app_description;
    const wchar_t *capabilities_key;
};

/**
 * \brief Registers an executable as a candidate handler for the current user.
 */
inline bool register_file_association(
    const FileAssociationRegistration &association, const std::wstring &exe_path, spdlog::logger &logger)
{
    const auto set_value = [&logger](const std::wstring &key, const wchar_t *name, const std::wstring &value) {
        const auto size = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
        const auto result = RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(), size);
        if (result != ERROR_SUCCESS) logger.warn("File association registration failed ({})", result);
        return result == ERROR_SUCCESS;
    };

    const auto prog_id_key = std::wstring(L"Software\\Classes\\") + association.prog_id;
    const std::wstring capabilities_key = association.capabilities_key;
    if (!set_value(prog_id_key, nullptr, association.file_type_name) ||
        !set_value(prog_id_key + L"\\shell\\open\\command", nullptr, L"\"" + exe_path + L"\" \"%1\"") ||
        !set_value(capabilities_key, L"ApplicationName", association.app_name) ||
        !set_value(capabilities_key, L"ApplicationDescription", association.app_description) ||
        !set_value(capabilities_key + L"\\FileAssociations", association.extension, association.prog_id) ||
        !set_value(L"Software\\RegisteredApplications", association.app_name, capabilities_key))
    {
        return false;
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

/**
 * \brief Opens Default Apps for the current user and falls back to the main Default Apps page.
 * \param registered_app_uri_name The URI-escaped RegisteredApplications value name.
 */
inline bool open_default_apps_settings(HWND owner, const std::wstring &registered_app_uri_name)
{
    const auto uri = L"ms-settings:defaultapps?registeredAppUser=" + registered_app_uri_name;
    const auto result = ShellExecuteW(owner, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) > 32) return true;

    const auto fallback = ShellExecuteW(owner, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(fallback) > 32;
}

/**
 * \brief Formats a duration into a string of format HH:MM:SS
 * \param seconds The duration in seconds
 * \return The formatted duration
 */
inline std::string format_duration(size_t seconds)
{
    char str[480] = {};
    sprintf(str, "%02zu:%02zu:%02zu", seconds / 3600, (seconds % 3600) / 60, seconds % 60);
    return str;
}

/**
 * \brief Formats an estimated duration into a friendly sentence.
 * \param seconds The estimated duration in seconds.
 * \return The formatted ETA.
 */
[[nodiscard]] inline std::string format_eta(double seconds)
{
    const auto total_seconds = std::lround(seconds);
    const auto hours = total_seconds / 3600;
    const auto minutes = (total_seconds / 60) % 60;
    const auto seconds_rem = total_seconds % 60;

    std::string str = "Estimated time remaining: ";
    if (hours > 0) std::format_to(std::back_inserter(str), "{} hour{} ", hours, hours == 1 ? "" : "s");
    if (hours > 0 || minutes > 0)
        std::format_to(std::back_inserter(str), "{} minute{} ", minutes, minutes == 1 ? "" : "s");
    std::format_to(std::back_inserter(str), "{} second{}", seconds_rem, seconds_rem == 1 ? "" : "s");
    return str;
}

/**
 * \brief Limits a string to a specific length, appending "..." if it exceeds the limit.
 * \param input The input string.
 * \param n The maximum length.
 * \return The limited string.
 */
[[nodiscard]] inline std::string limit_string(const std::string &input, const size_t n)
{
    if (input.size() <= n)
    {
        return input;
    }
    if (n <= 3)
    {
        return std::string(n, '.');
    }
    return input.substr(0, n - 3) + "...";
}

/**
 * \brief Loads a resource as a string.
 * \param id The resource id.
 * \param type The resource type.
 * \return The resource as a string, or an empty string if the resource could not be loaded.
 */
inline std::string load_resource_as_string(const int id, LPCSTR type)
{
    const HINSTANCE hinst = GetModuleHandle(nullptr);
    const HRSRC rc = FindResource(hinst, MAKEINTRESOURCE(id), type);
    if (!rc)
    {
        return "";
    }
    const HGLOBAL rc_data = LoadResource(hinst, rc);
    const auto size = SizeofResource(hinst, rc);
    const auto data = static_cast<const char *>(LockResource(rc_data));
    return std::string(data, size);
}

/**
 * \brief Loads a resource as an extended dialog template.
 * \param id The resource id.
 * \param dlg_template A pointer to a pointer that will receive the dialog template.
 * \return Whether the resource was successfully loaded.
 */
inline bool load_resource_as_dialog_template(const int id, DLGTEMPLATEEX **dlg_template)
{
    *dlg_template = nullptr;

    const HINSTANCE hinst = GetModuleHandle(nullptr);

    const HRSRC rc = FindResource(hinst, MAKEINTRESOURCE(id), RT_DIALOG);
    if (!rc)
    {
        return false;
    }

    const HGLOBAL rc_data = LoadResource(hinst, rc);
    if (!rc_data)
    {
        return false;
    }

    const auto data = static_cast<DLGTEMPLATEEX *>(LockResource(rc_data));
    if (!data)
    {
        return false;
    }

    *dlg_template = data;

    return true;
}

/**
 * \brief Formats a value according to short formatting rules.
 * \param value The value to format.
 * \return A formatted string representing the value in a short format (e.g., 1.23k for 1230).
 */
inline std::string format_short(const uint64_t value)
{
    if (value < 1'000) return std::to_string(value);

    auto str = std::format("{:.2f}k", (double)value / 1000.0);

    while (!str.empty() && str.find('.') < str.find('k') && (str.back() == '0' || str.back() == '.')) str.pop_back();

    return str;
}

/**
 * \brief Gets the text of a window.
 * \param hwnd The handle to the window.
 * \return The text of the window, or an empty optional if the operation failed.
 */
inline std::optional<std::string> get_window_text(const HWND hwnd)
{
    if (!IsWindow(hwnd))
    {
        return std::nullopt;
    }

    SetLastError(ERROR_SUCCESS);

    auto len = GetWindowTextLength(hwnd) + 1;

    if (len == 0)
    {
        if (GetLastError() != ERROR_SUCCESS)
        {
            return std::nullopt;
        }
        return "";
    }

    std::string str(len + 1, '\0');
    const int actual_length = GetWindowText(hwnd, str.data(), len + 1);
    str.resize(actual_length);

    return str;
}

/**
 * \brief Ensures that the specified index in the listbox is visible.
 * \param hwnd The handle to the listbox.
 * \param index The index to ensure is visible.
 */
inline void listbox_ensure_visible(const HWND hwnd, const int32_t index)
{
    const int sel = ListBox_GetCurSel(hwnd);

    if (sel == LB_ERR) return;

    const int top = ListBox_GetTopIndex(hwnd);

    RECT rc;
    GetClientRect(hwnd, &rc);

    const int item_height = ListBox_GetItemHeight(hwnd, 0);
    const int visible_count = (rc.bottom - rc.top) / item_height;

    if (sel < top || sel >= top + visible_count)
    {
        ListBox_SetTopIndex(hwnd, sel);
    }
}

inline LRESULT CALLBACK no_resize_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR ref_data)
{
    switch (msg)
    {
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, no_resize_subclass_proc, id);
        break;
    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProc(hwnd, msg, wparam, lparam);

        switch (hit)
        {
        case HTLEFT:
        case HTRIGHT:
        case HTTOP:
        case HTTOPLEFT:
        case HTTOPRIGHT:
        case HTBOTTOM:
        case HTBOTTOMLEFT:
        case HTBOTTOMRIGHT:
            return HTCLIENT;
        }

        return hit;
    }
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

inline void attach_no_resize_subproc(const HWND hwnd)
{
    SetWindowSubclass(hwnd, no_resize_subclass_proc, 0, 0);
}

/**
 * \brief Loads an embedded PNG as a scaled icon.
 * \param module The module containing the PNG as an RCDATA resource.
 * \param resource_id The resource identifier of the PNG.
 * \param size The icon dimensions in pixels; both must be positive.
 * \param tint If set, the color replacing the source RGB channels; source alpha is preserved.
 * \return An owning icon handle, or an empty handle on failure.
 * \remark GDI+ must be initialized. The icon uses premultiplied BGRA for DrawIconEx.
 */
inline wil::unique_hicon load_png_icon(
    HINSTANCE module, int resource_id, SIZE size, std::optional<COLORREF> tint = std::nullopt)
{
    if (size.cx <= 0 || size.cy <= 0) return {};
    const auto resource = FindResource(module, MAKEINTRESOURCE(resource_id), RT_RCDATA);
    if (!resource) return {};
    const auto data = LoadResource(module, resource);
    if (!data) return {};
    const auto bytes = static_cast<const BYTE *>(LockResource(data));
    if (!bytes) return {};
    Microsoft::WRL::ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(bytes, SizeofResource(module, resource)));
    if (!stream) return {};
    wil::unique_hicon icon;
    {
        const int width = size.cx;
        const int height = size.cy;
        Gdiplus::Bitmap source(stream.Get());
        if (source.GetLastStatus() != Gdiplus::Ok) return {};
        Gdiplus::Bitmap bitmap(width, height, PixelFormat32bppARGB);
        if (bitmap.GetLastStatus() != Gdiplus::Ok) return {};
        {
            Gdiplus::Graphics graphics(&bitmap);
            graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
            graphics.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
            graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            graphics.DrawImage(&source, 0, 0, width, height);
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        const auto color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        const auto mask = CreateBitmap(width, height, 1, 1, nullptr);
        if (color && mask)
        {
            // A zero AND mask lets DrawIconEx use the 32-bit alpha channel.
            const auto mask_dc = CreateCompatibleDC(nullptr);
            const auto old = SelectObject(mask_dc, mask);
            PatBlt(mask_dc, 0, 0, width, height, BLACKNESS);
            SelectObject(mask_dc, old);
            DeleteDC(mask_dc);
            auto pixels = static_cast<DWORD *>(bits);
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                {
                    Gdiplus::Color pixel;
                    bitmap.GetPixel(x, y, &pixel);
                    const DWORD alpha = pixel.GetAlpha();
                    const auto premultiply = [alpha](BYTE channel) { return (channel * alpha + 127) / 255; };
                    const COLORREF rgb = tint.value_or(pixel.ToCOLORREF());
                    pixels[y * width + x] = (alpha << 24) | (premultiply(GetRValue(rgb)) << 16) |
                                            (premultiply(GetGValue(rgb)) << 8) | premultiply(GetBValue(rgb));
                }
            ICONINFO icon_info{};
            icon_info.fIcon = TRUE;
            icon_info.hbmColor = color;
            icon_info.hbmMask = mask;
            icon.reset(CreateIconIndirect(&icon_info));
        }
        if (mask) DeleteObject(mask);
        if (color) DeleteObject(color);
    }
    return icon;
}

/**
 * \brief Loads an embedded PNG's alpha mask as a scaled, uniformly tinted icon.
 * \see load_png_icon
 */
inline wil::unique_hicon load_tinted_png_icon(HINSTANCE module, int resource_id, SIZE size, COLORREF tint)
{
    return load_png_icon(module, resource_id, size, tint);
}

/**
 * \brief Converts a bitmap with a white background into a Gdiplus::Bitmap with per-pixel
 * premultiplied alpha (PixelFormat32bppPARGB) by extracting alpha from the white matte.
 * \param hbmp_src The source bitmap.
 * \param invert Whether to invert the RGB channels before premultiplication.
 * \return A new Gdiplus::Bitmap, or nullptr on failure. The caller owns the returned object.
 */
inline Gdiplus::Bitmap *make_bitmap_alpha_from_white_matte(HBITMAP hbmp_src, bool invert = false)
{
    BITMAP bm{};
    if (!GetObject(hbmp_src, sizeof(bm), &bm)) return nullptr;

    const int w = bm.bmWidth;
    const int h = bm.bmHeight;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    std::vector<uint32_t> src(w * h);
    HDC hdc_screen = GetDC(nullptr);
    HDC hdc_src = CreateCompatibleDC(hdc_screen);
    HGDIOBJ old = SelectObject(hdc_src, hbmp_src);
    GetDIBits(hdc_src, hbmp_src, 0, h, src.data(), &bmi, DIB_RGB_COLORS);
    SelectObject(hdc_src, old);
    DeleteDC(hdc_src);
    ReleaseDC(nullptr, hdc_screen);

    auto *result = new Gdiplus::Bitmap(w, h, PixelFormat32bppPARGB);
    if (!result) return nullptr;

    Gdiplus::BitmapData bmd{};
    const Gdiplus::Rect full_rect(0, 0, w, h);
    if (result->LockBits(&full_rect, Gdiplus::ImageLockModeWrite, PixelFormat32bppPARGB, &bmd) != Gdiplus::Ok)
    {
        delete result;
        return nullptr;
    }

    for (int y = 0; y < h; ++y)
    {
        auto *row = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(bmd.Scan0) + y * bmd.Stride);
        for (int x = 0; x < w; ++x)
        {
            const uint32_t px = src[y * w + x];
            const uint8_t b_in = (px >> 0) & 0xFF;
            const uint8_t g_in = (px >> 8) & 0xFF;
            const uint8_t r_in = (px >> 16) & 0xFF;

            const uint8_t alpha = 255 - std::min({r_in, g_in, b_in});

            uint8_t r_out = 0;
            uint8_t g_out = 0;
            uint8_t b_out = 0;
            if (alpha > 0)
            {
                r_out = static_cast<uint8_t>(std::clamp((r_in - (255 - alpha)) * 255 / alpha, 0, 255));
                g_out = static_cast<uint8_t>(std::clamp((g_in - (255 - alpha)) * 255 / alpha, 0, 255));
                b_out = static_cast<uint8_t>(std::clamp((b_in - (255 - alpha)) * 255 / alpha, 0, 255));
            }

            if (invert)
            {
                r_out = 255 - r_out;
                g_out = 255 - g_out;
                b_out = 255 - b_out;
            }

            r_out = static_cast<uint8_t>(r_out * alpha / 255);
            g_out = static_cast<uint8_t>(g_out * alpha / 255);
            b_out = static_cast<uint8_t>(b_out * alpha / 255);

            row[x] = (static_cast<uint32_t>(alpha) << 24) | (static_cast<uint32_t>(r_out) << 16) |
                     (static_cast<uint32_t>(g_out) << 8) | static_cast<uint32_t>(b_out);
        }
    }

    result->UnlockBits(&bmd);
    return result;
}

/**
 * \brief Draws a bitmap resource into a DC with smooth transparency by extracting per-pixel
 * alpha from the white matte and scaling with high-quality bicubic interpolation via GDI+.
 * \param hdc The destination device context.
 * \param rc Destination rectangle; the bitmap is stretched to fill this area.
 * \param hinst The module instance containing the bitmap resource.
 * \param id The resource identifier of the bitmap.
 * \param invert Whether to invert the RGB channels before premultiplication.
 */
inline void draw_bitmap_transparent(HDC hdc, RECT rc, HINSTANCE hinst, int id, bool invert = false)
{
    HBITMAP hbmp_src = LoadBitmap(hinst, MAKEINTRESOURCE(id));
    if (!hbmp_src) return;

    Gdiplus::Bitmap *bmp = make_bitmap_alpha_from_white_matte(hbmp_src, invert);
    DeleteObject(hbmp_src);

    if (!bmp) return;

    Gdiplus::Graphics g(hdc);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

    const Gdiplus::RectF dest(static_cast<Gdiplus::REAL>(rc.left), static_cast<Gdiplus::REAL>(rc.top),
        static_cast<Gdiplus::REAL>(rc.right - rc.left), static_cast<Gdiplus::REAL>(rc.bottom - rc.top));

    g.DrawImage(bmp, dest);

    delete bmp;
}
