/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/App.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "Common/IOUtils.hpp"
#include "Common/MiscHelpers.hpp"
#include "Main.hpp"
#include <Common.Views/Config.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <components/RomBrowser.hpp>
#include <components/Statusbar.hpp>
#include <action/AppActions.hpp>
#include <Common.Views/Messages.hpp>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <mutex>
#include <numeric>
#include <ranges>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace RomBrowser
{

static constexpr int region_column = 0;
static constexpr int name_column = 1;

static constexpr std::array region_icons{
    IDR_REGION_BETA,
    IDR_REGION_UNKNOWN,
    IDR_REGION_AU,
    IDR_REGION_BR,
    IDR_REGION_CA,
    IDR_REGION_CN,
    IDR_REGION_DE,
    IDR_REGION_ES,
    IDR_REGION_EU,
    IDR_REGION_FR,
    IDR_REGION_IT,
    IDR_REGION_JP,
    IDR_REGION_KR,
    IDR_REGION_NL,
    IDR_REGION_SE,
    IDR_REGION_US,
};

struct RombrowserContext
{
    HWND hwnd{};
    std::vector<SimpleROMInfo> discovered_roms;
    std::vector<size_t> rows;
    std::mutex mutex;
};

static RombrowserContext g_ctx{};

std::vector<std::filesystem::path> discover_roms()
{
    const auto abs_rom_directory =
        std::filesystem::weakly_canonical(IOUtils::exe_path().parent_path() / g_config.rom_directory);

    if (!std::filesystem::exists(abs_rom_directory) || !std::filesystem::is_directory(abs_rom_directory))
    {
        return {};
    }

    std::vector<std::filesystem::path> rom_paths;
    std::vector<std::filesystem::path> filtered_rom_paths;
    std::unordered_set<std::filesystem::path> seen_rom_paths;

    // Add recent ROMs first
    rom_paths.reserve(g_config.recent_rom_paths.size());
    for (const auto &recent_rom : g_config.recent_rom_paths) rom_paths.push_back(recent_rom);

    // we aggregate all file paths and only filter them after we're done
    if (std::filesystem::is_directory(abs_rom_directory))
    {
        // this filters a directory iterator to get the paths of all regular files.
        auto only_file_paths = std::views::filter([](const std::filesystem::directory_entry &entry) {
            return entry.is_regular_file();
        }) | std::views::transform([](const std::filesystem::directory_entry &entry) { return entry.path(); });

        if (g_config.is_rombrowser_recursion_enabled)
        {
            auto path_iter = std::filesystem::recursive_directory_iterator(abs_rom_directory) | only_file_paths;
            std::ranges::copy(path_iter, std::back_inserter(rom_paths));
        }
        else
        {
            auto path_iter = std::filesystem::directory_iterator(abs_rom_directory) | only_file_paths;
            std::ranges::copy(path_iter, std::back_inserter(rom_paths));
        }
    }
    else
    {
        g_main_ctx.core.log_warn("ROM directory does not exist; no ROMs will show in the ROM browser");
    }

    // logically this should be bundled into the filter pipeline but I'm too lazy
    std::ranges::copy_if(rom_paths, std::back_inserter(filtered_rom_paths), [&](const auto &val) {
        char c_extension[_MAX_EXT] = {0};
        if (_splitpath_s(val.string().c_str(), nullptr, 0, nullptr, 0, nullptr, 0, c_extension, _countof(c_extension)))
        {
            return false;
        }
        const bool is_rom = MiscHelpers::iequals(c_extension, ".z64") || MiscHelpers::iequals(c_extension, ".n64") ||
                            MiscHelpers::iequals(c_extension, ".v64") || MiscHelpers::iequals(c_extension, ".rom");
        return is_rom && seen_rom_paths.insert(val).second;
    });
    return filtered_rom_paths;
}

static bool rombrowser_compare(size_t first_index, size_t second_index)
{
    if (!g_config.rombrowser_sort_ascending) std::swap(first_index, second_index);
    const auto &first = g_ctx.discovered_roms[first_index];
    const auto &second = g_ctx.discovered_roms[second_index];

    switch (g_config.rombrowser_sorted_column)
    {
    case 0:
        return first.header.Country_code < second.header.Country_code;
    case name_column: {
        const std::string_view first_name((const char *)first.header.nom, sizeof(first.header.nom));
        const std::string_view second_name((const char *)second.header.nom, sizeof(second.header.nom));
        return first_name < second_name;
    }
    case 2:
        return first.path < second.path;
    case 3:
        return first.size < second.size;
    }
    return false;
}

void rombrowser_update_sort()
{
    const auto hwnd = g_ctx.hwnd;
    const int selected = ListView_GetNextItem(hwnd, -1, LVNI_SELECTED);
    const int focused = ListView_GetNextItem(hwnd, -1, LVNI_FOCUSED);
    const auto selected_rom = selected == -1 ? 0 : g_ctx.rows[selected];
    const auto focused_rom = focused == -1 ? 0 : g_ctx.rows[focused];

    std::stable_sort(g_ctx.rows.begin(), g_ctx.rows.end(), rombrowser_compare);

    if (selected != -1)
    {
        const int row = std::ranges::find(g_ctx.rows, selected_rom) - g_ctx.rows.begin();
        if (row != selected)
        {
            ListView_SetItemState(hwnd, selected, 0, LVIS_SELECTED);
            ListView_SetItemState(hwnd, row, LVIS_SELECTED, LVIS_SELECTED);
        }
        ListView_SetSelectionMark(hwnd, row);
        ListView_EnsureVisible(hwnd, row, FALSE);
    }
    if (focused != -1)
    {
        const int row = std::ranges::find(g_ctx.rows, focused_rom) - g_ctx.rows.begin();
        ListView_SetItemState(hwnd, row, LVIS_FOCUSED, LVIS_FOCUSED);
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

// HACK: Windows doesn't automatically invalidate columns with non-left-aligned content
static LRESULT CALLBACK list_subclass_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR)
{
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, list_subclass_proc, id);

    const auto result = DefSubclassProc(hwnd, msg, wparam, lparam);

    if (msg == WM_NOTIFY)
    {
        const auto code = reinterpret_cast<LPNMHDR>(lparam)->code;
        if ((code == HDN_ITEMCHANGEDW || code == HDN_ITEMCHANGEDA) &&
            reinterpret_cast<LPNMHEADER>(lparam)->iItem == region_column)
        {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
    return result;
}

void rombrowser_create()
{
    assert(g_ctx.hwnd == nullptr);

    RECT rcl{}, rtool{}, rstatus{};
    GetClientRect(g_main_ctx.hwnd, &rcl);
    GetWindowRect(Statusbar::hwnd(), &rstatus);

    g_ctx.hwnd = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, NULL,
        WS_TABSTOP | WS_VISIBLE | WS_CHILD | LVS_SINGLESEL | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA, 0,
        rtool.bottom - rtool.top, rcl.right - rcl.left,
        rcl.bottom - rcl.top - rtool.bottom + rtool.top - rstatus.bottom + rstatus.top, g_main_ctx.hwnd,
        (HMENU)IDC_ROMLIST, g_main_ctx.hinst, NULL);
    ListView_SetUnicodeFormat(g_ctx.hwnd, TRUE);
    ListView_SetExtendedListViewStyle(g_ctx.hwnd, LVS_EX_GRIDLINES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

    SetWindowSubclass(g_ctx.hwnd, list_subclass_proc, 0, 0);

    const int icon_size = MulDiv(16, GetDpiForWindow(g_ctx.hwnd), 96);
    const HIMAGELIST h_small =
        ImageList_Create(icon_size, icon_size, ILC_COLOR32 | ILC_MASK, static_cast<int>(region_icons.size()), 0);

    for (const int resource_id : region_icons)
    {
        const auto icon = load_png_icon(g_main_ctx.hinst, resource_id, {icon_size, icon_size});
        const int index = icon ? ImageList_AddIcon(h_small, icon.get()) : -1;
        if (index == -1)
        {
            g_view_logger->error("[Rombrowser] Failed to load region icon {}", resource_id);
            ImageList_SetImageCount(h_small, ImageList_GetImageCount(h_small) + 1);
        }
    }

    ListView_SetImageList(g_ctx.hwnd, h_small, LVSIL_SMALL);

    LVCOLUMN lv_column = {0};
    lv_column.mask = LVCF_FMT | LVCF_WIDTH | LVCF_TEXT | LVCF_SUBITEM;

    lv_column.iImage = 1;
    lv_column.cx = g_config.rombrowser_column_widths[0];
    ListView_InsertColumn(g_ctx.hwnd, 0, &lv_column);

    lv_column.pszText = const_cast<LPSTR>("Name");
    lv_column.cx = g_config.rombrowser_column_widths[name_column];
    ListView_InsertColumn(g_ctx.hwnd, name_column, &lv_column);

    lv_column.pszText = const_cast<LPSTR>("Filename");
    lv_column.cx = g_config.rombrowser_column_widths[2];
    ListView_InsertColumn(g_ctx.hwnd, 2, &lv_column);

    lv_column.pszText = const_cast<LPSTR>("Size");
    lv_column.cx = g_config.rombrowser_column_widths[3];
    ListView_InsertColumn(g_ctx.hwnd, 3, &lv_column);

    BringWindowToTop(g_ctx.hwnd);
}

static int region_icon_from_country_code(uint16_t country_code)
{
    switch (country_code & 0xFF)
    {
    case 0x00:
    case '7':
        return IDR_REGION_BETA;
    case 'A': // Asian (NTSC)
    case 'J':
        return IDR_REGION_JP;
    case 'B':
        return IDR_REGION_BR;
    case 'C':
        return IDR_REGION_CN;
    case 'D':
        return IDR_REGION_DE;
    case 'E':
    case 'G': // Gateway 64 (NTSC)
        return IDR_REGION_US;
    case 'F':
        return IDR_REGION_FR;
    case 'H':
        return IDR_REGION_NL;
    case 'I':
        return IDR_REGION_IT;
    case 'K':
        return IDR_REGION_KR;
    case 'N':
        return IDR_REGION_CA;
    case 'S':
        return IDR_REGION_ES;
    case 'U':
        return IDR_REGION_AU;
    case 'W': // Scandinavian
        return IDR_REGION_SE;
    case 0x20:
    case 0x21:
    case 0x38:
    case 0x70:
    case 'L': // Gateway 64 (PAL)
    case 'P':
    case 'X':
    case 'Y':
        return IDR_REGION_EU;
    default:
        return IDR_REGION_UNKNOWN;
    }
}

static int rombrowser_country_code_to_image_index(uint16_t country_code)
{
    const auto it = std::ranges::find(region_icons, region_icon_from_country_code(country_code));
    return static_cast<int>(it - region_icons.begin());
}

static void build_impl()
{
    std::unique_lock lock(g_ctx.mutex, std::try_to_lock);
    if (!lock.owns_lock())
    {
        g_view_logger->info("[Rombrowser] build_impl busy!");
        return;
    }

    const auto start_time = std::chrono::high_resolution_clock::now();

    const auto rom_paths = discover_roms();

    std::vector<SimpleROMInfo> results(rom_paths.size());

    auto worker = [&](size_t begin, size_t end) {
        for (size_t j = begin; j < end; ++j)
        {
            const auto &path = rom_paths[j];

            FILE *f = nullptr;
            if (fopen_s(&f, path.string().c_str(), "rb")) continue;

            fseek(f, 0, SEEK_END);
            size_t len = ftell(f);
            fseek(f, 0, SEEK_SET);

            SimpleROMInfo entry{};
            entry.path = path.string();
            entry.size = len;

            if (len > sizeof(Core::CoreROMHeader))
            {
                Core::CoreROMHeader header{};
                fread(&header, sizeof(header), 1, f);

                g_main_ctx.core_ctx->vr_byteswap((uint8_t *)&header);

                MiscHelpers::strtrim((char *)header.nom, sizeof(header.nom));

                entry.header = header;
            }

            fclose(f);

            results[j] = std::move(entry);
        }
    };

    // Split the work across two threads since we're not heavily IO-bound on small reads.
    size_t mid = rom_paths.size() / 2;
    std::thread t1(worker, 0, mid);
    std::thread t2(worker, mid, rom_paths.size());
    t1.join();
    t2.join();

    std::erase_if(results, [](const SimpleROMInfo &entry) { return entry.path.empty(); });

    g_main_ctx.dispatcher->invoke([&results] {
        ListView_DeleteAllItems(g_ctx.hwnd);
        g_ctx.discovered_roms = std::move(results);
        g_ctx.rows.resize(g_ctx.discovered_roms.size());
        std::iota(g_ctx.rows.begin(), g_ctx.rows.end(), size_t{0});
        std::stable_sort(g_ctx.rows.begin(), g_ctx.rows.end(), rombrowser_compare);
        ListView_SetItemCount(g_ctx.hwnd, g_ctx.rows.size());
        InvalidateRect(g_ctx.hwnd, nullptr, TRUE);
    });

    g_view_logger->info("Rombrowser loading took {}ms",
        static_cast<int>((std::chrono::high_resolution_clock::now() - start_time).count() / 1'000'000));
}

void build()
{
    std::thread(build_impl).detach();
}

void rombrowser_update_size()
{
    if (g_main_ctx.core_ctx->vr_get_launched()) return;
    if (!IsWindow(g_ctx.hwnd)) return;

    // TODO: clean up this mess
    RECT rc, rc_main;
    WORD n_width, n_height;
    int32_t y = 0;
    GetClientRect(g_main_ctx.hwnd, &rc_main);
    n_width = rc_main.right - rc_main.left;
    n_height = rc_main.bottom - rc_main.top;
    if (Statusbar::hwnd())
    {
        GetWindowRect(Statusbar::hwnd(), &rc);
        n_height -= (WORD)(rc.bottom - rc.top);
    }
    MoveWindow(g_ctx.hwnd, 0, y, n_width, n_height - y, TRUE);
}

void invoke_selected_item()
{
    int32_t i = ListView_GetNextItem(g_ctx.hwnd, -1, LVNI_SELECTED);

    if (i == -1) return;

    AppActions::load_rom_from_path(g_ctx.discovered_roms[g_ctx.rows[i]].path);
}

static int find_rom_by_name(std::wstring_view query, int start, UINT flags)
{
    const bool partial = (flags & LVFI_PARTIAL) != 0;
    const int count = static_cast<int>(g_ctx.rows.size());
    if (query.empty() || count == 0 || !(flags & (LVFI_PARTIAL | LVFI_STRING))) return -1;

    if (partial && std::ranges::all_of(query, [first = query.front()](wchar_t character) {
            return CompareStringOrdinal(&first, 1, &character, 1, TRUE) == CSTR_EQUAL;
        }))
    {
        int current = ListView_GetNextItem(g_ctx.hwnd, -1, LVNI_FOCUSED);
        if (current == -1) current = ListView_GetNextItem(g_ctx.hwnd, -1, LVNI_SELECTED);
        if (current != -1) start = current + 1;
        query = query.substr(0, 1);
    }

    start = std::clamp(start, 0, count);
    const int search_count = flags & LVFI_WRAP ? count : count - start;
    for (int offset = 0; offset < search_count; ++offset)
    {
        const int row = (start + offset) % count;
        const auto &rom = g_ctx.discovered_roms[g_ctx.rows[row]];
        const auto name = IOUtils::to_wide_string(IOUtils::rom_name_to_string(rom.header.nom));
        const auto candidate = partial ? std::wstring_view{name}.substr(0, query.size()) : std::wstring_view{name};
        if (candidate.size() == query.size() &&
            CompareStringOrdinal(candidate.data(), static_cast<int>(candidate.size()), query.data(),
                static_cast<int>(query.size()), TRUE) == CSTR_EQUAL)
            return row;
    }
    return -1;
}

static void draw_region_icon(HDC dc, size_t row)
{
    if (row >= g_ctx.rows.size()) return;

    RECT cell{};
    if (!ListView_GetItemRect(g_ctx.hwnd, static_cast<int>(row), &cell, LVIR_BOUNDS)) return;
    cell.right = cell.left + ListView_GetColumnWidth(g_ctx.hwnd, region_column);

    const auto images = ListView_GetImageList(g_ctx.hwnd, LVSIL_SMALL);
    int width{}, height{};
    if (!ImageList_GetIconSize(images, &width, &height)) return;

    const auto &rom = g_ctx.discovered_roms[g_ctx.rows[row]];
    const int x = cell.left + (cell.right - cell.left - width) / 2;
    const int y = cell.top + (cell.bottom - cell.top - height) / 2;

    const int saved_dc = SaveDC(dc);
    IntersectClipRect(dc, cell.left, cell.top, cell.right, cell.bottom);
    ImageList_Draw(images, rombrowser_country_code_to_image_index(rom.header.Country_code), dc, x, y, ILD_TRANSPARENT);
    RestoreDC(dc, saved_dc);
}

LRESULT
notify(LPARAM lparam)
{
    switch (((LPNMHDR)lparam)->code)
    {
    case LVN_COLUMNCLICK: {
        auto lv = (LPNMLISTVIEW)lparam;

        if (g_config.rombrowser_sorted_column == lv->iSubItem)
        {
            g_config.rombrowser_sort_ascending ^= 1;
        }

        g_config.rombrowser_sorted_column = lv->iSubItem;

        rombrowser_update_sort();
        AppConfig::save();
        break;
    }
    case LVN_ODFINDITEMA: {
        const auto &find = *reinterpret_cast<const NMLVFINDITEMA *>(lparam);
        if (!(find.lvfi.flags & (LVFI_PARTIAL | LVFI_STRING)) || !find.lvfi.psz) return -1;
        return find_rom_by_name(IOUtils::to_wide_string(find.lvfi.psz), find.iStart, find.lvfi.flags);
    }
    case LVN_ODFINDITEMW: {
        const auto &find = *reinterpret_cast<const NMLVFINDITEMW *>(lparam);
        if (!(find.lvfi.flags & (LVFI_PARTIAL | LVFI_STRING)) || !find.lvfi.psz) return -1;
        return find_rom_by_name(find.lvfi.psz, find.iStart, find.lvfi.flags);
    }
    case LVN_GETDISPINFOA:
    case LVN_GETDISPINFOW: {
        auto fill = [&](auto *plvdi) {
            auto &item = plvdi->item;
            if (item.iItem < 0 || static_cast<size_t>(item.iItem) >= g_ctx.rows.size()) return;
            const auto &rombrowser_entry = g_ctx.discovered_roms[g_ctx.rows[item.iItem]];
            if (item.mask & LVIF_IMAGE)
            {
                item.iImage = I_IMAGENONE;
            }
            if (!(item.mask & LVIF_TEXT) || !item.pszText) return;

            std::string text;
            switch (item.iSubItem)
            {
            case name_column:
                text = IOUtils::rom_name_to_string((const char *)rombrowser_entry.header.nom);
                break;
            case 2: {
                char filename[MAX_PATH] = {0};
                _splitpath_s(
                    rombrowser_entry.path.c_str(), nullptr, 0, nullptr, 0, filename, _countof(filename), nullptr, 0);
                text = filename;
                break;
            }
            case 3:
                text = std::format("{} MB", rombrowser_entry.size / (1024 * 1024));
                break;
            default:
                break;
            }
            copy_listview_text(item.pszText, item.cchTextMax, text);
        };

        if (((LPNMHDR)lparam)->code == LVN_GETDISPINFOA)
            fill(reinterpret_cast<NMLVDISPINFOA *>(lparam));
        else
            fill(reinterpret_cast<NMLVDISPINFOW *>(lparam));
        break;
    }
    case LVN_KEYDOWN: {
        if (g_main_ctx.core_ctx->vr_get_core_executing())
        {
            break;
        }
        auto key = reinterpret_cast<LPNMLVKEYDOWN>(lparam)->wVKey;

        if (key == VK_RETURN)
        {
            invoke_selected_item();
            return TRUE;
        }

        break;
    }
    case NM_CUSTOMDRAW: {
        const auto &draw = reinterpret_cast<LPNMLVCUSTOMDRAW>(lparam)->nmcd;
        switch (draw.dwDrawStage)
        {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:
            return CDRF_NOTIFYPOSTPAINT;
        case CDDS_ITEMPOSTPAINT:
            draw_region_icon(draw.hdc, draw.dwItemSpec);
            break;
        }
        return CDRF_DODEFAULT;
    }
    case NM_DBLCLK:
        invoke_selected_item();
        break;
    }
    return 0;
}

std::filesystem::path find_available_rom(const std::function<bool(const Core::CoreROMHeader &)> &predicate)
{
    auto rom_paths = discover_roms();
    for (auto rom_path : rom_paths)
    {
        FILE *f = nullptr;
        if (fopen_s(&f, rom_path.string().c_str(), "rb"))
        {
            g_view_logger->info("[Rombrowser] Failed to read file '{}'. Skipping!\n", rom_path.string());
            continue;
        }

        fseek(f, 0, SEEK_END);
        uint64_t len = ftell(f);
        fseek(f, 0, SEEK_SET);

        if (len > sizeof(Core::CoreROMHeader))
        {
            auto header = (Core::CoreROMHeader *)malloc(sizeof(Core::CoreROMHeader));
            fread(header, sizeof(Core::CoreROMHeader), 1, f);

            g_main_ctx.core_ctx->vr_byteswap((uint8_t *)header);

            if (predicate(*header))
            {
                free(header);
                fclose(f);
                return rom_path;
            }

            free(header);
        }

        fclose(f);
    }

    return "";
}

std::vector<std::filesystem::path> find_available_roms(
    const std::function<bool(const Core::CoreROMHeader &)> &predicate)
{
    std::vector<std::filesystem::path> matching_roms;
    auto rom_paths = discover_roms();
    for (auto rom_path : rom_paths)
    {
        FILE *f = nullptr;
        if (fopen_s(&f, rom_path.string().c_str(), "rb"))
        {
            g_view_logger->info("[Rombrowser] Failed to read file '{}'. Skipping!\n", rom_path.string());
            continue;
        }

        fseek(f, 0, SEEK_END);
        uint64_t len = ftell(f);
        fseek(f, 0, SEEK_SET);

        if (len > sizeof(Core::CoreROMHeader))
        {
            auto header = (Core::CoreROMHeader *)malloc(sizeof(Core::CoreROMHeader));
            fread(header, sizeof(Core::CoreROMHeader), 1, f);

            g_main_ctx.core_ctx->vr_byteswap((uint8_t *)header);

            if (predicate(*header))
            {
                matching_roms.push_back(rom_path);
            }

            free(header);
        }

        fclose(f);
    }

    return matching_roms;
}

std::vector<SimpleROMInfo> get_discovered_roms()
{
    return g_ctx.discovered_roms;
}

void emu_launched_changed(bool value)
{
    g_main_ctx.dispatcher->invoke([value] {
        ShowWindow(g_ctx.hwnd, !value ? SW_SHOW : SW_HIDE);
        EnableWindow(g_ctx.hwnd, !value);
        if (!value && GetFocus() == g_main_ctx.hwnd) SetFocus(g_ctx.hwnd);
        rombrowser_update_size();
    });
}

void create()
{
    rombrowser_create();
    Messenger::subscribe<Messenger::Message::EmuLaunchedChanged>(emu_launched_changed);
    Messenger::subscribe<Messenger::Message::StatusbarVisibilityChanged>([](auto _) { rombrowser_update_size(); });
    Messenger::subscribe<Messenger::Message::SizeChanged>([](auto _) { rombrowser_update_size(); });
    Messenger::subscribe<Messenger::Message::ConfigSaving>([] {
        for (int i = 0; i < g_config.rombrowser_column_widths.size(); ++i)
        {
            g_config.rombrowser_column_widths[i] = ListView_GetColumnWidth(g_ctx.hwnd, i);
        }
    });
}
} // namespace RomBrowser
