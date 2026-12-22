// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "repair_internal.hpp"
#include "frame_measurements.hpp"
#include "pipeline.hpp"
#include "processing.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <tuple>

extern "C" {
#include <libavutil/intreadwrite.h>
#include <libavutil/pixdesc.h>
}

namespace cliprepair::repair_detail {
namespace {

using Wide = __int128_t;
constexpr std::int64_t tick_limit = std::int64_t{1} << 50;

struct Time { Wide ticks; Rational basis; };

Wide absolute(Wide value) { return value < 0 ? -value : value; }

bool close(Time a, Time b)
{
    const Wide x = Wide{a.basis.numerator} * b.basis.denominator;
    const Wide y = Wide{b.basis.numerator} * a.basis.denominator;
    return absolute(a.ticks * x - b.ticks * y) <= x + y;
}

bool valid_rational(Rational r) { return r.numerator > 0 && r.denominator > 0; }

Rational rational(AVRational r) { return {r.num, r.den}; }

std::string value(const char* name) { return name ? name : "unknown"; }

std::map<std::string, std::string> tags(const AVDictionary* dictionary)
{
    std::map<std::string, std::string> result;
    const AVDictionaryEntry* entry = nullptr;
    while ((entry = av_dict_iterate(dictionary, entry))) {
        std::string key = entry->key;
        for (auto& ch : key)
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (key == "duration" || key == "encoder" || key == "major_brand" || key == "minor_version" ||
            key == "compatible_brands" || key == "vendor_id" || key == "handler_name" ||
            (key == "language" && std::string_view(entry->value) == "und"))
            continue;
        require(key != "rotate" && !result.contains(key), "Unsupported or ambiguous stream metadata.");
        result.emplace(std::move(key), entry->value);
    }
    return result;
}

void video_properties(Media& result, const AVFrame& frame)
{
    result.video.width = frame.width;
    result.video.height = frame.height;
    result.video.pixel_format = value(av_get_pix_fmt_name(static_cast<AVPixelFormat>(frame.format)));
    result.color_range = value(av_color_range_name(frame.color_range));
    result.color_space = value(av_color_space_name(frame.colorspace));
    result.primaries = value(av_color_primaries_name(frame.color_primaries));
    result.transfer = value(av_color_transfer_name(frame.color_trc));
    result.chroma_location = value(av_chroma_location_name(frame.chroma_location));
    result.aspect = rational(frame.sample_aspect_ratio);
}

bool supported_frame(const AVFrame& frame)
{
    const auto* format = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(frame.format));
    return format && !(format->flags & (AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_FLOAT |
            AV_PIX_FMT_FLAG_BAYER | AV_PIX_FMT_FLAG_PAL)) &&
        !(frame.flags & AV_FRAME_FLAG_INTERLACED) && !frame.crop_top && !frame.crop_bottom &&
        !frame.crop_left && !frame.crop_right && frame.color_trc != AVCOL_TRC_SMPTE2084 &&
        frame.color_trc != AVCOL_TRC_ARIB_STD_B67 &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA) &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL) &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_DYNAMIC_HDR_PLUS) &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_DOVI_METADATA) &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_DISPLAYMATRIX) &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_A53_CC) &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_ICC_PROFILE) &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_SPHERICAL) &&
        !av_frame_get_side_data(&frame, AV_FRAME_DATA_STEREO3D);
}

Stream audio_stream(const AVStream& stream)
{
    const auto& c = *stream.codecpar;
    const auto codec = c.codec_id;
    require(codec == AV_CODEC_ID_AAC || codec == AV_CODEC_ID_PCM_S16LE ||
            codec == AV_CODEC_ID_PCM_S24LE || codec == AV_CODEC_ID_PCM_S32LE ||
            codec == AV_CODEC_ID_PCM_F32LE || codec == AV_CODEC_ID_PCM_F64LE, "Unsupported audio codec.");
    require(c.sample_rate > 0 && c.ch_layout.nb_channels > 0 && c.ch_layout.nb_channels <= 64 &&
            c.nb_coded_side_data == 0 && !c.seek_preroll && c.extradata_size >= 0 &&
            c.extradata_size <= 1024 * 1024, "Unsupported audio stream configuration.");
    char layout[256]{};
    const int size = av_channel_layout_describe(&c.ch_layout, layout, sizeof(layout));
    require(size >= 0 && size < int(sizeof(layout)), "Unsupported channel layout.");
    Stream info;
    info.index = stream.index;
    info.disposition = stream.disposition;
    info.time_base = rational(stream.time_base);
    require(valid_rational(info.time_base), "Audio stream has no valid time base.");
    info.codec = avcodec_get_name(codec);
    info.sample_rate = c.sample_rate;
    info.channels = c.ch_layout.nb_channels;
    info.layout = layout;
    info.initial_padding = c.initial_padding;
    info.trailing_padding = c.trailing_padding;
    info.codec_configuration = digest({c.extradata, size_t(c.extradata_size)});
    info.metadata = tags(stream.metadata);
    return info;
}

AudioPacket audio_packet(const AVPacket& p)
{
    require(p.size > 0 && p.data && p.duration > 0 && absolute(p.duration) < tick_limit &&
            absolute(p.pts) < tick_limit && absolute(p.dts) < tick_limit && p.pts == p.dts &&
            !(p.flags & AV_PKT_FLAG_CORRUPT), "Invalid or unsupported audio packet timing.");
    AudioPacket packet{digest({p.data, size_t(p.size)}), p.pts, p.dts, p.duration, 0, 0, 0, unsigned(p.flags & (AV_PKT_FLAG_DISCARD | AV_PKT_FLAG_DISPOSABLE))};
    if (p.side_data_elems) {
        const auto& side = p.side_data[0];
        require(p.side_data_elems == 1 && side.type == AV_PKT_DATA_SKIP_SAMPLES && side.size == 10,
                "Unsupported audio packet side data.");
        packet.skip = AV_RL32(side.data);
        packet.discard = AV_RL32(side.data + 4);
        packet.side_flags = 0x10000u | AV_RL16(side.data + 8);
    }
    return packet;
}

bool rate_fits(std::span<const cr_frame_v1> frames, Rational time_base, Rational rate)
{
    if (!valid_rational(rate) || frames.empty())
        return false;
    const Wide period = Wide{rate.denominator} * time_base.denominator;
    const Wide tick = Wide{rate.numerator} * time_base.numerator;
    if (period <= tick)
        return false;
    const Wide origin = frames.front().pts;
    Wide previous = origin - 1;
    for (const auto& frame : frames) {
        if (frame.pts <= previous || absolute((frame.pts - origin) * tick - frame.index * period) > tick ||
            absolute(frame.duration * tick - period) > tick)
            return false;
        previous = frame.pts;
    }
    const auto& last = frames.back();
    return absolute((last.pts - origin + last.duration) * tick - frames.size() * period) <= tick;
}

}

bool equal_rate(Rational a, Rational b)
{
    return valid_rational(a) && valid_rational(b) && Wide{a.numerator} * b.denominator == Wide{b.numerator} * a.denominator;
}

Media scan(SourceFile& file, const ScanOptions& options)
{
    Media result;
    DetectionResult residual;
    std::unique_ptr<Pipeline> pipeline;
    if (options.residual) {
        // Resolve plugins from the trusted default directory, independent of the saved report.
        residual.thread_budget = options.thread_budget;
        residual.decoder_threads = scan_decoder_threads(options.thread_budget);
        pipeline = std::make_unique<Pipeline>(residual);
    }
    auto* io = file.io();
    require(avio_seek(io, 0, SEEK_SET) == 0, "Cannot rewind the verified source.");
    io->eof_reached = 0;
    io->error = 0;
    DecodeHooks hooks;
    hooks.io = io;
    hooks.size = file.size();
    hooks.threads = scan_decoder_threads(options.thread_budget);
    hooks.measure_pixels = false;
    size_t packet_count = 0, selected = 0;
    LumaRaster luma(320);
    FramePtr prior, current;
    std::vector<std::uint8_t> pixels;
    std::vector<std::uint32_t> row;
    using Space = std::tuple<int, int, int, int, int, int, int, int, int, int>;
    std::optional<Space> layout;
    hooks.stream = [&](const AVFormatContext& format, const VideoSource& video) {
        require(!format.nb_chapters && !format.nb_programs, "Chapters or programs require preservation.");
        const auto& stream = *format.streams[video.stream_index];
        require(!stream.codecpar->nb_coded_side_data && !(stream.disposition & AV_DISPOSITION_ATTACHED_PIC),
                "Unsupported video side data or disposition.");
        result.video = video;
        result.disposition = stream.disposition;
        result.metadata = tags(format.metadata);
        result.video_metadata = tags(stream.metadata);
        for (unsigned i = 0; i < format.nb_streams; ++i) {
            const auto& item = *format.streams[i];
            if (item.index != video.stream_index) {
                require(item.codecpar->codec_type == AVMEDIA_TYPE_AUDIO && result.audio.size() < 16,
                        "Additional video, subtitle, attachment, or data streams require preservation.");
                result.audio.push_back(audio_stream(item));
            }
        }
        if (pipeline) {
            residual.source.stream_index = video.stream_index;
            residual.source.time_base = {video.time_base.numerator, video.time_base.denominator};
        }
    };
    hooks.packet = [&](const AVPacket& p) {
        for (auto& audio : result.audio) {
            if (audio.index == p.stream_index) {
                require(++packet_count <= 2'000'000, "Audio packet count exceeds the repair limit.");
                auto packet = audio_packet(p);
                require(audio.packets.empty() || (audio.packets.back().pts < packet.pts &&
                        !audio.packets.back().discard && !packet.skip), "Unsupported audio packet order or interior trim.");
                audio.packets.push_back(packet);
                break;
            }
        }
    };
    hooks.frame = [&](const AVFrame& f, const FrameMeasurements& m) {
        require(m.index < maximum_frames && supported_frame(f) && !m.decode_warning &&
                !m.timestamps_disagree && m.best_effort_timestamp && m.duration_ticks &&
                absolute(*m.best_effort_timestamp) < tick_limit && absolute(*m.duration_ticks) < tick_limit,
                "Unsupported frame layout, damaged frame, or incomplete decoded timing.");
        const Space space{f.width, f.height, f.format, f.color_range, f.colorspace, f.color_primaries,
                          f.color_trc, f.chroma_location, f.sample_aspect_ratio.num, f.sample_aspect_ratio.den};
        if (!layout) {
            video_properties(result, f);
            layout = space;
        }
        require(*layout == space, "Video layout or color metadata changes during decoding.");
        const cr_frame_v1 record{m.index, *m.best_effort_timestamp, *m.duration_ticks,
                                 CR_HAS_PTS | CR_HAS_DURATION, 0};
        result.frames.push_back(record);
        const bool keep = options.all_hashes ||
            (options.selection && selected < options.selection->size() && (*options.selection)[selected] == m.index);
        if (keep) {
            read_active_pixels(f, pixels, row);
            result.hashes.push_back(digest(pixels));
            ++selected;
        }

        if (options.signatures || (keep && options.perceptual) || pipeline) {
            require(luma.convert(f, !current && !prior, current), "Cannot measure the decoded raster.");
            if (options.signatures)
                result.signatures.push_back(structural_signature(*current));
            if (keep && options.perceptual)
                result.perceptual.push_back(luma_cells(*current, 16, 8));
            if (pipeline) {
                std::array<cr_raster_v1, 2> views{};
                size_t num = 0;
                const auto insert = [&](const AVFrame& frame, std::uint64_t index) {
                    views[num++] = {index, frame.data[0], unsigned(frame.width), unsigned(frame.height),
                                    unsigned(frame.linesize[0]), 0};
                };
                if (prior) insert(*prior, m.index - 1);
                insert(*current, m.index);
                residual.frames.push_back(record);
                pipeline->frame(std::span(views).first(num));
            }
            std::swap(prior, current);
        }
    };
    AnalysisProgress progress;
    if (options.progress)
        progress = [&](const auto& source, auto frames, auto elapsed) { options.progress->decoded(source, frames, elapsed); };
    decode_video({}, {}, progress, hooks);
    file.verify_stable();
    require(!result.frames.empty() &&
            (!options.selection || options.all_hashes || selected == options.selection->size()),
            "Decoded source does not cover the planned frame recipe.");
    for (const auto& stream : result.audio)
        require(!stream.packets.empty(), "An audio stream has no auditable packets.");
    if (pipeline) {
        pipeline->finish();
        require(residual.pairs.size() + 1 == result.frames.size() && residual.cadence.has_value(),
                "Residual measurement coverage is incomplete.");
        result.residual_supported = residual.cadence->supported;
        result.residual_informative = std::ranges::any_of(residual.validation, [](const auto& w) {
            return w.status != CR_UNINFORMATIVE;
        });
    }
    return result;
}

Rational verified_rate(const Media& media)
{
    const auto time = media.video.time_base;
    const auto n = media.video.nominal_frame_rate;
    const auto a = media.video.average_frame_rate;
    const bool nominal = n && rate_fits(media.frames, time, *n);
    const bool average = a && rate_fits(media.frames, time, *a);
    require((nominal || average) && (!nominal || !average || equal_rate(*n, *a)),
            "Decoded media does not have a verified CFR timeline.");
    return nominal ? *n : *a;
}

void check_timeline(const Media& target, const SavedAnalysis& saved, Rational source_rate, bool exact)
{
    const auto& original = saved.evidence;
    require(target.frames.size() == original.frames.size() && equal_rate(verified_rate(target), source_rate),
            "Target frame count or verified input rate differs from the original.");
    if (exact)
        require(target.video.stream_index == original.decoded.source.stream_index &&
                equal_rate(target.video.time_base, original.decoded.source.time_base) &&
                target.video.width == original.decoded.source.width && target.video.height == original.decoded.source.height &&
                target.video.pixel_format == original.decoded.source.pixel_format,
                "Exact source stream properties disagree with the saved analysis.");
    const auto a = original.decoded.source.time_base;
    const auto b = target.video.time_base;
    const Wide a_origin = original.frames.front().pts;
    const Wide b_origin = target.frames.front().pts;
    for (size_t i = 0; i < original.frames.size(); ++i) {
        const auto& f = original.frames[i];
        const auto& g = target.frames[i];
        require((f.flags & CR_HAS_DURATION) &&
                (exact ? f.pts == g.pts && f.duration == g.duration :
                 close({f.pts - a_origin, a}, {g.pts - b_origin, b}) && close({f.duration, a}, {g.duration, b})),
                "Target presentation timeline differs from the original.");
    }
    const auto& f = original.frames.back();
    const auto& g = target.frames.back();
    require(close({f.pts - a_origin + f.duration, a}, {g.pts - b_origin + g.duration, b}),
            "Target timeline endpoint differs from the original.");
}

namespace {

bool metadata_preserved(const std::map<std::string, std::string>& input,
                        const std::map<std::string, std::string>& output)
{
    return std::ranges::all_of(input, [&](const auto& tag) {
        const auto it = output.find(tag.first);
        return it != output.end() && it->second == tag.second;
    });
}

bool same_if_specified(std::string_view source, std::string_view output)
{
    return source == "unknown" || source == "unspecified" || source == output;
}

double luma_ssim(const std::array<std::uint8_t, 128>& a, const std::array<std::uint8_t, 128>& b)
{
    double x = 0, y = 0, xx = 0, yy = 0, xy = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        x += a[i]; y += b[i]; xx += a[i] * a[i]; yy += b[i] * b[i]; xy += a[i] * b[i];
    }
    const double n = a.size();
    x /= n; y /= n;
    constexpr double c1 = 6.5025, c2 = 58.5225;
    return ((2 * x * y + c1) * (2 * (xy / n - x * y) + c2)) /
        ((x * x + y * y + c1) * (xx / n - x * x + yy / n - y * y + c2));
}

}

RepairAudit audit(const Media& source, const Media& output, const Execution& execution,
                  const RepairRequest& request, std::string_view original_sha256, std::string_view target_sha256,
                  std::string_view approval_sha256, std::string_view output_sha256, size_t manual_conflicts)
{
    require(output.frames.size() == execution.keep.size() && source.hashes.size() == output.hashes.size() &&
            output.hashes.size() == execution.keep.size(), "Output count or frame hash coverage mismatch.");
    require(equal_rate(verified_rate(output), execution.rate), "Output frame-rate mismatch.");
    const auto tick = output.video.time_base;
    const Rational expected_tick{1, execution.clock};
    for (size_t i = 0; i < output.frames.size(); ++i) {
        const auto& frame = output.frames[i];
        const Wide x = tick.numerator * Wide{execution.clock};
        const auto error = absolute(frame.pts * x -
                                    (execution.start + Wide{i} * execution.step) * tick.denominator);
        require(error <= x, "Output PTS differs from the approved frame clock.");
    }
    const auto& last = output.frames.back();
    require(close({last.pts + Wide{last.duration}, tick},
                  {execution.start + Wide{output.frames.size()} * execution.step, expected_tick}),
            "Output video endpoint differs from the approved frame clock.");
    require(source.video.width == output.video.width && source.video.height == output.video.height &&
            source.video.pixel_format == output.video.pixel_format && source.disposition == output.disposition &&
            (!valid_rational(source.aspect) || equal_rate(source.aspect, output.aspect)) &&
            same_if_specified(source.color_range, output.color_range) &&
            same_if_specified(source.color_space, output.color_space) &&
            same_if_specified(source.primaries, output.primaries) && same_if_specified(source.transfer, output.transfer) &&
            same_if_specified(source.chroma_location, output.chroma_location) &&
            metadata_preserved(source.metadata, output.metadata) &&
            metadata_preserved(source.video_metadata, output.video_metadata),
            "Output video or container properties changed.");
    require(output.video.codec == (request.encoder == Encoder::ffv1 ? "ffv1" : "h264"),
            "Output video codec disagrees with the approved settings.");

    size_t packets = 0, trim_packets = 0;
    require(source.audio.size() == output.audio.size(), "Output audio stream count changed.");
    for (size_t i = 0; i < source.audio.size(); ++i) {
        const auto& a = source.audio[i];
        const auto& b = output.audio[i];
        require(a.codec == b.codec && a.channels == b.channels && a.sample_rate == b.sample_rate &&
                a.layout == b.layout && a.codec_configuration == b.codec_configuration &&
                a.initial_padding == b.initial_padding && a.trailing_padding == b.trailing_padding &&
                a.disposition == b.disposition && metadata_preserved(a.metadata, b.metadata) &&
                a.packets.size() == b.packets.size(), "Copied audio stream properties changed.");
        for (size_t j = 0; j < a.packets.size(); ++j) {
            const auto& p = a.packets[j];
            const auto& q = b.packets[j];
            require(p.payload == q.payload && p.skip == q.skip && p.discard == q.discard &&
                    p.side_flags == q.side_flags && p.flags == q.flags,
                    "Copied audio packet content, priming, or padding changed.");
            trim_packets += p.skip != 0 || p.discard != 0;
            require(close({p.pts, a.time_base}, {q.pts, b.time_base}) &&
                    close({p.dts, a.time_base}, {q.dts, b.time_base}) &&
                    close({p.duration, a.time_base}, {q.duration, b.time_base}),
                    "Copied audio packet timestamps changed.");
        }
        const auto& p = a.packets.back();
        const auto& q = b.packets.back();
        require(close({p.pts + Wide{p.duration}, a.time_base}, {q.pts + Wide{q.duration}, b.time_base}),
                "Copied audio endpoint changed.");
        packets += a.packets.size();
    }
    // Video starts on the original origin and packet timing is checked against the
    // original audio origin. Equal trim metadata keeps audible offsets unchanged.
    const bool lossless = request.quality == 0;
    const bool exact = source.hashes == output.hashes;
    require(!lossless || exact, "Decoded lossless frame mapping mismatch.");
    size_t new_repeats = 0;
    for (size_t i = 1; i < output.hashes.size(); ++i)
        new_repeats += output.hashes[i] == output.hashes[i - 1] && source.hashes[i] != source.hashes[i - 1];
    require(!new_repeats, "Output introduced exact repeated frames.");
    double ssim_mean = 0, ssim_min = 1;
    if (!lossless) {
        require(source.perceptual.size() == output.perceptual.size() && output.perceptual.size() == output.frames.size(),
                "Index-aligned perceptual coverage is incomplete.");
        for (size_t i = 0; i < output.perceptual.size(); ++i) {
            const auto score = luma_ssim(source.perceptual[i], output.perceptual[i]);
            ssim_mean += score;
            ssim_min = std::min(ssim_min, score);
        }
        ssim_mean /= output.perceptual.size();
    }

    const bool review = !lossless || output.residual_supported || !output.residual_informative ||
        request.policy == SourcePolicy::transfer || manual_conflicts != 0;
    std::ostringstream result;
    result.imbue(std::locale::classic());
    result << std::boolalpha << std::setprecision(12);
    result << "{\"schema\":\"cliprepair.repair-audit/1\",\"status\":";
    quote(result, review ? "review-required" : "technical-checks-passed");
    if (manual_conflicts)
        result << ",\"manually_resolved_conflicts\":" << manual_conflicts;
    result << ",\"exact_frame_mapping\":" << exact << ",\"output_frames\":" << output.frames.size()
           << ",\"output_rate\":{\"numerator\":" << execution.rate.numerator
           << ",\"denominator\":" << execution.rate.denominator << "},\"audio_streams\":" << output.audio.size()
           << ",\"unchanged_audio_packets\":" << packets << ",\"audio_trim_packets_verified\":" << trim_packets
           << ",\"video_first_pts\":" << output.frames.front().pts
           << ",\"video_end_pts\":" << last.pts + last.duration
           << ",\"video_time_base\":{\"numerator\":" << tick.numerator << ",\"denominator\":" << tick.denominator << '}'
           << ",\"introduced_exact_repeats\":" << new_repeats
           << ",\"residual_cadence\":";
    quote(result, output.residual_supported ? "supported" : output.residual_informative ? "no-supported-hypothesis" : "uninformative");
    result << ",\"index_aligned_reduced_luma_ssim\":";
    if (lossless)
        result << "null";
    else
        result << "{\"mean\":" << ssim_mean << ",\"minimum\":" << ssim_min << '}';
    result << ",\"original_sha256\":";
    quote(result, original_sha256);
    result << ",\"target_sha256\":";
    quote(result, target_sha256);
    result << ",\"binding_sha256\":";
    quote(result, approval_sha256);
    result << ",\"output_sha256\":";
    quote(result, output_sha256);
    result << ",\"limitations\":";
    quote(result, "Frame fidelity and packet timing are technical checks. Historical cadence and subjective sync remain separate.");
    result << "}\n";
    return {result.str(), review};
}

}
