/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common.hpp>

#include <sol/sol.hpp>
#include <lua/LuaValues.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <iterator>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <dwrite_1.h>

#include <Common.Win32/WinUtils.hpp>
#include <Common/Assert.hpp>
#include <Common/IOUtils.hpp>
#include <Common/LRUCache.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaRenderer.hpp>

inline bool operator==(const D2D1_COLOR_F &a, const D2D1_COLOR_F &b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

namespace LuaCore::Painter
{
namespace Detail
{
constexpr const char *IMAGE_MT = "mupen64.PainterImage";
constexpr const char *PAINTER_MT = "mupen64.Painter";
constexpr const char *MATRIX_MT = "mupen64.PainterMatrix3x2";
inline char current_painter_registry;
constexpr float UNCONSTRAINED_LAYOUT_SIZE = 10000000.0f;
constexpr size_t TEXT_LAYOUT_CACHE_CAPACITY = 2048;

constexpr size_t TEXT_MEASUREMENT_CACHE_CAPACITY = 2048;

struct PainterMatrix3x2
{
    D2D1::Matrix3x2F transform;
};

struct Image
{
    ComPtr<ID2D1BitmapRenderTarget> target;
    ComPtr<ID2D1Bitmap> bitmap;
    UINT width{};
    UINT height{};
    bool closed{};
    bool painting{};
};

struct TextStyle
{
    std::wstring family{L"Segoe UI"};
    float size{12.0f};
    DWRITE_FONT_WEIGHT weight{DWRITE_FONT_WEIGHT_NORMAL};
    DWRITE_FONT_STYLE slant{DWRITE_FONT_STYLE_NORMAL};
    bool underline{};
    bool strikethrough{};
    float letter_spacing{};
    float line_height{};
    bool has_line_height{};
    bool antialiased{true};
};

inline bool operator==(const TextStyle &a, const TextStyle &b)
{
    return a.family == b.family && a.size == b.size && a.weight == b.weight && a.slant == b.slant &&
           a.underline == b.underline && a.strikethrough == b.strikethrough && a.letter_spacing == b.letter_spacing &&
           a.line_height == b.line_height && a.has_line_height == b.has_line_height && a.antialiased == b.antialiased;
}

struct Stroke
{
    float width{1.0f};
    D2D1_STROKE_STYLE_PROPERTIES properties{D2D1::StrokeStyleProperties()};
    std::vector<float> dashes;
    bool specified{};
};

inline bool operator==(const Stroke &a, const Stroke &b)
{
    if (a.specified != b.specified || a.width != b.width || a.dashes != b.dashes) return false;
    if (!a.specified) return true;
    const auto &p = a.properties;
    const auto &q = b.properties;
    return p.startCap == q.startCap && p.endCap == q.endCap && p.dashCap == q.dashCap && p.lineJoin == q.lineJoin &&
           p.miterLimit == q.miterLimit && p.dashStyle == q.dashStyle && p.dashOffset == q.dashOffset;
}

enum class GradientType : std::uint8_t
{
    Linear,
    Radial,
};

struct GradientStop
{
    float offset{};
    D2D1_COLOR_F color{};
};

struct Gradient
{
    GradientType type{};
    D2D1_POINT_2F point0{};
    D2D1_POINT_2F point1{};
    std::vector<GradientStop> stops;
};

struct Paint
{
    bool is_gradient{};
    Gradient gradient{};
    D2D1_COLOR_F color{};
};

struct GradientResource
{
    Gradient value;
    ComPtr<ID2D1GradientStopCollection> stops;
    ComPtr<ID2D1LinearGradientBrush> linear;
    ComPtr<ID2D1RadialGradientBrush> radial;
};

struct StrokeResource
{
    Stroke value{};
    ComPtr<ID2D1StrokeStyle> native;
};

struct TextFormatResource
{
    TextStyle style{};
    DWRITE_TEXT_ALIGNMENT alignment{DWRITE_TEXT_ALIGNMENT_LEADING};
    DWRITE_PARAGRAPH_ALIGNMENT paragraph_alignment{DWRITE_PARAGRAPH_ALIGNMENT_NEAR};
    DWRITE_WORD_WRAPPING wrapping{DWRITE_WORD_WRAPPING_WRAP};
    ComPtr<IDWriteTextFormat> native;
};

struct ImageResource
{
    ComPtr<ID2D1Bitmap> bitmap;
    UINT width{};
    UINT height{};
};

struct ImageSlice
{
    D2D1_RECT_F source{};
    D2D1_RECT_F destination{};
};

struct PathOp
{
    enum class Kind : std::uint8_t
    {
        Move,
        Line,
        Cubic,
        Quadratic,
        Arc,
        Close,
    };

    struct CurveData
    {
        D2D1_POINT_2F point1;
        D2D1_POINT_2F point2;
    };
    struct ArcData
    {
        float radius;
        float start_angle;
        float end_angle;
        bool ccw;
    };

    Kind kind{};
    D2D1_POINT_2F point0{};
    union {
        CurveData curve;
        ArcData arc;
    };

    PathOp() : kind(Kind::Move), point0{}, curve{} {}
};

struct TextRun
{
    std::wstring text;
    D2D1_RECT_F rect{};
    UINT32 format{};
    bool ellipsis{};
    bool fit{};
    bool antialiased{true};
    D2D1_DRAW_TEXT_OPTIONS options{D2D1_DRAW_TEXT_OPTIONS_NONE};
};

constexpr std::uint8_t MAX_IMAGE_SLICES = 9;

struct ImagePayload
{
    std::array<ImageSlice, MAX_IMAGE_SLICES> slices{};
    std::uint8_t slice_count{};
    D2D1_COLOR_F tint{D2D1::ColorF(1, 1, 1, 1)};
    float opacity{1.0f};
    D2D1_BITMAP_INTERPOLATION_MODE interpolation{D2D1_BITMAP_INTERPOLATION_MODE_LINEAR};
    bool tinted{};
};

enum class CommandType : std::uint8_t
{
    Clear,
    PushClip,
    PopClip,
    FillPath,
    StrokePath,
    Image,
};

struct Command
{
    struct ClearData
    {
        D2D1_COLOR_F color;
    };
    struct ClipData
    {
        D2D1_RECT_F bounds;
    };
    struct PathData
    {
        D2D1_MATRIX_3X2_F transform;
        D2D1_COLOR_F color;
        UINT32 gradient;
        UINT32 stroke;
        // The path as ranges of Painter::path_ops and Painter::path_texts.
        UINT32 ops_begin;
        UINT32 ops_count;
        UINT32 texts_begin;
        UINT32 texts_count;
        float alpha;
        bool is_gradient;
    };
    struct ImageData
    {
        D2D1_MATRIX_3X2_F transform;
        UINT32 resource;
        UINT32 payload;
    };

    CommandType type{};
    union {
        ClearData clear;
        ClipData clip;
        PathData path;
        ImageData image;
    };

    Command() : type(CommandType::Clear), clear{} {}
};

inline D2D1::Matrix3x2F to_matrix(const D2D1_MATRIX_3X2_F &matrix)
{
    return D2D1::Matrix3x2F(matrix._11, matrix._12, matrix._21, matrix._22, matrix._31, matrix._32);
}

struct StateSnapshot
{
    D2D1::Matrix3x2F transform = D2D1::Matrix3x2F::Identity();
    float alpha{1.0f};
    size_t clip_depth{};
};

struct Painter
{
    ID2D1RenderTarget *target{};
    LuaRenderer *context{};
    bool active{};

    D2D1::Matrix3x2F transform = D2D1::Matrix3x2F::Identity();
    float alpha{1.0f};
    std::vector<StateSnapshot> states;

    std::vector<D2D1_RECT_F> clips;

    // Every path of the frame, back to back. The current path is the tail starting at path_ops_begin and
    // path_texts_begin. Path commands reference ranges of these, so recording one doesn't copy the path.
    std::vector<PathOp> path_ops;
    std::vector<TextRun> path_texts;
    size_t path_ops_begin{};
    size_t path_texts_begin{};
    // How far the recorded commands reference path_ops and path_texts. Anything past it can be discarded.
    size_t path_ops_used{};
    size_t path_texts_used{};

    std::vector<Command> commands;
    std::vector<ImagePayload> image_payloads;
    std::vector<GradientResource> gradients;
    std::vector<StrokeResource> strokes;
    std::vector<TextFormatResource> text_formats;
    std::vector<ImageResource> images;
};

inline std::string hresult_message(const char *operation, HRESULT hr)
{
    char *system_message = nullptr;
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
        static_cast<DWORD>(hr), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), reinterpret_cast<char *>(&system_message), 0,
        nullptr);
    if (system_message)
    {
        std::string_view detail(system_message);
        while (!detail.empty() && (detail.back() == '\r' || detail.back() == '\n')) detail.remove_suffix(1);
        LocalFree(system_message);
        return std::format("{} failed (HRESULT 0x{:08X}): {}", operation, static_cast<unsigned long>(hr), detail);
    }
    return std::format("{} failed (HRESULT 0x{:08X})", operation, static_cast<unsigned long>(hr));
}

inline void fail_hr(const char *operation, HRESULT hr)
{
    throw sol::error(hresult_message(operation, hr));
}

inline D2D1_COLOR_F parse_hex_color(std::string_view hex)
{
    auto parse_hex_digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    if (hex.size() != 6 && hex.size() != 8) throw sol::error("color string must be \"#RRGGBB\" or \"#RRGGBBAA\"");
    int values[4] = {0, 0, 0, 255};
    for (size_t i = 0; i < hex.size(); i += 2)
    {
        const int high = parse_hex_digit(hex[i]);
        const int low = i + 1 < hex.size() ? parse_hex_digit(hex[i + 1]) : high;
        if (high < 0 || low < 0) throw sol::error("color string contains an invalid hex digit");
        values[i / 2] = high << 4 | low;
    }
    constexpr float scale = 1.0f / 255.0f;
    return D2D1::ColorF(values[0] * scale, values[1] * scale, values[2] * scale, values[3] * scale);
}

inline float narrow_number(lua_Number value)
{
    if (value > std::numeric_limits<float>::max()) return std::numeric_limits<float>::infinity();
    if (value < -std::numeric_limits<float>::max()) return -std::numeric_limits<float>::infinity();
    return static_cast<float>(value);
}

// The argument parsers below work on stack indices and use the C API directly. Going through sol::object creates and
// releases a registry reference for every value, which dominates the cost of recording a drawing call.

// A table field or array element, pushed onto the stack for as long as this object lives.
class Field
{
  public:
    Field(lua_State *L, int table, const char *name) : m_state(L)
    {
        lua_getfield(L, table, name);
        m_index = lua_gettop(L);
    }

    // Array elements are read without metamethods.
    Field(lua_State *L, int table, lua_Integer n) : m_state(L)
    {
        lua_rawgeti(L, table, n);
        m_index = lua_gettop(L);
    }

    ~Field() { lua_pop(m_state, 1); }

    Field(const Field &) = delete;
    Field &operator=(const Field &) = delete;

    [[nodiscard]] int index() const { return m_index; }
    [[nodiscard]] int type() const { return lua_type(m_state, m_index); }
    [[nodiscard]] bool is_nil() const { return lua_isnoneornil(m_state, m_index); }

  private:
    lua_State *m_state;
    int m_index{};
};

inline void require_table(lua_State *L, int index)
{
    if (lua_type(L, index) != LUA_TTABLE) throw sol::error("expected a table");
}

inline float check_painter_number(lua_State *L, int index)
{
    int valid{};
    const lua_Number value = lua_tonumberx(L, index, &valid);
    if (!valid) throw sol::error("expected a number");
    return narrow_number(value);
}

inline float table_painter_number(lua_State *L, int table, const char *field, float fallback, bool required = false)
{
    const Field value(L, table, field);
    if (!value.is_nil()) return check_painter_number(L, value.index());
    if (required) throw sol::error(std::format("field '{}' is required", field));
    return fallback;
}

inline std::string table_string(lua_State *L, int table, const char *field, const char *fallback)
{
    const Field value(L, table, field);
    if (value.is_nil()) return fallback;

    const auto *text = lua_tostring(L, value.index());
    if (!text) throw sol::error(std::format("field '{}' must be a string", field));
    return text;
}

inline bool table_bool(lua_State *L, int table, const char *field, bool fallback)
{
    const Field value(L, table, field);
    if (value.is_nil()) return fallback;
    return lua_toboolean(L, value.index()) != 0;
}

inline D2D1_COLOR_F check_color(lua_State *L, int index)
{
    if (lua_type(L, index) == LUA_TSTRING)
    {
        size_t length{};
        const char *text = lua_tolstring(L, index, &length);
        return parse_hex_color(std::string_view(text, length));
    }

    require_table(L, index);
    const float r = table_painter_number(L, index, "r", 0, true);
    const float g = table_painter_number(L, index, "g", 0, true);
    const float b = table_painter_number(L, index, "b", 0, true);
    const float a = table_painter_number(L, index, "a", 1);
    return D2D1::ColorF(r, g, b, a);
}

inline std::vector<GradientStop> check_gradient_stops(lua_State *L, int table)
{
    const size_t count = lua_rawlen(L, table);
    if (count < 2) throw sol::error("a gradient requires at least two color stops");
    if (count > UINT32_MAX || count > std::numeric_limits<size_t>::max() / sizeof(GradientStop))
        throw sol::error("a gradient has too many color stops");

    std::vector<GradientStop> stops;
    stops.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        const Field stop(L, table, static_cast<lua_Integer>(i + 1));
        require_table(L, stop.index());
        const float value = table_painter_number(L, stop.index(), "offset", 0, true);
        const float offset = std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 1.0f;
        const Field color(L, stop.index(), "color");
        stops.push_back({offset, check_color(L, color.index())});
    }

    std::stable_sort(stops.begin(), stops.end(), [](const auto &a, const auto &b) { return a.offset < b.offset; });
    return stops;
}

inline bool has_color_channels(lua_State *L, int table)
{
    for (const char *name : {"r", "g", "b"})
        if (Field(L, table, name).is_nil()) return false;
    return true;
}

inline Paint check_paint(lua_State *L, int index)
{
    if (lua_type(L, index) != LUA_TTABLE) return {false, {}, check_color(L, index)};

    const Field kind(L, index, "type");
    if (kind.type() != LUA_TSTRING || has_color_channels(L, index)) return {false, {}, check_color(L, index)};

    size_t type_length{};
    const char *type_data = lua_tolstring(L, kind.index(), &type_length);
    const std::string_view type(type_data, type_length);
    Gradient gradient{};
    if (type == "linear_gradient")
    {
        gradient.type = GradientType::Linear;
        const auto coordinate = [&](const char *field) {
            const float value = table_painter_number(L, index, field, 0, true);
            return std::isfinite(value) ? value : 0.0f;
        };
        gradient.point0 = D2D1::Point2F(coordinate("x0"), coordinate("y0"));
        gradient.point1 = D2D1::Point2F(coordinate("x1"), coordinate("y1"));
        if (gradient.point0.x == gradient.point1.x && gradient.point0.y == gradient.point1.y)
        {
            const float next_x = gradient.point0.x + 1.0f;
            const float next_y = gradient.point0.y + 1.0f;
            if (std::isfinite(next_x) && next_x != gradient.point0.x)
                gradient.point1.x = next_x;
            else if (std::isfinite(next_y) && next_y != gradient.point0.y)
                gradient.point1.y = next_y;
            else
            {
                gradient.point0 = D2D1::Point2F(0, 0);
                gradient.point1 = D2D1::Point2F(1, 0);
            }
        }
    }
    else if (type == "radial_gradient")
    {
        gradient.type = GradientType::Radial;
        const auto coordinate = [&](const char *field) {
            const float value = table_painter_number(L, index, field, 0, true);
            return std::isfinite(value) ? value : 0.0f;
        };
        gradient.point0 = D2D1::Point2F(coordinate("center_x"), coordinate("center_y"));
        const auto radius = [&](const char *field) {
            const float value = table_painter_number(L, index, field, 0, true);
            return std::isfinite(value) ? std::max(value, 0.001f) : 1.0f;
        };
        gradient.point1 = D2D1::Point2F(radius("radius_x"), radius("radius_y"));
    }
    else
    {
        throw sol::error(std::format("unknown painter gradient type '{}'", type));
    }

    const Field stops(L, index, "stops");
    require_table(L, stops.index());
    gradient.stops = check_gradient_stops(L, stops.index());
    return {true, std::move(gradient), {}};
}

inline D2D1_RECT_F check_rect(lua_State *L, int table)
{
    float x = table_painter_number(L, table, "x", 0, true);
    float y = table_painter_number(L, table, "y", 0, true);
    float width = table_painter_number(L, table, "w", 0, true);
    float height = table_painter_number(L, table, "h", 0, true);
    if (width < 0)
    {
        x += width;
        width = -width;
    }
    if (height < 0)
    {
        y += height;
        height = -height;
    }
    return D2D1::RectF(x, y, x + width, y + height);
}

inline D2D1_RECT_F check_rect(const sol::stack_table &table)
{
    return check_rect(table.lua_state(), table.stack_index());
}

inline lua_Integer check_integer(lua_State *L, int index)
{
    int valid{};
    const auto integer = lua_tointegerx(L, index, &valid);
    if (!valid) throw sol::error("expected an integer");
    return integer;
}

inline LuaRenderer *check_context(lua_State *L)
{
    auto *environment = LuaRealmManager::instance().get_by_state(L);
    if (!environment) throw sol::error("painter is unavailable outside a Lua realm");
    environment->current_renderer().ensure_d2d_renderer_created();
    auto *context = &environment->current_renderer();
    if (context->d2d_render_target_stack.empty() || !context->d2d_render_target_stack.top())
        throw sol::error("Direct2D renderer is unavailable");
    return context;
}

inline Image *check_image(lua_State *L, int index)
{
    auto *image = static_cast<Image *>(luaL_testudata(L, index, IMAGE_MT));
    if (!image) throw sol::error("expected a PainterImage");
    if (image->closed || !image->target || !image->bitmap) throw sol::error("attempt to use a closed PainterImage");
    return image;
}

inline Painter *check_painter(lua_State *L, int index)
{
    auto *painter = static_cast<Painter *>(luaL_testudata(L, index, PAINTER_MT));
    if (!painter) throw sol::error("expected a Painter");
    if (!painter->active || !painter->target || !painter->context)
        throw sol::error("Painter is no longer valid (painters are callback-scoped)");
    if (painter->context->d2d_render_target_stack.empty() ||
        painter->context->d2d_render_target_stack.top() != painter->target)
        throw sol::error("Painter target is no longer active");
    return painter;
}

inline Painter *check_painter(sol::stack_object self)
{
    return check_painter(self.lua_state(), self.stack_index());
}

inline int set_current_painter(lua_State *L, int index)
{
    lua_rawgetp(L, LUA_REGISTRYINDEX, &current_painter_registry);
    const int previous = lua_gettop(L);
    lua_pushvalue(L, index);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &current_painter_registry);
    return previous;
}

inline void restore_current_painter(lua_State *L, int previous)
{
    lua_pushvalue(L, previous);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &current_painter_registry);
}

inline bool gradient_equal(const Gradient &a, const Gradient &b)
{
    if (a.type != b.type || a.point0.x != b.point0.x || a.point0.y != b.point0.y || a.point1.x != b.point1.x ||
        a.point1.y != b.point1.y || a.stops.size() != b.stops.size())
        return false;
    for (size_t i = 0; i < a.stops.size(); ++i)
        if (a.stops[i].offset != b.stops[i].offset || !(a.stops[i].color == b.stops[i].color)) return false;
    return true;
}

inline UINT32 intern_gradient(Painter *painter, Gradient gradient)
{
    for (UINT32 i = 0; i < painter->gradients.size(); ++i)
        if (gradient_equal(painter->gradients[i].value, gradient)) return i;
    painter->gradients.push_back({std::move(gradient)});
    return static_cast<UINT32>(painter->gradients.size() - 1);
}

inline void close_image(Image *image)
{
    if (image->closed) return;
    image->target.Reset();
    image->bitmap.Reset();
    image->closed = true;
}

inline Painter *push_painter(lua_State *L, LuaRenderer *context, ID2D1RenderTarget *target)
{
    auto *painter = new (lua_newuserdata(L, sizeof(Painter))) Painter{};
    painter->target = target;
    painter->context = context;
    painter->active = true;
    luaL_getmetatable(L, PAINTER_MT);
    lua_setmetatable(L, -2);
    return painter;
}

inline void discard_commands(Painter *painter)
{
    if (!painter) return;
    painter->commands.clear();
    painter->image_payloads.clear();
    painter->gradients.clear();
    painter->strokes.clear();
    painter->text_formats.clear();
    painter->images.clear();
    painter->path_ops.clear();
    painter->path_texts.clear();
    painter->path_ops_begin = painter->path_ops_used = 0;
    painter->path_texts_begin = painter->path_texts_used = 0;
    painter->states.clear();
    painter->clips.clear();
}

inline void invalidate_painter(Painter *painter)
{
    if (!painter) return;
    discard_commands(painter);
    painter->active = false;
    painter->target = nullptr;
    painter->context = nullptr;
}

inline D2D1_CAP_STYLE parse_cap(const std::string &value)
{
    if (value == "butt") return D2D1_CAP_STYLE_FLAT;
    if (value == "round") return D2D1_CAP_STYLE_ROUND;
    if (value == "square") return D2D1_CAP_STYLE_SQUARE;
    throw sol::error(std::format("invalid stroke cap '{}'", value));
}

inline D2D1_LINE_JOIN parse_join(const std::string &value)
{
    if (value == "miter") return D2D1_LINE_JOIN_MITER;
    if (value == "round") return D2D1_LINE_JOIN_ROUND;
    if (value == "bevel") return D2D1_LINE_JOIN_BEVEL;
    throw sol::error(std::format("invalid stroke join '{}'", value));
}

inline Stroke check_stroke(lua_State *L, int index)
{
    Stroke result{};
    if (lua_isnoneornil(L, index)) return result;
    require_table(L, index);
    result.specified = true;
    result.width = table_painter_number(L, index, "width", 1);

    const auto cap = parse_cap(table_string(L, index, "cap", "butt"));
    const auto join = parse_join(table_string(L, index, "join", "miter"));
    const float miter = table_painter_number(L, index, "miter_limit", 4);
    const float offset = table_painter_number(L, index, "dash_offset", 0);

    const Field dashes(L, index, "dashes");
    if (!dashes.is_nil())
    {
        require_table(L, dashes.index());
        const size_t count = lua_rawlen(L, dashes.index());
        result.dashes.reserve(count);
        for (size_t i = 0; i < count; ++i)
        {
            const Field dash(L, dashes.index(), static_cast<lua_Integer>(i + 1));
            result.dashes.push_back(check_painter_number(L, dash.index()) / result.width);
        }
    }

    result.properties = D2D1::StrokeStyleProperties(cap, cap, cap, join, miter,
        result.dashes.empty() ? D2D1_DASH_STYLE_SOLID : D2D1_DASH_STYLE_CUSTOM, offset / result.width);
    return result;
}

inline UINT32 intern_stroke(Painter *painter, Stroke stroke)
{
    for (UINT32 i = 0; i < painter->strokes.size(); ++i)
        if (painter->strokes[i].value == stroke) return i;
    painter->strokes.push_back({std::move(stroke), nullptr});
    return static_cast<UINT32>(painter->strokes.size() - 1);
}

inline std::string check_string(lua_State *L, int index)
{
    const auto *text = lua_tostring(L, index);
    if (!text) throw sol::error("expected a string");
    return text;
}

inline std::wstring check_wide_string(lua_State *L, int index)
{
    const auto text = check_string(L, index);
    if (text.empty()) return {};
    auto wide = IOUtils::to_wide_string(text);
    if (wide.empty()) throw sol::error("string is not valid UTF-8");
    return wide;
}

inline TextStyle check_text_style(lua_State *L, int table)
{
    TextStyle style{};

    {
        const Field family(L, table, "family");
        if (family.type() == LUA_TTABLE)
        {
            const size_t count = lua_rawlen(L, family.index());
            for (size_t i = 0; i < count; ++i)
            {
                const Field item(L, family.index(), static_cast<lua_Integer>(i + 1));
                auto candidate = check_wide_string(L, item.index());
                if (!candidate.empty() && style.family == L"Segoe UI") style.family = std::move(candidate);
            }
        }
        else if (!family.is_nil())
        {
            style.family = check_wide_string(L, family.index());
        }
    }
    if (style.family.empty()) style.family = L"Segoe UI";

    style.size = table_painter_number(L, table, "size", 12);
    const float weight = table_painter_number(L, table, "weight", 400);
    if (weight < 1 || weight > 1000 || std::floor(weight) != weight)
        throw sol::error("font weight must be an integer from 1 through 1000");
    style.weight = static_cast<DWRITE_FONT_WEIGHT>(static_cast<int>(weight));
    const auto slant = table_string(L, table, "slant", "normal");
    if (slant == "normal")
        style.slant = DWRITE_FONT_STYLE_NORMAL;
    else if (slant == "italic")
        style.slant = DWRITE_FONT_STYLE_ITALIC;
    else if (slant == "oblique")
        style.slant = DWRITE_FONT_STYLE_OBLIQUE;
    else
        throw sol::error(std::format("invalid font slant '{}'", slant));
    style.underline = table_bool(L, table, "underline", false);
    style.strikethrough = table_bool(L, table, "strikethrough", false);
    style.letter_spacing = table_painter_number(L, table, "letter_spacing", 0);
    const Field line_height(L, table, "line_height");
    if (!line_height.is_nil())
    {
        style.line_height = check_painter_number(L, line_height.index());
        style.has_line_height = true;
    }
    style.antialiased = table_bool(L, table, "antialiased", true);
    return style;
}

inline UINT32 intern_text_format(Painter *painter, const TextStyle &style, DWRITE_TEXT_ALIGNMENT alignment,
    DWRITE_PARAGRAPH_ALIGNMENT paragraph_alignment, DWRITE_WORD_WRAPPING wrapping)
{
    for (UINT32 i = 0; i < painter->text_formats.size(); ++i)
    {
        const auto &candidate = painter->text_formats[i];
        if (candidate.alignment == alignment && candidate.paragraph_alignment == paragraph_alignment &&
            candidate.wrapping == wrapping && candidate.style == style)
            return i;
    }
    TextFormatResource resource{};
    resource.style = style;
    resource.alignment = alignment;
    resource.paragraph_alignment = paragraph_alignment;
    resource.wrapping = wrapping;
    painter->text_formats.push_back(std::move(resource));
    return static_cast<UINT32>(painter->text_formats.size() - 1);
}

inline UINT32 intern_image(Painter *painter, const Image &image)
{
    for (UINT32 i = 0; i < painter->images.size(); ++i)
        if (painter->images[i].bitmap.Get() == image.bitmap.Get()) return i;
    painter->images.push_back({image.bitmap, image.width, image.height});
    return static_cast<UINT32>(painter->images.size() - 1);
}

inline std::vector<D2D1_POINT_2F> check_points(lua_State *L, int table)
{
    // The elements are read raw, which userdata passing for a table doesn't support.
    require_table(L, table);
    const size_t count = lua_rawlen(L, table);
    if (count < 4 || (count & 1) != 0) throw sol::error("points must contain at least two x/y pairs");

    std::vector<D2D1_POINT_2F> points;
    points.reserve(count / 2);
    for (size_t i = 0; i < count; i += 2)
    {
        const Field x(L, table, static_cast<lua_Integer>(i + 1));
        const float x_value = check_painter_number(L, x.index());
        const Field y(L, table, static_cast<lua_Integer>(i + 2));
        points.push_back(D2D1::Point2F(x_value, check_painter_number(L, y.index())));
    }
    return points;
}

inline DWRITE_WORD_WRAPPING parse_wrap(const std::string &wrap)
{
    if (wrap == "none") return DWRITE_WORD_WRAPPING_NO_WRAP;
    if (wrap == "word") return DWRITE_WORD_WRAPPING_WRAP;
    if (wrap == "character") return DWRITE_WORD_WRAPPING_CHARACTER;
    throw sol::error(std::format("invalid text wrap mode '{}'", wrap));
}

struct TextHitTestOptions
{
    float width = UNCONSTRAINED_LAYOUT_SIZE;
    float height = UNCONSTRAINED_LAYOUT_SIZE;
    bool has_width = false;
    std::string wrap = "none";
    std::string overflow = "clip";
    bool clip = true;
    bool fit = false;
    DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING;
    DWRITE_PARAGRAPH_ALIGNMENT paragraph_alignment = DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
};

inline TextHitTestOptions check_text_hit_test_options(lua_State *L, int table)
{
    TextHitTestOptions options;
    if (lua_isnoneornil(L, table)) return options;
    require_table(L, table);
    {
        const Field w_field(L, table, "w");
        if (!w_field.is_nil())
        {
            options.width = check_painter_number(L, w_field.index());
            options.has_width = true;
        }
        const Field h_field(L, table, "h");
        if (!h_field.is_nil()) options.height = check_painter_number(L, h_field.index());
    }
    options.wrap = table_string(L, table, "wrap", options.has_width ? "word" : "none");
    options.overflow = table_string(L, table, "overflow", "clip");
    if (options.overflow != "visible" && options.overflow != "clip" && options.overflow != "ellipsis")
        throw sol::error(std::format("invalid text overflow mode '{}'", options.overflow));
    options.clip = table_bool(L, table, "clip", true);
    options.fit = table_bool(L, table, "fit", false);
    const auto align_x = table_string(L, table, "align_x", "left");
    if (align_x == "left")
        options.alignment = DWRITE_TEXT_ALIGNMENT_LEADING;
    else if (align_x == "center")
        options.alignment = DWRITE_TEXT_ALIGNMENT_CENTER;
    else if (align_x == "right")
        options.alignment = DWRITE_TEXT_ALIGNMENT_TRAILING;
    else if (align_x == "justify")
        options.alignment = DWRITE_TEXT_ALIGNMENT_JUSTIFIED;
    else
        throw sol::error(std::format("invalid horizontal text alignment '{}'", align_x));
    const auto align_y = table_string(L, table, "align_y", "top");
    if (align_y == "top")
        options.paragraph_alignment = DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
    else if (align_y == "center")
        options.paragraph_alignment = DWRITE_PARAGRAPH_ALIGNMENT_CENTER;
    else if (align_y == "bottom")
        options.paragraph_alignment = DWRITE_PARAGRAPH_ALIGNMENT_FAR;
    else
        throw sol::error(std::format("invalid vertical text alignment '{}'", align_y));
    return options;
}

struct TextLayoutCacheKey
{
    std::wstring text;
    TextStyle style{};
    DWRITE_TEXT_ALIGNMENT alignment{};
    DWRITE_PARAGRAPH_ALIGNMENT paragraph_alignment{};
    DWRITE_WORD_WRAPPING wrapping{};
    float width{};
    float height{};
    bool ellipsis{};
    bool fit{};

    bool operator==(const TextLayoutCacheKey &) const = default;
};

struct TextLayoutCacheKeyHash
{
    template <typename T> static void combine(size_t &seed, const T &value)
    {
        seed ^= std::hash<T>{}(value) + static_cast<size_t>(0x9e3779b9) + (seed << 6) + (seed >> 2);
    }

    size_t operator()(const TextLayoutCacheKey &key) const
    {
        size_t hash = std::hash<std::wstring>{}(key.text);
        combine(hash, key.style.family);
        combine(hash, key.style.size);
        combine(hash, static_cast<int>(key.style.weight));
        combine(hash, static_cast<int>(key.style.slant));
        combine(hash, key.style.underline);
        combine(hash, key.style.strikethrough);
        combine(hash, key.style.letter_spacing);
        combine(hash, key.style.line_height);
        combine(hash, key.style.has_line_height);
        combine(hash, key.style.antialiased);
        combine(hash, static_cast<int>(key.alignment));
        combine(hash, static_cast<int>(key.paragraph_alignment));
        combine(hash, static_cast<int>(key.wrapping));
        combine(hash, key.width);
        combine(hash, key.height);
        combine(hash, key.ellipsis);
        combine(hash, key.fit);
        return hash;
    }
};

class TextLayoutCache : public LRU::Cache<TextLayoutCacheKey, ComPtr<IDWriteTextLayout>, TextLayoutCacheKeyHash>
{
    using Base = LRU::Cache<TextLayoutCacheKey, ComPtr<IDWriteTextLayout>, TextLayoutCacheKeyHash>;

  public:
    TextLayoutCache() : Base(TEXT_LAYOUT_CACHE_CAPACITY, {}) {}
    using Base::Base;
};

struct TextMeasurement
{
    float width{};
    float height{};
    UINT32 line_count{};
    float baseline{};
    bool truncated{};
};

struct TextMeasurementCacheKey
{
    std::wstring text;
    TextStyle style{};
    float width{};
    float height{};
    lua_Integer max_lines{};
    DWRITE_WORD_WRAPPING wrapping{};
    bool has_width{};
    bool has_height{};

    bool operator==(const TextMeasurementCacheKey &) const = default;
};

struct TextMeasurementCacheKeyHash
{
    template <typename T> static void combine(size_t &seed, const T &value)
    {
        seed ^= std::hash<T>{}(value) + static_cast<size_t>(0x9e3779b9) + (seed << 6) + (seed >> 2);
    }

    size_t operator()(const TextMeasurementCacheKey &key) const
    {
        size_t hash = std::hash<std::wstring>{}(key.text);
        combine(hash, key.style.family);
        combine(hash, key.style.size);
        combine(hash, static_cast<int>(key.style.weight));
        combine(hash, static_cast<int>(key.style.slant));
        combine(hash, key.style.underline);
        combine(hash, key.style.strikethrough);
        combine(hash, key.style.letter_spacing);
        combine(hash, key.style.line_height);
        combine(hash, key.style.has_line_height);
        combine(hash, key.style.antialiased);
        combine(hash, key.width);
        combine(hash, key.height);
        combine(hash, key.max_lines);
        combine(hash, static_cast<int>(key.wrapping));
        combine(hash, key.has_width);
        combine(hash, key.has_height);
        return hash;
    }
};

class TextMeasurementCache : public LRU::Cache<TextMeasurementCacheKey, TextMeasurement, TextMeasurementCacheKeyHash>
{
    using Base = LRU::Cache<TextMeasurementCacheKey, TextMeasurement, TextMeasurementCacheKeyHash>;

  public:
    TextMeasurementCache() : Base(TEXT_MEASUREMENT_CACHE_CAPACITY, {}) {}
    using Base::Base;
};

inline sol::table create_text_measurement(sol::state_view lua, const TextMeasurement &measurement)
{
    return lua.create_table_with("w", measurement.width, "h", measurement.height, "line_count", measurement.line_count,
        "baseline", measurement.baseline, "truncated", measurement.truncated);
}

inline PathOp make_move(float x, float y)
{
    PathOp op{};
    op.kind = PathOp::Kind::Move;
    op.point0 = D2D1::Point2F(x, y);
    return op;
}

inline PathOp make_line(float x, float y)
{
    PathOp op{};
    op.kind = PathOp::Kind::Line;
    op.point0 = D2D1::Point2F(x, y);
    return op;
}

inline PathOp make_cubic(float c1x, float c1y, float c2x, float c2y, float x, float y)
{
    PathOp op{};
    op.kind = PathOp::Kind::Cubic;
    op.point0 = D2D1::Point2F(c1x, c1y);
    op.curve.point1 = D2D1::Point2F(c2x, c2y);
    op.curve.point2 = D2D1::Point2F(x, y);
    return op;
}

inline PathOp make_quadratic(float cx, float cy, float x, float y)
{
    PathOp op{};
    op.kind = PathOp::Kind::Quadratic;
    op.point0 = D2D1::Point2F(cx, cy);
    op.curve.point1 = D2D1::Point2F(x, y);
    return op;
}

inline PathOp make_arc(float x, float y, float radius, float start_angle, float end_angle, bool ccw)
{
    PathOp op{};
    op.kind = PathOp::Kind::Arc;
    op.point0 = D2D1::Point2F(x, y);
    op.arc.radius = radius;
    op.arc.start_angle = start_angle;
    op.arc.end_angle = end_angle;
    op.arc.ccw = ccw;
    return op;
}

inline PathOp make_close()
{
    PathOp op{};
    op.kind = PathOp::Kind::Close;
    return op;
}

inline void append_rect(std::vector<PathOp> &ops, const D2D1_RECT_F &rect)
{
    ops.push_back(make_move(rect.left, rect.top));
    ops.push_back(make_line(rect.right, rect.top));
    ops.push_back(make_line(rect.right, rect.bottom));
    ops.push_back(make_line(rect.left, rect.bottom));
    ops.push_back(make_close());
}

inline void append_round_rect(std::vector<PathOp> &ops, const D2D1_RECT_F &rect, float radius)
{
    const float rad = radius;
    if (rad == 0)
    {
        append_rect(ops, rect);
        return;
    }
    const float left_center = rect.left + rad;
    const float right_center = rect.right - rad;
    const float top_center = rect.top + rad;
    const float bottom_center = rect.bottom - rad;
    ops.push_back(make_move(left_center, rect.top));
    ops.push_back(make_line(right_center, rect.top));
    ops.push_back(make_arc(right_center, top_center, rad, -std::numbers::pi * 0.5f, 0, false));
    ops.push_back(make_line(rect.right, bottom_center));
    ops.push_back(make_arc(right_center, bottom_center, rad, 0, std::numbers::pi * 0.5f, false));
    ops.push_back(make_line(left_center, rect.bottom));
    ops.push_back(make_arc(left_center, bottom_center, rad, std::numbers::pi * 0.5f, std::numbers::pi, false));
    ops.push_back(make_line(rect.left, top_center));
    ops.push_back(make_arc(left_center, top_center, rad, std::numbers::pi, std::numbers::pi * 1.5f, false));
    ops.push_back(make_close());
}

inline void append_circle(std::vector<PathOp> &ops, const D2D1_RECT_F &rect)
{
    const float center_x = (rect.left + rect.right) * 0.5f;
    const float center_y = (rect.top + rect.bottom) * 0.5f;
    const float radius = std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.5f;
    if (radius == 0) return;
    ops.push_back(make_move(center_x + radius, center_y));
    ops.push_back(make_arc(center_x, center_y, radius, 0, 2 * std::numbers::pi, false));
    ops.push_back(make_close());
}

inline bool points_equal(D2D1_POINT_2F a, D2D1_POINT_2F b)
{
    return std::fabs(a.x - b.x) < 1e-6f && std::fabs(a.y - b.y) < 1e-6f;
}

inline ComPtr<ID2D1PathGeometry> build_geometry(ID2D1Factory *factory, std::span<const PathOp> ops)
{
    ComPtr<ID2D1PathGeometry> geometry;
    need(factory->CreatePathGeometry(&geometry), "ID2D1Factory::CreatePathGeometry");
    need(geometry, "ID2D1Factory::CreatePathGeometry returned null");
    ComPtr<ID2D1GeometrySink> sink;
    need(geometry->Open(&sink), "ID2D1PathGeometry::Open");
    need(sink, "ID2D1PathGeometry::Open returned null");

    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    bool figure_open = false;
    D2D1_POINT_2F current{};

    auto begin = [&](D2D1_POINT_2F point) {
        sink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED);
        figure_open = true;
        current = point;
    };
    auto end_figure = [&](bool close) {
        if (!figure_open) return;
        sink->EndFigure(close ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        figure_open = false;
    };

    for (const auto &op : ops)
    {
        switch (op.kind)
        {
        case PathOp::Kind::Move:
            end_figure(false);
            begin(op.point0);
            break;
        case PathOp::Kind::Line:
            if (!figure_open)
                begin(op.point0);
            else
                sink->AddLine(op.point0);
            current = op.point0;
            break;
        case PathOp::Kind::Cubic:
            if (!figure_open) begin(op.point0);
            sink->AddBezier(D2D1_BEZIER_SEGMENT{op.point0, op.curve.point1, op.curve.point2});
            current = op.curve.point2;
            break;
        case PathOp::Kind::Quadratic: {
            const D2D1_POINT_2F start = figure_open ? current : op.point0;
            if (!figure_open) begin(start);
            const D2D1_POINT_2F control = op.point0;
            const D2D1_POINT_2F end = op.curve.point1;
            const D2D1_POINT_2F c1 = D2D1::Point2F(
                start.x + (2.0f / 3.0f) * (control.x - start.x), start.y + (2.0f / 3.0f) * (control.y - start.y));
            const D2D1_POINT_2F c2 =
                D2D1::Point2F(end.x + (2.0f / 3.0f) * (control.x - end.x), end.y + (2.0f / 3.0f) * (control.y - end.y));
            sink->AddBezier(D2D1_BEZIER_SEGMENT{c1, c2, end});
            current = end;
            break;
        }
        case PathOp::Kind::Arc: {
            if (op.arc.radius == 0) break;
            const float two_pi = 2 * std::numbers::pi;
            const float delta = op.arc.end_angle - op.arc.start_angle;
            if (std::fabs(delta) < 1e-6f) break;
            float sweep = std::fmod(delta, two_pi);
            if (std::fabs(sweep) < 1e-6f)
                sweep = op.arc.ccw ? -two_pi : two_pi;
            else if (op.arc.ccw && sweep > 0)
                sweep -= two_pi;
            else if (!op.arc.ccw && sweep < 0)
                sweep += two_pi;
            const D2D1_POINT_2F center = op.point0;
            const D2D1_POINT_2F start = D2D1::Point2F(center.x + op.arc.radius * std::cos(op.arc.start_angle),
                center.y + op.arc.radius * std::sin(op.arc.start_angle));
            if (!figure_open)
                begin(start);
            else if (!points_equal(current, start))
                sink->AddLine(start);
            const float segment_count = std::ceil(std::fabs(sweep) / (std::numbers::pi * 0.5f));
            const int segments = std::isfinite(segment_count) ? std::max(1, static_cast<int>(segment_count)) : 1;
            const auto direction = op.arc.ccw ? D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE : D2D1_SWEEP_DIRECTION_CLOCKWISE;
            for (int i = 1; i <= segments; ++i)
            {
                const float angle = op.arc.start_angle + sweep * static_cast<float>(i) / static_cast<float>(segments);
                D2D1_ARC_SEGMENT segment{};
                segment.point = D2D1::Point2F(
                    center.x + op.arc.radius * std::cos(angle), center.y + op.arc.radius * std::sin(angle));
                segment.size = D2D1::SizeF(op.arc.radius, op.arc.radius);
                segment.rotationAngle = 0;
                segment.sweepDirection = direction;
                segment.arcSize = D2D1_ARC_SIZE_SMALL;
                sink->AddArc(segment);
            }
            current = D2D1::Point2F(center.x + op.arc.radius * std::cos(op.arc.start_angle + sweep),
                center.y + op.arc.radius * std::sin(op.arc.start_angle + sweep));
            break;
        }
        case PathOp::Kind::Close:
            end_figure(true);
            break;
        }
    }
    end_figure(false);
    need(sink->Close(), "ID2D1PathGeometry::Close");
    return geometry;
}

inline void create_text_factory(ComPtr<IDWriteFactory> &factory)
{
    factory.Reset();
    need(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
             reinterpret_cast<IUnknown **>(factory.GetAddressOf())),
        "DWriteCreateFactory");
    need(factory, "DWriteCreateFactory returned null");
}

inline void create_text_format(IDWriteFactory *factory, const TextStyle &style, ComPtr<IDWriteTextFormat> &format)
{
    format.Reset();
    need(factory->CreateTextFormat(style.family.c_str(), nullptr, style.weight, style.slant, DWRITE_FONT_STRETCH_NORMAL,
             style.size, L"", &format),
        "IDWriteFactory::CreateTextFormat");
    need(format, "IDWriteFactory::CreateTextFormat returned null");
    if (style.has_line_height)
    {
        const float spacing = style.size * style.line_height;
        need(format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, spacing, spacing * 0.8f),
            "IDWriteTextFormat::SetLineSpacing");
    }
}

class TextFactoryCache
{
  public:
    IDWriteFactory *get()
    {
        if (!m_factory) create_text_factory(m_factory);
        return m_factory.Get();
    }

  private:
    ComPtr<IDWriteFactory> m_factory;
};

inline TextFactoryCache *get_text_factory_cache(lua_State *L)
{
    auto *environment = LuaRealmManager::instance().get_by_state(L);
    if (!environment) return nullptr;
    auto &cache = environment->current_renderer().painter_text_factory;
    if (!cache) cache = std::make_shared<TextFactoryCache>();
    return cache.get();
}

inline HRESULT create_text_layout(IDWriteFactory *factory, const wchar_t *text, UINT32 length,
    IDWriteTextFormat *format, float width, float height, ComPtr<IDWriteTextLayout> &layout)
{
    return factory->CreateTextLayout(text, length, format, width, height, &layout);
}

inline void apply_text_style(IDWriteTextLayout *layout, const TextStyle &style, UINT32 length)
{
    const DWRITE_TEXT_RANGE range{0, length};
    if (style.underline) need(layout->SetUnderline(TRUE, range), "IDWriteTextLayout::SetUnderline");
    if (style.strikethrough) need(layout->SetStrikethrough(TRUE, range), "IDWriteTextLayout::SetStrikethrough");
    if (style.letter_spacing != 0)
    {
        ComPtr<IDWriteTextLayout1> layout1;
        need(layout->QueryInterface(IID_PPV_ARGS(&layout1)),
            "IDWriteTextLayout1 is unsupported by this DirectWrite version (letter spacing)");
        need(layout1, "IDWriteTextLayout1 QueryInterface returned null");
        need(
            layout1->SetCharacterSpacing(0, style.letter_spacing, 0, range), "IDWriteTextLayout1::SetCharacterSpacing");
    }
}

inline ComPtr<IDWriteTextLayout> create_text_hit_test_layout(
    lua_State *L, const std::wstring &text, const TextStyle &style, const TextHitTestOptions &options)
{
    const DWRITE_WORD_WRAPPING wrapping = parse_wrap(options.wrap);
    const float layout_width = options.fit ? UNCONSTRAINED_LAYOUT_SIZE : options.width;
    const float layout_height = options.fit ? UNCONSTRAINED_LAYOUT_SIZE : options.height;
    const auto layout_alignment = options.fit ? DWRITE_TEXT_ALIGNMENT_LEADING : options.alignment;
    const auto layout_paragraph_alignment = options.fit ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : options.paragraph_alignment;
    auto *factory_cache = get_text_factory_cache(L);
    ComPtr<IDWriteFactory> local_factory;
    ComPtr<IDWriteTextFormat> format;
    IDWriteFactory *factory = factory_cache ? factory_cache->get() : nullptr;
    if (!factory)
    {
        create_text_factory(local_factory);
        factory = local_factory.Get();
    }
    create_text_format(factory, style, format);
    need(format->SetTextAlignment(layout_alignment), "IDWriteTextFormat::SetTextAlignment");
    need(format->SetParagraphAlignment(layout_paragraph_alignment), "IDWriteTextFormat::SetParagraphAlignment");
    need(format->SetWordWrapping(wrapping), "IDWriteTextFormat::SetWordWrapping");

    ComPtr<IDWriteTextLayout> layout;
    const UINT32 length = static_cast<UINT32>(std::min<size_t>(text.size(), UINT32_MAX));
    need(create_text_layout(factory, text.data(), length, format.Get(), layout_width, layout_height, layout),
        "IDWriteFactory::CreateTextLayout");
    need(layout, "IDWriteFactory::CreateTextLayout returned null");
    apply_text_style(layout.Get(), style, length);
    if (options.overflow == "ellipsis" && !options.fit)
    {
        ComPtr<IDWriteInlineObject> ellipsis;
        need(
            factory->CreateEllipsisTrimmingSign(format.Get(), &ellipsis), "IDWriteFactory::CreateEllipsisTrimmingSign");
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        need(layout->SetTrimming(&trimming, ellipsis.Get()), "IDWriteTextLayout::SetTrimming");
    }
    return layout;
}

struct TextFitTransform
{
    float scale{1.0f};
    float offset_x{};
    float offset_y{};
};

inline TextFitTransform get_text_fit_transform(IDWriteTextLayout *layout, const TextHitTestOptions &options)
{
    DWRITE_TEXT_METRICS metrics{};
    need(layout->GetMetrics(&metrics), "IDWriteTextLayout::GetMetrics");
    const float scale = std::min(1.0f,
        std::min(metrics.widthIncludingTrailingWhitespace > 0 ? options.width / metrics.widthIncludingTrailingWhitespace
                                                              : 1.0f,
            metrics.height > 0 ? options.height / metrics.height : 1.0f));
    if (!(scale > 0) || !std::isfinite(scale)) return {};
    const float fitted_width = metrics.widthIncludingTrailingWhitespace * scale;
    const float fitted_height = metrics.height * scale;
    TextFitTransform transform{scale};
    if (options.alignment == DWRITE_TEXT_ALIGNMENT_CENTER)
        transform.offset_x = (options.width - fitted_width) * 0.5f;
    else if (options.alignment == DWRITE_TEXT_ALIGNMENT_TRAILING)
        transform.offset_x = options.width - fitted_width;
    if (options.paragraph_alignment == DWRITE_PARAGRAPH_ALIGNMENT_CENTER)
        transform.offset_y = (options.height - fitted_height) * 0.5f;
    else if (options.paragraph_alignment == DWRITE_PARAGRAPH_ALIGNMENT_FAR)
        transform.offset_y = options.height - fitted_height;
    return transform;
}

inline void create_image_target(LuaRenderer &renderer, UINT width, UINT height, bool clear,
    ComPtr<ID2D1BitmapRenderTarget> &target, ComPtr<ID2D1Bitmap> &bitmap)
{
    const LuaRenderer::DrawLock lock(renderer);
    auto *parent = renderer.d2d_render_target_stack.top();
    target.Reset();
    bitmap.Reset();
    const D2D1_SIZE_F dip_size = D2D1::SizeF(static_cast<float>(width), static_cast<float>(height));
    const D2D1_SIZE_U pixel_size = D2D1::SizeU(width, height);
    need(parent->CreateCompatibleRenderTarget(
             &dip_size, &pixel_size, nullptr, D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, &target),
        "ID2D1RenderTarget::CreateCompatibleRenderTarget");
    need(target, "ID2D1RenderTarget::CreateCompatibleRenderTarget returned null");
    if (clear)
    {
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0, 0, 0, 0));
        need(target->EndDraw(), "ID2D1BitmapRenderTarget::EndDraw");
    }
    need(target->GetBitmap(&bitmap), "ID2D1BitmapRenderTarget::GetBitmap");
    need(bitmap, "ID2D1BitmapRenderTarget::GetBitmap returned null");
}

inline Image *push_image(
    lua_State *L, ComPtr<ID2D1BitmapRenderTarget> &&target, ComPtr<ID2D1Bitmap> &&bitmap, UINT width, UINT height)
{
    auto *image = new (lua_newuserdata(L, sizeof(Image))) Image{};
    image->target = std::move(target);
    image->bitmap = std::move(bitmap);
    image->width = width;
    image->height = height;
    luaL_getmetatable(L, IMAGE_MT);
    lua_setmetatable(L, -2);
    return image;
}

inline int push_decode_error(lua_State *L, const char *operation, HRESULT hr)
{
    const auto message = hresult_message(operation, hr);
    lua_pushnil(L);
    lua_pushlstring(L, message.data(), message.size());
    return 2;
}

inline int decode_source(lua_State *L, IWICBitmapSource *source)
{
    UINT width{}, height{};
    HRESULT hr = source->GetSize(&width, &height);
    if (FAILED(hr) || !width || !height)
        return push_decode_error(L, "IWICBitmapSource::GetSize", FAILED(hr) ? hr : E_INVALIDARG);
    auto &renderer = *check_context(L);
    auto *parent = renderer.d2d_render_target_stack.top();
    const UINT max_bitmap_size = parent->GetMaximumBitmapSize();
    if (!max_bitmap_size || width > max_bitmap_size || height > max_bitmap_size)
        return push_decode_error(L, "image dimensions exceed the Direct2D bitmap limit", E_INVALIDARG);

    ComPtr<IWICImagingFactory> wic;
    need(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.GetAddressOf())),
        "CoCreateInstance(WICImagingFactory)");
    need(wic, "CoCreateInstance(WICImagingFactory) returned null");
    ComPtr<IWICFormatConverter> converter;
    need(wic->CreateFormatConverter(&converter), "IWICImagingFactory::CreateFormatConverter");
    need(converter, "IWICImagingFactory::CreateFormatConverter returned null");
    hr = converter->Initialize(
        source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return push_decode_error(L, "WIC pixel conversion", hr);

    ComPtr<ID2D1BitmapRenderTarget> target;
    ComPtr<ID2D1Bitmap> bitmap;
    create_image_target(renderer, width, height, false, target, bitmap);
    ComPtr<ID2D1Bitmap> decoded;
    {
        const LuaRenderer::DrawLock lock(renderer);
        need(target->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &decoded),
            "ID2D1RenderTarget::CreateBitmapFromWicBitmap");
        need(decoded, "ID2D1RenderTarget::CreateBitmapFromWicBitmap returned null");
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0, 0, 0, 0));
        target->DrawBitmap(decoded.Get(), D2D1::RectF(0, 0, static_cast<float>(width), static_cast<float>(height)), 1,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, nullptr);
        need(target->EndDraw(), "ID2D1BitmapRenderTarget::EndDraw");
    }
    push_image(L, std::move(target), std::move(bitmap), width, height);
    return 1;
}

inline int decode_decoder(lua_State *L, IWICBitmapDecoder *decoder)
{
    ComPtr<IWICBitmapFrameDecode> frame;
    const HRESULT hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame) return push_decode_error(L, "IWICBitmapDecoder::GetFrame", FAILED(hr) ? hr : E_FAIL);
    return decode_source(L, frame.Get());
}

inline void image_close(sol::this_state L)
{
    auto *image = static_cast<Image *>(luaL_checkudata(L, 1, IMAGE_MT));
    if (image->painting) throw sol::error("cannot close a PainterImage while it is being painted");
    close_image(image);
}

inline int image_gc(lua_State *L)
{
    auto *image = static_cast<Image *>(luaL_checkudata(L, 1, IMAGE_MT));
    close_image(image);
    image->~Image();
    return 0;
}

inline int painter_gc(lua_State *L)
{
    auto *painter = static_cast<Painter *>(luaL_checkudata(L, 1, PAINTER_MT));
    invalidate_painter(painter);
    painter->~Painter();
    return 0;
}

inline sol::object image_index(sol::this_state L, sol::stack_object self, sol::stack_object name)
{
    const char *key = luaL_checkstring(L, name.stack_index());
    if (strcmp(key, "w") == 0 || strcmp(key, "h") == 0)
    {
        const auto *image = check_image(L, self.stack_index());
        return sol::make_object(L, strcmp(key, "w") == 0 ? image->width : image->height);
    }

    luaL_checkudata(L, self.stack_index(), IMAGE_MT);
    const auto metatable = sol::state_view(L).registry().raw_get<sol::table>(IMAGE_MT);
    return metatable.get<sol::object>(key);
}

inline void emit_path_command(Painter *painter, CommandType type, Paint paint, UINT32 stroke)
{
    Command command{};
    command.type = type;
    command.path.transform = {painter->transform._11, painter->transform._12, painter->transform._21,
        painter->transform._22, painter->transform._31, painter->transform._32};
    command.path.stroke = stroke;
    command.path.ops_begin = static_cast<UINT32>(painter->path_ops_begin);
    command.path.ops_count = static_cast<UINT32>(painter->path_ops.size() - painter->path_ops_begin);
    command.path.texts_begin = static_cast<UINT32>(painter->path_texts_begin);
    command.path.texts_count = static_cast<UINT32>(painter->path_texts.size() - painter->path_texts_begin);
    painter->path_ops_used = painter->path_ops.size();
    painter->path_texts_used = painter->path_texts.size();
    command.path.is_gradient = false;
    if (paint.is_gradient)
    {
        command.path.gradient = intern_gradient(painter, std::move(paint.gradient));
        command.path.alpha = painter->alpha;
        command.path.is_gradient = true;
    }
    else
    {
        auto draw_color = paint.color;
        draw_color.a *= painter->alpha;
        command.path.color = draw_color;
    }
    painter->commands.push_back(std::move(command));
}

inline D2D1_POINT_2F transform_point(const D2D1::Matrix3x2F &matrix, D2D1_POINT_2F point)
{
    return D2D1::Point2F(point.x * matrix._11 + point.y * matrix._21 + matrix._31,
        point.x * matrix._12 + point.y * matrix._22 + matrix._32);
}

inline D2D1_RECT_F transform_rect(const D2D1::Matrix3x2F &matrix, const D2D1_RECT_F &rect)
{
    const D2D1_POINT_2F corners[4] = {transform_point(matrix, D2D1::Point2F(rect.left, rect.top)),
        transform_point(matrix, D2D1::Point2F(rect.right, rect.top)),
        transform_point(matrix, D2D1::Point2F(rect.right, rect.bottom)),
        transform_point(matrix, D2D1::Point2F(rect.left, rect.bottom))};
    float min_x = corners[0].x;
    float min_y = corners[0].y;
    float max_x = corners[0].x;
    float max_y = corners[0].y;
    for (int i = 1; i < 4; ++i)
    {
        min_x = std::min(min_x, corners[i].x);
        min_y = std::min(min_y, corners[i].y);
        max_x = std::max(max_x, corners[i].x);
        max_y = std::max(max_y, corners[i].y);
    }
    return D2D1::RectF(min_x, min_y, max_x, max_y);
}

inline float snap_image_coordinate(float coordinate, float scale, float translation, float dpi)
{
    if (!std::isfinite(coordinate) || !std::isfinite(scale) || scale == 0 || !std::isfinite(translation) ||
        !(dpi > 0) || !std::isfinite(dpi))
        return coordinate;
    const float device_pixel = (coordinate * scale + translation) * dpi / 96.0f;
    if (!std::isfinite(device_pixel)) return coordinate;
    return (std::round(device_pixel) * 96.0f / dpi - translation) / scale;
}

inline std::array<float, 4> snap_nine_slice_axis(
    float start, float inner_start, float inner_end, float end, float scale, float translation, float dpi)
{
    std::array<float, 4> result{start, inner_start, inner_end, end};
    if (!std::isfinite(start) || !std::isfinite(inner_start) || !std::isfinite(inner_end) || !std::isfinite(end) ||
        !std::isfinite(scale) || scale == 0 || !std::isfinite(translation) || !(dpi > 0) || !std::isfinite(dpi))
        return result;

    const float pixels_per_dip = dpi / 96.0f;
    const float start_pixel = std::round((start * scale + translation) * pixels_per_dip);
    const float end_pixel = std::round((end * scale + translation) * pixels_per_dip);
    float left_width_pixels = std::round((inner_start - start) * scale * pixels_per_dip);
    float right_width_pixels = std::round((end - inner_end) * scale * pixels_per_dip);
    const float total_width_pixels = end_pixel - start_pixel;
    const float total_corner_pixels = std::fabs(left_width_pixels) + std::fabs(right_width_pixels);
    if (total_corner_pixels > std::fabs(total_width_pixels))
    {
        const float direction = std::signbit(total_width_pixels) ? -1.0f : 1.0f;
        left_width_pixels =
            std::round(std::fabs(total_width_pixels) * std::fabs(left_width_pixels) / total_corner_pixels) * direction;
        right_width_pixels = total_width_pixels - left_width_pixels;
    }

    const auto to_coordinate = [scale, translation, pixels_per_dip](
                                   float pixel) { return (pixel / pixels_per_dip - translation) / scale; };
    result[0] = to_coordinate(start_pixel);
    result[1] = to_coordinate(start_pixel + left_width_pixels);
    result[2] = to_coordinate(end_pixel - right_width_pixels);
    result[3] = to_coordinate(end_pixel);
    return result;
}

inline void painter_clear(sol::stack_object self, sol::stack_object color)
{
    auto *painter = check_painter(self);
    Command command{};
    command.type = CommandType::Clear;
    command.clear.color = check_color(color.lua_state(), color.stack_index());
    painter->commands.push_back(std::move(command));
}

inline void painter_begin_path(sol::this_state L)
{
    auto *painter = check_painter(L, 1);
    painter->path_ops.resize(painter->path_ops_used);
    painter->path_texts.resize(painter->path_texts_used);
    painter->path_ops_begin = painter->path_ops_used;
    painter->path_texts_begin = painter->path_texts_used;
}

inline void painter_move_to(sol::stack_object self, lua_Number x_value, lua_Number y_value)
{
    auto *painter = check_painter(self);
    painter->path_ops.push_back(make_move(narrow_number(x_value), narrow_number(y_value)));
}

inline void painter_line_to(sol::stack_object self, lua_Number x_value, lua_Number y_value)
{
    auto *painter = check_painter(self);
    painter->path_ops.push_back(make_line(narrow_number(x_value), narrow_number(y_value)));
}

inline void painter_cubic_to(
    sol::stack_object self, lua_Number c1x, lua_Number c1y, lua_Number c2x, lua_Number c2y, lua_Number x, lua_Number y)
{
    auto *painter = check_painter(self);
    painter->path_ops.push_back(make_cubic(narrow_number(c1x), narrow_number(c1y), narrow_number(c2x),
        narrow_number(c2y), narrow_number(x), narrow_number(y)));
}

inline void painter_quadratic_to(sol::stack_object self, lua_Number cx, lua_Number cy, lua_Number x, lua_Number y)
{
    auto *painter = check_painter(self);
    painter->path_ops.push_back(
        make_quadratic(narrow_number(cx), narrow_number(cy), narrow_number(x), narrow_number(y)));
}

inline void painter_arc(sol::stack_object self, lua_Number x, lua_Number y, lua_Number radius_value,
    lua_Number start_angle, lua_Number end_angle, sol::stack_object ccw_value)
{
    auto *painter = check_painter(self);
    const float radius = narrow_number(radius_value);
    const bool ccw = lua_toboolean(ccw_value.lua_state(), ccw_value.stack_index()) != 0;
    painter->path_ops.push_back(make_arc(
        narrow_number(x), narrow_number(y), radius, narrow_number(start_angle), narrow_number(end_angle), ccw));
}

inline void painter_close_path(sol::this_state L)
{
    auto *painter = check_painter(L, 1);
    painter->path_ops.push_back(make_close());
}

inline float matrix_dx(sol::this_state L)
{
    const auto *matrix = static_cast<PainterMatrix3x2 *>(luaL_checkudata(L, 1, MATRIX_MT));
    return matrix->transform._31;
}

inline float matrix_dy(sol::this_state L)
{
    const auto *matrix = static_cast<PainterMatrix3x2 *>(luaL_checkudata(L, 1, MATRIX_MT));
    return matrix->transform._32;
}

inline float matrix_sx(sol::this_state L)
{
    const auto *matrix = static_cast<PainterMatrix3x2 *>(luaL_checkudata(L, 1, MATRIX_MT));
    return std::hypot(matrix->transform._11, matrix->transform._12);
}

inline float matrix_sy(sol::this_state L)
{
    const auto *matrix = static_cast<PainterMatrix3x2 *>(luaL_checkudata(L, 1, MATRIX_MT));
    return std::hypot(matrix->transform._21, matrix->transform._22);
}

inline int matrix_gc(lua_State *L)
{
    static_cast<PainterMatrix3x2 *>(luaL_checkudata(L, 1, MATRIX_MT))->~PainterMatrix3x2();
    return 0;
}

inline sol::object matrix_index(sol::this_state L, sol::stack_object self, sol::stack_object name)
{
    const auto *matrix = static_cast<PainterMatrix3x2 *>(luaL_checkudata(L, self.stack_index(), MATRIX_MT));
    size_t key_length{};
    const char *key_data = luaL_checklstring(L, name.stack_index(), &key_length);
    const std::string_view key(key_data, key_length);
    if (key == "m11") return sol::make_object(L, matrix->transform._11);
    if (key == "m12") return sol::make_object(L, matrix->transform._12);
    if (key == "m21") return sol::make_object(L, matrix->transform._21);
    if (key == "m22") return sol::make_object(L, matrix->transform._22);
    if (key == "m31") return sol::make_object(L, matrix->transform._31);
    if (key == "m32") return sol::make_object(L, matrix->transform._32);

    const auto metatable = sol::state_view(L).registry().raw_get<sol::table>(MATRIX_MT);
    return metatable.raw_get<sol::object>(key);
}

inline void matrix_newindex(sol::this_state L)
{
    auto *matrix = static_cast<PainterMatrix3x2 *>(luaL_checkudata(L, 1, MATRIX_MT));
    size_t key_length{};
    const char *key_data = luaL_checklstring(L, 2, &key_length);
    const std::string_view key(key_data, key_length);
    const float value = narrow_number(luaL_checknumber(L, 3));
    if (key == "m11")
        matrix->transform._11 = value;
    else if (key == "m12")
        matrix->transform._12 = value;
    else if (key == "m21")
        matrix->transform._21 = value;
    else if (key == "m22")
        matrix->transform._22 = value;
    else if (key == "m31")
        matrix->transform._31 = value;
    else if (key == "m32")
        matrix->transform._32 = value;
    else
        throw sol::error(std::format("unknown PainterMatrix3x2 component '{}'", key));
}

inline sol::stack_count painter_get_transform(sol::this_state L)
{
    const auto *painter = check_painter(L, 1);
    new (lua_newuserdata(L, sizeof(PainterMatrix3x2))) PainterMatrix3x2{painter->transform};
    luaL_getmetatable(L, MATRIX_MT);
    lua_setmetatable(L, -2);
    return {1};
}

inline void painter_set_transform(sol::this_state L)
{
    auto *painter = check_painter(L, 1);
    const auto *matrix = static_cast<PainterMatrix3x2 *>(luaL_checkudata(L, 2, MATRIX_MT));
    painter->transform = matrix->transform;
}

inline float painter_get_alpha(sol::this_state L)
{
    const auto *painter = check_painter(L, 1);
    return painter->alpha;
}

inline void painter_set_alpha(sol::stack_object self, lua_Number alpha_value)
{
    auto *painter = check_painter(self);
    const float alpha = narrow_number(alpha_value);
    painter->alpha = std::isfinite(alpha) ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;
}

inline void painter_save(sol::this_state L)
{
    auto *painter = check_painter(L, 1);
    painter->states.push_back({painter->transform, painter->alpha, painter->clips.size()});
}

inline void painter_restore(sol::this_state L)
{
    auto *painter = check_painter(L, 1);
    if (painter->states.empty()) throw sol::error("restore() called without a matching save()");
    const StateSnapshot state = painter->states.back();
    painter->states.pop_back();
    while (painter->clips.size() > state.clip_depth)
    {
        painter->clips.pop_back();
        Command command{};
        command.type = CommandType::PopClip;
        painter->commands.push_back(std::move(command));
    }
    painter->transform = state.transform;
    painter->alpha = state.alpha;
}

inline void painter_clip(sol::stack_object self, sol::stack_table bounds)
{
    auto *painter = check_painter(self);
    const auto rect = check_rect(bounds);
    const D2D1_RECT_F device = transform_rect(painter->transform, rect);
    Command command{};
    command.type = CommandType::PushClip;
    command.clip.bounds = device;
    painter->commands.push_back(std::move(command));
    painter->clips.push_back(device);
}

inline void painter_translate(sol::stack_object self, lua_Number x_value, lua_Number y_value)
{
    auto *painter = check_painter(self);
    const float x = narrow_number(x_value);
    const float y = narrow_number(y_value);
    painter->transform = D2D1::Matrix3x2F::Translation(x, y) * painter->transform;
}

inline void painter_rotate(sol::stack_object self, lua_Number angle)
{
    auto *painter = check_painter(self);
    const float radians = narrow_number(angle);
    painter->transform = D2D1::Matrix3x2F::Rotation(radians * (180.0f / std::numbers::pi)) * painter->transform;
}

inline void painter_scale(sol::stack_object self, lua_Number x_value, lua_Number y_value)
{
    auto *painter = check_painter(self);
    const float x = narrow_number(x_value);
    const float y = narrow_number(y_value);
    painter->transform = D2D1::Matrix3x2F::Scale(x, y) * painter->transform;
}

inline void painter_stroke(sol::stack_object self, sol::stack_object paint_value, sol::stack_object stroke_value)
{
    auto *painter = check_painter(self);
    auto paint = check_paint(paint_value.lua_state(), paint_value.stack_index());
    const auto stroke = check_stroke(stroke_value.lua_state(), stroke_value.stack_index());
    emit_path_command(painter, CommandType::StrokePath, std::move(paint), intern_stroke(painter, stroke));
}

inline void painter_fill(sol::stack_object self, sol::stack_object paint_value)
{
    auto *painter = check_painter(self);
    auto paint = check_paint(paint_value.lua_state(), paint_value.stack_index());
    emit_path_command(painter, CommandType::FillPath, std::move(paint), 0);
}

inline void painter_text(
    sol::stack_object self, sol::stack_object text_value, sol::stack_table bounds, sol::stack_table table_value)
{
    auto *painter = check_painter(self);
    const auto L = table_value.lua_state();
    const int table = table_value.stack_index();
    auto text = check_wide_string(L, text_value.stack_index());
    const auto rect = check_rect(bounds);
    const auto style = check_text_style(L, table);

    DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING;
    DWRITE_PARAGRAPH_ALIGNMENT paragraph_alignment = DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
    const auto align_x = table_string(L, table, "align_x", "left");
    if (align_x == "left")
        alignment = DWRITE_TEXT_ALIGNMENT_LEADING;
    else if (align_x == "center")
        alignment = DWRITE_TEXT_ALIGNMENT_CENTER;
    else if (align_x == "right")
        alignment = DWRITE_TEXT_ALIGNMENT_TRAILING;
    else if (align_x == "justify")
        alignment = DWRITE_TEXT_ALIGNMENT_JUSTIFIED;
    else
        throw sol::error(std::format("invalid horizontal text alignment '{}'", align_x));
    const auto align_y = table_string(L, table, "align_y", "top");
    if (align_y == "top")
        paragraph_alignment = DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
    else if (align_y == "center")
        paragraph_alignment = DWRITE_PARAGRAPH_ALIGNMENT_CENTER;
    else if (align_y == "bottom")
        paragraph_alignment = DWRITE_PARAGRAPH_ALIGNMENT_FAR;
    else
        throw sol::error(std::format("invalid vertical text alignment '{}'", align_y));
    const auto wrapping = parse_wrap(table_string(L, table, "wrap", "word"));
    const auto overflow = table_string(L, table, "overflow", "clip");
    if (overflow != "visible" && overflow != "clip" && overflow != "ellipsis")
        throw sol::error(std::format("invalid text overflow mode '{}'", overflow));
    const bool clip = table_bool(L, table, "clip", true);

    TextRun run{};
    run.text = std::move(text);
    run.rect = rect;
    run.format = intern_text_format(painter, style, alignment, paragraph_alignment, wrapping);
    run.ellipsis = overflow == "ellipsis";
    run.fit = table_bool(L, table, "fit", false);
    run.antialiased = style.antialiased;
    if (clip && overflow != "visible") run.options = D2D1_DRAW_TEXT_OPTIONS_CLIP;
    painter->path_texts.push_back(std::move(run));
}

inline void painter_rect(sol::stack_object self, sol::stack_table bounds)
{
    auto *painter = check_painter(self);
    const auto rect = check_rect(bounds);
    append_rect(painter->path_ops, rect);
}

inline void painter_round_rect(sol::stack_object self, sol::stack_table bounds, lua_Number radius)
{
    auto *painter = check_painter(self);
    const auto rect = check_rect(bounds);
    append_round_rect(painter->path_ops, rect, narrow_number(radius));
}

inline void painter_circle(sol::stack_object self, sol::stack_table bounds)
{
    auto *painter = check_painter(self);
    const auto rect = check_rect(bounds);
    append_circle(painter->path_ops, rect);
}

inline void painter_line(sol::stack_object self, lua_Number x1, lua_Number y1, lua_Number x2, lua_Number y2)
{
    auto *painter = check_painter(self);
    painter->path_ops.push_back(make_move(narrow_number(x1), narrow_number(y1)));
    painter->path_ops.push_back(make_line(narrow_number(x2), narrow_number(y2)));
}

inline void painter_polyline(sol::stack_object self, sol::stack_table values)
{
    auto *painter = check_painter(self);
    const auto points = check_points(values.lua_state(), values.stack_index());
    painter->path_ops.push_back(make_move(points.front().x, points.front().y));
    for (size_t i = 1; i < points.size(); ++i) painter->path_ops.push_back(make_line(points[i].x, points[i].y));
}

inline void painter_polygon(sol::stack_object self, sol::stack_table values)
{
    auto *painter = check_painter(self);
    const auto points = check_points(values.lua_state(), values.stack_index());
    if (points.size() < 3) throw sol::error("a polygon requires at least three points");
    painter->path_ops.push_back(make_move(points.front().x, points.front().y));
    for (size_t i = 1; i < points.size(); ++i) painter->path_ops.push_back(make_line(points[i].x, points[i].y));
    painter->path_ops.push_back(make_close());
}

inline void painter_image(
    sol::stack_object self, sol::stack_object image_value, sol::stack_table bounds, sol::stack_object options)
{
    auto *painter = check_painter(self);
    auto *image = check_image(image_value.lua_state(), image_value.stack_index());
    const auto destination = check_rect(bounds);
    D2D1_RECT_F source = D2D1::RectF(0, 0, static_cast<float>(image->width), static_cast<float>(image->height));
    D2D1_RECT_F center{};
    bool has_source = false;
    bool nine_sliced = false;
    float opacity = 1;
    D2D1_BITMAP_INTERPOLATION_MODE interpolation = D2D1_BITMAP_INTERPOLATION_MODE_LINEAR;
    bool tinted = false;
    D2D1_COLOR_F tint = D2D1::ColorF(1, 1, 1, 1);
    const auto L = bounds.lua_state();
    const int table = options.stack_index();
    if (!lua_isnoneornil(L, table))
    {
        require_table(L, table);
        opacity = table_painter_number(L, table, "opacity", 1);
        const auto sampling = table_string(L, table, "sampling", "linear");
        if (sampling == "nearest")
            interpolation = D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR;
        else if (sampling != "linear")
            throw sol::error(std::format("invalid image sampling mode '{}'", sampling));
        {
            const Field source_field(L, table, "source");
            if (!source_field.is_nil())
            {
                require_table(L, source_field.index());
                source = check_rect(L, source_field.index());
                has_source = true;
            }
        }
        {
            const Field center_field(L, table, "center");
            if (!center_field.is_nil())
            {
                require_table(L, center_field.index());
                center = check_rect(L, center_field.index());
                nine_sliced = true;
            }
        }
        const Field tint_field(L, table, "tint");
        if (!tint_field.is_nil())
        {
            tint = check_color(L, tint_field.index());
            tinted = tint.r != 1 || tint.g != 1 || tint.b != 1 || tint.a != 1;
        }
    }
    if (nine_sliced && !has_source) throw sol::error("nine-sliced images require a source rectangle");
    if (nine_sliced && (center.left < source.left || center.top < source.top || center.right > source.right ||
                           center.bottom > source.bottom))
        throw sol::error("nine-slice center must lie within the source rectangle");
    if (tinted)
    {
        ComPtr<ID2D1DeviceContext> device_context;
        if (FAILED(painter->target->QueryInterface(IID_PPV_ARGS(&device_context))) || !device_context)
            throw sol::error("image tinting is unavailable on this drawing target");
    }

    ImagePayload image_payload{};
    image_payload.tint = tint;
    image_payload.opacity = opacity * painter->alpha;
    image_payload.interpolation = interpolation;
    image_payload.tinted = tinted;
    const auto add_slice = [&](const ImageSlice &slice) { image_payload.slices[image_payload.slice_count++] = slice; };
    const auto &transform = painter->transform;
    const bool axis_aligned = std::fabs(transform._12) <= 1e-6f && std::fabs(transform._21) <= 1e-6f;
    FLOAT dpi_x = 96.0f;
    FLOAT dpi_y = 96.0f;
    if (nine_sliced && axis_aligned) painter->target->GetDpi(&dpi_x, &dpi_y);
    if (nine_sliced)
    {
        const float left_width = center.left - source.left;
        const float right_width = source.right - center.right;
        const float top_height = center.top - source.top;
        const float bottom_height = source.bottom - center.bottom;
        const float destination_width = destination.right - destination.left;
        const float destination_height = destination.bottom - destination.top;
        const float transform_scale_x = std::hypot(transform._11, transform._12);
        const float transform_scale_y = std::hypot(transform._21, transform._22);
        const float corner_scale_x = transform_scale_x > 0 && std::isfinite(transform_scale_x) ? transform_scale_x : 1;
        const float corner_scale_y = transform_scale_y > 0 && std::isfinite(transform_scale_y) ? transform_scale_y : 1;
        const float destination_left_width = left_width / corner_scale_x;
        const float destination_right_width = right_width / corner_scale_x;
        const float destination_top_height = top_height / corner_scale_y;
        const float destination_bottom_height = bottom_height / corner_scale_y;
        if (destination_width < destination_left_width + destination_right_width ||
            destination_height < destination_top_height + destination_bottom_height)
        {
            const auto snapped_destination =
                axis_aligned ? D2D1::RectF(snap_image_coordinate(destination.left, transform._11, transform._31, dpi_x),
                                   snap_image_coordinate(destination.top, transform._22, transform._32, dpi_y),
                                   snap_image_coordinate(destination.right, transform._11, transform._31, dpi_x),
                                   snap_image_coordinate(destination.bottom, transform._22, transform._32, dpi_y))
                             : destination;
            add_slice({center, snapped_destination});
        }
        else
        {
            const float source_x[] = {source.left, center.left, center.right, source.right};
            const float source_y[] = {source.top, center.top, center.bottom, source.bottom};
            const auto destination_x =
                axis_aligned ? snap_nine_slice_axis(destination.left, destination.left + destination_left_width,
                                   destination.right - destination_right_width, destination.right, transform._11,
                                   transform._31, dpi_x)
                             : std::array<float, 4>{destination.left, destination.left + destination_left_width,
                                   destination.right - destination_right_width, destination.right};
            const auto destination_y =
                axis_aligned ? snap_nine_slice_axis(destination.top, destination.top + destination_top_height,
                                   destination.bottom - destination_bottom_height, destination.bottom, transform._22,
                                   transform._32, dpi_y)
                             : std::array<float, 4>{destination.top, destination.top + destination_top_height,
                                   destination.bottom - destination_bottom_height, destination.bottom};
            for (int y = 0; y < 3; ++y)
            {
                for (int x = 0; x < 3; ++x)
                {
                    const auto slice_source = D2D1::RectF(source_x[x], source_y[y], source_x[x + 1], source_y[y + 1]);
                    const auto slice_destination =
                        D2D1::RectF(destination_x[x], destination_y[y], destination_x[x + 1], destination_y[y + 1]);
                    if (slice_source.right > slice_source.left && slice_source.bottom > slice_source.top &&
                        slice_destination.right > slice_destination.left &&
                        slice_destination.bottom > slice_destination.top)
                        add_slice({slice_source, slice_destination});
                }
            }
        }
    }
    else
    {
        add_slice({source, destination});
    }

    const UINT32 image_resource = intern_image(painter, *image);
    Command command{};
    command.type = CommandType::Image;
    command.image.transform = {painter->transform._11, painter->transform._12, painter->transform._21,
        painter->transform._22, painter->transform._31, painter->transform._32};
    command.image.resource = image_resource;
    command.image.payload = static_cast<UINT32>(painter->image_payloads.size());
    painter->image_payloads.push_back(std::move(image_payload));
    painter->commands.push_back(std::move(command));
}

// Command execution.

inline void ensure_d2d_factory(Painter *painter, ComPtr<ID2D1Factory> &factory)
{
    if (!factory) painter->target->GetFactory(factory.ReleaseAndGetAddressOf());
    need(factory, "ID2D1RenderTarget::GetFactory returned null");
}

// One brush serves every solid color of a frame, as drawing calls capture the brush's color.
inline ID2D1SolidColorBrush *realize_brush(
    Painter *painter, const D2D1_COLOR_F &color, ComPtr<ID2D1SolidColorBrush> &brush)
{
    if (brush)
    {
        brush->SetColor(color);
    }
    else
    {
        need(painter->target->CreateSolidColorBrush(color, &brush), "ID2D1RenderTarget::CreateSolidColorBrush");
        need(brush, "ID2D1RenderTarget::CreateSolidColorBrush returned null");
    }
    return brush.Get();
}

inline void realize_gradient_brush(Painter *painter, UINT32 index, ID2D1Brush **brush)
{
    auto &resource = painter->gradients[index];
    if (!resource.stops)
    {
        std::vector<D2D1_GRADIENT_STOP> stops;
        stops.reserve(resource.value.stops.size());
        for (const auto &stop : resource.value.stops) stops.push_back({stop.offset, stop.color});
        need(painter->target->CreateGradientStopCollection(stops.data(), static_cast<UINT32>(stops.size()),
                 D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &resource.stops),
            "ID2D1RenderTarget::CreateGradientStopCollection");
        need(resource.stops, "ID2D1RenderTarget::CreateGradientStopCollection returned null");
    }
    if (resource.value.type == GradientType::Linear)
    {
        if (!resource.linear)
        {
            const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES properties{resource.value.point0, resource.value.point1};
            need(painter->target->CreateLinearGradientBrush(properties, resource.stops.Get(), &resource.linear),
                "ID2D1RenderTarget::CreateLinearGradientBrush");
            need(resource.linear, "ID2D1RenderTarget::CreateLinearGradientBrush returned null");
        }
        *brush = resource.linear.Get();
    }
    else
    {
        if (!resource.radial)
        {
            const D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES properties{
                resource.value.point0, D2D1::Point2F(0, 0), resource.value.point1.x, resource.value.point1.y};
            need(painter->target->CreateRadialGradientBrush(properties, resource.stops.Get(), &resource.radial),
                "ID2D1RenderTarget::CreateRadialGradientBrush");
            need(resource.radial, "ID2D1RenderTarget::CreateRadialGradientBrush returned null");
        }
        *brush = resource.radial.Get();
    }
}

inline void realize_stroke(
    Painter *painter, UINT32 index, ComPtr<ID2D1Factory> &factory, ID2D1StrokeStyle **style, float *width)
{
    auto &resource = painter->strokes[index];
    *width = resource.value.width;
    if (!resource.value.specified)
    {
        *style = nullptr;
        return;
    }
    if (!resource.native)
    {
        ensure_d2d_factory(painter, factory);
        need(factory->CreateStrokeStyle(resource.value.properties,
                 resource.value.dashes.empty() ? nullptr : resource.value.dashes.data(),
                 static_cast<UINT32>(resource.value.dashes.size()), &resource.native),
            "ID2D1Factory::CreateStrokeStyle");
        need(resource.native, "ID2D1Factory::CreateStrokeStyle returned null");
    }
    *style = resource.native.Get();
}

inline void realize_text_format(
    Painter *painter, UINT32 index, ComPtr<IDWriteFactory> &factory, ComPtr<IDWriteTextFormat> &format)
{
    auto &resource = painter->text_formats[index];
    if (!resource.native)
    {
        auto &factory_cache = painter->context->painter_text_factory;
        if (!factory_cache) factory_cache = std::make_shared<TextFactoryCache>();
        factory = factory_cache->get();
        create_text_format(factory.Get(), resource.style, resource.native);
        need(resource.native->SetTextAlignment(resource.alignment), "IDWriteTextFormat::SetTextAlignment");
        need(resource.native->SetParagraphAlignment(resource.paragraph_alignment),
            "IDWriteTextFormat::SetParagraphAlignment");
        need(resource.native->SetWordWrapping(resource.wrapping), "IDWriteTextFormat::SetWordWrapping");
    }
    format = resource.native;
}

inline void draw_text_runs(Painter *painter, std::span<const TextRun> runs, ID2D1Brush *brush,
    ComPtr<IDWriteFactory> &text_factory, TextLayoutCache &cache, TextLayoutCacheKey &key,
    const D2D1::Matrix3x2F &command_transform)
{
    for (const auto &run : runs)
    {
        if (run.text.empty()) continue;
        const float width = run.rect.right - run.rect.left;
        const float height = run.rect.bottom - run.rect.top;
        if (!(width > 0) || !(height > 0)) continue;
        // HACK: Workaround for wine crash with offscreen glyphs in this case...
        if (!run.fit && (run.options & D2D1_DRAW_TEXT_OPTIONS_CLIP))
        {
            const auto bounds = transform_rect(command_transform, run.rect);
            const auto size = painter->target->GetSize();
            if (bounds.right <= 0 || bounds.bottom <= 0 || bounds.left >= size.width || bounds.top >= size.height)
                continue;
        }
        const auto &format_resource = painter->text_formats[run.format];
        const float layout_width = run.fit ? UNCONSTRAINED_LAYOUT_SIZE : width;
        const float layout_height = run.fit ? UNCONSTRAINED_LAYOUT_SIZE : height;
        const bool layout_ellipsis = run.ellipsis && !run.fit;
        const auto layout_alignment = run.fit ? DWRITE_TEXT_ALIGNMENT_LEADING : format_resource.alignment;
        const auto layout_paragraph_alignment =
            run.fit ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : format_resource.paragraph_alignment;
        // The key is reused between runs, so that its strings aren't allocated anew for every lookup.
        key.text = run.text;
        key.style = format_resource.style;
        key.alignment = layout_alignment;
        key.paragraph_alignment = layout_paragraph_alignment;
        key.wrapping = format_resource.wrapping;
        key.width = layout_width;
        key.height = layout_height;
        key.ellipsis = layout_ellipsis;
        key.fit = run.fit;
        const auto cached = cache.get_ref(key);
        IDWriteTextLayout *layout = cached ? cached->Get() : nullptr;
        if (!layout)
        {
            ComPtr<IDWriteTextFormat> format;
            if (run.fit)
            {
                auto &factory_cache = painter->context->painter_text_factory;
                if (!factory_cache) factory_cache = std::make_shared<TextFactoryCache>();
                text_factory = factory_cache->get();
                create_text_format(text_factory.Get(), format_resource.style, format);
                need(format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING), "IDWriteTextFormat::SetTextAlignment");
                need(format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR),
                    "IDWriteTextFormat::SetParagraphAlignment");
                need(format->SetWordWrapping(format_resource.wrapping), "IDWriteTextFormat::SetWordWrapping");
            }
            else
            {
                realize_text_format(painter, run.format, text_factory, format);
            }
            const UINT32 length = static_cast<UINT32>(std::min<size_t>(run.text.size(), UINT32_MAX));
            ComPtr<IDWriteTextLayout> new_layout;
            need(create_text_layout(text_factory.Get(), run.text.data(), length, format.Get(), layout_width,
                     layout_height, new_layout),
                "IDWriteFactory::CreateTextLayout");
            need(new_layout, "IDWriteFactory::CreateTextLayout returned null");
            apply_text_style(new_layout.Get(), format_resource.style, length);
            if (layout_ellipsis)
            {
                ComPtr<IDWriteInlineObject> ellipsis;
                need(text_factory->CreateEllipsisTrimmingSign(format.Get(), &ellipsis),
                    "IDWriteFactory::CreateEllipsisTrimmingSign");
                need(ellipsis, "IDWriteFactory::CreateEllipsisTrimmingSign returned null");
                const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                need(new_layout->SetTrimming(&trimming, ellipsis.Get()), "IDWriteTextLayout::SetTrimming");
            }
            layout = new_layout.Get();
            cache.add(key, std::move(new_layout));
        }

        // HACK: Wine's aliased glyph renderer can crash while scrolling text into view.
        const bool antialiased = run.antialiased || g_main_ctx.wine;
        painter->target->SetTextAntialiasMode(
            antialiased ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE : D2D1_TEXT_ANTIALIAS_MODE_ALIASED);
        if (!run.fit)
        {
            painter->target->DrawTextLayout(D2D1::Point2F(run.rect.left, run.rect.top), layout, brush, run.options);
            continue;
        }

        DWRITE_TEXT_METRICS metrics{};
        need(layout->GetMetrics(&metrics), "IDWriteTextLayout::GetMetrics");
        const float scale = std::min(1.0f,
            std::min(
                metrics.widthIncludingTrailingWhitespace > 0 ? width / metrics.widthIncludingTrailingWhitespace : 1.0f,
                metrics.height > 0 ? height / metrics.height : 1.0f));
        float x = run.rect.left;
        float y = run.rect.top;
        const float fitted_width = metrics.widthIncludingTrailingWhitespace * scale;
        const float fitted_height = metrics.height * scale;
        if (format_resource.alignment == DWRITE_TEXT_ALIGNMENT_CENTER)
            x += (width - fitted_width) * 0.5f;
        else if (format_resource.alignment == DWRITE_TEXT_ALIGNMENT_TRAILING)
            x += width - fitted_width;
        if (format_resource.paragraph_alignment == DWRITE_PARAGRAPH_ALIGNMENT_CENTER)
            y += (height - fitted_height) * 0.5f;
        else if (format_resource.paragraph_alignment == DWRITE_PARAGRAPH_ALIGNMENT_FAR)
            y += height - fitted_height;

        if (scale != 1.0f)
        {
            painter->target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * command_transform);
            x /= scale;
            y /= scale;
        }
        painter->target->DrawTextLayout(D2D1::Point2F(x, y), layout, brush, run.options);
        if (scale != 1.0f) painter->target->SetTransform(command_transform);
    }
}

inline void execute_tinted_image(
    Painter *painter, UINT32 image, const ImagePayload &payload, const D2D1::Matrix3x2F &transform)
{
    ComPtr<ID2D1DeviceContext> dc;
    need(painter->target->QueryInterface(IID_PPV_ARGS(&dc)), "image tinting requires an ID2D1DeviceContext");
    need(dc, "ID2D1DeviceContext QueryInterface returned null");
    ComPtr<ID2D1Effect> effect;
    need(dc->CreateEffect(CLSID_D2D1ColorMatrix, &effect), "ID2D1DeviceContext::CreateEffect");
    effect->SetInput(0, painter->images[image].bitmap.Get());
    const float alpha = payload.tint.a * payload.opacity;
    const D2D1_MATRIX_5X4_F matrix = D2D1::Matrix5x4F(payload.tint.r * alpha, 0, 0, 0, 0, payload.tint.g * alpha, 0, 0,
        0, 0, payload.tint.b * alpha, 0, 0, 0, 0, alpha, 0, 0, 0, 0);
    need(effect->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, matrix), "ID2D1Effect::SetValue");
    ComPtr<ID2D1Image> output;
    effect->GetOutput(&output);
    need(output, "ID2D1Effect::GetOutput returned null");
    const auto interpolation = payload.interpolation == D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                                   ? D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                                   : D2D1_INTERPOLATION_MODE_LINEAR;
    for (std::uint8_t i = 0; i < payload.slice_count; ++i)
    {
        const auto &slice = payload.slices[i];
        const float source_width = slice.source.right - slice.source.left;
        const float source_height = slice.source.bottom - slice.source.top;
        const float sx = source_width > 0 ? (slice.destination.right - slice.destination.left) / source_width : 1;
        const float sy = source_height > 0 ? (slice.destination.bottom - slice.destination.top) / source_height : 1;
        dc->SetTransform(D2D1::Matrix3x2F::Scale(sx, sy) *
                         D2D1::Matrix3x2F::Translation(slice.destination.left, slice.destination.top) * transform);
        dc->DrawImage(output.Get(), D2D1::Point2F(0, 0), slice.source, interpolation, D2D1_COMPOSITE_MODE_SOURCE_OVER);
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
}

inline void execute_commands(Painter *painter)
{
    ComPtr<ID2D1Factory> d2d_factory;
    ComPtr<IDWriteFactory> text_factory;
    std::vector<D2D1_RECT_F> active_clips;
    ComPtr<ID2D1SolidColorBrush> solid_brush;
    TextLayoutCacheKey text_key;
    // The last built geometry, reused when the same path is drawn again, as by a fill followed by a stroke.
    ComPtr<ID2D1PathGeometry> geometry;
    UINT32 geometry_begin{};
    UINT32 geometry_count{};

    auto &text_layout_cache = painter->context->painter_text_layouts;
    if (!text_layout_cache) text_layout_cache = std::make_shared<TextLayoutCache>();

    for (auto &command : painter->commands)
    {
        if (command.type == CommandType::PushClip)
        {
            painter->target->SetTransform(D2D1::Matrix3x2F::Identity());
            painter->target->PushAxisAlignedClip(command.clip.bounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            active_clips.push_back(command.clip.bounds);
            continue;
        }
        if (command.type == CommandType::PopClip)
        {
            if (!active_clips.empty())
            {
                painter->target->PopAxisAlignedClip();
                active_clips.pop_back();
            }
            continue;
        }
        if (command.type == CommandType::Clear)
        {
            painter->target->SetTransform(D2D1::Matrix3x2F::Identity());
            for (size_t i = 0; i < active_clips.size(); ++i) painter->target->PopAxisAlignedClip();
            painter->target->Clear(command.clear.color);
            for (const auto &clip : active_clips)
                painter->target->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            continue;
        }

        painter->target->SetTransform(
            command.type == CommandType::Image ? command.image.transform : command.path.transform);

        if (command.type == CommandType::Image)
        {
            const auto &payload = painter->image_payloads[command.image.payload];
            if (!payload.tinted)
            {
                for (std::uint8_t i = 0; i < payload.slice_count; ++i)
                {
                    const auto &slice = payload.slices[i];
                    painter->target->DrawBitmap(painter->images[command.image.resource].bitmap.Get(), slice.destination,
                        payload.opacity, payload.interpolation, slice.source);
                }
            }
            else
                execute_tinted_image(painter, command.image.resource, payload, to_matrix(command.image.transform));
            continue;
        }

        ID2D1Brush *brush = nullptr;
        if (command.path.is_gradient)
        {
            realize_gradient_brush(painter, command.path.gradient, &brush);
            brush->SetOpacity(command.path.alpha);
        }
        else
        {
            brush = realize_brush(painter, command.path.color, solid_brush);
        }

        const auto ops =
            std::span<const PathOp>(painter->path_ops).subspan(command.path.ops_begin, command.path.ops_count);
        const auto realize_geometry = [&] {
            if (geometry && geometry_begin == command.path.ops_begin && geometry_count == command.path.ops_count)
                return;
            ensure_d2d_factory(painter, d2d_factory);
            geometry = build_geometry(d2d_factory.Get(), ops);
            geometry_begin = command.path.ops_begin;
            geometry_count = command.path.ops_count;
        };

        if (command.type == CommandType::FillPath)
        {
            if (!ops.empty())
            {
                realize_geometry();
                painter->target->FillGeometry(geometry.Get(), brush);
            }
            const auto texts = std::span<const TextRun>(painter->path_texts)
                                   .subspan(command.path.texts_begin, command.path.texts_count);
            draw_text_runs(
                painter, texts, brush, text_factory, *text_layout_cache, text_key, to_matrix(command.path.transform));
        }
        else
        {
            ID2D1StrokeStyle *stroke_style = nullptr;
            float stroke_width = 1.0f;
            realize_stroke(painter, command.path.stroke, d2d_factory, &stroke_style, &stroke_width);
            if (!ops.empty())
            {
                realize_geometry();
                painter->target->DrawGeometry(geometry.Get(), brush, stroke_width, stroke_style);
            }
        }
    }

    while (!active_clips.empty())
    {
        painter->target->PopAxisAlignedClip();
        active_clips.pop_back();
    }
}

inline HRESULT draw_commands(Painter *painter)
{
    const LuaRenderer::DrawLock lock(*painter->context);
    painter->target->BeginDraw();
    painter->target->SetTransform(D2D1::Matrix3x2F::Identity());
    execute_commands(painter);
    return painter->target->EndDraw();
}

// Keep the original error object on the stack until the painting scope has
// restored its target and invalidated the painter. The caller can then rethrow it.
template <typename... Args> inline bool call_paint_handler(lua_State *L, int index, Args &&...args)
{
    const sol::protected_function handler(L, index, {});
    auto result = handler(std::forward<Args>(args)...);
    if (result.valid()) return true;
    result.abandon();
    return false;
}

inline sol::stack_count screen_paint(sol::this_state L)
{
    luaL_checktype(L, 1, LUA_TFUNCTION);
    auto *context = check_context(L);
    auto *target = context->d2d_render_target_stack.top();

    context->begin_screen_paint();
    auto *painter = push_painter(L, context, target);
    const int painter_index = lua_gettop(L);
    const int previous_painter = set_current_painter(L, painter_index);
    const bool success = call_paint_handler(L, 1);
    const HRESULT hr = success ? draw_commands(painter) : S_OK;
    invalidate_painter(painter);
    restore_current_painter(L, previous_painter);
    context->end_screen_paint();
    lua_remove(L, previous_painter);
    lua_remove(L, painter_index);

    if (!success) return {lua_error(L)};
    if (FAILED(hr)) fail_hr("ID2D1RenderTarget::EndDraw", hr);
    return {0};
}

inline sol::stack_count image_paint(sol::this_state L)
{
    auto *image = check_image(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (image->painting) throw sol::error("a PainterImage cannot recursively paint itself");
    auto *context = check_context(L);
    image->painting = true;
    context->d2d_render_target_stack.push(image->target.Get());
    auto *painter = push_painter(L, context, image->target.Get());
    const int painter_index = lua_gettop(L);
    const int previous_painter = set_current_painter(L, painter_index);
    const bool success = call_paint_handler(L, 2, sol::stack_object(L, painter_index));
    const HRESULT hr = success ? draw_commands(painter) : S_OK;
    invalidate_painter(painter);
    restore_current_painter(L, previous_painter);
    context->d2d_render_target_stack.pop();
    image->painting = false;
    lua_remove(L, previous_painter);
    lua_remove(L, painter_index);
    if (!success) return {lua_error(L)};
    if (FAILED(hr)) fail_hr("ID2D1BitmapRenderTarget::EndDraw", hr);
    return 0;
}

} // namespace Detail

inline sol::stack_count current(sol::this_state L)
{
    lua_rawgetp(L, LUA_REGISTRYINDEX, &Detail::current_painter_registry);
    if (lua_isnil(L, -1)) throw sol::error("painter.current() must be called from a painter scope");
    Detail::check_painter(L, -1);
    return {1};
}

inline std::optional<float> get_target_fps(sol::this_state L)
{
    auto *environment = LuaRealmManager::instance().get_by_state(L);
    if (!environment) throw sol::error("painter is unavailable outside a Lua realm");
    return environment->current_renderer().target_fps();
}

inline void set_target_fps(sol::this_state L, sol::stack_object fps_value)
{
    auto *environment = LuaRealmManager::instance().get_by_state(L);
    if (!environment) throw sol::error("painter is unavailable outside a Lua realm");
    std::optional<float> fps;
    if (fps_value.valid()) fps = static_cast<float>(luaL_checknumber(L, fps_value.stack_index()));
    environment->current_renderer().set_target_fps(fps);
}

inline sol::stack_count new_image(sol::this_state L, lua_Number width_arg, lua_Number height_arg)
{
    const double width_value = std::ceil(width_arg);
    const double height_value = std::ceil(height_arg);
    if (!std::isfinite(width_value) || !std::isfinite(height_value) || width_value <= 0 || height_value <= 0 ||
        width_value > UINT_MAX || height_value > UINT_MAX)
        throw sol::error("image dimensions must be positive 32-bit integers");
    const UINT width = static_cast<UINT>(width_value);
    const UINT height = static_cast<UINT>(height_value);
    auto &renderer = *Detail::check_context(L);
    auto *parent = renderer.d2d_render_target_stack.top();
    const UINT max_bitmap_size = parent->GetMaximumBitmapSize();
    if (!max_bitmap_size || width > max_bitmap_size || height > max_bitmap_size)
        throw sol::error("image dimensions exceed the Direct2D bitmap limit");
    ComPtr<ID2D1BitmapRenderTarget> target;
    ComPtr<ID2D1Bitmap> bitmap;
    Detail::create_image_target(renderer, width, height, true, target, bitmap);
    Detail::push_image(L, std::move(target), std::move(bitmap), width, height);
    return {1};
}

inline sol::stack_count load_image(sol::this_state L, sol::stack_object path_value)
{
    const auto path = Detail::check_wide_string(L, path_value.stack_index());
    ComPtr<IWICImagingFactory> wic;
    need(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.GetAddressOf())),
        "CoCreateInstance(WICImagingFactory)");
    need(wic, "CoCreateInstance(WICImagingFactory) returned null");
    ComPtr<IWICBitmapDecoder> decoder;
    const HRESULT hr =
        wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);
    if (FAILED(hr) || !decoder)
        return {Detail::push_decode_error(L, "WIC image file decoding", FAILED(hr) ? hr : E_FAIL)};
    return {Detail::decode_decoder(L, decoder.Get())};
}

inline sol::stack_count decode_image(sol::this_state L, sol::stack_object bytes)
{
    size_t size{};
    const char *data = luaL_checklstring(bytes.lua_state(), bytes.stack_index(), &size);
    if (!size || size > UINT_MAX)
    {
        lua_pushnil(L);
        lua_pushstring(L, "image data must be a non-empty string no larger than 4 GiB");
        return {2};
    }
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE *>(data), static_cast<UINT>(size)));
    if (!stream) return {Detail::push_decode_error(L, "SHCreateMemStream", E_OUTOFMEMORY)};
    ComPtr<IWICImagingFactory> wic;
    need(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.GetAddressOf())),
        "CoCreateInstance(WICImagingFactory)");
    need(wic, "CoCreateInstance(WICImagingFactory) returned null");
    ComPtr<IWICBitmapDecoder> decoder;
    const HRESULT hr = wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
    if (FAILED(hr) || !decoder)
        return {Detail::push_decode_error(L, "WIC memory image decoding", FAILED(hr) ? hr : E_FAIL)};
    return {Detail::decode_decoder(L, decoder.Get())};
}

inline sol::table image_formats(sol::this_state L)
{
    static constexpr const char *formats[] = {"bmp", "png", "ico", "jpeg", "gif", "tiff", "wdp"};
    auto result = sol::state_view(L).create_table(static_cast<int>(std::size(formats)), 0);
    for (size_t i = 0; i < std::size(formats); ++i) result.raw_set(i + 1, formats[i]);
    return result;
}

inline sol::table measure_text(
    sol::this_state L, sol::stack_object text_value, sol::stack_table style_value, sol::stack_object limits)
{
    auto text_argument = Detail::check_wide_string(L, text_value.stack_index());
    auto style_argument = Detail::check_text_style(L, style_value.stack_index());
    float width = Detail::UNCONSTRAINED_LAYOUT_SIZE;
    float height = Detail::UNCONSTRAINED_LAYOUT_SIZE;
    bool has_width = false;
    bool has_height = false;
    lua_Integer max_lines = 0;
    std::string wrap = "none";
    const int table = limits.stack_index();
    if (!lua_isnoneornil(L, table))
    {
        Detail::require_table(L, table);
        {
            const Detail::Field w_field(L, table, "w");
            if (!w_field.is_nil())
            {
                width = Detail::check_painter_number(L, w_field.index());
                has_width = true;
            }
            const Detail::Field h_field(L, table, "h");
            if (!h_field.is_nil())
            {
                height = Detail::check_painter_number(L, h_field.index());
                has_height = true;
            }
        }
        wrap = Detail::table_string(L, table, "wrap", has_width ? "word" : "none");
        const Detail::Field max_lines_field(L, table, "max_lines");
        if (!max_lines_field.is_nil()) max_lines = Detail::check_integer(L, max_lines_field.index());
    }

    const DWRITE_WORD_WRAPPING wrapping = Detail::parse_wrap(wrap);
    Detail::TextMeasurementCache *measurement_cache = nullptr;
    if (auto *environment = LuaRealmManager::instance().get_by_state(L))
    {
        auto &cache = environment->current_renderer().painter_text_measurements;
        if (!cache) cache = std::make_shared<Detail::TextMeasurementCache>();
        measurement_cache = cache.get();
    }

    Detail::TextMeasurement measurement{};
    const Detail::TextMeasurementCacheKey measurement_key{
        std::move(text_argument), std::move(style_argument), width, height, max_lines, wrapping, has_width, has_height};
    const auto &text = measurement_key.text;
    const auto &style = measurement_key.style;
    if (measurement_cache)
    {
        if (const auto cached = measurement_cache->get(measurement_key); cached.has_value())
        {
            measurement = *cached;
            return Detail::create_text_measurement(sol::state_view(L), measurement);
        }
    }

    auto *factory_cache = Detail::get_text_factory_cache(L);
    ComPtr<IDWriteFactory> local_factory;
    ComPtr<IDWriteTextFormat> format;
    IDWriteFactory *factory = factory_cache ? factory_cache->get() : nullptr;
    if (!factory)
    {
        Detail::create_text_factory(local_factory);
        factory = local_factory.Get();
    }
    Detail::create_text_format(factory, style, format);
    need(format->SetWordWrapping(wrapping), "IDWriteTextFormat::SetWordWrapping");
    ComPtr<IDWriteTextLayout> layout;
    const UINT32 length = static_cast<UINT32>(std::min<size_t>(text.size(), UINT32_MAX));
    need(Detail::create_text_layout(
             factory, text.data(), length, format.Get(), width, Detail::UNCONSTRAINED_LAYOUT_SIZE, layout),
        "IDWriteFactory::CreateTextLayout");
    need(layout, "IDWriteFactory::CreateTextLayout returned null");
    Detail::apply_text_style(layout.Get(), style, length);

    DWRITE_TEXT_METRICS metrics{};
    need(layout->GetMetrics(&metrics), "IDWriteTextLayout::GetMetrics");
    UINT32 line_count{};
    layout->GetLineMetrics(nullptr, 0, &line_count);
    std::vector<DWRITE_LINE_METRICS> lines(line_count);
    HRESULT hr = S_OK;
    if (line_count) hr = layout->GetLineMetrics(lines.data(), line_count, &line_count);
    need(hr, "IDWriteTextLayout::GetLineMetrics");

    UINT32 reported_lines = line_count;
    bool truncated = false;
    if (max_lines > 0 && static_cast<lua_Unsigned>(max_lines) < reported_lines)
    {
        reported_lines = static_cast<UINT32>(max_lines);
        truncated = true;
    }
    float measured_height = 0;
    for (UINT32 i = 0; i < reported_lines; ++i) measured_height += lines[i].height;
    if (line_count == 0) measured_height = metrics.height;
    if (has_height && measured_height > height)
    {
        measured_height = height;
        truncated = true;
    }
    if (has_width && metrics.widthIncludingTrailingWhitespace > width && wrap == "none") truncated = true;
    if (reported_lines < line_count) truncated = true;
    for (const auto &line : lines)
        if (line.isTrimmed) truncated = true;

    measurement.width = has_width ? std::min(metrics.widthIncludingTrailingWhitespace, width)
                                  : metrics.widthIncludingTrailingWhitespace;
    measurement.height = measured_height;
    measurement.line_count = reported_lines;
    measurement.baseline = lines.empty() ? 0 : lines.front().baseline;
    measurement.truncated = truncated;
    if (measurement_cache) measurement_cache->add(measurement_key, measurement);
    return Detail::create_text_measurement(sol::state_view(L), measurement);
}

inline sol::table hittest_text_position(sol::this_state L, sol::stack_object text_value, lua_Number point_x_value,
    lua_Number point_y_value, sol::stack_table style_value, sol::stack_object options_value)
{
    const auto lua_text = Detail::check_string(L, text_value.stack_index());
    const auto text = Detail::check_wide_string(L, text_value.stack_index());
    const float point_x = Detail::narrow_number(point_x_value);
    const float point_y = Detail::narrow_number(point_y_value);
    const auto style = Detail::check_text_style(L, style_value.stack_index());
    const auto options = Detail::check_text_hit_test_options(L, options_value.stack_index());
    const auto layout = Detail::create_text_hit_test_layout(L, text, style, options);
    const UINT32 length = static_cast<UINT32>(std::min<size_t>(text.size(), UINT32_MAX));

    const auto fit_transform =
        options.fit ? Detail::get_text_fit_transform(layout.Get(), options) : Detail::TextFitTransform{};
    const float layout_point_x = options.fit ? (point_x - fit_transform.offset_x) / fit_transform.scale : point_x;
    const float layout_point_y = options.fit ? (point_y - fit_transform.offset_y) / fit_transform.scale : point_y;
    DWriteTextHitTestResult hit_result{};
    if (g_main_ctx.wine)
    {
        const float layout_width = options.fit ? Detail::UNCONSTRAINED_LAYOUT_SIZE : options.width;
        const float layout_height = options.fit ? Detail::UNCONSTRAINED_LAYOUT_SIZE : options.height;
        need(hit_test_text_layout_point(
                 layout.Get(), length, layout_point_x, layout_point_y, layout_width, layout_height, hit_result),
            "hit_test_text_layout_point");
    }
    else
    {
        need(layout->HitTestPoint(layout_point_x, layout_point_y, &hit_result.is_trailing_hit, &hit_result.is_inside,
                 &hit_result.metrics),
            "IDWriteTextLayout::HitTestPoint");
    }
    if (options.clip && (point_x < 0 || point_y < 0 || point_x > options.width || point_y > options.height))
        hit_result.is_inside = FALSE;

    UINT32 line = 1;
    UINT32 line_count{};
    layout->GetLineMetrics(nullptr, 0, &line_count);
    std::vector<DWRITE_LINE_METRICS> lines(line_count);
    if (line_count)
    {
        HRESULT hr = layout->GetLineMetrics(lines.data(), line_count, &line_count);
        need(hr, "IDWriteTextLayout::GetLineMetrics");
    }

    const UINT32 hit_position = std::min(hit_result.metrics.textPosition, length);
    const UINT32 hit_end =
        hit_result.metrics.length > length - hit_position ? length : hit_position + hit_result.metrics.length;
    const UINT32 caret_position = hit_result.is_trailing_hit ? hit_end : hit_position;
    if (line_count)
    {
        UINT32 line_start = 0;
        for (UINT32 i = 0; i < line_count; ++i)
        {
            if (caret_position < line_start + lines[i].length || i + 1 == line_count)
            {
                line = i + 1;
                break;
            }
            line_start += lines[i].length;
        }
    }
    const auto lua_index = [&lua_text](UINT32 utf16_position) {
        size_t code_units = 0;
        size_t byte_offset = 0;
        while (byte_offset < lua_text.size() && code_units < utf16_position)
        {
            const auto first = static_cast<unsigned char>(lua_text[byte_offset]);
            size_t byte_length = 1;
            if (first >= 0xF0)
                byte_length = 4;
            else if (first >= 0xE0)
                byte_length = 3;
            else if (first >= 0xC0)
                byte_length = 2;
            const size_t utf16_length = byte_length == 4 ? 2 : 1;
            if (code_units + utf16_length > utf16_position) break;
            code_units += utf16_length;
            byte_offset += byte_length;
        }
        return static_cast<lua_Integer>(byte_offset + 1);
    };
    return sol::state_view(L).create_table_with(
        "index", lua_index(caret_position), "line", line, "inside", hit_result.is_inside != FALSE);
}

inline sol::table hittest_text_index(sol::this_state L, sol::stack_object text_value, sol::stack_object index_value,
    sol::stack_table style_value, sol::stack_object options_value)
{
    const auto lua_text = Detail::check_string(L, text_value.stack_index());
    const auto text = Detail::check_wide_string(L, text_value.stack_index());
    const lua_Integer index = Detail::check_integer(L, index_value.stack_index());
    if (index < 1 || static_cast<lua_Unsigned>(index - 1) > lua_text.size())
        throw sol::error("text index is out of range");
    const size_t byte_position = static_cast<size_t>(index - 1);
    size_t byte_offset = 0;
    UINT32 utf16_position = 0;
    while (byte_offset < byte_position)
    {
        const auto first = static_cast<unsigned char>(lua_text[byte_offset]);
        size_t byte_length = 1;
        if (first >= 0xF0)
            byte_length = 4;
        else if (first >= 0xE0)
            byte_length = 3;
        else if (first >= 0xC0)
            byte_length = 2;
        if (byte_offset + byte_length > byte_position)
            throw sol::error("text index must be at a UTF-8 codepoint boundary");
        byte_offset += byte_length;
        utf16_position += byte_length == 4 ? 2 : 1;
    }

    const auto style = Detail::check_text_style(L, style_value.stack_index());
    const auto options = Detail::check_text_hit_test_options(L, options_value.stack_index());
    const auto layout = Detail::create_text_hit_test_layout(L, text, style, options);
    const auto fit_transform =
        options.fit ? Detail::get_text_fit_transform(layout.Get(), options) : Detail::TextFitTransform{};
    FLOAT x = 0;
    FLOAT y = 0;
    if (g_main_ctx.wine && text.empty())
    {
        DWRITE_TEXT_METRICS metrics{};
        need(layout->GetMetrics(&metrics), "IDWriteTextLayout::GetMetrics");
        x = metrics.left;
        y = metrics.top;
    }
    else
    {
        DWRITE_HIT_TEST_METRICS hit{};
        need(
            layout->HitTestTextPosition(utf16_position, FALSE, &x, &y, &hit), "IDWriteTextLayout::HitTestTextPosition");
    }
    if (options.fit)
    {
        x = fit_transform.offset_x + x * fit_transform.scale;
        y = fit_transform.offset_y + y * fit_transform.scale;
    }

    UINT32 line = 1;
    UINT32 line_count{};
    layout->GetLineMetrics(nullptr, 0, &line_count);
    std::vector<DWRITE_LINE_METRICS> lines(line_count);
    if (line_count)
    {
        HRESULT hr = layout->GetLineMetrics(lines.data(), line_count, &line_count);
        need(hr, "IDWriteTextLayout::GetLineMetrics");
        UINT32 line_start = 0;
        for (UINT32 i = 0; i < line_count; ++i)
        {
            if (utf16_position < line_start + lines[i].length || i + 1 == line_count)
            {
                line = i + 1;
                break;
            }
            line_start += lines[i].length;
        }
    }

    return sol::state_view(L).create_table_with("x", x, "y", y, "line", line);
}

inline void register_types(lua_State *L)
{
    sol::state_view lua(L);
    auto registry = lua.registry();
    const auto create_metatable = [&](const char *name) {
        auto table = lua.create_table();
        table["__name"] = name;
        registry[name] = table;
        return table;
    };

    auto image = create_metatable(Detail::IMAGE_MT);
    image.set_function("paint", Detail::image_paint);
    image.set_function("close", Detail::image_close);
    image.set_function("__gc", Detail::image_gc);
    image.set_function("__index", Detail::image_index);

    auto painter = create_metatable(Detail::PAINTER_MT);
    painter.set_function("clear", Detail::painter_clear);
    painter.set_function("begin_path", Detail::painter_begin_path);
    painter.set_function("move_to", Detail::painter_move_to);
    painter.set_function("line_to", Detail::painter_line_to);
    painter.set_function("cubic_to", Detail::painter_cubic_to);
    painter.set_function("quadratic_to", Detail::painter_quadratic_to);
    painter.set_function("arc", Detail::painter_arc);
    painter.set_function("close_path", Detail::painter_close_path);
    painter.set_function("get_transform", Detail::painter_get_transform);
    painter.set_function("set_transform", Detail::painter_set_transform);
    painter.set_function("get_alpha", Detail::painter_get_alpha);
    painter.set_function("set_alpha", Detail::painter_set_alpha);
    painter.set_function("save", Detail::painter_save);
    painter.set_function("restore", Detail::painter_restore);
    painter.set_function("clip", Detail::painter_clip);
    painter.set_function("translate", Detail::painter_translate);
    painter.set_function("rotate", Detail::painter_rotate);
    painter.set_function("scale", Detail::painter_scale);
    painter.set_function("stroke", Detail::painter_stroke);
    painter.set_function("fill", Detail::painter_fill);
    painter.set_function("text", Detail::painter_text);
    painter.set_function("rect", Detail::painter_rect);
    painter.set_function("round_rect", Detail::painter_round_rect);
    painter.set_function("circle", Detail::painter_circle);
    painter.set_function("line", Detail::painter_line);
    painter.set_function("polyline", Detail::painter_polyline);
    painter.set_function("polygon", Detail::painter_polygon);
    painter.set_function("image", Detail::painter_image);
    painter.set_function("__gc", Detail::painter_gc);
    painter["__index"] = painter;

    auto matrix = create_metatable(Detail::MATRIX_MT);
    matrix.set_function("dx", Detail::matrix_dx);
    matrix.set_function("dy", Detail::matrix_dy);
    matrix.set_function("sx", Detail::matrix_sx);
    matrix.set_function("sy", Detail::matrix_sy);
    matrix.set_function("__gc", Detail::matrix_gc);
    matrix.set_function("__index", Detail::matrix_index);
    matrix.set_function("__newindex", Detail::matrix_newindex);
}

inline sol::protected_function_result invoke_paint_callback(const sol::main_protected_function &func)
{
    const auto paint =
        sol::make_object(func.lua_state(), &sol::c_call<decltype(&Detail::screen_paint), &Detail::screen_paint>);
    // Keep the callback's error object so the caller can apply its usual reporting.
    const sol::main_protected_function dispatch(func.lua_state(), paint, {});
    return dispatch(func);
}
} // namespace LuaCore::Painter
