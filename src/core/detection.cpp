// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "decode.hpp"
#include "frame_measurements.hpp"
#include "pipeline.hpp"
#include "planner.hpp"
#include "processing.hpp"
#include "repair_internal.hpp"
#include "source_file.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <ranges>
#include <stdexcept>
#include <tuple>

extern "C" {
#include <libavutil/pixdesc.h>
}

namespace cliprepair {
namespace {

void name(std::span<char> buffer, const char* text)
{
    std::snprintf(buffer.data(), buffer.size(), "%s", text ? text : "unknown");
}

cr_ratio ratio(std::optional<Rational> r)
{
    return r ? cr_ratio{r->numerator, r->denominator} : cr_ratio{};
}

template<class Video>
void describe_color(cr_source_v1& source, const Video& video, AVPixelFormat pixel_format,
                    AVColorSpace space, AVColorPrimaries primaries, AVColorRange range,
                    AVColorTransferCharacteristic transfer, AVChromaLocation chroma)
{
    source.width = video.width;
    source.height = video.height;
    name(source.pixel_format, av_get_pix_fmt_name(pixel_format));
    if (const auto* descriptor = av_pix_fmt_desc_get(pixel_format)) {
        source.depth = descriptor->comp[0].depth;
        source.chroma_x_shift = descriptor->log2_chroma_w;
        source.chroma_y_shift = descriptor->log2_chroma_h;
    }
    source.hdr |= transfer == AVCOL_TRC_SMPTE2084 || transfer == AVCOL_TRC_ARIB_STD_B67;
    name(source.color_range, av_color_range_name(range));
    name(source.color_space, av_color_space_name(space));
    name(source.color_primaries, av_color_primaries_name(primaries));
    name(source.color_transfer, av_color_transfer_name(transfer));
    name(source.chroma_location, av_chroma_location_name(chroma));
}

struct AudioScan {
    AudioStream info;
    AVRational time_base;
    int sample_rate;
    int bytes_per_sample_frame;
    int64_t first_pts = AV_NOPTS_VALUE;
    std::uint64_t samples = 0;

    static bool pcm(AVCodecID codec)
    {
        switch (codec) {
        case AV_CODEC_ID_PCM_S16LE:
        case AV_CODEC_ID_PCM_S24LE:
        case AV_CODEC_ID_PCM_S32LE:
        case AV_CODEC_ID_PCM_F32LE:
        case AV_CODEC_ID_PCM_F64LE:
            return true;
        default:
            return false;
        }
    }

    explicit AudioScan(const AVStream& stream) :
        info{stream.index, avcodec_get_name(stream.codecpar->codec_id), unsigned(stream.disposition)}, time_base(stream.time_base),
        sample_rate(stream.codecpar->sample_rate), bytes_per_sample_frame(stream.codecpar->block_align)
    {
        const auto& codec = *stream.codecpar;
        const int channels = codec.ch_layout.nb_channels;
        const int depth = av_get_exact_bits_per_sample(codec.codec_id);
        if (!bytes_per_sample_frame && channels > 0 && channels <= 64 && depth > 0 && depth <= 64)
            bytes_per_sample_frame = channels * (depth / 8);
        info.copy_compatible = pcm(codec.codec_id) && sample_rate > 0 && bytes_per_sample_frame > 0 &&
            time_base.num > 0 && time_base.den > 0 && !codec.initial_padding && !codec.trailing_padding &&
            !codec.seek_preroll && codec.nb_coded_side_data == 0;
    }

    void packet(const AVPacket& packet)
    {
        if (!info.copy_compatible)
            return;
        if (packet.pts == AV_NOPTS_VALUE || packet.pts != packet.dts || packet.pts < 0 ||
            packet.duration <= 0 || packet.size <= 0 || packet.size % bytes_per_sample_frame ||
            packet.side_data_elems || packet.flags & AV_PKT_FLAG_CORRUPT) {
            info.copy_compatible = false;
            return;
        }
        if (first_pts == AV_NOPTS_VALUE)
            first_pts = packet.pts;
        const auto packet_samples = packet.size / bytes_per_sample_frame;
        using Wide = __int128_t;
        const Wide scale = Wide{time_base.num} * sample_rate;
        const Wide start_error = (Wide{packet.pts} - first_pts) * scale - Wide{samples} * time_base.den;
        const Wide duration_error = Wide{packet.duration} * scale - Wide{packet_samples} * time_base.den;
        // Check the actual PCM sample count against the packet grid with one source tick of rounding.
        if (start_error < -scale || start_error > scale || duration_error < -scale || duration_error > scale ||
            samples > std::uint64_t(std::numeric_limits<std::int64_t>::max()) - packet_samples ||
            packet.pts > std::numeric_limits<int64_t>::max() - packet.duration) {
            info.copy_compatible = false;
            return;
        }
        samples += packet_samples;
        info.start_ms = av_rescale_q(first_pts, time_base, {1, 1000});
        info.end_ms = av_rescale_q(packet.pts + packet.duration, time_base, {1, 1000});
        if (info.start_ms < 0 || info.end_ms < info.start_ms)
            info.copy_compatible = false;
    }
};

bool has_hdr(const AVFrame& frame)
{
    return av_frame_get_side_data(&frame, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA) ||
        av_frame_get_side_data(&frame, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL) ||
        av_frame_get_side_data(&frame, AV_FRAME_DATA_DYNAMIC_HDR_PLUS) ||
        av_frame_get_side_data(&frame, AV_FRAME_DATA_DOVI_METADATA);
}

}

DetectionResult analyze_video(const std::filesystem::path& input, DetectionOptions options,
                              const AnalysisProgress& progress)
{
    return analyze_video(input, std::move(options), progress, {});
}

DetectionResult analyze_video(const std::filesystem::path& input, DetectionOptions options,
                              const AnalysisProgress& progress, const ProcessingProgress& phases)
{
    if (!options.raster_width || options.raster_width > 8192 || options.threads > 64)
        throw std::invalid_argument("Raster width must be 1–8192 and the thread limit must be 0–64.");
    if (std::ranges::find(supported_problem_groups, options.group) == supported_problem_groups.end())
        throw std::invalid_argument("The supported problem group is duplicate-frames.");
    DetectionResult result;
    result.settings = std::move(options);
    result.thread_budget = thread_budget(result.settings.threads);
    result.decoder_threads = scan_decoder_threads(result.thread_budget);
    Pipeline pipeline(result);
    SourceFile file(input);
    {
        Phase phase(phases, "Analysis / source SHA-256");
        result.sha256 = file.digest();
        phase.finish();
    }

    DecodeHooks hooks;
    hooks.io = file.io();
    hooks.size = file.size();
    hooks.threads = result.decoder_threads;
    hooks.p1_luma = false;
    std::vector<AudioScan> audio;
    const auto restrict = [&](std::string reason) {
        if (std::ranges::find(result.command_restrictions, reason) == result.command_restrictions.end())
            result.command_restrictions.push_back(std::move(reason));
    };
    hooks.stream = [&](const AVFormatContext& format, const VideoSource& video) {
        auto& source = result.source;
        const auto& stream = *format.streams[video.stream_index];
        const auto& codec = *stream.codecpar;
        source.time_base = ratio(video.time_base);
        source.nominal_rate = ratio(video.nominal_frame_rate);
        source.average_rate = ratio(video.average_frame_rate);
        source.stream_index = video.stream_index;
        source.stream_id = stream.id;
        source.disposition = stream.disposition;
        name(source.container, video.container.c_str());
        name(source.codec, video.codec.c_str());
        describe_color(source, codec, static_cast<AVPixelFormat>(codec.format), codec.color_space,
                       codec.color_primaries, codec.color_range, codec.color_trc, codec.chroma_location);
        if (format.nb_chapters || format.nb_programs)
            restrict("Chapter or program preservation needs additional review.");
        if (stream.disposition & (AV_DISPOSITION_ATTACHED_PIC | AV_DISPOSITION_NON_DIEGETIC))
            restrict("Unsupported video stream disposition.");
        if (codec.nb_coded_side_data)
            restrict("Video stream side data requires additional preservation checks.");
        for (unsigned i = 0; i < format.nb_streams; ++i) {
            const auto& other = *format.streams[i];
            if (other.index == video.stream_index)
                continue;
            if (other.codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
                audio.emplace_back(other);
            else
                restrict("An additional video, subtitle, attachment or data stream requires preservation.");
        }
    };
    hooks.packet = [&](const AVPacket& packet) {
        for (auto& scan : audio)
            if (scan.info.index == packet.stream_index)
                scan.packet(packet);
    };

    LumaRaster converter(result.settings.raster_width);
    LumaRaster signature_converter(320);
    FramePtr prior, current, signature_raster;
    FramePtr previous_native(pipeline.needs_raster() ? av_frame_alloc() : nullptr);
    if (pipeline.needs_raster() && !previous_native)
        throw std::bad_alloc();
    using Layout = std::tuple<int, int, int, AVColorSpace, AVColorPrimaries, AVColorRange,
                              AVColorTransferCharacteristic, AVChromaLocation, int, int>;
    std::optional<Layout> last_layout;
    hooks.frame = [&](const AVFrame& frame, const FrameMeasurements& p1) {
        if (p1.index >= maximum_frames)
            throw std::runtime_error("Decoded frame count exceeds the P2 analysis limit.");
        bool same_layout = false;
        const Layout layout{frame.width, frame.height, frame.format, frame.colorspace, frame.color_primaries,
                            frame.color_range, frame.color_trc, frame.chroma_location,
                            frame.sample_aspect_ratio.num, frame.sample_aspect_ratio.den};
        if (last_layout) {
            same_layout = *last_layout == layout;
            if (!same_layout)
                restrict("Decoded video format, aspect ratio or color properties change within the clip.");
        } else {
            result.source.sample_aspect_ratio = {frame.sample_aspect_ratio.num, frame.sample_aspect_ratio.den};
            describe_color(result.source, frame, static_cast<AVPixelFormat>(frame.format),
                           frame.colorspace, frame.color_primaries, frame.color_range, frame.color_trc,
                           frame.chroma_location);
        }
        const auto pts = p1.best_effort_timestamp ? p1.best_effort_timestamp : p1.pts;
        cr_frame_v1 record{p1.index, pts.value_or(0), p1.duration_ticks.value_or(0), 0, 0};
        if (pts) record.flags |= CR_HAS_PTS;
        if (p1.duration_ticks) record.flags |= CR_HAS_DURATION;
        if (p1.pixel_identical.value_or(false)) record.flags |= CR_EXACT_PAIR;
        if (p1.decode_warning) record.flags |= CR_DECODE_WARNING;
        if (last_layout && !same_layout) record.flags |= CR_LAYOUT_CHANGE;
        if (frame.flags & AV_FRAME_FLAG_INTERLACED) record.flags |= CR_INTERLACED;
        if (p1.timestamps_disagree || p1.non_increasing_timestamp) record.flags |= CR_TIMESTAMP_CONFLICT;
        result.frames.push_back(record);
        result.source.hdr |= has_hdr(frame);
        if (frame.crop_top || frame.crop_bottom || frame.crop_left || frame.crop_right)
            restrict("Decoded crop metadata requires additional review.");

        std::array<cr_raster_v1, 2> views{};
        std::size_t view_count = 0;
        if ((pipeline.needs_raster() || result.settings.signatures) && frame.width > 0 && frame.height > 0 &&
            static_cast<std::int64_t>(frame.height) * std::min<int>(result.settings.raster_width, frame.width)
                <= static_cast<std::int64_t>(8192) * frame.width &&
            converter.convert(frame, !same_layout, current)) {
            const auto view = [](const AVFrame& image, std::uint64_t index) -> cr_raster_v1 {
                return {index, image.data[0], static_cast<uint32_t>(image.width),
                        static_cast<uint32_t>(image.height), static_cast<uint32_t>(image.linesize[0]), 0};
            };
            if (prior && same_layout)
                views[view_count++] = view(*prior, p1.index - 1);
            views[view_count++] = view(*current, p1.index);
            if (result.settings.signatures) {
                const AVFrame* structure = current.get();
                if (std::min<int>(result.settings.raster_width, frame.width) != std::min(320, frame.width)) {
                    if (static_cast<std::int64_t>(frame.height) * std::min(320, frame.width) >
                        8192LL * frame.width || !signature_converter.convert(frame, !same_layout, signature_raster))
                        throw std::runtime_error("Cannot generate a complete structural signature set.");
                    structure = signature_raster.get();
                }
                result.signatures.push_back(repair_detail::structural_signature(*structure));
            }
            std::swap(prior, current);
        } else {
            if (result.settings.signatures)
                throw std::runtime_error("Cannot generate a complete structural signature set.");
            prior.reset();
        }
        pipeline.frame(std::span(views).first(view_count));
        // Equal reduced luma alone cannot distinguish quantization from hidden color or detail.
        if (!(record.flags & CR_EXACT_PAIR) && pipeline.unchanged_raster()) {
            const bool within_unit = previous_native && within_native_quantization(frame, *previous_native);
            result.frames.back().flags |= within_unit ? CR_NATIVE_UNIT_VARIATION : CR_COLOR_MOTION;
        }
        if (previous_native) {
            av_frame_unref(previous_native.get());
            if (av_frame_ref(previous_native.get(), &frame) < 0)
                throw std::bad_alloc();
        }
        last_layout = layout;
    };

    {
        Phase phase(phases, "Analysis / source decode and measurements");
        const auto update = [&](const VideoSource& source, std::uint64_t count, std::optional<double> elapsed) {
            phase.decoded(source, count, elapsed);
            if (progress)
                progress(source, count, elapsed);
        };
        result.decoded = decode_video({}, {}, phases || progress ? AnalysisProgress(update) : AnalysisProgress{}, hooks);
        phase.finish();
    }
    file.verify_stable();
    if (result.frames.empty())
        throw std::runtime_error("Source contains no decoded frames.");
    Phase planning(phases, "Analysis / cadence and planning");
    pipeline.finish();
    file.verify_stable();
    if (result.source.hdr)
        restrict("HDR metadata preservation requires additional review.");
    for (auto& scan : audio) {
        scan.info.copy_compatible &= scan.samples > 0;
        result.audio.push_back(std::move(scan.info));
    }
    validate_detection(result);
    result.plan = make_repair_plan(result);
    planning.finish();
    return result;
}

}
