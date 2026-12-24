/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Logging.hpp"

#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QString>
#include <QtLogging>
#include <QtTypes>

#include <spdlog/common.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace Logging
{

Q_LOGGING_CATEGORY(lcCore, "mupen64.core", QtInfoMsg)
Q_LOGGING_CATEGORY(lcVideo, "mupen64.video")
Q_LOGGING_CATEGORY(lcAudio, "mupen64.audio")
Q_LOGGING_CATEGORY(lcInput, "mupen64.input")
Q_LOGGING_CATEGORY(lcRsp, "mupen64.rsp")
Q_LOGGING_CATEGORY(lcView, "mupen64.view")

namespace
{

/** @brief How many log files to keep, including the current one. */
constexpr qsizetype max_log_files = 20;

/** @brief The logger behind the message handler. Never freed, since threads may log during shutdown. */
spdlog::logger *g_logger = nullptr;

/** @brief Gets the directory log files are stored in. */
std::filesystem::path logDirectory()
{
    const auto stateDir = QStandardPaths::writableLocation(QStandardPaths::StateLocation);
    return std::filesystem::path(stateDir.toStdU16String()) / "logs";
}

/** @brief Gets a timestamped path for this run's log file. */
std::filesystem::path newLogPath(const std::filesystem::path &directory)
{
    const auto timestamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
    return directory / ("mupen-" + timestamp.toStdString() + ".log");
}

/** @brief Deletes the oldest log files, leaving room for a new one within max_log_files. */
void removeOldLogs(const std::filesystem::path &directory)
{
    // sorted newest first
    const auto logs = QDir(directory).entryInfoList({"mupen-*.log"}, QDir::Files, QDir::Time);
    for (const auto &log : logs.sliced(qMin(logs.size(), max_log_files - 1))) QFile::remove(log.filePath());
}

/**
 * @brief Creates the logger with its console and file sinks.
 * @note Falls back to the console alone if the log file can't be opened.
 */
spdlog::logger *createLogger()
{
    auto logger = std::make_unique<spdlog::logger>("mupen64", std::make_shared<spdlog::sinks::stderr_color_sink_mt>());

    std::string fileError;
    try
    {
        const auto directory = logDirectory();
        std::filesystem::create_directories(directory);
        removeOldLogs(directory);
        logger->sinks().push_back(std::make_shared<spdlog::sinks::basic_file_sink_mt>(newLogPath(directory).string()));
    }
    catch (const std::exception &err)
    {
        fileError = err.what();
    }

    // Qt's categories do the filtering
    logger->set_level(spdlog::level::trace);
    logger->flush_on(spdlog::level::info);
    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");

    if (!fileError.empty()) logger->warn("[{}] Logging to the console only: {}", lcView().categoryName(), fileError);
    return logger.release();
}

/** @brief Maps a Qt message type to an spdlog level. */
spdlog::level::level_enum toSpdlogLevel(QtMsgType type)
{
    switch (type)
    {
    case QtDebugMsg:
        return spdlog::level::debug;
    case QtInfoMsg:
        return spdlog::level::info;
    case QtWarningMsg:
        return spdlog::level::warn;
    case QtCriticalMsg:
        return spdlog::level::err;
    case QtFatalMsg:
        return spdlog::level::critical;
    }
    return spdlog::level::err;
}

/** @brief The Qt message handler: writes a message to the logger, prefixed with its category. */
void handleMessage(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    const char *category = context.category ? context.category : "default";
    const QByteArray text = message.toUtf8();
    g_logger->log(toSpdlogLevel(type), "[{}] {}", category, std::string_view(text.constData(), text.size()));
}

} // namespace

void init()
{
#ifdef Q_OS_WIN
    // log text is UTF-8
    SetConsoleOutputCP(CP_UTF8);
#endif
    g_logger = createLogger();
    qInstallMessageHandler(handleMessage);
}

void write(const QLoggingCategory &category, QtMsgType level, std::string_view message)
{
    if (!category.isEnabled(level)) return;
    const QMessageLogContext context(nullptr, 0, nullptr, category.categoryName());
    qt_message_output(level, context, QString::fromUtf8(message));
}

} // namespace Logging
