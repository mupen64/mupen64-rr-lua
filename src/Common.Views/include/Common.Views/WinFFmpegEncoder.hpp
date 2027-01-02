/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Encoder.hpp"

extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}

#include <Common.Views/Resampler.hpp>
#include <windows.h>

/**
 * The named pipe which the NUT stream is sent to FFmpeg through.
 */
struct FFmpegPipe
{
    HANDLE pipe;
    HANDLE event;
    HANDLE process;
    std::filesystem::path output;
};

class WinFFmpegEncoder : public Encoder
{
  public:
    std::optional<std::string> start(Params params) override;
    bool stop() override;
    bool append_video(uint8_t *image) override;
    bool append_audio(std::span<const int16_t> pcm, uint32_t source_rate) override;
    std::string get_desired_extension() const override;

  private:
    std::optional<std::string> add_streams(AVFormatContext *ctx);
    std::optional<std::string> check_ffmpeg();
    std::optional<std::string> write_probe_input(const std::filesystem::path &path);
    std::optional<std::string> open_muxer();
    void free_muxer();
    void close_pipe();
    bool wait_for_ffmpeg(DWORD stall_timeout_ms);
    bool write_av_packet(int stream_index, const uint8_t *data, int size, int64_t pts, int64_t duration);

    Params m_params{};
    Resampler m_resampler;

    FFmpegPipe m_io{};

    AVFormatContext *m_fmt_ctx{};
    AVIOContext *m_avio_ctx{};
    AVStream *m_video_stream{};
    AVStream *m_audio_stream{};

    int64_t m_video_pts = 0;
    int64_t m_audio_pts = 0;
};
