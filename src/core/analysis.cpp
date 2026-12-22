// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cliprepair/analysis.hpp>

#include "decode.hpp"
#include "frame_measurements.hpp"
#include "processing.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixdesc.h>
}

namespace cliprepair {
namespace {

struct FormatDeleter {
    void operator()(AVFormatContext* context) const { avformat_close_input(&context); }
};

struct DecoderDeleter {
    void operator()(AVCodecContext* context) const { avcodec_free_context(&context); }
};

struct PacketDeleter {
    void operator()(AVPacket* packet) const { av_packet_free(&packet); }
};

void check(int status, const char* operation)
{
    if (status < 0) {
        char error[AV_ERROR_MAX_STRING_SIZE];
        av_strerror(status, error, sizeof(error));
        throw std::runtime_error(std::string(operation) + ": " + error);
    }
}

std::optional<Rational> rate(AVRational value)
{
    if (value.num > 0 && value.den > 0) {
        return Rational{value.num, value.den};
    }
    return std::nullopt;
}

std::optional<std::int64_t> timestamp(std::int64_t ticks)
{
    return ticks == AV_NOPTS_VALUE ? std::nullopt : std::optional{ticks};
}

double seconds(long double ticks, Rational basis)
{
    return static_cast<double>(ticks * basis.numerator / basis.denominator);
}

void set_image_format(VideoSource& source, int width, int height, int format)
{
    source.width = width;
    source.height = height;
    const auto* name = av_get_pix_fmt_name(static_cast<AVPixelFormat>(format));
    source.pixel_format = name ? name : "unknown";
}

class Timeline {
public:
    void measure(const AVFrame& frame, FrameMeasurements& measurements, AnalysisResult& result)
    {
        const auto basis = result.source.time_base;
        measurements.pts = timestamp(frame.pts);
        measurements.best_effort_timestamp = timestamp(frame.best_effort_timestamp);
        if (frame.duration > 0) {
            measurements.duration_ticks = frame.duration;
            measurements.duration_seconds = seconds(frame.duration, basis);
        }
        measurements.timestamps_disagree = measurements.pts && measurements.best_effort_timestamp
            && measurements.pts != measurements.best_effort_timestamp;

        const auto current = measurements.best_effort_timestamp
            ? measurements.best_effort_timestamp : measurements.pts;
        if (current) {
            measurements.position_seconds = seconds(*current, basis);
        } else {
            ++result.missing_timestamps;
        }
        if (current && previous) {
            const auto delta = static_cast<long double>(*current) - *previous;
            measurements.delta_seconds = seconds(delta, basis);
            measurements.non_increasing_timestamp = delta <= 0;
            if (delta > 0 && !measurements.timestamps_disagree && !previous_disagreement) {
                minimum_delta = intervals == 0 ? delta : std::min(delta, minimum_delta);
                maximum_delta = intervals == 0 ? delta : std::max(delta, maximum_delta);
                ++intervals;
            }
        }
        if (measurements.timestamps_disagree || measurements.non_increasing_timestamp) {
            ++result.conflicting_timestamps;
        }
        if (measurements.index == 0) {
            first = current;
        }
        previous = current;
        previous_disagreement = measurements.timestamps_disagree;
    }

    void finish(AnalysisResult& result) const
    {
        if (first && previous && result.missing_timestamps == 0 && result.conflicting_timestamps == 0) {
            if (const auto last_duration = result.frames.back().duration_ticks) {
                result.decoded_duration_seconds = seconds(
                    static_cast<long double>(*previous) - *first + *last_duration, result.source.time_base);
            }
        }
        if (intervals < 2) {
            return;
        }
        if (maximum_delta - minimum_delta > 1) {
            result.timing = FrameTiming::vfr_hint;
            return;
        }
        if (result.missing_timestamps || result.conflicting_timestamps) {
            result.timing = FrameTiming::inconclusive;
            return;
        }
        const auto matches_quantization = [&](const std::optional<Rational>& fps) {
            if (!fps) {
                return false;
            }
            const auto basis = result.source.time_base;
            const auto period = static_cast<long double>(fps->denominator) * basis.denominator
                / (static_cast<long double>(fps->numerator) * basis.numerator);
            return minimum_delta == std::floor(period) && maximum_delta == std::ceil(period);
        };
        result.timing = minimum_delta == maximum_delta || matches_quantization(result.source.nominal_frame_rate)
            || matches_quantization(result.source.average_frame_rate) ? FrameTiming::cfr_hint : FrameTiming::inconclusive;
    }

    std::optional<double> elapsed(const VideoSource& source) const
    {
        const auto origin = source.start_pts ? source.start_pts : first;
        if (previous && origin) {
            return seconds(static_cast<long double>(*previous) - *origin, source.time_base);
        }
        return std::nullopt;
    }

private:
    std::optional<std::int64_t> first;
    std::optional<std::int64_t> previous;
    bool previous_disagreement = false;
    std::uint64_t intervals = 0;
    long double minimum_delta = 0;
    long double maximum_delta = 0;
};

} // namespace

AnalysisResult decode_video(const std::filesystem::path& input, AnalysisOptions options,
                            const AnalysisProgress& progress, const DecodeHooks& hooks)
{
    const auto started = std::chrono::steady_clock::now();
    if (options.analysis_width < 1) {
        throw std::invalid_argument("Analysis width must be a positive integer.");
    }
    if (!hooks.io && !std::filesystem::is_regular_file(input)) {
        throw std::runtime_error("Input must be an existing local video file.");
    }

    AVFormatContext* input_context = nullptr;
    AVDictionary* format_options = nullptr;
    const auto url = hooks.io ? std::string{} : "file:" + std::filesystem::absolute(input).string();
    if (hooks.io) {
        input_context = avformat_alloc_context();
        if (!input_context)
            throw std::bad_alloc();
        input_context->pb = hooks.io;
        input_context->flags |= AVFMT_FLAG_CUSTOM_IO;
        input_context->max_streams = 64;
        input_context->io_open = [](AVFormatContext*, AVIOContext**, const char*, int, AVDictionary**) {
            return AVERROR(EPERM);
        };
    }
    int status = av_dict_set(&format_options, "protocol_whitelist", "file", 0);
    if (status >= 0) {
        status = avformat_open_input(&input_context, hooks.io ? nullptr : url.c_str(), nullptr, &format_options);
    }
    av_dict_free(&format_options);
    const std::unique_ptr<AVFormatContext, FormatDeleter> format(input_context);
    check(status, "Cannot open video");
    check(avformat_find_stream_info(format.get(), nullptr), "Cannot read stream information");

    const AVCodec* codec = nullptr;
    const int stream_index = av_find_best_stream(format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    check(stream_index, "No decodable video stream found");
    const auto& stream = *format->streams[stream_index];
    const auto basis = rate(stream.time_base);
    if (!basis) {
        throw std::runtime_error("The video stream has no valid time base.");
    }

    AnalysisResult result;
    result.options = options;
    auto& source = result.source;
    source.container = format->iformat->name;
    source.codec = avcodec_get_name(stream.codecpar->codec_id);
    source.stream_index = stream_index;
    source.file_size = hooks.io ? hooks.size : std::filesystem::file_size(input);
    source.time_base = *basis;
    source.nominal_frame_rate = rate(stream.r_frame_rate);
    source.average_frame_rate = rate(stream.avg_frame_rate);
    source.start_pts = timestamp(stream.start_time);
    set_image_format(source, stream.codecpar->width, stream.codecpar->height, stream.codecpar->format);
    if (stream.duration > 0) {
        source.duration_seconds = seconds(stream.duration, *basis);
    } else if (format->nb_streams == 1 && format->duration > 0) {
        source.duration_seconds = seconds(format->duration, {1, AV_TIME_BASE});
    }
    if (stream.nb_frames > 0) {
        source.reported_frames = stream.nb_frames;
    }

    if (hooks.stream)
        hooks.stream(*format, source);
    if (hooks.probe_only)
        return result;

    const std::unique_ptr<AVCodecContext, DecoderDeleter> decoder(avcodec_alloc_context3(codec));
    const std::unique_ptr<AVPacket, PacketDeleter> packet(av_packet_alloc());
    const FramePtr frame(av_frame_alloc());
    if (!decoder || !packet || !frame)
        throw std::bad_alloc();
    check(avcodec_parameters_to_context(decoder.get(), stream.codecpar), "Cannot initialize video decoder");
    decoder->thread_count = hooks.threads;
    if (hooks.io)
        decoder->max_pixels = 8192LL * 8192;
    decoder->pkt_timebase = stream.time_base;
    check(avcodec_open2(decoder.get(), codec, nullptr), "Cannot open video decoder");
    if (hooks.seek_pts && av_seek_frame(format.get(), stream_index, *hooks.seek_pts, AVSEEK_FLAG_BACKWARD) < 0)
        throw VideoSeekError{};

    Timeline timeline;
    ImageMeasurements images(options.analysis_width);
    std::uint64_t frame_index = 0;
    bool stopped = false;
    const auto receive_frames = [&] {
        int received;
        while ((received = avcodec_receive_frame(decoder.get(), frame.get())) >= 0) {
            FrameMeasurements measurements;
            measurements.index = frame_index++;
            measurements.decode_warning = (frame->flags & AV_FRAME_FLAG_CORRUPT) || frame->decode_error_flags;
            if (measurements.index == 0) {
                set_image_format(source, frame->width, frame->height, frame->format);
            }
            timeline.measure(*frame, measurements, result);
            if (hooks.measure_pixels)
                images.measure(*frame, measurements, hooks.p1_luma);
            if (hooks.frame)
                hooks.frame(*frame, measurements);
            result.identical_pairs += measurements.pixel_identical.value_or(false);
            if (hooks.collect_frames)
                result.frames.push_back(measurements);
            av_frame_unref(frame.get());
            if (progress) {
                progress(source, frame_index, timeline.elapsed(source));
            }
            if (hooks.stop && hooks.stop()) {
                stopped = true;
                return AVERROR_EOF;
            }
        }
        if (received != AVERROR(EAGAIN) && received != AVERROR_EOF) {
            check(received, "Cannot decode video frame");
        }
        return received;
    };

    while ((status = av_read_frame(format.get(), packet.get())) >= 0) {
        if (hooks.packet)
            hooks.packet(*packet);
        if (packet->stream_index == stream_index) {
            check(avcodec_send_packet(decoder.get(), packet.get()), "Cannot submit video packet");
            receive_frames();
            if (stopped)
                return result;
        }
        av_packet_unref(packet.get());
    }
    if (status != AVERROR_EOF) {
        check(status, "Cannot read video packet");
    }
    check(avcodec_send_packet(decoder.get(), nullptr), "Cannot flush video decoder");
    if (receive_frames() != AVERROR_EOF) {
        throw std::runtime_error("Video decoder did not finish draining.");
    }
    if (hooks.collect_frames)
        timeline.finish(result);
    result.elapsed_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return result;
}

AnalysisResult analyse_video(const std::filesystem::path& input, AnalysisOptions options,
                            const AnalysisProgress& progress)
{
    DecodeHooks hooks;
    hooks.threads = scan_decoder_threads(thread_budget(options.threads));
    return decode_video(input, options, progress, hooks);
}

} // namespace cliprepair
