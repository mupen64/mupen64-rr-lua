/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <concepts>
#include <string_view>

#include <QLoggingCategory>
#include <QtLogging>

/** @brief The frontend's logging backend: Qt's message handler, writing to the console and a log file. */
namespace Logging
{

/** @brief Messages from the emulator core. Debug messages are off by default. */
Q_DECLARE_LOGGING_CATEGORY(lcCore)
/** @brief Messages from the video plugin. */
Q_DECLARE_LOGGING_CATEGORY(lcVideo)
/** @brief Messages from the audio plugin. */
Q_DECLARE_LOGGING_CATEGORY(lcAudio)
/** @brief Messages from the input plugin. */
Q_DECLARE_LOGGING_CATEGORY(lcInput)
/** @brief Messages from the RSP plugin. */
Q_DECLARE_LOGGING_CATEGORY(lcRsp)
/** @brief Messages from the frontend itself. */
Q_DECLARE_LOGGING_CATEGORY(lcView)

/**
 * @brief Opens a new log file and installs the message handler.
 * @note Call once from main(), after setting the organization and application names.
 */
void init();

/**
 * @brief Logs preformatted UTF-8 text as is, if the category has the level enabled.
 * @note Safe to call from any thread.
 */
void write(const QLoggingCategory &category, QtMsgType level, std::string_view message);

/**
 * @brief Logs to a fixed category and level, for use as a core or plugin log callback.
 * @tparam Message Deduced when assigning to a function pointer.
 */
template <const QLoggingCategory &(*Category)(), QtMsgType Level,
    std::convertible_to<std::string_view> Message = std::string_view>
void writeTo(Message message)
{
    write(Category(), Level, message);
}

} // namespace Logging
