/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaPainter.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <QColor>
#include <QFont>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>

#include <QtCanvasPainter/QCanvasBrush>
#include <QtCanvasPainter/QCanvasGradient>
#include <QtCanvasPainter/QCanvasLinearGradient>
#include <QtCanvasPainter/QCanvasPainter>
#include <QtCanvasPainter/QCanvasRadialGradient>

#include <PaintCommandBuffer.hpp>

namespace
{
// Registry slot holding the innermost running painter's userdata, or nil.
constexpr const char *current_painter_key = "__lua_current_painter";

// Argument parsing mirrors the Win32 painter, but throws instead of calling luaL_error: sol turns exceptions into Lua
// errors, while a longjmp would skip C++ destructors.

[[noreturn]] void fail(const std::string &message)
{
    throw std::runtime_error(message);
}

// Arguments arrive as stack-based sol types. Tables nested in them must be referenced, as sol pops what it reads
// out of a table.
// An optional argument. sol::optional would take a value of the wrong type as absent.
template <typename T> using OptionalArg = std::variant<sol::lua_nil_t, T>;

template <typename Object>
using TableFor = std::conditional_t<sol::is_stack_based_v<Object>, sol::stack_table, sol::table>;

/** Reads a numeric field; nullopt fallback makes it required. */
template <typename Table> double fieldNumber(const Table &table, const char *field, std::optional<double> fallback)
{
    if (const auto value = table.template get<sol::optional<double>>(field)) return *value;
    if (table.template get<sol::type>(field) != sol::type::lua_nil)
        fail(std::format("field '{}' must be a number", field));
    if (!fallback) fail(std::format("field '{}' is required", field));
    return *fallback;
}

template <typename Table> std::string fieldString(const Table &table, const char *field, std::string_view fallback)
{
    if (auto value = table.template get<sol::optional<std::string>>(field)) return std::move(*value);
    if (table.template get<sol::type>(field) != sol::type::lua_nil)
        fail(std::format("field '{}' must be a string", field));
    return std::string(fallback);
}

/** Reads a field as a condition: any value but nil and false is true. */
template <typename Table> bool fieldBool(const Table &table, const char *field, bool fallback)
{
    // sol's bool getter rejects non-booleans in debug builds, so other truthy values are handled here
    const auto type = table.template get<sol::type>(field);
    if (type == sol::type::lua_nil) return fallback;
    return type != sol::type::boolean || table.template get<bool>(field);
}

template <typename Table> bool hasField(const Table &table, const char *field)
{
    return table.template get<sol::type>(field) != sol::type::lua_nil;
}

/** Reads an optional table field. */
template <typename Table> std::optional<sol::table> fieldTable(const Table &table, const char *field)
{
    const auto value = table.template get<sol::object>(field);
    if (value.get_type() == sol::type::lua_nil) return std::nullopt;
    if (value.get_type() != sol::type::table) fail(std::format("field '{}' must be a table", field));
    return value.template as<sol::table>();
}

QRectF checkRect(const sol::stack_table &table)
{
    double x = fieldNumber(table, "x", std::nullopt);
    double y = fieldNumber(table, "y", std::nullopt);
    double w = fieldNumber(table, "w", std::nullopt);
    double h = fieldNumber(table, "h", std::nullopt);
    // negative sizes extend the other way, like Windows
    if (w < 0)
    {
        x += w;
        w = -w;
    }
    if (h < 0)
    {
        y += h;
        h = -h;
    }
    return QRectF(x, y, w, h);
}

/** Clamps a color channel, as QColor can't hold values outside [0, 1]. */
float channel(double value)
{
    return std::isfinite(value) ? static_cast<float>(std::clamp(value, 0.0, 1.0)) : 0.0f;
}

QColor parseHexColor(std::string_view hex)
{
    const auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    if (hex.size() != 6 && hex.size() != 8) fail("color string must be \"#RRGGBB\" or \"#RRGGBBAA\"");

    int values[4] = {0, 0, 0, 255};
    for (size_t i = 0; i < hex.size(); i += 2)
    {
        const int high = digit(hex[i]);
        const int low = digit(hex[i + 1]);
        if (high < 0 || low < 0) fail("color string contains an invalid hex digit");
        values[i / 2] = high * 16 + low;
    }
    return QColor(values[0], values[1], values[2], values[3]);
}

template <typename Object> QColor checkColor(const Object &value)
{
    if (value.get_type() == sol::type::string) return parseHexColor(value.template as<std::string_view>());
    if (value.get_type() != sol::type::table) fail("color must be a table or a string");
    const auto table = value.template as<TableFor<Object>>();
    return QColor::fromRgbF(channel(fieldNumber(table, "r", std::nullopt)),
        channel(fieldNumber(table, "g", std::nullopt)), channel(fieldNumber(table, "b", std::nullopt)),
        channel(fieldNumber(table, "a", 1.0)));
}

QCanvasGradientStops checkGradientStops(const sol::table &table)
{
    const auto count = static_cast<lua_Integer>(table.size());
    if (count < 2) fail("a gradient requires at least two color stops");

    QCanvasGradientStops stops;
    stops.reserve(count);
    for (lua_Integer i = 1; i <= count; ++i)
    {
        const auto stop = table.raw_get<sol::optional<sol::table>>(i);
        if (!stop) fail("gradient stops must be tables");
        const double offset = fieldNumber(*stop, "offset", std::nullopt);
        const QColor color = checkColor(stop->get<sol::object>("color"));
        stops.append({std::isfinite(offset) ? std::clamp(offset, 0.0, 1.0) : 1.0, color});
    }
    // stable, so coincident stops keep their order and make a hard edge
    std::ranges::stable_sort(stops, {}, &QCanvasGradientStop::position);
    return stops;
}

PaintStyle checkPaint(const sol::stack_object &value)
{
    if (value.get_type() != sol::type::table) return checkColor(value);
    const auto table = value.as<sol::stack_table>();

    // a table with color channels is a color, even if it has a type field
    const auto type = table.get<sol::optional<std::string>>("type");
    if (!type || (hasField(table, "r") && hasField(table, "g") && hasField(table, "b"))) return checkColor(value);

    const auto coordinate = [&](const char *field) {
        const double result = fieldNumber(table, field, std::nullopt);
        return std::isfinite(result) ? result : 0.0;
    };

    const auto stopsTable = fieldTable(table, "stops");
    if (!stopsTable) fail("field 'stops' is required");
    const QCanvasGradientStops stops = checkGradientStops(*stopsTable);

    if (*type == "linear_gradient")
    {
        const QPointF start(coordinate("x0"), coordinate("y0"));
        QPointF end(coordinate("x1"), coordinate("y1"));
        // coincident endpoints are separated by a pixel, like Windows
        if (start == end) end.rx() += 1;
        QCanvasLinearGradient gradient(start, end);
        gradient.setStops(stops);
        return QCanvasBrush(gradient);
    }
    if (*type == "radial_gradient")
    {
        const QPointF center(coordinate("center_x"), coordinate("center_y"));
        const auto radius = [&](const char *field) {
            const double result = fieldNumber(table, field, std::nullopt);
            return std::isfinite(result) ? std::max(result, 0.001) : 1.0;
        };
        const double radiusX = radius("radius_x");
        const double radiusY = radius("radius_y");
        // TODO: QCanvasRadialGradient is circular, so elliptical gradients use the mean radius
        QCanvasRadialGradient gradient(center, 0, (radiusX + radiusY) / 2);
        gradient.setStops(stops);
        return QCanvasBrush(gradient);
    }
    fail(std::format("unknown painter gradient type '{}'", *type));
}

PaintStrokeParams checkStroke(const OptionalArg<sol::stack_table> &style)
{
    PaintStrokeParams params{
        .width = 1,
        .lineCap = QCanvasPainter::LineCap::Butt,
        .lineJoin = QCanvasPainter::LineJoin::Miter,
        .miterLimit = 4,
    };
    if (std::holds_alternative<sol::lua_nil_t>(style)) return params;
    const auto &table = std::get<sol::stack_table>(style);

    params.width = fieldNumber(table, "width", 1.0);

    const std::string cap = fieldString(table, "cap", "butt");
    if (cap == "butt")
        params.lineCap = QCanvasPainter::LineCap::Butt;
    else if (cap == "round")
        params.lineCap = QCanvasPainter::LineCap::Round;
    else if (cap == "square")
        params.lineCap = QCanvasPainter::LineCap::Square;
    else
        fail(std::format("invalid stroke cap '{}'", cap));

    const std::string join = fieldString(table, "join", "miter");
    if (join == "miter")
        params.lineJoin = QCanvasPainter::LineJoin::Miter;
    else if (join == "round")
        params.lineJoin = QCanvasPainter::LineJoin::Round;
    else if (join == "bevel")
        params.lineJoin = QCanvasPainter::LineJoin::Bevel;
    else
        fail(std::format("invalid stroke join '{}'", join));

    params.miterLimit = fieldNumber(table, "miter_limit", 4.0);

    // TODO: dashes when Qt Canvas Painter implements them; validated so scripts get the same errors as on Windows
    fieldNumber(table, "dash_offset", 0.0);
    if (const auto dashes = fieldTable(table, "dashes"))
    {
        const auto count = static_cast<lua_Integer>(dashes->size());
        for (lua_Integer i = 1; i <= count; ++i)
            if (!dashes->raw_get<sol::optional<double>>(i)) fail("dash lengths must be numbers");
    }
    return params;
}

PaintTextParams checkTextStyle(const sol::stack_table &table)
{
    QFont font;
    const auto family = table.get<sol::object>("family");
    if (family.get_type() == sol::type::string)
    {
        font.setFamilies({QString::fromStdString(family.as<std::string>())});
    }
    else if (family.get_type() == sol::type::table)
    {
        // unlike Windows, which takes the first nonempty family, the whole list is used for fallback
        const auto list = family.as<sol::table>();
        QStringList families;
        const auto count = static_cast<lua_Integer>(list.size());
        for (lua_Integer i = 1; i <= count; ++i)
        {
            const auto entry = list.raw_get<sol::optional<std::string>>(i);
            if (!entry) fail("font family list entries must be strings");
            if (!entry->empty()) families.append(QString::fromStdString(*entry));
        }
        if (!families.isEmpty()) font.setFamilies(families);
    }
    else if (family.get_type() != sol::type::lua_nil)
    {
        fail("font family must be a string or an array of strings");
    }

    // sizes are device-independent pixels at 96 DPI
    font.setPointSizeF(fieldNumber(table, "size", 12.0) * 72.0 / 96.0);

    const double weight = fieldNumber(table, "weight", 400.0);
    if (weight < 1 || weight > 1000 || std::floor(weight) != weight)
        fail("font weight must be an integer from 1 through 1000");
    font.setWeight(static_cast<QFont::Weight>(static_cast<int>(weight)));

    const std::string slant = fieldString(table, "slant", "normal");
    if (slant == "normal")
        font.setStyle(QFont::StyleNormal);
    else if (slant == "italic")
        font.setStyle(QFont::StyleItalic);
    else if (slant == "oblique")
        font.setStyle(QFont::StyleOblique);
    else
        fail(std::format("invalid font slant '{}'", slant));

    font.setUnderline(fieldBool(table, "underline", false));
    font.setStrikeOut(fieldBool(table, "strikethrough", false));
    font.setLetterSpacing(QFont::AbsoluteSpacing, fieldNumber(table, "letter_spacing", 0.0));

    PaintTextParams params{
        .font = font,
        .lineHeight = std::nullopt,
        .antialias = fieldBool(table, "antialiased", true),
        .fit = fieldBool(table, "fit", false),
        .align = QCanvasPainter::TextAlign::Left,
        .baseline = QCanvasPainter::TextBaseline::Top,
        .wrap = QCanvasPainter::WrapMode::Wrap,
    };
    if (hasField(table, "line_height")) params.lineHeight = fieldNumber(table, "line_height", std::nullopt);

    const std::string alignX = fieldString(table, "align_x", "left");
    if (alignX == "left" || alignX == "justify") // TODO: justify, which Qt Canvas Painter lacks
        params.align = QCanvasPainter::TextAlign::Left;
    else if (alignX == "center")
        params.align = QCanvasPainter::TextAlign::Center;
    else if (alignX == "right")
        params.align = QCanvasPainter::TextAlign::Right;
    else
        fail(std::format("invalid horizontal text alignment '{}'", alignX));

    const std::string alignY = fieldString(table, "align_y", "top");
    if (alignY == "top")
        params.baseline = QCanvasPainter::TextBaseline::Top;
    else if (alignY == "center")
        params.baseline = QCanvasPainter::TextBaseline::Middle;
    else if (alignY == "bottom")
        params.baseline = QCanvasPainter::TextBaseline::Bottom;
    else
        fail(std::format("invalid vertical text alignment '{}'", alignY));

    const std::string wrap = fieldString(table, "wrap", "word");
    if (wrap == "none")
        params.wrap = QCanvasPainter::WrapMode::NoWrap;
    else if (wrap == "word")
        params.wrap = QCanvasPainter::WrapMode::Wrap;
    else if (wrap == "character")
        params.wrap = QCanvasPainter::WrapMode::WrapAnywhere;
    else
        fail(std::format("invalid text wrap mode '{}'", wrap));

    // TODO: overflow and clip; validated so scripts get the same errors as on Windows
    const std::string overflow = fieldString(table, "overflow", "clip");
    if (overflow != "visible" && overflow != "clip" && overflow != "ellipsis")
        fail(std::format("invalid text overflow mode '{}'", overflow));

    return params;
}

std::vector<QPointF> checkPoints(const sol::stack_table &table)
{
    const auto count = static_cast<lua_Integer>(table.size());
    if (count < 4 || count % 2 != 0) fail("points must contain at least two x/y pairs");

    std::vector<QPointF> points;
    points.reserve(static_cast<size_t>(count / 2));
    for (lua_Integer i = 1; i < count; i += 2)
    {
        const auto x = table.raw_get<sol::optional<double>>(i);
        const auto y = table.raw_get<sol::optional<double>>(i + 1);
        if (!x || !y) fail("point coordinates must be numbers");
        points.emplace_back(*x, *y);
    }
    return points;
}

void registerMatrixType(sol::state_view &lua)
{
    // clang-format off
    lua.new_usertype<LuaPainterMatrix>("PainterMatrix3x2",
        sol::no_constructor,
        "m11", &LuaPainterMatrix::m11,
        "m12", &LuaPainterMatrix::m12,
        "m21", &LuaPainterMatrix::m21,
        "m22", &LuaPainterMatrix::m22,
        "m31", &LuaPainterMatrix::m31,
        "m32", &LuaPainterMatrix::m32,
        "dx", &LuaPainterMatrix::dx,
        "dy", &LuaPainterMatrix::dy,
        "sx", &LuaPainterMatrix::sx,
        "sy", &LuaPainterMatrix::sy,
        sol::meta_function::new_index, [](LuaPainterMatrix &, std::string_view key, const sol::stack_object &) {
            fail(std::format("unknown PainterMatrix3x2 component '{}'", key));
        }
    );
    // clang-format on
    lua.set("PainterMatrix3x2", sol::lua_nil);
}

// Painter methods.

using Self = LuaPainter &;
using State = sol::this_state;

void luaClear(Self self, State L, const sol::stack_object &color)
{
    auto &buffer = self.buffer(L);
    buffer.clearColor(checkColor(color));
}

void luaMoveTo(Self self, State L, double x, double y)
{
    self.buffer(L).moveTo({x, y});
}

void luaLineTo(Self self, State L, double x, double y)
{
    self.buffer(L).lineTo({x, y});
}

void luaCubicTo(Self self, State L, double c1x, double c1y, double c2x, double c2y, double x, double y)
{
    self.buffer(L).cubicTo({c1x, c1y}, {c2x, c2y}, {x, y});
}

void luaQuadraticTo(Self self, State L, double cx, double cy, double x, double y)
{
    self.buffer(L).quadraticTo({cx, cy}, {x, y});
}

void luaArc(Self self, State L, double x, double y, double radius, double startAngle, double endAngle,
    const OptionalArg<bool> &ccw)
{
    self.buffer(L).arc({x, y}, radius, startAngle, endAngle, ccw == OptionalArg<bool>(true));
}

LuaPainterMatrix luaGetTransform(Self self, State L)
{
    return LuaPainterMatrix::fromTransform(self.buffer(L).transform());
}

void luaSetTransform(Self self, State L, const LuaPainterMatrix &matrix)
{
    self.buffer(L).setTransform(matrix.toTransform());
}

void luaRestore(Self self, State L)
{
    if (!self.buffer(L).restore()) fail("restore() called without a matching save()");
}

void luaClip(Self self, State L, const sol::stack_table &rect)
{
    auto &buffer = self.buffer(L);
    buffer.addClip(checkRect(rect));
}

void luaStroke(Self self, State L, const sol::stack_object &paint, const OptionalArg<sol::stack_table> &style)
{
    auto &buffer = self.buffer(L);
    const PaintStyle parsed = checkPaint(paint);
    buffer.stroke(parsed, checkStroke(style));
}

void luaFill(Self self, State L, const sol::stack_object &paint)
{
    auto &buffer = self.buffer(L);
    buffer.fill(checkPaint(paint));
}

void luaText(Self self, State L, std::string_view text, const sol::stack_table &rect, const sol::stack_table &style)
{
    auto &buffer = self.buffer(L);
    const QRectF parsedRect = checkRect(rect);
    buffer.text(QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())), parsedRect, checkTextStyle(style));
}

void luaRect(Self self, State L, const sol::stack_table &rect)
{
    auto &buffer = self.buffer(L);
    buffer.rect(checkRect(rect));
}

void luaRoundRect(Self self, State L, const sol::stack_table &rect, double radius)
{
    auto &buffer = self.buffer(L);
    buffer.roundRect(checkRect(rect), radius);
}

void luaCircle(Self self, State L, const sol::stack_table &rect)
{
    auto &buffer = self.buffer(L);
    buffer.circle(checkRect(rect));
}

void luaLine(Self self, State L, double x1, double y1, double x2, double y2)
{
    self.buffer(L).line({x1, y1}, {x2, y2});
}

void luaPolyline(Self self, State L, const sol::stack_table &points)
{
    auto &buffer = self.buffer(L);
    buffer.polyline(checkPoints(points));
}

void luaPolygon(Self self, State L, const sol::stack_table &points)
{
    auto &buffer = self.buffer(L);
    const auto parsed = checkPoints(points);
    if (parsed.size() < 3) fail("a polygon requires at least three points");
    buffer.polygon(parsed);
}
} // namespace

LuaPainterMatrix LuaPainterMatrix::fromTransform(const QTransform &transform)
{
    // painter transforms are always affine, so the projective components are dropped
    return {transform.m11(), transform.m12(), transform.m21(), transform.m22(), transform.dx(), transform.dy()};
}

QTransform LuaPainterMatrix::toTransform() const
{
    return QTransform(m11, m12, m21, m22, m31, m32);
}

PaintCommandBuffer &LuaPainter::buffer(lua_State *L) const
{
    // same messages as Windows
    if (!m_buffer) throw std::runtime_error("Painter is no longer valid (painters are callback-scoped)");
    if (current(L) != this) throw std::runtime_error("Painter target is no longer active");
    return *m_buffer;
}

LuaPainter *LuaPainter::current(lua_State *L)
{
    lua_getfield(L, LUA_REGISTRYINDEX, current_painter_key);
    LuaPainter *painter = lua_isnil(L, -1) ? nullptr : sol::stack::get<LuaPainter *>(L, -1);
    lua_pop(L, 1);
    return painter;
}

sol::object LuaPainter::currentObject(lua_State *L)
{
    return sol::state_view(L).registry()[current_painter_key];
}

void LuaPainter::registerType(sol::state_view &lua)
{
    registerMatrixType(lua);

    // TODO: image, with PainterImage
    // clang-format off
    lua.new_usertype<LuaPainter>("Painter",
        sol::no_constructor,
        "clear", luaClear,
        "begin_path", [](Self self, State L) { self.buffer(L).beginPath(); },
        "move_to", luaMoveTo,
        "line_to", luaLineTo,
        "cubic_to", luaCubicTo,
        "quadratic_to", luaQuadraticTo,
        "arc", luaArc,
        "close_path", [](Self self, State L) { self.buffer(L).closePath(); },
        "get_transform", luaGetTransform,
        "set_transform", luaSetTransform,
        "get_alpha", [](Self self, State L) { return self.buffer(L).alpha(); },
        "set_alpha", [](Self self, State L, double alpha) { self.buffer(L).setAlpha(alpha); },
        "save", [](Self self, State L) { self.buffer(L).save(); },
        "restore", luaRestore,
        "clip", luaClip,
        "translate", [](Self self, State L, double x, double y) { self.buffer(L).translate({x, y}); },
        "rotate", [](Self self, State L, double angle) { self.buffer(L).rotate(angle); },
        "scale", [](Self self, State L, double x, double y) { self.buffer(L).scale({x, y}); },
        "stroke", luaStroke,
        "fill", luaFill,
        "text", luaText,
        "rect", luaRect,
        "round_rect", luaRoundRect,
        "circle", luaCircle,
        "line", luaLine,
        "polyline", luaPolyline,
        "polygon", luaPolygon
    );
    // clang-format on

    // the metatable stays in the registry; scripts shouldn't see the type as a global
    lua.set("Painter", sol::lua_nil);
}

LuaPainter::Scope::Scope(lua_State *L, PaintCommandBuffer &buffer) : m_state(L)
{
    sol::stack::push(L, LuaPainter(buffer));
    m_painter = sol::stack::get<LuaPainter *>(L, -1);
    m_userdata = sol::reference(L, -1);
    lua_pop(L, 1);

    // scopes nest, e.g. painting an image inside atpaint, so the outer painter comes back afterwards
    lua_getfield(L, LUA_REGISTRYINDEX, current_painter_key);
    m_previous = sol::reference(L, -1);
    lua_pop(L, 1);

    m_userdata.push(L);
    lua_setfield(L, LUA_REGISTRYINDEX, current_painter_key);
}

LuaPainter::Scope::~Scope()
{
    m_painter->m_buffer = nullptr;

    m_previous.push(m_state);
    lua_setfield(m_state, LUA_REGISTRYINDEX, current_painter_key);
}
