/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Painter/LuaPainterImage.hpp"
#include "LuaInstance.hpp"
#include "LuaInternal.hpp"
#include "Painter/LuaPainter.hpp"
#include "Painter/LuaWindow.hpp"

#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

#include <QBuffer>
#include <QByteArray>
#include <QImage>
#include <QImageReader>
#include <QList>
#include <QString>

#include <EmuDisplay.hpp>

namespace
{
// larger than Direct2D's usual limit, but well within what GPUs take as a texture
constexpr int max_image_size = 16384;

EmuDisplay *activeDisplay(lua_State *L)
{
    LuaInstance *inst = LuaInternal::getInstance(L);
    const LuaWindow *window = inst ? inst->activeWindow() : nullptr;
    // same message as Windows
    if (!window) throw std::runtime_error("painter is unavailable outside a Lua realm");
    EmuDisplay *display = window->display();
    if (!display) throw std::runtime_error("the active window has no display to hold images");
    return display;
}

/** @brief Decodes `reader`'s first image onto the active display, returning `image, nil` or `nil, message`. */
std::tuple<sol::object, sol::object> decode(sol::this_state L, QImageReader &reader, std::string_view operation)
{
    const auto failure = [&](const QString &message) {
        return std::tuple(sol::make_object(L, sol::lua_nil),
            sol::make_object(L, std::format("{} failed: {}", operation, message.toStdString())));
    };

    const QImage image = reader.read();
    if (image.isNull()) return failure(reader.errorString());
    if (image.width() > max_image_size || image.height() > max_image_size)
        return failure(QStringLiteral("image dimensions exceed the maximum image size"));

    EmuDisplay *display = activeDisplay(L);
    const QSize size = image.size();
    const PaintImageId id = display->uploadImage(image);
    return std::tuple(sol::make_object(L, LuaPainterImage(display, id, size)), sol::make_object(L, sol::lua_nil));
}
} // namespace

LuaPainterImage::LuaPainterImage(EmuDisplay *display, PaintImageId id, QSize size)
    : m_display(display), m_id(id), m_size(size)
{
}

LuaPainterImage::~LuaPainterImage()
{
    // never while painting: the paint's caller holds the image
    if (m_id && m_display) m_display->destroyImage(m_id);
}

LuaPainterImage::LuaPainterImage(LuaPainterImage &&other) noexcept
    : m_display(std::move(other.m_display)), m_id(std::exchange(other.m_id, 0)), m_size(other.m_size),
      m_painting(other.m_painting)
{
}

EmuDisplay *LuaPainterImage::display() const
{
    // same message as Windows
    if (!m_id) throw std::runtime_error("attempt to use a closed PainterImage");
    if (!m_display) throw std::runtime_error("attempt to use a PainterImage whose window was closed");
    return m_display;
}

PaintImageId LuaPainterImage::id(const EmuDisplay *display) const
{
    if (this->display() != display)
        throw std::invalid_argument("a PainterImage can only be used on the window that created it");
    return m_id;
}

QSize LuaPainterImage::size() const
{
    // same message as Windows
    if (!m_id) throw std::runtime_error("attempt to use a closed PainterImage");
    return m_size;
}

void LuaPainterImage::paint(sol::this_state L, const sol::protected_function &callback)
{
    EmuDisplay *target = display();
    // same message as Windows
    if (m_painting) throw std::invalid_argument("a PainterImage cannot recursively paint itself");

    PaintCommandBuffer &buffer = target->beginImagePaint(m_id);
    m_painting = true;
    sol::protected_function_result result;
    {
        const LuaPainter::Scope scope(L, buffer, target);
        result = callback(LuaPainter::currentObject(L));
    }
    m_painting = false;

    // the callback may have closed the window, taking the display and the paint with it
    if (!m_display) return;
    if (!result.valid())
    {
        m_display->discardImagePaint();
        throw result.get<sol::error>();
    }
    m_display->endImagePaint();
}

void LuaPainterImage::close()
{
    // same message as Windows
    if (m_painting) throw std::runtime_error("cannot close a PainterImage while it is being painted");
    if (m_id && m_display) m_display->destroyImage(m_id);
    m_id = 0;
}

LuaPainterImage LuaPainterImage::luaNewImage(sol::this_state L, double width, double height)
{
    // like Windows: fractional sizes round up
    width = std::ceil(width);
    height = std::ceil(height);

    // same message as Windows
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0)
        throw std::invalid_argument("image dimensions must be positive 32-bit integers");
    if (width > max_image_size || height > max_image_size)
        throw std::invalid_argument("image dimensions exceed the maximum image size");

    EmuDisplay *display = activeDisplay(L);
    const QSize size(static_cast<int>(width), static_cast<int>(height));
    return {display, display->createImage(size), size};
}

std::tuple<sol::object, sol::object> LuaPainterImage::luaLoadImage(sol::this_state L, std::string_view path)
{
    QImageReader reader(QString::fromUtf8(path.data(), static_cast<qsizetype>(path.size())));
    return decode(L, reader, "image file decoding");
}

sol::table LuaPainterImage::luaImageFormats(sol::this_state L)
{
    // Qt's names, e.g. "jpg" and "jpeg" both; Windows lists a fixed set
    const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    sol::table result = sol::state_view(L).create_table(static_cast<int>(formats.size()), 0);
    for (qsizetype i = 0; i < formats.size(); ++i)
        result.set(i + 1, std::string_view(formats[i].constData(), static_cast<size_t>(formats[i].size())));
    return result;
}

std::tuple<sol::object, sol::object> LuaPainterImage::luaDecodeImage(sol::this_state L, std::string_view data)
{
    // same message as Windows
    if (data.empty())
        return std::tuple(sol::make_object(L, sol::lua_nil),
            sol::make_object(L, "image data must be a non-empty string no larger than 4 GiB"));

    // the reader is done with the data before this returns, so it needn't be copied
    QByteArray bytes = QByteArray::fromRawData(data.data(), static_cast<qsizetype>(data.size()));
    QBuffer device(&bytes);
    QImageReader reader(&device);
    return decode(L, reader, "memory image decoding");
}

void LuaPainterImage::registerType(sol::state_view &lua)
{
    // clang-format off
    lua.new_usertype<LuaPainterImage>("PainterImage",
        sol::no_constructor,
        "w", sol::readonly_property([](const LuaPainterImage &self) { return self.size().width(); }),
        "h", sol::readonly_property([](const LuaPainterImage &self) { return self.size().height(); }),
        "paint", &LuaPainterImage::paint,
        "close", &LuaPainterImage::close
    );
    // clang-format on

    // the metatable stays in the registry; scripts shouldn't see the type as a global
    lua.set("PainterImage", sol::lua_nil);
}
