/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/App.hpp>
#include <Common.Views/WinFFmpegEncoder.hpp>
#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <libavcodec/avcodec.h>
#include <libavcodec/codec_id.h>
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/mathematics.h>
#include <libavutil/mem.h>
#include <libavutil/pixfmt.h>
#include <libavutil/samplefmt.h>
#include <optional>
#include <span>
#include <string>
#include <windows.h>

const std::string NUT_PIPE_NAME = "\\\\.\\pipe\\mupennut";
const std::string FFMPEG_OPTIONS = "-y -i {} {} \"{}\"";

struct PipeIO
{
    HANDLE pipe;
    HANDLE event;
};

static int avio_write_cb(void *opaque, const uint8_t *buf, int size)
{
    auto *io = static_cast<PipeIO *>(opaque);
    OVERLAPPED ov{};
    ov.hEvent = io->event;
    ResetEvent(ov.hEvent);

    DWORD written = 0;
    if (!WriteFile(io->pipe, buf, size, nullptr, &ov))
    {
        if (GetLastError() != ERROR_IO_PENDING)
        {
            g_view_logger->error("[WinFFmpegEncoder] WriteFile failed: {}", GetLastError());
            return AVERROR(EIO);
        }
    }
    if (!GetOverlappedResult(io->pipe, &ov, &written, TRUE))
    {
        g_view_logger->error("[WinFFmpegEncoder] GetOverlappedResult failed: {}", GetLastError());
        return AVERROR(EIO);
    }
    return static_cast<int>(written);
}

static int64_t avio_seek_cb(void *, int64_t, int)
{
    return AVERROR(ENOSYS);
}

std::optional<std::string> WinFFmpegEncoder::start(Params params)
{
    m_params = params;
    m_video_pts = 0;
    m_audio_pts = 0;
    m_video_frame = 0;
    m_audio_frame = 0.0;
    m_in_sample = 0;
    m_dropped_frames = 0;
    m_last_write_was_video = false;

    m_pipe = CreateNamedPipe(NUT_PIPE_NAME.c_str(), PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_WAIT, 1,
        1 << 20, // 1 MB write buffer
        0, 0, nullptr);

    if (m_pipe == INVALID_HANDLE_VALUE)
    {
        return "Failed to create NUT pipe.";
    }

    m_pipe_write_event = CreateEvent(nullptr, TRUE, FALSE, nullptr);

    const auto path_str = m_params.path.string();
    const auto options =
        std::vformat(FFMPEG_OPTIONS, std::make_format_args(NUT_PIPE_NAME, g_config.ffmpeg_options, path_str));

    g_view_logger->info("[WinFFmpegEncoder] Starting encode with commandline:");
    g_view_logger->info("[WinFFmpegEncoder] {}", options);

    DeleteFile(params.path.string().c_str());

    memset(&m_si, 0, sizeof(m_si));
    memset(&m_pi, 0, sizeof(m_pi));

    const auto ffmpeg_path = g_config.ffmpeg_path.string();
    if (!CreateProcess(ffmpeg_path.c_str(), const_cast<char *>(options.data()), nullptr, nullptr, FALSE, 0, nullptr,
            nullptr, &m_si, &m_pi))
    {
        g_view_logger->error("[WinFFmpegEncoder] CreateProcess failed ({}).", GetLastError());
        CloseHandle(m_pipe);
        CloseHandle(m_pipe_write_event);
        return std::format("Failed to start ffmpeg process! Does ffmpeg exist on disk at '{}'?", ffmpeg_path);
    }

    {
        OVERLAPPED ov_connect{};
        ov_connect.hEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
        ConnectNamedPipe(m_pipe, &ov_connect);

        HANDLE wait_handles[] = {ov_connect.hEvent, m_pi.hProcess};
        DWORD wait = WaitForMultipleObjects(2, wait_handles, FALSE, 10'000);

        CloseHandle(ov_connect.hEvent);

        if (wait != WAIT_OBJECT_0)
        {
            g_view_logger->error("[WinFFmpegEncoder] Timed out waiting for FFmpeg to open the pipe.");
            TerminateProcess(m_pi.hProcess, 1);
            CloseHandle(m_pi.hProcess);
            CloseHandle(m_pi.hThread);
            CloseHandle(m_pipe);
            CloseHandle(m_pipe_write_event);
            return "FFmpeg did not open the input pipe in time.";
        }
    }

    int ret = avformat_alloc_output_context2(&m_fmt_ctx, nullptr, "nut", nullptr);
    if (ret < 0 || !m_fmt_ctx)
    {
        return "Failed to allocate NUT output context.";
    }

    m_video_stream = avformat_new_stream(m_fmt_ctx, nullptr);
    m_video_stream->id = 0;
    m_video_stream->time_base = {1, static_cast<int>(m_params.fps)};
    m_video_stream->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    m_video_stream->codecpar->codec_id = AV_CODEC_ID_RAWVIDEO;
    m_video_stream->codecpar->width = static_cast<int>(m_params.width);
    m_video_stream->codecpar->height = static_cast<int>(m_params.height);
    m_video_stream->codecpar->format = AV_PIX_FMT_BGRA;
    m_video_stream->codecpar->bits_per_coded_sample = 32;
    m_video_stream->codecpar->codec_tag = avcodec_pix_fmt_to_codec_tag(AV_PIX_FMT_BGRA);

    m_audio_stream = avformat_new_stream(m_fmt_ctx, nullptr);
    m_audio_stream->id = 1;
    m_audio_stream->time_base = {1, static_cast<int>(audio_output_rate)};
    m_audio_stream->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    m_audio_stream->codecpar->codec_id = AV_CODEC_ID_PCM_S16LE;
    m_audio_stream->codecpar->sample_rate = static_cast<int>(audio_output_rate);
    m_audio_stream->codecpar->format = AV_SAMPLE_FMT_S16;
    m_audio_stream->codecpar->bits_per_coded_sample = 16;
    AVChannelLayout stereo_layout = AV_CHANNEL_LAYOUT_STEREO;
    av_channel_layout_copy(&m_audio_stream->codecpar->ch_layout, &stereo_layout);

    static PipeIO pipe_io{};
    pipe_io.pipe = m_pipe;
    pipe_io.event = m_pipe_write_event;

    constexpr int avio_buf_size = 64 * 1024;
    uint8_t *avio_buf = static_cast<uint8_t *>(av_malloc(avio_buf_size));
    m_avio_ctx =
        avio_alloc_context(avio_buf, avio_buf_size, 1 /*write*/, &pipe_io, nullptr, avio_write_cb, avio_seek_cb);
    m_avio_ctx->seekable = 0;
    m_fmt_ctx->pb = m_avio_ctx;
    m_fmt_ctx->flags |= AVFMT_FLAG_NOBUFFER;

    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "strict", "experimental", 0);
    ret = avformat_write_header(m_fmt_ctx, &opts);
    av_dict_free(&opts);

    if (ret < 0)
    {
        char errbuf[128];
        av_strerror(ret, errbuf, sizeof(errbuf));
        g_view_logger->error("[WinFFmpegEncoder] avformat_write_header failed: {}", errbuf);
        avformat_free_context(m_fmt_ctx);
        m_fmt_ctx = nullptr;
        CloseHandle(m_pipe);
        CloseHandle(m_pipe_write_event);
        return std::format("Failed to write NUT header: {}", std::string(errbuf, errbuf + strlen(errbuf)));
    }

    g_view_logger->info("[WinFFmpegEncoder] NUT stream started ({}x{} @ {} fps, {} Hz audio)", m_params.width,
        m_params.height, m_params.fps, audio_output_rate);

    return std::nullopt;
}

bool WinFFmpegEncoder::stop()
{
    if (m_fmt_ctx)
    {
        av_write_trailer(m_fmt_ctx);
        avio_flush(m_avio_ctx);
    }

    DisconnectNamedPipe(m_pipe);
    CloseHandle(m_pipe);
    CloseHandle(m_pipe_write_event);
    m_pipe = nullptr;
    m_pipe_write_event = nullptr;

    WaitForSingleObject(m_pi.hProcess, INFINITE);
    CloseHandle(m_pi.hProcess);
    CloseHandle(m_pi.hThread);

    if (m_avio_ctx)
    {
        av_free(m_avio_ctx->buffer);
        avio_context_free(&m_avio_ctx);
        m_avio_ctx = nullptr;
    }
    if (m_fmt_ctx)
    {
        avformat_free_context(m_fmt_ctx);
        m_fmt_ctx = nullptr;
    }

    if (m_dropped_frames > 0)
    {
        DialogService::show_dialog(std::format("{} frames were dropped during capture due to low memory.\n"
                                               "The capture might contain empty frames.",
                                       m_dropped_frames),
            "FFmpeg");
    }

    return true;
}

bool WinFFmpegEncoder::write_av_packet(int stream_index, uint8_t *data, int size, int64_t pts, int64_t duration)
{
    AVPacket *pkt = av_packet_alloc();
    pkt->data = data;
    pkt->size = size;
    pkt->stream_index = stream_index;
    pkt->pts = pts;
    pkt->dts = pts;
    pkt->duration = duration;

    int ret = av_write_frame(m_fmt_ctx, pkt);

    // Prevent av_packet_free from freeing externally-owned data
    pkt->data = nullptr;
    pkt->size = 0;
    av_packet_free(&pkt);

    if (ret < 0)
    {
        char errbuf[128];
        av_strerror(ret, errbuf, sizeof(errbuf));
        g_view_logger->error("[WinFFmpegEncoder] av_write_frame failed: {}", errbuf);
        return false;
    }
    return true;
}

bool WinFFmpegEncoder::append_video(uint8_t *image)
{
    const auto sync = g_config.synchronization_mode;
    const auto frame_bytes = static_cast<int>(m_params.width * m_params.height * 4);
    const AVRational fps_tb = {1, static_cast<int>(m_params.fps)};
    const int64_t frame_dur = av_rescale_q(1, fps_tb, m_video_stream->time_base);

    if (sync == Config::Sync::Video || sync == Config::Sync::None)
    {
        const int64_t pts = av_rescale_q(m_video_pts++, fps_tb, m_video_stream->time_base);
        if (!write_av_packet(m_video_stream->index, image, frame_bytes, pts, frame_dur)) return false;
        m_video_frame++;
    }
    else // Audio sync
    {
        const double drift = m_audio_frame - static_cast<double>(m_video_frame);
        constexpr double drift_threshold = 3.0;

        // Video is ahead of audio, drop frame
        if (drift < -drift_threshold)
        {
            return true;
        }

        const int64_t pts = av_rescale_q(m_video_pts++, fps_tb, m_video_stream->time_base);
        if (!write_av_packet(m_video_stream->index, image, frame_bytes, pts, frame_dur)) return false;
        m_video_frame++;

        // Audio is ahead of video, duplicate frame
        if (drift > drift_threshold)
        {
            const int64_t pts2 = av_rescale_q(m_video_pts++, fps_tb, m_video_stream->time_base);
            if (!write_av_packet(m_video_stream->index, image, frame_bytes, pts2, frame_dur)) return false;
            m_video_frame++;
        }
    }

    m_last_write_was_video = true;
    return true;
}

bool WinFFmpegEncoder::append_audio(uint8_t *audio, size_t length, uint8_t, uint32_t source_rate)
{
    if (length < 4) return true;

    if (source_rate != audio_output_rate || m_resampler.active())
    {
        const std::span input(reinterpret_cast<const short *>(audio), length / sizeof(short));
        if (!m_resampler.process(input, source_rate, audio_output_rate, false)) return false;

        auto output = m_resampler.output();
        if (output.empty()) return true;
        audio = reinterpret_cast<uint8_t *>(output.data());
        length = output.size_bytes();
    }

    const AVRational arate_tb = {1, static_cast<int>(audio_output_rate)};

    m_in_sample += length / 4;
    m_audio_frame = static_cast<double>(m_in_sample) * m_params.fps / audio_output_rate;

    const auto nb_samples = static_cast<int64_t>(length / 4);
    const int64_t pts = av_rescale_q(m_audio_pts, arate_tb, m_audio_stream->time_base);
    const int64_t dur = av_rescale_q(nb_samples, arate_tb, m_audio_stream->time_base);
    if (!write_av_packet(m_audio_stream->index, audio, static_cast<int>(length), pts, dur)) return false;
    m_audio_pts += nb_samples;

    m_last_write_was_video = false;
    return true;
}

std::string WinFFmpegEncoder::get_desired_extension() const
{
    return ".mp4";
}
