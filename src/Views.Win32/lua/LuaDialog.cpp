/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/LuaThread.hpp>
#include "Common.Views/Config.hpp"
#include "Common.Win32/ResizeAnchor.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Main.hpp"
#include "WinDarkMode.h"
#include "lua/LuaRealm.hpp"
#include "lua/LuaTypes.hpp"
#include <Common.Views/Messages.hpp>
#include <algorithm>
#include <array>
#include <commctrl.h>
#include <components/FilePicker.hpp>
#include <components/ReorderableListView.hpp>
#include <cstddef>
#include <filesystem>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaDialog.hpp>
#include <memory>
#include <string>
#include <vector>
#include <wil/resource.h>

// wParam: either nullptr, or a pointer to a InstanceContext whose running state has changed
#define MUPM_RUNNING_STATE_CHANGED (WM_USER + 24)

#define MUPM_REBUILD_INSTANCE_LIST (WM_USER + 25)

struct InstanceContext : std::enable_shared_from_this<InstanceContext>
{
    HWND hwnd{};
    std::filesystem::path typed_path{};
    std::string logs{};
    std::filesystem::path running_path{};
    size_t start_id{};
    bool running{};
    /// @thread_owner{lua_thread}
    std::weak_ptr<LuaRealm> env{};

    [[nodiscard]] bool trusted() const { return g_config.trusted_lua_paths.contains(typed_path.string()); }
};

struct DialogState
{
    HWND mgr_hwnd{};
    HWND lv_hwnd{};
    HWND inst_hwnd{};
    HWND placeholder_hwnd{};
    RECT initial_rect{};
    wil::unique_hicon running_icon{};
    wil::unique_hicon trusted_icon{};
    int icon_size{};
    int icon_label_gap{};
    std::vector<std::shared_ptr<InstanceContext>> stored_contexts{};
};

static DialogState g_dlg{};
static std::vector<std::shared_ptr<InstanceContext>> g_lua_instance_wnd_ctxs{};

static void refresh_script_icons(HWND list)
{
    const auto dpi = GetDpiForWindow(list);
    const int size = MulDiv(16, dpi, 96);
    if (size != g_dlg.icon_size || !ListView_GetImageList(list, LVSIL_SMALL))
    {
        const auto indent_images = ImageList_Create(1, size, ILC_COLOR32, 1, 0);
        if (!indent_images) return;
        const wil::unique_himagelist old_images(ListView_SetImageList(list, indent_images, LVSIL_SMALL));
    }
    const bool dark = WinDarkMode::effective_theme() == WinDarkMode::EffectiveTheme::Dark;
    const auto running_color = dark ? RGB(255, 255, 255) : RGB(0, 0, 0);
    g_dlg.running_icon = load_tinted_png_icon(g_main_ctx.hinst, 29002, {size, size}, running_color);
    g_dlg.trusted_icon = load_tinted_png_icon(g_main_ctx.hinst, 29022, {size, size}, RGB(224, 169, 0));
    g_dlg.icon_size = size;
    g_dlg.icon_label_gap = MulDiv(4, dpi, 96);
    InvalidateRect(list, nullptr, FALSE);
}

static std::array<HICON, 2> script_icons(const InstanceContext &ctx)
{
    return {ctx.running ? g_dlg.running_icon.get() : nullptr, ctx.trusted() ? g_dlg.trusted_icon.get() : nullptr};
}

static int script_icon_indent(const std::array<HICON, 2> &icons)
{
    const int count = static_cast<int>(icons.size() - std::ranges::count(icons, HICON{}));
    return count ? count * g_dlg.icon_size + g_dlg.icon_label_gap : 0;
}

static void draw_script_icons(HWND list, HDC dc, int index, const InstanceContext &ctx)
{
    const auto icons = script_icons(ctx);
    const int indent = script_icon_indent(icons);
    if (!indent) return;

    RECT label{};
    if (!ListView_GetItemRect(list, index, &label, LVIR_LABEL)) return;

    const int size = g_dlg.icon_size;
    int x = label.left - indent;
    const int y = label.top + (label.bottom - label.top - size) / 2;
    for (const auto icon : icons)
    {
        if (!icon) continue;
        DrawIconEx(dc, x, y, icon, size, size, 0, nullptr, DI_NORMAL);
        x += size;
    }
}

static void draw_visible_script_icons(HWND list, HDC dc)
{
    const int first = std::max(0, ListView_GetTopIndex(list));
    const int end =
        std::min(first + ListView_GetCountPerPage(list) + 1, static_cast<int>(g_lua_instance_wnd_ctxs.size()));
    for (int i = first; i < end; ++i) draw_script_icons(list, dc, i, *g_lua_instance_wnd_ctxs[i]);
}

static LRESULT CALLBACK script_list_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR)
{
    if (msg == WM_PAINT)
    {
        RECT repaint{};
        if (!GetUpdateRect(hwnd, &repaint, FALSE)) return DefSubclassProc(hwnd, msg, wparam, lparam);

        RECT client{};
        GetClientRect(hwnd, &client);
        repaint.left = client.left;
        repaint.right = client.right;
        InvalidateRect(hwnd, &repaint, TRUE);

        const auto result = DefSubclassProc(hwnd, msg, wparam, lparam);
        if (const auto dc = GetDC(hwnd))
        {
            IntersectClipRect(dc, repaint.left, repaint.top, repaint.right, repaint.bottom);
            draw_visible_script_icons(hwnd, dc);
            ReleaseDC(hwnd, dc);
        }
        return result;
    }

    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, script_list_subclass_proc, id);
    const auto result = DefSubclassProc(hwnd, msg, wparam, lparam);
    if (msg == WM_PRINTCLIENT && wparam) draw_visible_script_icons(hwnd, reinterpret_cast<HDC>(wparam));
    if (msg == WM_THEMECHANGED || msg == WM_DPICHANGED_AFTERPARENT) refresh_script_icons(hwnd);
    return result;
}

/**
 * \brief Updates the config's lua_paths field to match the local Lua instances.
 */
static void update_config_paths()
{
    // Prevent updating config paths while the application is exiting so we don't write an empty list :P
    if (g_main_ctx.exiting) return;

    std::vector<std::filesystem::path> paths;
    paths.reserve(g_lua_instance_wnd_ctxs.size());

    for (auto it = g_lua_instance_wnd_ctxs.rbegin(); it != g_lua_instance_wnd_ctxs.rend(); ++it)
    {
        paths.push_back((*it)->typed_path);
    }

    if (paths == g_config.lua_paths) return;

    g_config.lua_paths = std::move(paths);
    g_main_ctx.dispatcher->post(AppConfig::save);
}

/**
 * \brief Selects the specified instance in the manager dialog.
 */
static void select_instance(const InstanceContext &ctx)
{
    if (!IsWindow(g_dlg.mgr_hwnd))
    {
        return;
    }

    set_listview_selection(g_dlg.lv_hwnd, {0});
    SendMessage(g_dlg.mgr_hwnd, WM_COMMAND, MAKEWPARAM(IDC_INSTANCES, LBN_SELCHANGE), 0);
}

/**
 * \brief Prints text to an instance.
 */
static void print(InstanceContext &ctx, const std::string &text)
{
    constexpr auto max_buffer = 0x7000;

    if (IsWindow(ctx.hwnd))
    {
        HWND con_wnd = GetDlgItem(ctx.hwnd, IDC_LOG);
        SetWindowRedraw(con_wnd, false);
        int length = GetWindowTextLength(con_wnd);
        if (length >= max_buffer)
        {
            SendMessage(con_wnd, EM_SETSEL, 0, length / 2);
            SendMessage(con_wnd, EM_REPLACESEL, false, (LPARAM) "");
            length = GetWindowTextLength(con_wnd);
        }
        SendMessage(con_wnd, EM_SETSEL, length, length);
        SendMessage(con_wnd, EM_REPLACESEL, false, (LPARAM)text.c_str());
        SetWindowRedraw(con_wnd, true);

        SendMessage(con_wnd, EM_SCROLLCARET, 0, 0);
    }

    ctx.logs += text;

    if (ctx.logs.size() > max_buffer)
    {
        ctx.logs.erase(0, ctx.logs.size() - max_buffer);
    }
}

static void update_running_state(const InstanceContext &ctx)
{
    PostMessage(ctx.hwnd, MUPM_RUNNING_STATE_CHANGED, 0, 0);
    PostMessage(g_dlg.mgr_hwnd, MUPM_REBUILD_INSTANCE_LIST, 0, 0);
}

static void stop_realm(InstanceContext &ctx)
{
    if (const auto realm = ctx.env.lock()) realm->stop();
}

static void stop(InstanceContext &ctx)
{
    ++ctx.start_id;
    ctx.running = false;
    ctx.running_path.clear();
    update_running_state(ctx);
    LuaThread::post([ctx = ctx.shared_from_this()] { stop_realm(*ctx); });
}

static void start(InstanceContext &ctx, const std::filesystem::path &path)
{
    if (g_main_ctx.exiting) return;

    const auto id = ++ctx.start_id;
    ctx.running = true;
    ctx.running_path = path;
    update_running_state(ctx);

    LuaThread::post([ctx = ctx.shared_from_this(), id, path, trusted = ctx.trusted()] {
        stop_realm(*ctx);
        const auto weak = ctx->weak_from_this();
        const auto realm = LuaRealm::create(
            path,
            [weak, id](const LuaRealm *) {
                if (const auto ctx = weak.lock()) ctx->env.reset();
                g_main_ctx.dispatcher->post([weak, id] {
                    if (const auto ctx = weak.lock(); ctx && ctx->start_id == id)
                    {
                        ctx->running = false;
                        ctx->running_path.clear();
                        update_running_state(*ctx);
                    }
                });
            },
            [weak](const LuaRealm *, const std::string &text) {
                LuaThread::on_ui([&] {
                    if (const auto ctx = weak.lock()) print(*ctx, text);
                });
            });
        ctx->env = realm;
        LuaRealmManager::instance().add(realm);

        const auto result = realm->start(trusted);
        if (!result)
        {
            realm->print(realm.get(), result.error());
            return;
        }

        g_main_ctx.dispatcher->post([path] { Messenger::broadcast<Messenger::Message::ScriptStarted>(path); });
    });
}

/**
 * \brief Inserts an instance to the front of the list of Lua instances, and returns a pointer to the context.
 */
static std::shared_ptr<InstanceContext> add_instance(const std::filesystem::path &path)
{
    const auto ctx = std::make_shared<InstanceContext>();
    ctx->typed_path = path;

    g_lua_instance_wnd_ctxs.insert(g_lua_instance_wnd_ctxs.begin(), ctx);

    if (!IsWindow(g_dlg.mgr_hwnd))
    {
        return ctx;
    }

    SendMessage(g_dlg.mgr_hwnd, MUPM_REBUILD_INSTANCE_LIST, 0, 0);

    return ctx;
}

/**
 * \brief Performs the same operation as `add_instance`, but also selects the newly added instance in the manager
 * dialog.
 */
static std::shared_ptr<InstanceContext> add_and_select_instance(const std::filesystem::path &path)
{
    const auto ctx = add_instance(path);
    update_config_paths();

    select_instance(*ctx);

    return ctx;
}

/**
 * \brief Swaps the positions of two Lua instances in the list.
 * \param from The index of the instance to move.
 * \param to The index to move the instance to.
 */
static void move_instance_in_list(size_t from, size_t to)
{
    if (from >= g_lua_instance_wnd_ctxs.size() || to >= g_lua_instance_wnd_ctxs.size() || to < 0)
    {
        return;
    }

    const auto ctx = g_lua_instance_wnd_ctxs[from];
    g_lua_instance_wnd_ctxs.erase(g_lua_instance_wnd_ctxs.begin() + from);
    g_lua_instance_wnd_ctxs.insert(g_lua_instance_wnd_ctxs.begin() + to, ctx);

    update_config_paths();
    PostMessage(g_dlg.mgr_hwnd, MUPM_REBUILD_INSTANCE_LIST, 0, 0);
}

/**
 * \brief Destroys the placeholder dialog if it exists, removing its anchors from the manager dialog.
 */
static void destroy_placeholder_dialog(DialogState &dlg)
{
    if (!IsWindow(dlg.placeholder_hwnd))
    {
        return;
    }

    ResizeAnchor::remove_anchor(dlg.mgr_hwnd, dlg.placeholder_hwnd);
    DestroyWindow(dlg.placeholder_hwnd);
    dlg.placeholder_hwnd = nullptr;
}

/**
 * \brief Creates the placeholder dialog that is shown when no Lua instance is selected, destroying any existing
 * placeholder dialog first.
 */
static void create_placeholder_dialog(DialogState &dlg)
{
    destroy_placeholder_dialog(dlg);

    dlg.placeholder_hwnd =
        CreateDialog(g_main_ctx.hinst, MAKEINTRESOURCE(IDD_LUA_INSTANCE_PLACEHOLDER), dlg.mgr_hwnd, nullptr);
    SetWindowPos(
        dlg.placeholder_hwnd, nullptr, dlg.initial_rect.right, 0, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW);
    ResizeAnchor::add_anchors(
        dlg.mgr_hwnd, {{dlg.placeholder_hwnd, ResizeAnchor::full_anchor | ResizeAnchor::invalidate_erase}});
    ResizeAnchor::add_anchors(dlg.placeholder_hwnd,
        {{GetDlgItem(dlg.placeholder_hwnd, IDC_STATIC), ResizeAnchor::full_anchor | ResizeAnchor::invalidate_erase}});
    WinDarkMode::attach(dlg.placeholder_hwnd);
}

/**
 * \brief Adds recent scripts to the instance list. If the script is already in the list, it will not be added again.
 */
static void add_recent_scripts_to_instance_list()
{
    for (const auto &path : g_config.recent_lua_script_paths)
    {
        const bool already_present = std::ranges::find_if(g_lua_instance_wnd_ctxs, [&](const auto &ctx) {
            return ctx->typed_path == path;
        }) != g_lua_instance_wnd_ctxs.end();

        if (!already_present)
        {
            add_instance(path);
        }
    }
    update_config_paths();
}

/**
 * \brief Adds a new Lua instance and starts it immediately. Shows the Lua dialog if it is not already visible.
 */
static void add_and_start(const std::filesystem::path &path)
{
    LuaDialog::show();
    const auto ctx = add_and_select_instance(path);
    start(*ctx, path);
}

static bool instance_context_alive(const InstanceContext *ctx)
{
    return ctx && std::ranges::any_of(g_lua_instance_wnd_ctxs, [&](const auto &c) { return c.get() == ctx; });
}

static INT_PTR CALLBACK lua_instance_dialog_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == WM_INITDIALOG)
    {
        SetWindowLongPtr(hwnd, GWLP_USERDATA, lparam);
    }

    auto ctx = (InstanceContext *)GetWindowLongPtr(hwnd, GWLP_USERDATA);

    if (!instance_context_alive(ctx))
    {
        return FALSE;
    }

    switch (msg)
    {
    case WM_INITDIALOG:
        ctx->hwnd = hwnd;

        Edit_SetText(GetDlgItem(hwnd, IDC_PATH), ctx->typed_path.string().c_str());
        Edit_SetText(GetDlgItem(hwnd, IDC_LOG), ctx->logs.c_str());

        PostMessage(hwnd, MUPM_RUNNING_STATE_CHANGED, 0, 0);

        ResizeAnchor::add_anchors(hwnd, {
                                            {GetDlgItem(hwnd, IDC_PATH), ResizeAnchor::horizontal_anchor},
                                            {GetDlgItem(hwnd, IDC_BROWSE), ResizeAnchor::AnchorFlags::Right},
                                            {GetDlgItem(hwnd, IDC_LOG), ResizeAnchor::full_anchor},
                                        });
        WinDarkMode::attach(hwnd);
        break;
    case WM_DESTROY:
        ctx->hwnd = nullptr;
        break;
    case MUPM_RUNNING_STATE_CHANGED: {
        const bool running = ctx->running;
        const auto start_hwnd = GetDlgItem(hwnd, IDC_START);
        const auto stop_hwnd = GetDlgItem(hwnd, IDC_STOP);

        Button_SetText(start_hwnd, running ? "Restart" : "Start");
        if (GetFocus() == stop_hwnd && !running) SendMessage(hwnd, WM_NEXTDLGCTL, 0, FALSE);
        Button_Enable(stop_hwnd, running);

        break;
    }
    case WM_COMMAND:
        switch (LOWORD(wparam))
        {
        case IDC_BROWSE: {
            const auto path = FilePicker::show_open_dialog("o_lua", hwnd, "*.lua");
            if (path.empty())
            {
                break;
            }

            ctx->typed_path = path;
            update_config_paths();

            Edit_SetText(GetDlgItem(hwnd, IDC_PATH), path.string().c_str());
            SendMessage(g_dlg.mgr_hwnd, MUPM_REBUILD_INSTANCE_LIST, 0, 0);

            break;
        }
        case IDC_START: {
            const auto path = get_window_text(GetDlgItem(hwnd, IDC_PATH)).value_or(ctx->typed_path.string());
            start(*ctx, path);
            break;
        }
        case IDC_STOP:
            stop(*ctx);
            break;
        case IDC_CLEAR:
            ctx->logs = "";
            Edit_SetText(GetDlgItem(hwnd, IDC_LOG), ctx->logs.c_str());
            break;
        default:
            break;
        }
        break;
    case WM_NOTIFY:
        switch (((LPNMHDR)lparam)->code)
        {
        case BCN_DROPDOWN: {
            const auto nmbcdd = (NMBCDROPDOWN *)lparam;
            if (nmbcdd->hdr.idFrom == IDC_START)
            {
                POINT pt{};
                GetCursorPos(&pt);

                HMENU h_menu = CreatePopupMenu();
                AppendMenu(h_menu, MF_STRING | (ctx->trusted() ? MF_CHECKED : 0), 1, "Trusted Mode");
                const int offset = TrackPopupMenuEx(h_menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, hwnd, nullptr);

                if (offset == 1)
                {
                    if (ctx->trusted())
                    {
                        g_config.trusted_lua_paths.erase(ctx->typed_path.string());
                    }
                    else
                    {
                        g_config.trusted_lua_paths[ctx->typed_path.string()] = "";
                    }
                    AppConfig::save();
                }

                PostMessage(g_dlg.mgr_hwnd, MUPM_REBUILD_INSTANCE_LIST, 0, 0);

                return TRUE;
            }
            break;
        }
        default:
            break;
        }
        return FALSE;
    default:
        break;
    }
    return FALSE;
}

static INT_PTR CALLBACK lua_manager_dialog_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg)
    {
    case WM_INITDIALOG: {
        g_dlg.mgr_hwnd = hwnd;
        g_dlg.lv_hwnd = GetDlgItem(hwnd, IDC_INSTANCES);

        ListView_SetExtendedListViewStyle(g_dlg.lv_hwnd, LVS_EX_GRIDLINES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

        LVCOLUMN lv_column = {0};
        lv_column.mask = LVCF_FMT | LVCF_DEFAULTWIDTH | LVCF_TEXT | LVCF_SUBITEM;

        lv_column.pszText = const_cast<char *>("Scripts");
        ListView_InsertColumn(g_dlg.lv_hwnd, 0, &lv_column);

        RECT lv_rc{};
        GetClientRect(g_dlg.lv_hwnd, &lv_rc);
        ListView_SetColumnWidth(g_dlg.lv_hwnd, 0, lv_rc.right);

        ReorderableListView::make_reorderable(g_dlg.lv_hwnd, hwnd, {.on_reorder = move_instance_in_list});

        // Grow the manager dialog to fit the instance dialog (we need to manually load the template and read its width)
        DLGTEMPLATEEX *dlg_template{};
        load_resource_as_dialog_template(IDD_LUA_INSTANCE, &dlg_template);

        RECT dlg_rect = {0, 0, dlg_template->cx, dlg_template->cy};
        MapDialogRect(hwnd, &dlg_rect);

        RECT mgr_rc{};
        GetClientRect(hwnd, &mgr_rc);

        RECT effective_rc = mgr_rc;
        AdjustWindowRect(&effective_rc, GetWindowLong(hwnd, GWL_STYLE), FALSE);

        SetWindowPos(
            hwnd, 0, 0, 0, effective_rc.right + dlg_rect.right, effective_rc.bottom, SWP_NOMOVE | SWP_NOZORDER);

        g_dlg.initial_rect = mgr_rc;

        SendMessage(hwnd, MUPM_REBUILD_INSTANCE_LIST, 0, 0);

        ResizeAnchor::add_anchors(
            hwnd, {{GetDlgItem(hwnd, IDC_ADD_INSTANCE), ResizeAnchor::AnchorFlags::Bottom},
                      {g_dlg.lv_hwnd, ResizeAnchor::AnchorFlags::Top | ResizeAnchor::AnchorFlags::Bottom}});

        create_placeholder_dialog(g_dlg);

        WinDarkMode::attach(hwnd);
        refresh_script_icons(g_dlg.lv_hwnd);
        SetWindowSubclass(g_dlg.lv_hwnd, script_list_subclass_proc, 0, 0);
        return TRUE;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return TRUE;
    case WM_DESTROY:
        destroy_placeholder_dialog(g_dlg);
        DestroyWindow(g_dlg.inst_hwnd);
        g_dlg.inst_hwnd = nullptr;
        g_dlg.mgr_hwnd = nullptr;
        g_dlg.running_icon.reset();
        g_dlg.trusted_icon.reset();
        break;
    case MUPM_REBUILD_INSTANCE_LIST: {
        ListView_DeleteAllItems(g_dlg.lv_hwnd);

        LV_ITEM lv_item = {0};
        lv_item.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_INDENT;
        lv_item.pszText = LPSTR_TEXTCALLBACK;
        lv_item.iImage = I_IMAGENONE;
        lv_item.iIndent = I_INDENTCALLBACK;

        const int count = static_cast<int>(g_lua_instance_wnd_ctxs.size());
        for (int i = 0; i < count; ++i)
        {
            lv_item.iItem = i;
            ListView_InsertItem(g_dlg.lv_hwnd, &lv_item);
        }
        break;
    }
    case WM_CONTEXTMENU: {
        if (wparam != (WPARAM)g_dlg.lv_hwnd)
        {
            break;
        }

        const auto item_count = ListView_GetItemCount(g_dlg.lv_hwnd);

        if (item_count == 0)
        {
            break;
        }

        const auto selected_index = ListView_GetNextItem(g_dlg.lv_hwnd, -1, LVNI_SELECTED);
        if (selected_index == -1 || selected_index >= item_count)
        {
            break;
        }

        const auto &selected_ctx = g_lua_instance_wnd_ctxs[selected_index];

        HMENU h_menu = CreatePopupMenu();
        const int disable_if_stopped = selected_ctx->running ? MF_ENABLED : MF_DISABLED;
        AppendMenu(h_menu, MF_STRING, 1, selected_ctx->running ? "Restart" : "Start");
        AppendMenu(h_menu, disable_if_stopped | MF_STRING, 2, "Stop");
        AppendMenu(h_menu, MF_STRING, 3, "Remove");
        AppendMenu(h_menu, MF_SEPARATOR, 4, "");
        AppendMenu(h_menu, MF_STRING, 5, "Stop All");
        AppendMenu(h_menu, MF_STRING, 6, "Add Recent Scripts");

        const int offset = TrackPopupMenuEx(
            h_menu, TPM_RETURNCMD | TPM_NONOTIFY, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), hwnd, nullptr);

        switch (offset)
        {
        case 1:
            start(*selected_ctx, selected_ctx->typed_path);
            break;
        case 2:
            stop(*selected_ctx);
            break;
        case 3:
            stop(*selected_ctx);
            g_lua_instance_wnd_ctxs.erase(g_lua_instance_wnd_ctxs.begin() + selected_index);
            update_config_paths();
            PostMessage(hwnd, MUPM_REBUILD_INSTANCE_LIST, 0, 0);
            break;
        case 5:
            for (const auto &ctx : g_lua_instance_wnd_ctxs)
            {
                stop(*ctx);
            }
            break;
        case 6:
            add_recent_scripts_to_instance_list();
            break;
        default:
            break;
        }

        break;
    }
    case WM_COMMAND: {
        switch (LOWORD(wparam))
        {
        case IDC_ADD_INSTANCE: {
            const auto path = FilePicker::show_open_dialog("o_lua_instance", hwnd, "*.lua");
            if (path.empty())
            {
                break;
            }
            add_and_select_instance(path);
            break;
        }
        default:
            break;
        }
        break;
    }
    case WM_NOTIFY: {
        switch (((LPNMHDR)lparam)->code)
        {
        case LVN_GETDISPINFOA:
        case LVN_GETDISPINFOW: {
            const auto &notification = *reinterpret_cast<const NMHDR *>(lparam);
            if (notification.hwndFrom != g_dlg.lv_hwnd) break;

            const auto fill = [](auto &item) {
                if (item.iSubItem != 0 || item.iItem < 0 ||
                    static_cast<size_t>(item.iItem) >= g_lua_instance_wnd_ctxs.size())
                    return;

                const auto &ctx = *g_lua_instance_wnd_ctxs[item.iItem];
                if (item.mask & LVIF_INDENT) item.iIndent = script_icon_indent(script_icons(ctx));
                if ((item.mask & LVIF_TEXT) && item.pszText)
                {
                    const auto &path = ctx.running ? ctx.running_path : ctx.typed_path;
                    copy_listview_text(item.pszText, item.cchTextMax, path.filename().string());
                }
            };

            if (notification.code == LVN_GETDISPINFOA)
                fill(reinterpret_cast<NMLVDISPINFOA *>(lparam)->item);
            else
                fill(reinterpret_cast<NMLVDISPINFOW *>(lparam)->item);
            break;
        }
        case LVN_ITEMCHANGED: {
            if (IsWindow(g_dlg.inst_hwnd))
            {
                ResizeAnchor::remove_anchor(hwnd, g_dlg.inst_hwnd);
                DestroyWindow(g_dlg.inst_hwnd);
            }

            const auto index = ListView_GetNextItem(g_dlg.lv_hwnd, -1, LVNI_SELECTED);
            if (index == -1 || index >= g_lua_instance_wnd_ctxs.size())
            {
                create_placeholder_dialog(g_dlg);
                break;
            }

            destroy_placeholder_dialog(g_dlg);

            const auto param = g_lua_instance_wnd_ctxs[index].get();
            g_dlg.inst_hwnd = CreateDialogParam(
                g_main_ctx.hinst, MAKEINTRESOURCE(IDD_LUA_INSTANCE), hwnd, lua_instance_dialog_proc, (LPARAM)param);

            SetWindowPos(g_dlg.inst_hwnd, nullptr, g_dlg.initial_rect.right, 0, 0, 0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW);

            ResizeAnchor::add_anchors(
                hwnd, {{g_dlg.inst_hwnd, ResizeAnchor::AnchorFlags::Left | ResizeAnchor::AnchorFlags::Right |
                                             ResizeAnchor::AnchorFlags::Top | ResizeAnchor::AnchorFlags::Bottom}});

            break;
        }
        case NM_DBLCLK: {
            const auto index = ListView_GetNextItem(g_dlg.lv_hwnd, -1, LVNI_SELECTED);
            if (index == -1 || index >= g_lua_instance_wnd_ctxs.size())
            {
                break;
            }

            const auto &ctx = g_lua_instance_wnd_ctxs[index];

            start(*ctx, ctx->typed_path);

            break;
        }
        break;
        default:
            break;
        }

        break;
    }
    default:
        break;
    }
    return FALSE;
}

void LuaDialog::init()
{
    for (const auto &path : g_config.lua_paths)
    {
        add_instance(path);
    }
}

void LuaDialog::show()
{
    if (g_dlg.mgr_hwnd)
    {
        ShowWindow(g_dlg.mgr_hwnd, SW_RESTORE);
        BringWindowToTop(g_dlg.mgr_hwnd);
        return;
    }
    CreateDialog(g_main_ctx.hinst, MAKEINTRESOURCE(IDD_LUA_MANAGER), g_main_ctx.hwnd, lua_manager_dialog_proc);
    ShowWindow(g_dlg.mgr_hwnd, SW_SHOW);
}

void LuaDialog::start_and_add_if_needed(const std::filesystem::path &path)
{
    const auto existing_ctx = std::ranges::find_if(
        g_lua_instance_wnd_ctxs, [&](const auto &ctx) { return ctx->typed_path == path && !ctx->running; });

    if (existing_ctx == g_lua_instance_wnd_ctxs.end())
    {
        add_and_start(path);
        return;
    }

    const auto ctx = *existing_ctx;

    LuaDialog::show();
    select_instance(*ctx);

    start(*ctx, path);
}

void LuaDialog::stop_all()
{
    for (const auto &ctx : g_lua_instance_wnd_ctxs)
    {
        stop(*ctx.get());
    }
}

void LuaDialog::close_all()
{
    stop_all();
    g_lua_instance_wnd_ctxs.clear();
    update_config_paths();
    SendMessage(g_dlg.mgr_hwnd, MUPM_REBUILD_INSTANCE_LIST, 0, 0);

    set_listview_selection(g_dlg.lv_hwnd, {});
}

void LuaDialog::store_and_stop_all()
{
    std::vector<std::shared_ptr<InstanceContext>> contexts;
    g_main_ctx.dispatcher->invoke([&] { contexts = g_lua_instance_wnd_ctxs; });
    const auto store = [contexts = std::move(contexts)] {
        std::vector<std::shared_ptr<InstanceContext>> stored;
        for (const auto &ctx : contexts)
        {
            const auto realm = ctx->env.lock();
            if (realm && realm->query_hint(LUA_HINT_RESTART_WITH_EMU) != "0")
            {
                stored.push_back(ctx);
                realm->stop();
            }
        }
        LuaThread::on_ui([&] { g_dlg.stored_contexts = std::move(stored); });
    };
    if (is_on_gui_thread())
        LuaThread::post(store);
    else
        LuaThread::invoke(store);
}

void LuaDialog::restore()
{
    for (const auto &ctx : g_dlg.stored_contexts)
    {
        if (instance_context_alive(ctx.get())) start(*ctx, ctx->typed_path);
    }
    g_dlg.stored_contexts.clear();
}

HWND LuaDialog::hwnd()
{
    return g_dlg.mgr_hwnd;
}
