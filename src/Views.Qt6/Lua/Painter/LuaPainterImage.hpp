/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <string_view>
#include <tuple>

#include <QPointer>
#include <QSize>

#include <lua.hpp>
#include <sol/sol.hpp>

#include <Painter/PaintCommandBuffer.hpp>

class EmuDisplay;

/**
 * @brief A script's image on one display, drawable and paintable only there. See `PainterImage` in `api.lua`.
 * @note Lua owns it by value; closing it, collecting it or losing the display releases the display's copy.
 */
class LuaPainterImage
{
  public:
    LuaPainterImage(EmuDisplay *display, PaintImageId id, QSize size);
    ~LuaPainterImage();

    LuaPainterImage(LuaPainterImage &&other) noexcept;
    LuaPainterImage &operator=(LuaPainterImage &&other) = delete;
    LuaPainterImage(const LuaPainterImage &) = delete;
    LuaPainterImage &operator=(const LuaPainterImage &) = delete;

    /**
     * @brief The image's id on `display`; throws if it is closed, its display is gone, or it belongs to another
     * display.
     */
    PaintImageId id(const EmuDisplay *display) const;
    /** @brief The natural size; throws if closed. */
    QSize size() const;
    /** @brief Whether paint() is running. */
    bool isPainting() const { return m_painting; }

    /** @brief Runs `callback` with a painter recording onto this image, then hands the drawing to the display. */
    void paint(sol::this_state L, const sol::protected_function &callback);
    /** @brief Releases the image; later uses throw. */
    void close();

    /** @brief `painter.new_image`. See `api.lua`. */
    static LuaPainterImage luaNewImage(sol::this_state L, double width, double height);
    /** @brief `painter.load_image`. See `api.lua`. */
    static std::tuple<sol::object, sol::object> luaLoadImage(sol::this_state L, std::string_view path);
    /** @brief `painter.decode_image`. See `api.lua`. */
    static std::tuple<sol::object, sol::object> luaDecodeImage(sol::this_state L, std::string_view data);
    /** @brief `painter.image_formats`: the formats load_image and decode_image can read. */
    static sol::table luaImageFormats(sol::this_state L);

    /** @brief Registers the `PainterImage` type. */
    static void registerType(sol::state_view &lua);

  private:
    /** @brief The display, never null; throws if closed or the display is gone. */
    EmuDisplay *display() const;

    QPointer<EmuDisplay> m_display;
    // 0 once closed
    PaintImageId m_id;
    QSize m_size;
    bool m_painting{false};
};
