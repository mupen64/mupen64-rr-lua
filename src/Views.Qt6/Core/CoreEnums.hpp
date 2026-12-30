/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QObject>
#include <QJSValue>
#include <QQmlEngine>
#include <qqmlintegration.h>

#include <Core/Types.hpp>

/**
 * @brief QML-friendly adaptation of `CoreResult`.
 */
class QmlCoreResult : public QObject
{
    Q_OBJECT
    QML_SINGLETON
    QML_NAMED_ELEMENT(CoreResult)
  public:
    // Names match ::CoreResult.
    // NOLINTBEGIN(readability-identifier-naming)
    enum Value
    {
        // Generic
        // ==========================================

        // The operation completed successfully
        Res_Ok,

        // The operation was cancelled by the user
        Res_Cancelled,

        // VCR
        // ==========================================

        // The provided data has an invalid format
        VCR_InvalidFormat,
        // The provided file is inaccessible or does not exist
        VCR_BadFile,
        // The cheat data couldn't be written to disk
        VCR_CheatWriteFailed,
        // The controller configuration is invalid
        VCR_InvalidControllers,
        // The movie's savestate is missing or invalid
        VCR_InvalidSavestate,
        // The resulting frame is outside the bounds of the movie
        VCR_InvalidFrame,
        // There is no rom which matches this movie
        VCR_NoMatchingRom,
        // The VCR engine is idle, but must be active to complete this operation
        VCR_Idle,
        // The provided freeze buffer is not from the currently active movie
        VCR_NotFromThisMovie,
        // The movie's version is invalid
        VCR_InvalidVersion,
        // The operation requires a playback or recording task
        VCR_NeedsPlaybackOrRecording,
        // The operation requires a playback task
        VCR_NeedsPlayback,
        // The provided start type is invalid.
        VCR_InvalidStartType,
        // Another warp modify operation is already running
        VCR_WarpModifyAlreadyRunning,
        // Warp modifications can only be performed during recording
        VCR_WarpModifyNeedsRecordingTask,
        // The provided input buffer is empty
        VCR_WarpModifyEmptyInputBuffer,
        // Another seek operation is already running
        VCR_SeekAlreadyRunning,
        // The seek operation could not be initiated due to a savestate not being loaded successfully
        VCR_SeekSavestateLoadFailed,
        // The seek operation can't be initiated because the seek savestate interval is 0
        VCR_SeekSavestateIntervalZero,
        // The seek string is malformed
        VCR_SeekStringMalformed,

        // VR
        // ==========================================

        // Couldn't find a rom matching the provided movie
        VR_NoMatchingRom,
        // An error occured during plugin loading
        VR_PluginError,
        // The ROM or alternative rom source is invalid
        VR_RomInvalid,
        // The emulator isn't running yet
        VR_NotRunning,
        // Failed to open core streams
        VR_FileOpenFailed,

        // Savestates
        // ==========================================

        // The core isn't launched
        ST_CoreNotLaunched,
        // The savestate file wasn't found
        ST_NotFound,
        // The savestate couldn't be written to disk
        ST_FileWriteError,
        // Couldn't decompress the savestate
        ST_DecompressionError,
        // The event queue was too long
        ST_EventQueueTooLong,
        // The CPU registers contained invalid values
        ST_InvalidRegisters,

        // Plugins
        // ==========================================

        // The plugin library couldn't be loaded
        Pl_LoadLibraryFailed,
        // The plugin doesn't export a GetDllInfo function
        Pl_NoGetDllInfo,

        // Init
        // ==========================================

        // The core params are missing a critical component.
        IN_MissingComponent,
    };
    // NOLINTEND(readability-identifier-naming)
    Q_ENUM(Value)

    static Value fromCore(::Core::CoreResult result) { return (Value)(int)result; }
    static ::Core::CoreResult toCore(Value value) { return (::Core::CoreResult)(int)value; }

    static std::optional<std::pair<QAnyStringView, QAnyStringView>> messageCpp(Value value);

    Q_INVOKABLE QJSValue message(Value value)
    {
        auto result = messageCpp(value);
        if (!result.has_value()) return QJSValue::NullValue;

        auto obj = qmlEngine(this)->newObject();
        auto [module, error] = result.value();
        obj.setProperty("module", module.toString());
        obj.setProperty("error", error.toString());
        return obj;
    }
};

/**
 * @brief QML-friendly adaptation of `CoreMessageTone`.
 */
class QmlCoreMessageTone : public QObject
{
    Q_OBJECT
    QML_SINGLETON
    QML_NAMED_ELEMENT(CoreMessageTone)
  public:
    enum Value
    {
        Error = static_cast<int>(::Core::CoreMessageTone::Error),
        Warn = static_cast<int>(::Core::CoreMessageTone::Warn),
        Info = static_cast<int>(::Core::CoreMessageTone::Info),
    };
    Q_ENUM(Value)

    static Value fromCore(::Core::CoreMessageTone result) { return (Value)(int)result; }
    static ::Core::CoreMessageTone toCore(Value value) { return (::Core::CoreMessageTone)(int)value; }
};

/**
 * @brief QML-friendly adaptation of `CoreSpeedMode`.
 */
class QmlCoreSpeedMode : public QObject
{
    Q_OBJECT
    QML_SINGLETON
    QML_NAMED_ELEMENT(CoreSpeedMode)
  public:
    enum Value
    {
        Normal = static_cast<int>(::Core::CoreSpeedMode::Normal),
        FastForward = static_cast<int>(::Core::CoreSpeedMode::FastForward),
        UltraFastForward = static_cast<int>(::Core::CoreSpeedMode::UltraFastForward),
    };
    Q_ENUM(Value)

    static Value fromCore(::Core::CoreSpeedMode result) { return (Value)(int)result; }
    static ::Core::CoreSpeedMode toCore(Value value) { return (::Core::CoreSpeedMode)(int)value; }
};

/**
 * @brief QML-friendly adaptation of the VCR start flags.
 */
class QmlVCRStartFrom : public QObject
{
    Q_OBJECT
    QML_SINGLETON
    QML_NAMED_ELEMENT(VCRStartFrom)
  public:
    enum Value
    {
        Snapshot = static_cast<int>(Core::MOVIE_START_FROM_SNAPSHOT),
        Nothing = static_cast<int>(Core::MOVIE_START_FROM_NOTHING),
        Eeprom = static_cast<int>(Core::MOVIE_START_FROM_EEPROM),
    };
    Q_FLAG(Value)

    // static Value fromCore(::CoreSpeedMode result) { return (Value)(int)result; }
    // static ::CoreSpeedMode toCore(Value value) { return (::CoreSpeedMode)(int)value; }
};

/**
 * @brief QML-friendly adaptation of `CoreVCRTask`.
 */
class QmlCoreVCRTask : public QObject
{
    Q_OBJECT
    QML_SINGLETON
    QML_NAMED_ELEMENT(VCRTask)
  public:
    enum Value
    {
        Idle = static_cast<int>(Core::CoreVCRTask::Idle),
        StartRecordingFromReset = static_cast<int>(Core::CoreVCRTask::StartRecordingFromReset),
        StartRecordingFromSnapshot = static_cast<int>(Core::CoreVCRTask::StartRecordingFromSnapshot),
        Recording = static_cast<int>(Core::CoreVCRTask::Recording),
        StartPlaybackFromReset = static_cast<int>(Core::CoreVCRTask::StartPlaybackFromReset),
        StartPlaybackFromSnapshot = static_cast<int>(Core::CoreVCRTask::StartPlaybackFromSnapshot),
        Playback = static_cast<int>(Core::CoreVCRTask::Playback),
    };
    Q_ENUM(Value)

    static Value fromCore(::Core::CoreVCRTask result) { return (Value)(int)result; }
    static ::Core::CoreVCRTask toCore(Value value) { return (::Core::CoreVCRTask)(int)value; }
};
