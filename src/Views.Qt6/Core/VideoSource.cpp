/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "VideoSource.hpp"

#include <cstdint>
#include <mutex>
#include <optional>

#include <QImage>

void VideoSource::setFunctions(M64RRSpec::PtrReadVideo readVideo, M64RRSpec::PtrGetVideoSequence getVideoSequence)
{
    m_read_video = readVideo;
    m_get_video_sequence = getVideoSequence;
}

bool VideoSource::readIfNew(QImage &image, std::optional<uint64_t> &lastSequence)
{
    std::lock_guard lock(m_mutex);
    if (m_read_video == nullptr) return false;

    int32_t width = 0;
    int32_t height = 0;
    m_read_video(nullptr, &width, &height);
    if (width <= 0 || height <= 0) return false;

    // check if we need to reread.
    const bool resized = image.width() != width || image.height() != height;
    const std::optional<uint64_t> sequence =
        m_get_video_sequence ? std::optional(m_get_video_sequence()) : std::nullopt;
    if (!resized && sequence && sequence == lastSequence) return false;

    if (resized)
    {
        image = QImage(width, height, QImage::Format_RGB32);
        // make the image orange in case read_video isn't working
        image.fill(0x00FF8000);
    }

    m_read_video(image.bits(), nullptr, nullptr);
    lastSequence = sequence;
    return true;
}
