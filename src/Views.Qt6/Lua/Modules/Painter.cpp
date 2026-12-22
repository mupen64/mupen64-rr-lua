/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"
#include "Painter/LuaPainter.hpp"
#include "Painter/LuaPainterImage.hpp"
#include "LuaUtils.hpp"
#include "Painter/LuaWindow.hpp"
#include <optional>
#include <stdexcept>
#include <variant>

#include <sol/sol.hpp>

namespace LuaInternal
{

namespace
{

sol::object current(sol::this_state L)
{
    sol::object painter = LuaPainter::currentObject(L);
    // same message as Windows
    if (painter.get_type() == sol::type::lua_nil)
        throw std::runtime_error("painter.current() must be called from a painter scope");
    return painter;
}

LuaWindow &activeWindow(lua_State *L)
{
    LuaInstance *inst = getInstance(L);
    LuaWindow *window = inst ? inst->activeWindow() : nullptr;
    // same message as Windows
    if (!window) throw std::runtime_error("painter is unavailable outside a Lua realm");
    return *window;
}

std::optional<double> getTargetFps(sol::this_state L)
{
    return activeWindow(L).targetFps();
}

void setTargetFps(sol::this_state L, const std::variant<sol::lua_nil_t, double> &fps)
{
    // nil follows the monitor's refresh rate; the window ignores non-finite and non-positive rates
    if (const auto *value = std::get_if<double>(&fps))
        activeWindow(L).setTargetFps(*value);
    else
        activeWindow(L).setTargetFps(std::nullopt);
}

} // namespace

void registerPainterAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "painter", {
        reg<"current", current>,
        reg<"get_target_fps", getTargetFps>,
        reg<"set_target_fps", setTargetFps>,
        reg<"new_image", &LuaPainterImage::luaNewImage>,
        reg<"load_image", &LuaPainterImage::luaLoadImage>,
        reg<"decode_image", &LuaPainterImage::luaDecodeImage>,
        reg<"image_formats", &LuaPainterImage::luaImageFormats>,
        reg<"measure_text", &LuaPainter::luaMeasureText>,
        reg<"hittest_text_position", &LuaPainter::luaHitTestTextPosition>,
        reg<"hittest_text_index", &LuaPainter::luaHitTestTextIndex>,
        // the historical misspelling, kept for compatibility
        reg<"hitest_text_index", &LuaPainter::luaHitTestTextIndex>,
    });
    // clang-format on
}

} // namespace LuaInternal
