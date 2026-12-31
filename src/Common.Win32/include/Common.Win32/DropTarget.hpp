/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common.Win32/Common.hpp>
#include <Common.Win32/WinUtils.hpp>
#include <WinDarkMode.h>
#include <ole2.h>
#include <algorithm>
#include <deque>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>

/**
 * \brief Attaches file drop handling and a hover guide to individual windows.
 * \remarks Call on the window's UI thread after OleInitialize. Attachments are removed when the window is destroyed.
 */
namespace DropTarget
{
struct Options
{
    std::wstring title;
    std::wstring caption;
    std::wstring filter;
    std::function<void(const std::filesystem::path &)> on_drop;
    std::function<bool(const std::filesystem::path &)> can_drop;
};

inline void relayout(HWND hwnd);
inline void detach(HWND hwnd);

namespace detail
{
inline constexpr auto context_property = L"Common.Win32.DropTarget";
inline constexpr auto overlay_class = L"Common.Win32.DropTarget.Overlay";
inline const UINT drop_message = RegisterWindowMessageW(L"Common.Win32.DropTarget.Drop");

class Target final : public IDropTarget
{
    LONG m_refs = 1;
    std::optional<std::filesystem::path> m_dragged_file;

    std::optional<std::filesystem::path> read_file(IDataObject *data) const
    {
        if (!data) return std::nullopt;
        FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM medium{};
        if (FAILED(data->GetData(&format, &medium))) return std::nullopt;
        std::optional<std::filesystem::path> path;
        if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal)
        {
            const auto drop = static_cast<HDROP>(medium.hGlobal);
            if (DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0) == 1)
            {
                const auto length = DragQueryFileW(drop, 0, nullptr, 0);
                std::wstring filename(length + 1, L'\0');
                if (length && DragQueryFileW(drop, 0, filename.data(), static_cast<UINT>(filename.size())) == length)
                {
                    filename.resize(length);
                    path = std::move(filename);
                }
            }
        }
        ReleaseStgMedium(&medium);
        if (path)
        {
            const auto attributes = GetFileAttributesW(path->c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) ||
                !PathMatchSpecW(path->filename().c_str(), options.filter.c_str()))
                path.reset();
        }
        return path;
    }

    bool accepts(const std::optional<std::filesystem::path> &path) const
    {
        return IsWindowEnabled(owner) && path && (!options.can_drop || options.can_drop(*path));
    }

  public:
    HWND owner{};
    HWND overlay{};
    Options options;
    std::deque<std::filesystem::path> pending;

    Target(HWND hwnd, Options value) : owner(hwnd), options(std::move(value)) {}

    ~Target()
    {
        if (IsWindow(overlay)) DestroyWindow(overlay);
    }

    void layout(bool show = false)
    {
        if (!show && !IsWindowVisible(overlay)) return;
        RECT client{};
        GetClientRect(owner, &client);
        POINT origin{};
        ClientToScreen(owner, &origin);
        RECT previous{};
        GetWindowRect(overlay, &previous);
        const bool resized =
            previous.right - previous.left != client.right || previous.bottom - previous.top != client.bottom;
        if (!show && !resized && previous.left == origin.x && previous.top == origin.y) return;
        SetWindowPos(overlay, get_insert_after_for_owned_popup(overlay), origin.x, origin.y, client.right,
            client.bottom, SWP_NOACTIVATE | SWP_NOOWNERZORDER | (show ? SWP_SHOWWINDOW : SWP_NOZORDER));
        if (show || resized) InvalidateRect(overlay, nullptr, FALSE);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **object) override
    {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDropTarget) return E_NOINTERFACE;
        *object = static_cast<IDropTarget *>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_refs); }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto refs = InterlockedDecrement(&m_refs);
        if (!refs) delete this;
        return refs;
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD, POINTL, DWORD *effect) override
    {
        if (!effect) return E_INVALIDARG;
        m_dragged_file = read_file(data);
        if (IsWindowEnabled(owner)) layout(true);
        *effect = accepts(m_dragged_file) ? *effect & DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD *effect) override
    {
        if (!effect) return E_INVALIDARG;
        if (IsWindowEnabled(owner) && !IsWindowVisible(overlay)) layout(true);
        *effect = accepts(m_dragged_file) ? *effect & DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragLeave() override
    {
        ShowWindow(overlay, SW_HIDE);
        m_dragged_file.reset();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject *data, DWORD, POINTL, DWORD *effect) override
    {
        if (!effect) return E_INVALIDARG;
        const bool can_copy = (*effect & DROPEFFECT_COPY) != 0;
        DragLeave();
        *effect = DROPEFFECT_NONE;
        const auto path = read_file(data);
        if (!can_copy || !accepts(path)) return S_OK;
        pending.push_back(*path);
        if (PostMessage(owner, drop_message, 0, 0))
            *effect = DROPEFFECT_COPY;
        else
            pending.pop_back();
        return S_OK;
    }
};

inline LRESULT CALLBACK overlay_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    auto *target = reinterpret_cast<Target *>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    switch (message)
    {
    case WM_NCCREATE:
        target = static_cast<Target *>(reinterpret_cast<CREATESTRUCT *>(lparam)->lpCreateParams);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(target));
        break;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        RECT client{};
        GetClientRect(hwnd, &client);
        const auto &theme = WinDarkMode::theme_data();
        FillRect(dc, &client, theme.bg_brush);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, theme.text_1_color);
        auto font = reinterpret_cast<HFONT>(SendMessage(target->owner, WM_GETFONT, 0, 0));
        if (!font) font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        const auto old_font = SelectObject(dc, font);
        TEXTMETRIC metrics{};
        GetTextMetrics(dc, &metrics);
        const int margin = metrics.tmHeight;
        const auto width = std::max<LONG>(1, client.right - 2 * margin);
        const auto guide = target->options.title + L"\n\n" + target->options.caption;
        const UINT flags = DT_CENTER | DT_WORDBREAK | DT_NOPREFIX;
        RECT text{0, 0, width, 0};
        DrawTextW(dc, guide.c_str(), -1, &text, flags | DT_CALCRECT);
        const auto top = std::max<LONG>(margin, (client.bottom - text.bottom) / 2);
        text = {margin, top, margin + width, top + text.bottom};
        DrawTextW(dc, guide.c_str(), -1, &text, flags);
        SelectObject(dc, old_font);
        EndPaint(hwnd, &paint);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

inline Target *context(HWND hwnd)
{
    return static_cast<Target *>(GetPropW(hwnd, context_property));
}

inline LRESULT CALLBACK owner_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR)
{
    if (message == WM_NCDESTROY)
        detach(hwnd);
    else if (message == WM_ENABLE && !wparam)
    {
        if (auto *target = context(hwnd)) ShowWindow(target->overlay, SW_HIDE);
    }
    else if (message == drop_message)
    {
        if (auto *target = context(hwnd); target && !target->pending.empty())
        {
            auto path = std::move(target->pending.front());
            target->pending.pop_front();
            // The callback may destroy the window and its attachment.
            const auto callback = target->options.on_drop;
            callback(path);
        }
        return 0;
    }
    return DefSubclassProc(hwnd, message, wparam, lparam);
}
} // namespace detail

/**
 * \brief Updates the overlay position and size for the specified window.
 */
inline void relayout(HWND hwnd)
{
    auto *target = detail::context(hwnd);
    if (target) target->layout();
}

/**
 * \brief Removes the specified window's drop handler and overlay.
 */
inline void detach(HWND hwnd)
{
    auto *target = static_cast<detail::Target *>(RemovePropW(hwnd, detail::context_property));
    if (!target) return;
    RemoveWindowSubclass(hwnd, detail::owner_proc, 0);
    RevokeDragDrop(hwnd);
    target->Release();
}

/**
 * \brief Attaches a drop handler and guide. Rejects multiple files, folders and files outside the filter.
 * \returns False if attachment fails or the window already has an attachment.
 */
inline bool attach(HWND hwnd, Options options)
{
    if (!IsWindow(hwnd) || detail::context(hwnd) || options.filter.empty() || !options.on_drop) return false;
    WNDCLASSW wc{};
    wc.lpfnWndProc = detail::overlay_proc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpszClassName = detail::overlay_class;
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    auto *target = new detail::Target(hwnd, std::move(options));
    target->overlay = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        detail::overlay_class, L"", WS_POPUP, 0, 0, 0, 0, hwnd, nullptr, wc.hInstance, target);
    if (!target->overlay || !SetLayeredWindowAttributes(target->overlay, 0, 240, LWA_ALPHA) ||
        !SetPropW(hwnd, detail::context_property, target) || !SetWindowSubclass(hwnd, detail::owner_proc, 0, 0) ||
        FAILED(RegisterDragDrop(hwnd, target)))
    {
        RemoveWindowSubclass(hwnd, detail::owner_proc, 0);
        RemovePropW(hwnd, detail::context_property);
        target->Release();
        return false;
    }
    return true;
}
} // namespace DropTarget
