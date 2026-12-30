/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"
#include "LuaUtils.hpp"
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QString>

#include <sol/sol.hpp>

namespace LuaInternal
{

namespace
{

// "text" is the only content type, as on Windows
void checkType(std::string_view type)
{
    if (type != "text") throw std::invalid_argument(std::format("Unknown clipboard type: {}", type));
}

// call on the GUI thread; after clear(), some platforms report empty text rather than no data
bool hasText()
{
    const QMimeData *data = QGuiApplication::clipboard()->mimeData();
    return data && data->hasText() && !data->text().isEmpty();
}

std::optional<std::string> get(std::string_view type)
{
    checkType(type);
    return onGui([]() -> std::optional<std::string> {
        if (!hasText()) return std::nullopt;
        return QGuiApplication::clipboard()->text().toStdString();
    });
}

std::optional<std::string> getContentType()
{
    if (!onGui(hasText)) return std::nullopt;
    return "text";
}

bool set(std::string_view type, std::string_view value)
{
    checkType(type);
    onGui([text = QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()))] {
        QGuiApplication::clipboard()->setText(text);
    });
    return true;
}

bool clear()
{
    onGui([] { QGuiApplication::clipboard()->clear(); });
    return true;
}

} // namespace

void registerClipboardAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "clipboard", {
        reg<"get", get>,
        reg<"get_content_type", getContentType>,
        reg<"set", set>,
        reg<"clear", clear>,
    });
    // clang-format on
}

} // namespace LuaInternal
