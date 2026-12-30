/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/modules/Win32Wgui.hpp>

#include <cstddef>
#include <filesystem>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <sol/sol.hpp>

#include <Common.Win32/Common.hpp>
#include <Common/IOUtils.hpp>
#include <Common/MiscHelpers.hpp>
#include <Common/StrUtils.hpp>

#include <Common.Views/Lua/Values.hpp>

#include "Loggers.hpp"
#include "Main.hpp"
#include <lua/LuaRealm.hpp>
#include <lua/LuaRenderer.hpp>

Win32Wgui::Win32Wgui(LuaRealm &realm) : m_realm(realm)
{
}

void Win32Wgui::stop()
{
    m_stopped = true;
}

LuaRenderer &Win32Wgui::renderer()
{
    // Finalizers can call in after the script has stopped and its renderer has been shut down.
    if (m_stopped) throw sol::error("the script has stopped");
    return m_realm.renderer;
}

const int hexTable[256] = {
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    1,
    2,
    3,
    4,
    5,
    6,
    7,
    8,
    9,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    10,
    11,
    12,
    13,
    14,
    15,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    10,
    11,
    12,
    13,
    14,
    15,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
};

const std::unordered_map<std::string, COLORREF> color_map = {
    {"white", 0xFFFFFFFF},
    {"black", 0xFF000000},
    {"clear", 0x00000000},
    {"gray", 0xFF808080},
    {"red", 0xFF0000FF},
    {"orange", 0xFF0080FF},
    {"yellow", 0xFF00FFFF},
    {"chartreuse", 0xFF00FF80},
    {"green", 0xFF00FF00},
    {"teal", 0xFF80FF00},
    {"cyan", 0xFFFFFF00},
    {"blue", 0xFFFF0000},
    {"purple", 0xFFFF0080},
};

static std::optional<CLSID> get_encoder_clsid_for_extension(const std::string_view extension)
{
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);

    if (size == 0) return std::nullopt;

    auto image_codec_info = reinterpret_cast<Gdiplus::ImageCodecInfo *>(malloc(size));
    if (image_codec_info == nullptr) return std::nullopt;

    Gdiplus::GetImageEncoders(num, size, image_codec_info);

    for (UINT i = 0; i < num; ++i)
    {
        const auto extension_pattern = IOUtils::to_utf8_string(image_codec_info[i].FilenameExtension);
        const auto allowed_extensions = StrUtils::split_string(extension_pattern, ";");

        for (auto ext : allowed_extensions)
        {
            ext = ext.substr(1); // remove the '*'
            if (MiscHelpers::iequals(ext, extension))
            {
                const auto clsid = image_codec_info[i].Clsid;
                free(image_codec_info);
                return clsid;
            }
        }
    }

    free(image_codec_info);
    return std::nullopt;
}

static COLORREF StrToColor(const std::string &s, bool alpha = false, COLORREF def = 0)
{
    if (s[0] == '#')
    {
        int l = s.size();
        if (l == 4)
        {
            return (hexTable[s[1]] * 0x10 + hexTable[s[1]]) | ((hexTable[s[2]] * 0x10 + hexTable[s[2]]) << 8) |
                   ((hexTable[s[3]] * 0x10 + hexTable[s[3]]) << 16) | (alpha ? 0xFF000000 : 0);
        }
        else if (alpha && l == 5)
        {
            return (hexTable[s[1]] * 0x10 + hexTable[s[1]]) | ((hexTable[s[2]] * 0x10 + hexTable[s[2]]) << 8) |
                   ((hexTable[s[3]] * 0x10 + hexTable[s[3]]) << 16) | ((hexTable[s[4]] * 0x10 + hexTable[s[4]]) << 24);
        }
        else if (l == 7)
        {
            return (hexTable[s[1]] * 0x10 + hexTable[s[2]]) | ((hexTable[s[3]] * 0x10 + hexTable[s[4]]) << 8) |
                   ((hexTable[s[5]] * 0x10 + hexTable[s[6]]) << 16) | (alpha ? 0xFF000000 : 0);
        }
        else if (alpha && l == 9)
        {
            return (hexTable[s[1]] * 0x10 + hexTable[s[2]]) | ((hexTable[s[3]] * 0x10 + hexTable[s[4]]) << 8) |
                   ((hexTable[s[5]] * 0x10 + hexTable[s[6]]) << 16) | ((hexTable[s[7]] * 0x10 + hexTable[s[8]]) << 24);
        }
    }
    else
    {
        if (color_map.contains(s))
        {
            return (alpha ? 0xFFFFFFFF : 0xFFFFFF) & color_map.at(s);
        }
    }
    return (alpha ? 0xFF000000 : 0x00000000) | def;
}

// Preserve Lua's number-to-string coercion and GDI's C-string handling.
static const char *to_string(sol::stack_object value)
{
    return lua_tostring(value.lua_state(), value.stack_index());
}

// Keep Lua's exact integer coercion for integer-valued arguments and table entries.
static lua_Integer to_integer(sol::stack_object value)
{
    return lua_tointeger(value.lua_state(), value.stack_index());
}

static lua_Integer to_integer(const sol::object &value)
{
    const auto guard = sol::stack::push_pop(value);
    return to_integer(sol::stack_object(value.lua_state(), guard.index_of(value)));
}

static lua_Integer check_integer(sol::stack_object value)
{
    int valid{};
    const auto result = lua_tointegerx(value.lua_state(), value.stack_index(), &valid);
    if (!valid) throw sol::error("expected an integer");
    return result;
}

static lua_Number optional_number(sol::stack_object value, lua_Number fallback)
{
    if (!value.valid()) return fallback;
    int valid{};
    const auto number = lua_tonumberx(value.lua_state(), value.stack_index(), &valid);
    if (!valid) throw sol::error("expected a number");
    return number;
}

void Win32Wgui::set_brush(sol::stack_object color)
{
    auto &r = renderer();

    auto s = std::string(LuaCore::check_string(color));

    if (r.brush)
    {
        ::DeleteObject(r.brush);
    }
    if (MiscHelpers::iequals(s, "null"))
        r.brush = (HBRUSH)::GetStockObject(NULL_BRUSH);
    else
        r.brush = ::CreateSolidBrush(StrToColor(s));
}

void Win32Wgui::set_pen(sol::stack_object color, sol::stack_object pen_width)
{
    auto &r = renderer();

    auto s = std::string(LuaCore::check_string(color));
    int width = optional_number(pen_width, 1);

    if (r.pen)
    {
        ::DeleteObject(r.pen);
    }
    if (MiscHelpers::iequals(s, "null"))
        r.pen = (HPEN)::GetStockObject(NULL_PEN);
    else
        r.pen = ::CreatePen(PS_SOLID, width, StrToColor(s));
}

void Win32Wgui::set_color(sol::stack_object color)
{
    auto &r = renderer();
    r.col = StrToColor(LuaCore::check_string(color));
}

void Win32Wgui::set_bk(sol::stack_object color)
{
    auto &r = renderer();

    auto s = std::string(LuaCore::check_string(color));

    if (MiscHelpers::iequals(s, "null"))
    {
        r.bkmode = TRANSPARENT;
    }
    else
    {
        r.bkcol = StrToColor(s);
        r.bkmode = OPAQUE;
    }
}

void Win32Wgui::set_font(lua_Number font_size, sol::stack_object family, sol::stack_object font_style)
{
    auto &r = renderer();
    LOGFONT font = {0};

    auto font_name = std::string(family.valid() ? LuaCore::check_string(family) : "MS Gothic");
    auto style = std::string(font_style.valid() ? LuaCore::check_string(font_style) : "");

    if (r.font)
    {
        ::DeleteObject(r.font);
    }
    // set the size of the font
    font.lfHeight = -::MulDiv(font_size, ::GetDeviceCaps(r.gdi_back_dc, LOGPIXELSY), 72);
    ::lstrcpyn(font.lfFaceName, font_name.c_str(), LF_FACESIZE);
    font.lfCharSet = DEFAULT_CHARSET;

    for (const auto p : style)
    {
        switch (p)
        {
        case 'b':
            font.lfWeight = FW_BOLD;
            break;
        case 'i':
            font.lfItalic = TRUE;
            break;
        case 'u':
            font.lfUnderline = TRUE;
            break;
        case 's':
            font.lfStrikeOut = TRUE;
            break;
        case 'a':
            font.lfQuality = ANTIALIASED_QUALITY;
            break;
        default:
            break;
        }
    }

    r.font = ::CreateFontIndirect(&font);
}

void Win32Wgui::text(lua_Number x, lua_Number y, sol::stack_object value)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    ::SetBkMode(r.gdi_back_dc, r.bkmode);
    ::SetBkColor(r.gdi_back_dc, r.bkcol);
    ::SetTextColor(r.gdi_back_dc, r.col);
    ::SelectObject(r.gdi_back_dc, r.font);

    auto text = std::string(LuaCore::check_string(value));

    ::TextOut(r.gdi_back_dc, x, y, text.c_str(), text.size());
}

static bool GetRectLua(sol::stack_object value, RECT *rect)
{
    if (value.get_type() != sol::type::table) return false;

    const auto table = value.as<sol::table>();
    rect->left = to_integer(table.get<sol::object>("l"));
    rect->top = to_integer(table.get<sol::object>("t"));
    const auto right = table.get<sol::object>("r");
    if (right == sol::nil)
    {
        const auto width = table.get<sol::object>("w");
        if (width == sol::nil) return false;
        rect->right = rect->left + to_integer(width);
        rect->bottom = rect->top + to_integer(table.get<sol::object>("h"));
    }
    else
    {
        rect->right = to_integer(right);
        rect->bottom = to_integer(table.get<sol::object>("b"));
    }
    return true;
}

sol::table Win32Wgui::get_text_extent(sol::this_state L, sol::stack_object value)
{
    auto &r = renderer();
    auto string = std::string(LuaCore::check_string(value));

    ::SelectObject(r.gdi_back_dc, r.font);

    SIZE size = {0};
    ::GetTextExtentPoint32(r.gdi_back_dc, string.c_str(), string.size(), &size);

    return sol::state_view(L).create_table_with("width", size.cx, "height", size.cy);
}

void Win32Wgui::draw_text(sol::stack_object value, sol::stack_object bounds, sol::stack_object options)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    ::SetBkMode(r.gdi_back_dc, r.bkmode);
    ::SetBkColor(r.gdi_back_dc, r.bkcol);
    ::SetTextColor(r.gdi_back_dc, r.col);
    ::SelectObject(r.gdi_back_dc, r.font);

    RECT rect = {0};
    UINT format = DT_NOPREFIX | DT_WORDBREAK;
    if (!GetRectLua(bounds, &rect))
    {
        format |= DT_NOCLIP;
    }
    if (options.valid())
    {
        const char *p = to_string(options);
        for (; p && *p; p++)
        {
            switch (*p)
            {
            case 'l':
                format |= DT_LEFT;
                break;
            case 'r':
                format |= DT_RIGHT;
                break;
            case 't':
                format |= DT_TOP;
                break;
            case 'b':
                format |= DT_BOTTOM;
                break;
            case 'c':
                format |= DT_CENTER;
                break;
            case 'v':
                format |= DT_VCENTER;
                break;
            case 'e':
                format |= DT_WORD_ELLIPSIS;
                break;
            case 's':
                format |= DT_SINGLELINE;
                break;
            case 'n':
                format &= ~DT_WORDBREAK;
                break;
            }
        }
    }
    auto str = std::string(LuaCore::check_string(value));

    ::DrawText(r.gdi_back_dc, str.c_str(), -1, &rect, format);
}

void Win32Wgui::draw_text_alt(sol::stack_object value, sol::stack_object flags, sol::stack_object left,
    sol::stack_object top, sol::stack_object right, sol::stack_object bottom)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    ::SetBkMode(r.gdi_back_dc, r.bkmode);
    ::SetBkColor(r.gdi_back_dc, r.bkcol);
    ::SetTextColor(r.gdi_back_dc, r.col);
    ::SelectObject(r.gdi_back_dc, r.font);

    RECT rect = {0};
    auto string = std::string(LuaCore::check_string(value));
    UINT format = check_integer(flags);
    rect.left = check_integer(left);
    rect.top = check_integer(top);
    rect.right = check_integer(right);
    rect.bottom = check_integer(bottom);

    ::DrawTextEx(r.gdi_back_dc, string.data(), -1, &rect, format, NULL);
}

void Win32Wgui::rect(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom,
    sol::stack_object corner_width, sol::stack_object corner_height)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    int cornerW = optional_number(corner_width, 0);
    int cornerH = optional_number(corner_height, 0);

    ::SelectObject(r.gdi_back_dc, r.brush);
    ::SelectObject(r.gdi_back_dc, r.pen);
    ::RoundRect(r.gdi_back_dc, left, top, right, bottom, cornerW, cornerH);
}

lua_Integer Win32Wgui::load_image(sol::stack_object filename)
{
    auto &r = renderer();
    const std::string path = LuaCore::check_string(filename);
    const auto wpath = IOUtils::to_wide_string(path);

    auto img = std::make_unique<Gdiplus::Bitmap>(wpath.c_str());
    if (!img || img->GetLastStatus())
    {
        throw sol::error(std::format("Couldn't find image '{}'", path));
    }

    r.image_pool_index++;
    r.image_pool[r.image_pool_index] = img.get();
    img.release();

    return r.image_pool_index;
}

void Win32Wgui::delete_image(sol::stack_object index)
{
    auto &r = renderer();
    size_t key = check_integer(index);

    if (key == 0)
    {
        g_view_logger->info("Deleting all images");
        for (auto &[_, val] : r.image_pool)
        {
            delete val;
        }
        r.image_pool.clear();
    }
    else
    {
        if (!r.image_pool.contains(key))
        {
            throw sol::error("Argument #1: Image index doesn't exist");
        }

        delete r.image_pool[key];
        r.image_pool[key] = nullptr;
        r.image_pool.erase(key);
    }
}

bool Win32Wgui::save_image(sol::stack_object index, sol::stack_object filename)
{
    auto &r = renderer();
    const auto key = check_integer(index);
    const std::filesystem::path path = LuaCore::check_string(filename);

    if (!r.image_pool.contains(key))
    {
        throw sol::error("Argument #1: Image index doesn't exist");
    }

    const auto clsid = get_encoder_clsid_for_extension(path.extension().string());
    if (!clsid.has_value()) return false;

    const auto img = r.image_pool[key];

    const auto status = img->Save(path.c_str(), &clsid.value(), nullptr);

    return status == Gdiplus::Ok;
}

void Win32Wgui::draw_image(sol::this_state L, sol::stack_object index, sol::variadic_args arguments)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    size_t key = check_integer(index);

    if (!r.image_pool.contains(key))
    {
        throw sol::error("Argument #1: Image index doesn't exist");
    }

    // Gets the number of arguments
    const auto args = arguments.size() + 1;
    const auto check_number = [&](int offset) {
        const auto value = sol::stack::check_get<lua_Number>(L, arguments.stack_index() + offset, sol::no_panic);
        if (!value) throw sol::error("expected a number");
        return *value;
    };

    Gdiplus::Graphics gfx(r.gdi_back_dc);
    Gdiplus::Bitmap *img = r.image_pool[key];

    // Original DrawImage
    if (args == 3)
    {
        int x = check_number(0);
        int y = check_number(1);

        gfx.DrawImage(img, x, y); // Gdiplus::Image *image, int x, int y
        return;
    }
    else if (args == 4)
    {
        int x = check_number(0);
        int y = check_number(1);
        float scale = check_number(2);
        if (scale == 0) return;

        // Create a Rect at x and y and scale the image's width and height
        Gdiplus::Rect dest(x, y, img->GetWidth() * scale, img->GetHeight() * scale);

        gfx.DrawImage(img, dest);
        // Gdiplus::Image *image, const Gdiplus::Rect &rect
        return;
    }
    // In original DrawImage
    else if (args == 5)
    {
        int x = check_number(0);
        int y = check_number(1);
        int w = check_number(2);
        int h = check_number(3);
        if (w == 0 or h == 0) return;

        Gdiplus::Rect dest(x, y, w, h);

        gfx.DrawImage(img, dest);
        // Gdiplus::Image *image, const Gdiplus::Rect &rect
        return;
    }
    else if (args == 10)
    {
        int x = check_number(0);
        int y = check_number(1);
        int w = check_number(2);
        int h = check_number(3);
        int srcx = check_number(4);
        int srcy = check_number(5);
        int srcw = check_number(6);
        int srch = check_number(7);
        float rotate = check_number(8);
        if (w == 0 or h == 0 or srcw == 0 or srch == 0) return;
        bool shouldrotate = ((int)rotate % 360) != 0;
        // Only rotate if the angle isn't a multiple of 360 Modulo only works with int

        Gdiplus::Rect dest(x, y, w, h);

        // Rotate
        if (shouldrotate)
        {
            Gdiplus::PointF center(x + (w / 2), y + (h / 2));
            // The center of dest
            Gdiplus::Matrix matrix;
            matrix.RotateAt(rotate, center);
            // rotate "rotate" number of degrees around "center"
            gfx.SetTransform(&matrix);
        }

        gfx.DrawImage(img, dest, srcx, srcy, srcw, srch, Gdiplus::UnitPixel);
        // Gdiplus::Image *image, const Gdiplus::Rect &destRect, int srcx, int srcy, int srcheight, Gdiplus::srcUnit

        if (shouldrotate) gfx.ResetTransform();
        return;
    }
    throw sol::error("Incorrect number of arguments");
}

lua_Integer Win32Wgui::load_screen()
{
    auto &r = renderer();

    // Copy screen into the loadscreen dc
    if (!r.loadscreen_dc) r.loadscreen_reset();
    auto dc = ::GetDC(g_main_ctx.hwnd);
    ::BitBlt(r.loadscreen_dc, 0, 0, r.dc_size.width, r.dc_size.height, dc, 0, 0, SRCCOPY);
    ::ReleaseDC(g_main_ctx.hwnd, dc);

    Gdiplus::Bitmap *out = new Gdiplus::Bitmap(r.loadscreen_bmp, nullptr);

    r.image_pool_index++;
    r.image_pool[r.image_pool_index] = out;

    return r.image_pool_index;
}

void Win32Wgui::load_screen_reset()
{
    auto &r = renderer();
    r.loadscreen_reset();
}

sol::table Win32Wgui::get_image_info(sol::this_state L, sol::stack_object index)
{
    auto &r = renderer();
    size_t key = check_integer(index);

    if (!r.image_pool.contains(key))
    {
        throw sol::error("Argument #1: Image index doesn't exist");
    }

    Gdiplus::Bitmap *img = r.image_pool[key];

    return sol::state_view(L).create_table_with("width", img->GetWidth(), "height", img->GetHeight());
}

static sol::table checked_table(const sol::object &value)
{
    if (value.get_type() != sol::type::table) throw sol::error("expected a table");
    return value.as<sol::table>();
}

static lua_Integer point_count(const sol::table &points)
{
    // Honor __len and require an integer result.
    const auto guard = sol::stack::push_pop(points);
    return luaL_len(points.lua_state(), guard.index_of(points));
}

void Win32Wgui::fill_polygon_alpha(
    sol::table points, sol::stack_object alpha, sol::stack_object red, sol::stack_object green, sol::stack_object blue)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    const int n = point_count(points);
    if (n > 255) throw sol::error(std::format("wgui.polygon: too many points ({} > 255)", n));

    std::vector<Gdiplus::PointF> pts(n);
    for (lua_Integer i = 0; i < n; ++i)
    {
        const auto point = checked_table(points.get<sol::object>(i + 1));
        pts[i].X = to_integer(point.get<sol::object>(1));
        pts[i].Y = to_integer(point.get<sol::object>(2));
    }

    Gdiplus::Graphics gfx(r.gdi_back_dc);
    Gdiplus::SolidBrush brush(
        Gdiplus::Color(check_integer(alpha), check_integer(red), check_integer(green), check_integer(blue)));
    gfx.FillPolygon(&brush, pts.data(), n);
}

void Win32Wgui::fill_ellipse_alpha(lua_Number x, lua_Number y, lua_Number w, lua_Number h, sol::stack_object color)
{
    auto &r = renderer();

    auto col = std::string(LuaCore::check_string(color));

    Gdiplus::Graphics gfx(r.gdi_back_dc);
    Gdiplus::SolidBrush brush(Gdiplus::Color(StrToColor(col, true)));

    gfx.FillEllipse(&brush, static_cast<int>(x), static_cast<int>(y), static_cast<int>(w), static_cast<int>(h));
}

void Win32Wgui::fill_rect_alpha(lua_Number x, lua_Number y, lua_Number w, lua_Number h, sol::stack_object color)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    auto col = std::string(LuaCore::check_string(color));

    Gdiplus::Graphics gfx(r.gdi_back_dc);
    Gdiplus::SolidBrush brush(Gdiplus::Color(StrToColor(col, true)));

    gfx.FillRectangle(&brush, static_cast<int>(x), static_cast<int>(y), static_cast<int>(w), static_cast<int>(h));
}

void Win32Wgui::fill_rect(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom, lua_Number red,
    lua_Number green, lua_Number blue)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    COLORREF color = RGB(red, green, blue);
    COLORREF colorold = ::SetBkColor(r.gdi_back_dc, color);
    RECT rect;
    rect.left = left;
    rect.top = top;
    rect.right = right;
    rect.bottom = bottom;
    ::ExtTextOut(r.gdi_back_dc, 0, 0, ETO_OPAQUE, &rect, "", 0, 0);
    ::SetBkColor(r.gdi_back_dc, colorold);
}

void Win32Wgui::ellipse(lua_Number left, lua_Number top, lua_Number right, lua_Number bottom)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    ::SelectObject(r.gdi_back_dc, r.brush);
    ::SelectObject(r.gdi_back_dc, r.pen);

    ::Ellipse(r.gdi_back_dc, left, top, right, bottom);
}

void Win32Wgui::polygon(sol::table points)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    POINT p[0x100];
    const int n = point_count(points);
    if (n >= static_cast<int>(std::size(p)))
        throw sol::error(std::format("wgui.polygon: too many points ({} < {})", std::size(p), n));
    for (lua_Integer i = 0; i < n; ++i)
    {
        const auto point = checked_table(points.get<sol::object>(i + 1));
        p[i].x = to_integer(point.get<sol::object>(1));
        p[i].y = to_integer(point.get<sol::object>(2));
    }
    ::SelectObject(r.gdi_back_dc, r.brush);
    ::SelectObject(r.gdi_back_dc, r.pen);
    ::Polygon(r.gdi_back_dc, p, n);
}

void Win32Wgui::line(lua_Number x1, lua_Number y1, lua_Number x2, lua_Number y2)
{
    auto &r = renderer();
    r.mark_gdi_dirty();

    ::SelectObject(r.gdi_back_dc, r.pen);
    ::MoveToEx(r.gdi_back_dc, x1, y1, NULL);
    ::LineTo(r.gdi_back_dc, x2, y2);
}

void Win32Wgui::set_clip(
    sol::stack_object left, sol::stack_object top, sol::stack_object width, sol::stack_object height)
{
    auto &r = renderer();

    auto rgn = ::CreateRectRgn(check_integer(left), check_integer(top), check_integer(left) + check_integer(width),
        check_integer(top) + check_integer(height));
    ::SelectClipRgn(r.gdi_back_dc, rgn);
    ::DeleteObject(rgn);
}

void Win32Wgui::reset_clip()
{
    auto &r = renderer();

    ::SelectClipRgn(r.gdi_back_dc, NULL);
}
