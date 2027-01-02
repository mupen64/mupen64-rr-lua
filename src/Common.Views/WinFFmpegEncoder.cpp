/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/App.hpp>
#include <Common.Views/WinFFmpegEncoder.hpp>
#include <Common.Views/Config.hpp>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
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
#include <system_error>
#include <vector>
#include <windows.h>

const std::string NUT_PIPE_NAME = "\\\\.\\pipe\\mupennut";
// The executable, the input, the user's options, options which override them, and the output.
constexpr auto FFMPEG_COMMAND = "\"{}\" -nostdin -y -i \"{}\" {} {} \"{}\"";

// The oldest supported FFmpeg release is 6.0, which has this libavutil version. The libavutil version is checked
// instead of FFmpeg's own, because builds from git don't report a release number.
constexpr int MIN_LIBAVUTIL_MAJOR = 58;

// How long FFmpeg can do next to nothing while we're waiting for it before it's considered hung.
constexpr DWORD STALL_TIMEOUT_MS = 30'000;
// Same, but once writing to it has already failed.
constexpr DWORD FAILED_STALL_TIMEOUT_MS = 5'000;

struct FFmpegActivity
{
    uint64_t cpu_time; // In 100 ns units.
    uint64_t io_bytes;
    uint64_t output_size;
    std::filesystem::file_time_type output_time;
};

static bool is_wine()
{
    return GetProcAddress(GetModuleHandle("ntdll.dll"), "wine_get_version") != nullptr;
}

static FFmpegActivity get_ffmpeg_activity(HANDLE process, const std::filesystem::path &output)
{
    FFmpegActivity activity{};

    // NOTE: Wine reports the calling process's CPU time for other processes, which would make a hung FFmpeg look busy.
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!is_wine() && GetProcessTimes(process, &created, &exited, &kernel, &user))
    {
        const auto to_u64 = [](const FILETIME &time) {
            return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        };
        activity.cpu_time = to_u64(kernel) + to_u64(user);
    }

    IO_COUNTERS io{};
    if (GetProcessIoCounters(process, &io))
    {
        activity.io_bytes = io.ReadTransferCount + io.WriteTransferCount;
    }

    std::error_code ec;
    const auto size = std::filesystem::file_size(output, ec);
    if (!ec) activity.output_size = size;
    const auto time = std::filesystem::last_write_time(output, ec);
    if (!ec) activity.output_time = time;

    return activity;
}

/**
 * \brief Waits for a handle to be signaled for as long as FFmpeg keeps working. A slow encode can take arbitrarily
 * long, so this only gives up once, during a whole timeout period, FFmpeg has used less than half a second of CPU time,
 * transferred less than 1 MB of data and not touched the output file.
 * \return Whether the handle was signaled.
 */
static bool wait_unless_stalled(HANDLE handle, HANDLE process, const std::filesystem::path &output, DWORD timeout_ms)
{
    auto last = get_ffmpeg_activity(process, output);
    while (true)
    {
        const DWORD result = WaitForSingleObject(handle, timeout_ms);
        if (result != WAIT_TIMEOUT) return result == WAIT_OBJECT_0;

        const auto now = get_ffmpeg_activity(process, output);
        if (now.cpu_time - last.cpu_time < 5'000'000 && now.io_bytes - last.io_bytes < (1 << 20) &&
            now.output_size == last.output_size && now.output_time == last.output_time)
        {
            return false;
        }
        last = now;
    }
}

static std::string av_error_to_string(int error)
{
    char errbuf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(error, errbuf, sizeof(errbuf));
    return errbuf;
}

static int avio_write_cb(void *opaque, const uint8_t *buf, int size)
{
    const auto *io = static_cast<const FFmpegPipe *>(opaque);
    OVERLAPPED ov{};
    ov.hEvent = io->event;

    DWORD written = 0;
    if (!WriteFile(io->pipe, buf, size, nullptr, &ov))
    {
        if (GetLastError() != ERROR_IO_PENDING)
        {
            g_view_logger->error("[WinFFmpegEncoder] WriteFile failed: {}", GetLastError());
            return AVERROR(EIO);
        }

        if (!wait_unless_stalled(ov.hEvent, io->process, io->output, STALL_TIMEOUT_MS))
        {
            g_view_logger->error("[WinFFmpegEncoder] FFmpeg stopped reading its input.");
            // The buffer and OVERLAPPED have to stay alive until the cancellation has completed.
            CancelIoEx(io->pipe, &ov);
            GetOverlappedResult(io->pipe, &ov, &written, TRUE);
            return AVERROR(ETIMEDOUT);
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

struct CommandResult
{
    DWORD exit_code;
    std::string output;
};

/**
 * \brief Runs a short-lived command without a window, collecting its stdout and stderr in a file, which unlike a pipe
 * can't fill up and block the process.
 * \return The result, or nothing if the command couldn't be run or didn't finish in time.
 */
static std::optional<CommandResult> run_command(
    const std::string &executable, std::string command_line, const std::filesystem::path &log_path)
{
    SECURITY_ATTRIBUTES inheritable{.nLength = sizeof(SECURITY_ATTRIBUTES), .bInheritHandle = TRUE};
    const HANDLE log = CreateFile(log_path.string().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inheritable,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log == INVALID_HANDLE_VALUE) return std::nullopt;

    STARTUPINFO si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = log;
    si.hStdError = log;
    PROCESS_INFORMATION pi{};

    const bool started = CreateProcess(
        executable.c_str(), command_line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(log);
    if (!started) return std::nullopt;

    const bool exited = WaitForSingleObject(pi.hProcess, STALL_TIMEOUT_MS) == WAIT_OBJECT_0;
    CommandResult result{};
    if (exited)
    {
        GetExitCodeProcess(pi.hProcess, &result.exit_code);
    }
    else
    {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, FAILED_STALL_TIMEOUT_MS);
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (!exited) return std::nullopt;

    std::ifstream file(log_path, std::ios::binary);
    result.output.assign(std::istreambuf_iterator<char>(file), {});
    return result;
}

std::optional<std::string> WinFFmpegEncoder::add_streams(AVFormatContext *ctx)
{
    m_video_stream = avformat_new_stream(ctx, nullptr);
    m_audio_stream = avformat_new_stream(ctx, nullptr);
    if (!m_video_stream || !m_audio_stream)
    {
        return "Failed to create NUT streams.";
    }

    m_video_stream->id = 0;
    m_video_stream->time_base = {1, static_cast<int>(m_params.fps)};
    m_video_stream->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    m_video_stream->codecpar->codec_id = AV_CODEC_ID_RAWVIDEO;
    m_video_stream->codecpar->width = static_cast<int>(m_params.width);
    m_video_stream->codecpar->height = static_cast<int>(m_params.height);
    m_video_stream->codecpar->format = AV_PIX_FMT_BGRA;
    m_video_stream->codecpar->bits_per_coded_sample = 32;
    m_video_stream->codecpar->codec_tag = avcodec_pix_fmt_to_codec_tag(AV_PIX_FMT_BGRA);

    m_audio_stream->id = 1;
    m_audio_stream->time_base = {1, static_cast<int>(audio_output_rate)};
    m_audio_stream->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    m_audio_stream->codecpar->codec_id = AV_CODEC_ID_PCM_S16LE;
    m_audio_stream->codecpar->sample_rate = static_cast<int>(audio_output_rate);
    m_audio_stream->codecpar->format = AV_SAMPLE_FMT_S16;
    m_audio_stream->codecpar->bits_per_coded_sample = 16;
    AVChannelLayout stereo_layout = AV_CHANNEL_LAYOUT_STEREO;
    av_channel_layout_copy(&m_audio_stream->codecpar->ch_layout, &stereo_layout);

    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "strict", "experimental", 0);
    const int ret = avformat_write_header(ctx, &opts);
    av_dict_free(&opts);

    if (ret < 0)
    {
        return std::format("Failed to write NUT header: {}", av_error_to_string(ret));
    }
    return std::nullopt;
}

std::optional<std::string> WinFFmpegEncoder::write_probe_input(const std::filesystem::path &path)
{
    constexpr int frames = 4;
    const auto utf8_path = path.u8string();

    if (avformat_alloc_output_context2(&m_fmt_ctx, nullptr, "nut", nullptr) < 0 || !m_fmt_ctx)
    {
        return "Failed to allocate NUT output context.";
    }

    auto error = [&]() -> std::optional<std::string> {
        if (avio_open(&m_fmt_ctx->pb, reinterpret_cast<const char *>(utf8_path.c_str()), AVIO_FLAG_WRITE) < 0)
        {
            return "Failed to create a temporary file for testing FFmpeg.";
        }
        if (auto result = add_streams(m_fmt_ctx)) return result;

        const std::vector<uint8_t> image(static_cast<size_t>(m_params.width) * m_params.height * 4);
        const std::vector<int16_t> pcm(static_cast<size_t>(audio_output_rate / m_params.fps) * 2);
        const auto samples = static_cast<int64_t>(pcm.size() / 2);
        const AVRational fps_tb = {1, static_cast<int>(m_params.fps)};
        const AVRational arate_tb = {1, static_cast<int>(audio_output_rate)};
        for (int i = 0; i < frames; ++i)
        {
            if (!write_av_packet(m_video_stream->index, image.data(), static_cast<int>(image.size()),
                    av_rescale_q(i, fps_tb, m_video_stream->time_base),
                    av_rescale_q(1, fps_tb, m_video_stream->time_base)) ||
                !write_av_packet(m_audio_stream->index, reinterpret_cast<const uint8_t *>(pcm.data()),
                    static_cast<int>(pcm.size() * sizeof(int16_t)),
                    av_rescale_q(i * samples, arate_tb, m_audio_stream->time_base),
                    av_rescale_q(samples, arate_tb, m_audio_stream->time_base)))
            {
                return "Failed to write a temporary file for testing FFmpeg.";
            }
        }
        if (av_write_trailer(m_fmt_ctx) < 0) return "Failed to write a temporary file for testing FFmpeg.";
        return std::nullopt;
    }();

    avio_closep(&m_fmt_ctx->pb);
    avformat_free_context(m_fmt_ctx);
    m_fmt_ctx = nullptr;
    return error;
}

/**
 * \brief Checks that the configured FFmpeg is recent enough and can encode a few frames with the configured options.
 * This catches problems which would otherwise only show up once frames are being captured, such as a missing encoder.
 */
std::optional<std::string> WinFFmpegEncoder::check_ffmpeg()
{
    const auto ffmpeg_path = g_config.ffmpeg_path.string();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(g_config.ffmpeg_path, ec))
    {
        return std::format("FFmpeg wasn't found at '{}'.\nSet its path in the capture settings.", ffmpeg_path);
    }

    const auto dir =
        std::filesystem::temp_directory_path(ec) / std::format("mupen-ffmpeg-check-{}", GetCurrentProcessId());
    std::filesystem::create_directories(dir, ec);
    const auto log_path = dir / "log.txt";

    auto error = [&]() -> std::optional<std::string> {
        const auto version = run_command(ffmpeg_path, std::format("\"{}\" -version", ffmpeg_path), log_path);
        int libavutil_major = 0;
        if (version && version->exit_code == 0 && version->output.starts_with("ffmpeg version"))
        {
            const auto line = version->output.find("\nlibavutil");
            if (line != std::string::npos)
            {
                (void)std::sscanf(version->output.c_str() + line, " libavutil %d", &libavutil_major);
            }
        }
        if (libavutil_major == 0)
        {
            return std::format(
                "Couldn't get the FFmpeg version of '{}'.\nIs it a working copy of FFmpeg?", ffmpeg_path);
        }
        if (libavutil_major < MIN_LIBAVUTIL_MAJOR)
        {
            const auto first_line = version->output.substr(0, version->output.find_first_of("\r\n"));
            return std::format("FFmpeg 6.0 or newer is required, but '{}' is older:\n\n{}", ffmpeg_path, first_line);
        }

        const auto input_path = dir / "input.nut";
        if (auto result = write_probe_input(input_path)) return result;

        const auto output_path = dir / ("output" + get_desired_extension());
        // The duration limit keeps additional inputs in the user's options from making the test run forever.
        const auto command = std::format(FFMPEG_COMMAND, ffmpeg_path, input_path.string(), g_config.ffmpeg_options,
            "-v error -t 1", output_path.string());
        const auto encode = run_command(ffmpeg_path, command, log_path);
        if (!encode)
        {
            return "FFmpeg didn't finish a test encode in time. Check the FFmpeg arguments in the capture settings.";
        }
        if (encode->exit_code != 0)
        {
            constexpr size_t max_length = 1000;
            const auto &output = encode->output;
            g_view_logger->error("[WinFFmpegEncoder] Test encode failed:\n{}", output);
            return std::format("FFmpeg can't encode with the current arguments:\n\n{}",
                output.size() > max_length ? output.substr(output.size() - max_length) : output);
        }
        return std::nullopt;
    }();

    std::filesystem::remove_all(dir, ec);
    return error;
}

std::optional<std::string> WinFFmpegEncoder::open_muxer()
{
    if (avformat_alloc_output_context2(&m_fmt_ctx, nullptr, "nut", nullptr) < 0 || !m_fmt_ctx)
    {
        return "Failed to allocate NUT output context.";
    }

    constexpr int avio_buf_size = 64 * 1024;
    uint8_t *avio_buf = static_cast<uint8_t *>(av_malloc(avio_buf_size));
    m_avio_ctx = avio_alloc_context(avio_buf, avio_buf_size, 1 /*write*/, &m_io, nullptr, avio_write_cb, avio_seek_cb);
    if (!m_avio_ctx)
    {
        av_free(avio_buf);
        return "Failed to allocate NUT output context.";
    }
    m_avio_ctx->seekable = 0;
    m_fmt_ctx->pb = m_avio_ctx;
    m_fmt_ctx->flags |= AVFMT_FLAG_NOBUFFER;

    return add_streams(m_fmt_ctx);
}

void WinFFmpegEncoder::free_muxer()
{
    if (m_fmt_ctx)
    {
        avformat_free_context(m_fmt_ctx);
        m_fmt_ctx = nullptr;
    }
    if (m_avio_ctx)
    {
        av_free(m_avio_ctx->buffer);
        avio_context_free(&m_avio_ctx);
    }
}

void WinFFmpegEncoder::close_pipe()
{
    // NOTE: The pipe isn't flushed or disconnected here. FlushFileBuffers blocks forever if FFmpeg has stopped reading,
    // and DisconnectNamedPipe discards unread data. After just closing it, FFmpeg can still read what's left.
    if (m_io.pipe) CloseHandle(m_io.pipe);
    if (m_io.event) CloseHandle(m_io.event);
    m_io.pipe = nullptr;
    m_io.event = nullptr;
}

/**
 * \brief Waits for FFmpeg to exit, killing it if it hangs.
 * \return Whether FFmpeg exited successfully.
 */
bool WinFFmpegEncoder::wait_for_ffmpeg(DWORD stall_timeout_ms)
{
    if (!m_io.process) return false;

    DWORD exit_code = 1;
    if (wait_unless_stalled(m_io.process, m_io.process, m_io.output, stall_timeout_ms))
    {
        GetExitCodeProcess(m_io.process, &exit_code);
    }
    else
    {
        g_view_logger->error("[WinFFmpegEncoder] FFmpeg didn't exit, killing it.");
        TerminateProcess(m_io.process, 1);
        WaitForSingleObject(m_io.process, FAILED_STALL_TIMEOUT_MS);
    }

    CloseHandle(m_io.process);
    m_io.process = nullptr;

    if (exit_code != 0) g_view_logger->error("[WinFFmpegEncoder] FFmpeg failed with exit code {}.", exit_code);
    return exit_code == 0;
}

std::optional<std::string> WinFFmpegEncoder::start(Params params)
{
    m_params = params;
    m_video_pts = 0;
    m_audio_pts = 0;
    m_io.output = params.path;

    if (auto error = check_ffmpeg()) return error;

    m_io.pipe = CreateNamedPipe(NUT_PIPE_NAME.c_str(), PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_WAIT, 1,
        1 << 20, // 1 MB write buffer
        0, 0, nullptr);

    if (m_io.pipe == INVALID_HANDLE_VALUE)
    {
        m_io.pipe = nullptr;
        return "Failed to create NUT pipe.";
    }

    m_io.event = CreateEvent(nullptr, TRUE, FALSE, nullptr);

    // This has to be called before FFmpeg is started. If it connects first, the event is never signaled.
    OVERLAPPED ov_connect{};
    ov_connect.hEvent = m_io.event;
    if (ConnectNamedPipe(m_io.pipe, &ov_connect) || GetLastError() != ERROR_IO_PENDING)
    {
        close_pipe();
        return "Failed to listen on the NUT pipe.";
    }

    const auto ffmpeg_path = g_config.ffmpeg_path.string();
    const auto path_str = m_params.path.string();
    auto command = std::format(FFMPEG_COMMAND, ffmpeg_path, NUT_PIPE_NAME, g_config.ffmpeg_options, "", path_str);

    g_view_logger->info("[WinFFmpegEncoder] Starting encode with commandline:");
    g_view_logger->info("[WinFFmpegEncoder] {}", command);

    DeleteFile(path_str.c_str());

    STARTUPINFO si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    bool connected = false;
    if (CreateProcess(ffmpeg_path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    {
        CloseHandle(pi.hThread);
        m_io.process = pi.hProcess;

        const HANDLE wait_handles[] = {m_io.event, m_io.process};
        connected = WaitForMultipleObjects(2, wait_handles, FALSE, 10'000) == WAIT_OBJECT_0;
    }
    else
    {
        g_view_logger->error("[WinFFmpegEncoder] CreateProcess failed ({}).", GetLastError());
    }

    std::optional<std::string> error;
    if (!m_io.process)
    {
        error = std::format("Failed to start ffmpeg process! Does ffmpeg exist on disk at '{}'?", ffmpeg_path);
    }
    else if (!connected)
    {
        error = "FFmpeg did not open the input pipe.";
    }

    if (!connected)
    {
        // The OVERLAPPED has to stay alive until the cancellation has completed.
        DWORD unused = 0;
        CancelIoEx(m_io.pipe, &ov_connect);
        GetOverlappedResult(m_io.pipe, &ov_connect, &unused, TRUE);
    }
    else
    {
        error = open_muxer();
    }

    if (error)
    {
        g_view_logger->error("[WinFFmpegEncoder] {}", *error);
        if (m_io.process) TerminateProcess(m_io.process, 1);
        free_muxer();
        close_pipe();
        wait_for_ffmpeg(FAILED_STALL_TIMEOUT_MS);
        return error;
    }

    g_view_logger->info("[WinFFmpegEncoder] NUT stream started ({}x{} @ {} fps, {} Hz audio)", m_params.width,
        m_params.height, m_params.fps, audio_output_rate);

    return std::nullopt;
}

bool WinFFmpegEncoder::stop()
{
    if (!m_fmt_ctx) return false;

    // These fail immediately if writing to the pipe has failed before, as the error is sticky.
    const int ret = av_write_trailer(m_fmt_ctx);
    avio_flush(m_avio_ctx);
    const bool written = ret >= 0 && m_avio_ctx->error >= 0;

    free_muxer();
    close_pipe();

    const bool exited_ok = wait_for_ffmpeg(written ? STALL_TIMEOUT_MS : FAILED_STALL_TIMEOUT_MS);
    return written && exited_ok;
}

bool WinFFmpegEncoder::write_av_packet(int stream_index, const uint8_t *data, int size, int64_t pts, int64_t duration)
{
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) return false;

    pkt->data = const_cast<uint8_t *>(data);
    pkt->size = size;
    pkt->stream_index = stream_index;
    pkt->pts = pts;
    pkt->dts = pts;
    pkt->duration = duration;

    const int ret = av_interleaved_write_frame(m_fmt_ctx, pkt);
    av_packet_free(&pkt);

    if (ret < 0)
    {
        g_view_logger->error("[WinFFmpegEncoder] av_interleaved_write_frame failed: {}", av_error_to_string(ret));
        return false;
    }
    return true;
}

bool WinFFmpegEncoder::append_video(uint8_t *image)
{
    const auto frame_bytes = static_cast<int>(m_params.width * m_params.height * 4);
    const AVRational fps_tb = {1, static_cast<int>(m_params.fps)};
    const int64_t frame_dur = av_rescale_q(1, fps_tb, m_video_stream->time_base);

    const int64_t pts = av_rescale_q(m_video_pts, fps_tb, m_video_stream->time_base);
    if (!write_av_packet(m_video_stream->index, image, frame_bytes, pts, frame_dur)) return false;
    ++m_video_pts;
    return true;
}

bool WinFFmpegEncoder::append_audio(std::span<const int16_t> pcm, uint32_t source_rate)
{
    if (source_rate != audio_output_rate || m_resampler.active())
    {
        if (!m_resampler.process(pcm, source_rate, audio_output_rate)) return false;
        pcm = m_resampler.output();
    }
    if (pcm.empty()) return true;

    const AVRational arate_tb = {1, static_cast<int>(audio_output_rate)};
    const auto nb_samples = static_cast<int64_t>(pcm.size() / 2);
    const int64_t pts = av_rescale_q(m_audio_pts, arate_tb, m_audio_stream->time_base);
    const int64_t dur = av_rescale_q(nb_samples, arate_tb, m_audio_stream->time_base);
    if (!write_av_packet(m_audio_stream->index, reinterpret_cast<const uint8_t *>(pcm.data()),
            static_cast<int>(pcm.size_bytes()), pts, dur))
        return false;
    m_audio_pts += nb_samples;
    return true;
}

std::string WinFFmpegEncoder::get_desired_extension() const
{
    return ".mp4";
}
