// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cliprepair/media.hpp>
#include <cliprepair/detection.hpp>

#include "processing.hpp"
#include "source_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <ranges>
#include <stdexcept>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/mastering_display_metadata.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace cliprepair {
namespace {

std::string value(const char* name)
{
    return name && std::string_view(name) != "unknown" && std::string_view(name) != "unspecified" ? name : "";
}

std::optional<Rational> aspect(AVRational value)
{
    if (value.num > 0 && value.den > 0)
        return Rational{value.num, value.den};
    return {};
}

bool hdr_transfer(AVColorTransferCharacteristic transfer)
{
    return transfer == AVCOL_TRC_SMPTE2084 || transfer == AVCOL_TRC_ARIB_STD_B67;
}

MediaVideoProperties pixel_format(AVPixelFormat format)
{
    MediaVideoProperties result;
    result.pixel_format = value(av_get_pix_fmt_name(format));
    const auto* descriptor = av_pix_fmt_desc_get(format);
    if (!descriptor || descriptor->flags & (AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_PAL))
        return result;
    int depth = 0;
    for (int i = 0; i < descriptor->nb_components; ++i) {
        depth = std::max(depth, descriptor->comp[i].depth);
        result.component_depths.push_back(descriptor->comp[i].depth);
    }
    if (depth > 0)
        result.depth = depth;
    if (descriptor->flags & AV_PIX_FMT_FLAG_RGB)
        result.chroma_sampling = "RGB";
    else if (descriptor->nb_components < 3)
        result.chroma_sampling = "4:0:0";
    else if (descriptor->log2_chroma_w == 0 && descriptor->log2_chroma_h == 0)
        result.chroma_sampling = "4:4:4";
    else if (descriptor->log2_chroma_w == 1 && descriptor->log2_chroma_h == 0)
        result.chroma_sampling = "4:2:2";
    else if (descriptor->log2_chroma_w == 1 && descriptor->log2_chroma_h == 1)
        result.chroma_sampling = "4:2:0";
    else if (descriptor->log2_chroma_w == 2 && descriptor->log2_chroma_h == 0)
        result.chroma_sampling = "4:1:1";
    else if (descriptor->log2_chroma_w == 2 && descriptor->log2_chroma_h == 2)
        result.chroma_sampling = "4:1:0";
    else if (descriptor->log2_chroma_w == 0 && descriptor->log2_chroma_h == 1)
        result.chroma_sampling = "4:4:0";
    return result;
}

MediaVideoProperties declared_properties(const AVStream& stream)
{
    const auto& codec = *stream.codecpar;
    auto result = pixel_format(static_cast<AVPixelFormat>(codec.format));
    result.primaries = value(av_color_primaries_name(codec.color_primaries));
    result.transfer = value(av_color_transfer_name(codec.color_trc));
    result.matrix = value(av_color_space_name(codec.color_space));
    result.color_range = value(av_color_range_name(codec.color_range));
    result.chroma_location = value(av_chroma_location_name(codec.chroma_location));
    const auto stream_sar = aspect(stream.sample_aspect_ratio);
    const auto codec_sar = aspect(codec.sample_aspect_ratio);
    result.conflicting_sample_aspect = stream_sar && codec_sar &&
        av_cmp_q(stream.sample_aspect_ratio, codec.sample_aspect_ratio) != 0;
    const auto sar = result.conflicting_sample_aspect ? Rational{} :
        stream_sar.value_or(codec_sar.value_or(Rational{}));
    result.sample_aspect = aspect({sar.numerator, sar.denominator});
    if (result.sample_aspect && codec.width > 0 && codec.height > 0) {
        AVRational dar{};
        av_reduce(&dar.num, &dar.den, std::int64_t(codec.width) * sar.numerator,
                  std::int64_t(codec.height) * sar.denominator, INT_MAX);
        result.display_aspect = aspect(dar);
    }
    result.scan = codec.field_order == AV_FIELD_UNKNOWN ? ScanType::unknown :
        codec.field_order == AV_FIELD_PROGRESSIVE ? ScanType::progressive : ScanType::interlaced;
    const auto has = [&](AVPacketSideDataType type) {
        return av_packet_side_data_get(codec.coded_side_data, codec.nb_coded_side_data, type) != nullptr;
    };
    if (const auto* data = av_packet_side_data_get(codec.coded_side_data, codec.nb_coded_side_data,
                                                   AV_PKT_DATA_MASTERING_DISPLAY_METADATA)) {
        result.mastering_display = true;
        if (data->size >= sizeof(AVMasteringDisplayMetadata)) {
            AVMasteringDisplayMetadata metadata;
            std::memcpy(&metadata, data->data, sizeof(metadata));
            if (metadata.has_luminance && metadata.min_luminance.den > 0 && metadata.max_luminance.den > 0) {
                result.mastering_min_nits = av_q2d(metadata.min_luminance);
                result.mastering_max_nits = av_q2d(metadata.max_luminance);
            }
        }
    }
    if (const auto* data = av_packet_side_data_get(codec.coded_side_data, codec.nb_coded_side_data,
                                                   AV_PKT_DATA_CONTENT_LIGHT_LEVEL)) {
        result.content_light = true;
        if (data->size >= sizeof(AVContentLightMetadata)) {
            AVContentLightMetadata metadata;
            std::memcpy(&metadata, data->data, sizeof(metadata));
            if (metadata.MaxCLL)
                result.max_content_light = metadata.MaxCLL;
            if (metadata.MaxFALL)
                result.max_average_light = metadata.MaxFALL;
        }
    }
    result.dynamic_hdr = has(AV_PKT_DATA_DYNAMIC_HDR10_PLUS);
    result.dolby_vision = has(AV_PKT_DATA_DOVI_CONF);
    result.hdr = hdr_transfer(codec.color_trc) || result.mastering_display || result.content_light ||
        result.dynamic_hdr || result.dolby_vision;
    return result;
}

int matrix_coefficients(AVColorSpace matrix)
{
    switch (matrix) {
    case AVCOL_SPC_BT709: return SWS_CS_ITU709;
    case AVCOL_SPC_FCC: return SWS_CS_FCC;
    case AVCOL_SPC_BT470BG: return SWS_CS_ITU601;
    case AVCOL_SPC_SMPTE170M: return SWS_CS_SMPTE170M;
    case AVCOL_SPC_SMPTE240M: return SWS_CS_SMPTE240M;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL: return SWS_CS_BT2020;
    default: return SWS_CS_DEFAULT;
    }
}

PreviewFrame convert(const AVFrame& frame, std::uint64_t index, std::optional<double> time)
{
    if (frame.width <= 0 || frame.height <= 0)
        throw std::runtime_error("Preview frame has no supported size.");
    double display_width = frame.width;
    if (const auto sar = aspect(frame.sample_aspect_ratio))
        display_width *= double(sar->numerator) / sar->denominator;
    const double scale = std::min({1., 560. / display_width, 360. / frame.height});
    const int width = std::max(1, int(std::round(display_width * scale)));
    const int height = std::max(1, int(std::round(frame.height * scale)));
    const int stride = (width * 3 + 31) & ~31;
    const auto format = static_cast<AVPixelFormat>(frame.format);
    const std::unique_ptr<SwsContext, decltype(&sws_freeContext)> converter(
        sws_getContext(frame.width, frame.height, format, width, height, AV_PIX_FMT_RGB24,
                       SWS_BILINEAR, nullptr, nullptr, nullptr), sws_freeContext);
    if (!converter)
        throw std::runtime_error("Cannot convert this pixel format for preview.");
    const auto* coefficients = sws_getCoefficients(matrix_coefficients(frame.colorspace));
    const auto name = value(av_get_pix_fmt_name(format));
    const auto* descriptor = av_pix_fmt_desc_get(format);
    const int full_range = frame.color_range == AVCOL_RANGE_JPEG ||
        (frame.color_range == AVCOL_RANGE_UNSPECIFIED &&
         (name.starts_with("yuvj") || (descriptor && descriptor->flags & AV_PIX_FMT_FLAG_RGB)));
    if (sws_setColorspaceDetails(converter.get(), coefficients, full_range, coefficients, 1, 0,
                                 1 << 16, 1 << 16) < 0)
        throw std::runtime_error("Cannot configure the preview color conversion.");
    const bool hdr = hdr_transfer(frame.color_trc) ||
        av_frame_get_side_data(&frame, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA) ||
        av_frame_get_side_data(&frame, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL) ||
        av_frame_get_side_data(&frame, AV_FRAME_DATA_DYNAMIC_HDR_PLUS) ||
        av_frame_get_side_data(&frame, AV_FRAME_DATA_DOVI_METADATA);
    PreviewFrame result{index, time, width, height, stride, hdr,
                        std::vector<std::uint8_t>(std::size_t(stride) * height + 64)};
    std::uint8_t* buffers[4]{result.rgb.data()};
    int strides[4]{stride};
    if (sws_scale(converter.get(), frame.data, frame.linesize, 0, frame.height, buffers, strides) != height)
        throw std::runtime_error("Cannot render the complete preview frame.");
    return result;
}

}

MediaVideoProperties describe_pixel_format(std::string_view name)
{
    return pixel_format(av_get_pix_fmt(std::string(name).c_str()));
}

MediaInfo probe_video(const std::filesystem::path& input)
{
    SourceFile file(input);
    DecodeHooks hooks;
    hooks.io = file.io();
    hooks.size = file.size();
    hooks.probe_only = true;
    MediaInfo result;
    hooks.stream = [&](const AVFormatContext& format, const VideoSource& video) {
        result.declared = declared_properties(*format.streams[video.stream_index]);
        result.chapters_or_programs = format.nb_chapters || format.nb_programs;
        for (unsigned i = 0; i < format.nb_streams; ++i) {
            const auto& stream = *format.streams[i];
            const auto& codec = *stream.codecpar;
            if (codec.codec_type == AVMEDIA_TYPE_AUDIO) {
                char layout[128]{};
                if (codec.ch_layout.order != AV_CHANNEL_ORDER_UNSPEC)
                    av_channel_layout_describe(&codec.ch_layout, layout, sizeof(layout));
                std::optional<double> start;
                if (stream.start_time != AV_NOPTS_VALUE && stream.time_base.num > 0 && stream.time_base.den > 0)
                    start = double(stream.start_time) * av_q2d(stream.time_base);
                result.audio.push_back({stream.index, avcodec_get_name(codec.codec_id), layout,
                                        codec.sample_rate, codec.ch_layout.nb_channels, start});
            } else if (stream.index != video.stream_index) {
                result.ancillary_streams = true;
            }
        }
    };
    result.video = decode_video({}, {}, {}, hooks).source;
    file.verify_stable();
    return result;
}

struct VideoPreview::State {
    State(const std::filesystem::path& path, std::string_view sha, std::vector<std::int64_t> timestamps)
        : file(path), seek_pts(std::move(timestamps))
    {
        if (sha.empty() || file.digest() != sha)
            throw std::runtime_error("The preview source does not match the saved analysis or prepared target.");
        if (std::ranges::adjacent_find(seek_pts, std::greater_equal<>{}) != seek_pts.end())
            seek_pts.clear();
    }

    SourceFile file;
    std::vector<std::int64_t> seek_pts;
    bool can_extend_index = true;
    std::deque<PreviewPair> cache;
};

VideoPreview::VideoPreview(const std::filesystem::path& path, std::string_view sha,
                           std::vector<std::int64_t> timestamps)
    : state(std::make_unique<State>(path, sha, std::move(timestamps)))
{
}

VideoPreview::~VideoPreview() = default;

PreviewPair VideoPreview::read(std::uint64_t index, unsigned threads, const std::function<bool()>& cancelled)
{
    if (cancelled && cancelled())
        throw std::runtime_error("Preview cancelled.");
    state->file.verify_stable();
    for (const auto& pair : state->cache)
        if (pair.current.index == index)
            return pair;

    auto frames = read_range(index ? index - 1 : 0, index, threads, cancelled);
    PreviewPair pair{{}, std::move(frames.back())};
    if (index)
        pair.previous = std::move(frames.front());
    state->cache.push_front(pair);
    if (state->cache.size() > 8)
        state->cache.pop_back();
    return pair;
}

std::vector<PreviewFrame> VideoPreview::read_range(std::uint64_t first, std::uint64_t last, unsigned threads,
                                                   const std::function<bool()>& cancelled)
{
    constexpr std::size_t maximum_preview_range = 64;
    if (last < first || last - first >= maximum_preview_range)
        throw std::invalid_argument("Preview range must contain between 1 and 64 frames.");
    const auto count = std::size_t(last - first + 1);
    const auto check_cancel = [&] {
        if (cancelled && cancelled())
            throw std::runtime_error("Preview cancelled.");
    };
    check_cancel();
    state->file.verify_stable();

    const auto decode = [&](bool seek) {
        if (avio_seek(state->file.io(), 0, SEEK_SET) < 0)
            throw std::runtime_error("Cannot rewind the preview source.");
        DecodeHooks hooks;
        hooks.io = state->file.io();
        hooks.size = state->file.size();
        hooks.threads = scan_decoder_threads(thread_budget(threads));
        hooks.measure_pixels = false;
        hooks.collect_frames = false;
        if (seek)
            hooks.seek_pts = state->seek_pts[first];
        hooks.packet = [&](const AVPacket&) { check_cancel(); };
        std::vector<PreviewFrame> frames;
        frames.reserve(count);
        std::optional<std::uint64_t> matched;
        hooks.frame = [&](const AVFrame& frame, const FrameMeasurements& measurements) {
            check_cancel();
            auto slot = measurements.index;
            const auto pts = measurements.best_effort_timestamp
                ? measurements.best_effort_timestamp : measurements.pts;
            if (seek) {
                if (!pts || measurements.timestamps_disagree || measurements.decode_warning)
                    throw VideoSeekError{};
                if (!matched) {
                    const auto found = std::ranges::lower_bound(state->seek_pts, *pts);
                    if (found == state->seek_pts.end() || *found != *pts)
                        throw VideoSeekError{};
                    matched = found - state->seek_pts.begin();
                    if (*matched > first)
                        throw VideoSeekError{};
                } else {
                    ++*matched;
                }
                slot = *matched;
                if (slot >= state->seek_pts.size() || state->seek_pts[slot] != *pts)
                    throw VideoSeekError{};
            } else if (state->can_extend_index && slot == state->seek_pts.size() && slot < maximum_frames) {
                if (!pts || measurements.timestamps_disagree || measurements.decode_warning ||
                    (!state->seek_pts.empty() && state->seek_pts.back() >= *pts))
                    state->can_extend_index = false;
                else
                    state->seek_pts.push_back(*pts);
            }
            if (slot >= first && slot <= last)
                frames.push_back(convert(frame, slot, measurements.position_seconds));
        };
        hooks.stop = [&] { return frames.size() == count; };
        decode_video({}, {}, {}, hooks);
        if (frames.size() != count) {
            if (seek)
                throw VideoSeekError{};
            throw std::runtime_error("The requested presentation frames could not be decoded.");
        }
        check_cancel();
        state->file.verify_stable();
        return frames;
    };

    if (first && last < state->seek_pts.size()) {
        try {
            return decode(true);
        } catch (const VideoSeekError&) {
            // Preroll or timestamp mapping is uncertain. Count from frame zero.
        }
    }
    return decode(false);
}

}
