/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <filesystem>
#include <functional>
#include <span>

#include <Common.Views/Config.hpp>

/**
 * Provides capturing functionality to the view.
 * \warning This namespace is not thread-safe unless otherwise specified.
 */
namespace CaptureManager
{

/**
 * \brief Initializes the capture manager
 */
void init();

/**
 * \brief Whether a capture is currently running
 * \remarks This method is thread-safe.
 */
bool is_capturing();

/**
 * \brief Starts capturing a video.
 * \param path The movie's path
 * \param encoder_type The encoder to use for capturing
 * \param ask_for_capture_settings Whether the codec dialog should be shown. If false, the previously used codec or the
 * default one will be used. \param callback The callback that will be invoked when the operation completes. Can be
 * null. \remarks This function must be called from a thread that isn't directly or indirectly interlocked with the
 * emulator thread. Emulation will be paused until the operation completes.
 */
void start_capture(std::filesystem::path path, Config::EncoderType encoder_type, bool ask_for_capture_settings = true,
    const std::function<void(bool)> &callback = nullptr);

/**
 * \brief Like `start_capture`, but starts synchronously.
 * \remarks This function must be called from a thread that isn't directly or indirectly interlocked with the
 * emulator thread.
 */
bool start_capture_sync(
    const std::filesystem::path &path, Config::EncoderType encoder_type, bool ask_for_capture_settings);

/**
 * \brief Stops capturing a video.
 * \param callback The callback that will be invoked when the operation completes. Can be null.
 * \remarks This function must be called from a thread that isn't directly or indirectly interlocked with the emulator
 * thread. Emulation will be paused until the operation completes.
 */
void stop_capture(const std::function<void(bool)> &callback = nullptr);

/**
 * \brief Notifies the capture manager of a VI.
 */
void vi();

/**
 * \brief Notifies the capture manager of input changes.
 */
void input();

/**
 * \brief Adds PCM for the current VI.
 */
void new_audio_available(std::span<const int16_t> pcm, uint32_t sample_rate);

/**
 * \brief Discards audio from the unfinished VI after a savestate load.
 */
void discard_pending_audio();

/**
 * Gets the current video frame index.
 */
size_t get_video_frame();

/**
 * Gets the current output path.
 */
std::filesystem::path get_current_path();
} // namespace CaptureManager
