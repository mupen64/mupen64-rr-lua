/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <cstdint>
#include <mutex>
#include <optional>

#include <QImage>

#include <Core/Plugin.hpp>

/**
 * @brief Reads frames out of the video plugin. Shared between EmuContext and the display's render thread.
 *
 * EmuContext holds lock() while loading or unloading the video plugin, so that no read is in progress when the plugin
 * goes away. Readers hold a shared_ptr, so the object outlives EmuContext if a read is still pending.
 */
class VideoSource
{
  public:
    /**
     * @brief Locks out readers.
     *
     * Hold this while loading or unloading the video plugin, and while calling setFunctions().
     */
    [[nodiscard]] std::unique_lock<std::mutex> lock() { return std::unique_lock(m_mutex); }

    /**
     * @brief Sets the video plugin's functions. The caller must hold lock().
     *
     * @param readVideo The plugin's M64RRReadVideo, or nullptr if no plugin is loaded.
     * @param getVideoSequence The plugin's M64RRGetVideoSequence, or nullptr if unavailable; frames are then always
     * read.
     */
    void setFunctions(M64RRSpec::PtrReadVideo readVideo, M64RRSpec::PtrGetVideoSequence getVideoSequence);

    /**
     * @brief Reads the current frame into an image, unless it is unchanged since the last read. Thread-safe.
     * @note May reallocate the image.
     *
     * @param image The image to read into.
     * @param lastSequence The sequence of the frame in the image, or nullopt to force a read. Updated on read.
     * @return Whether the image was updated.
     */
    bool readIfNew(QImage &image, std::optional<uint64_t> &lastSequence);

  private:
    std::mutex m_mutex;
    M64RRSpec::PtrReadVideo m_read_video{};
    M64RRSpec::PtrGetVideoSequence m_get_video_sequence{};
};
