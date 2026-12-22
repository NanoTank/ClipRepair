// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "planner.hpp"

#include <cliprepair/version.hpp>

#include <iomanip>
#include <limits>
#include <locale>
#include <ostream>

namespace cliprepair {
namespace {

void configure(std::ostream& out)
{
    out.imbue(std::locale::classic());
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << std::boolalpha << std::setprecision(std::numeric_limits<double>::max_digits10);
}

void json(std::ostream& out, std::string_view value)
{
    constexpr char hex[] = "0123456789abcdef";
    out << '"';
    for (const unsigned char ch : value) {
        if (ch == '"' || ch == '\\')
            out << '\\' << static_cast<char>(ch);
        else if (ch < 32)
            out << "\\u00" << hex[ch / 16] << hex[ch % 16];
        else
            out << static_cast<char>(ch);
    }
    out << '"';
}

void ratio(std::ostream& out, std::optional<Rational> value)
{
    if (value)
        out << "{\"numerator\":" << value->numerator << ",\"denominator\":" << value->denominator << '}';
    else
        out << "null";
}

template<class Range, class Write>
void array(std::ostream& out, const Range& range, Write write)
{
    out << '[';
    bool first = true;
    for (const auto& value : range) {
        if (!first)
            out << ',';
        first = false;
        write(value);
    }
    out << ']';
}

template<class Range>
void numbers(std::ostream& out, const Range& range)
{
    array(out, range, [&](auto value) { out << value; });
}

void strings(std::ostream& out, const std::vector<std::string>& values)
{
    array(out, values, [&](const auto& value) { json(out, value); });
}

std::string_view model_name(unsigned kind)
{
    switch (kind) {
    case CR_FIXED: return "fixed";
    case CR_ALTERNATING: return "rational-alternating";
    case CR_RATIONAL: return "rational";
    default: return "none";
    }
}

std::string_view status_name(unsigned status)
{
    switch (status) {
    case CR_SUPPORTS: return "supports";
    case CR_UNRESOLVED: return "unresolved";
    case CR_CONTRADICTS: return "contradicts";
    default: return "uninformative";
    }
}

void model(std::ostream& out, cr_model_v1 m)
{
    out << "{\"kind\":";
    json(out, model_name(m.kind));
    out << ",\"period\":" << m.period << ",\"kept_per_period\":" << m.kept
        << ",\"phase\":" << m.phase << '}';
}

void cadence(std::ostream& out, const cr_cadence_v1& result)
{
    out << "{\"model\":";
    model(out, result.model);
    out << ",\"supported\":" << bool(result.supported) << ",\"score\":" << result.score
        << ",\"margin\":" << result.margin << ",\"exact_model_margin\":" << result.exact_margin
        << ",\"phase_margin\":" << result.phase_margin
        << ",\"exact_ratio_ambiguous\":" << bool(result.ratio_ambiguous)
        << ",\"phase_ambiguous\":" << bool(result.phase_ambiguous)
        << ",\"candidate_ratios\":" << result.candidate_ratios << ",\"search_mode\":";
    json(out, result.rational_search ? "general-rational-full" : "legacy-adaptive");
    out << '}';
}

void source(std::ostream& out, const DetectionResult& result)
{
    const auto& s = result.source;
    const auto& video = result.decoded.source;
    out << "{\"sha256\":";
    json(out, result.sha256);
    out << ",\"digest_algorithm\":\"sha256\",\"digest_scope\":\"complete-file\",\"file_size_bytes\":"
        << video.file_size << ",\"stream_index\":" << s.stream_index << ",\"stream_id\":" << s.stream_id
        << ",\"disposition\":" << s.disposition << ",\"width\":" << s.width
        << ",\"height\":" << s.height << ",\"bit_depth\":" << s.depth << ",\"chroma_x_shift\":" << s.chroma_x_shift
        << ",\"chroma_y_shift\":" << s.chroma_y_shift << ",\"hdr\":" << bool(s.hdr);
    for (const auto& [key, value] : {
        std::pair{"container", s.container}, {"codec", s.codec}, {"pixel_format", s.pixel_format},
        {"color_range", s.color_range}, {"color_space", s.color_space}, {"color_primaries", s.color_primaries},
        {"color_transfer", s.color_transfer}, {"chroma_location", s.chroma_location}
    }) {
        out << ',';
        json(out, key);
        out << ':';
        json(out, value);
    }
    out << ",\"time_base\":";
    ratio(out, video.time_base);
    out << ",\"sample_aspect_ratio\":";
    ratio(out, s.sample_aspect_ratio.numerator && s.sample_aspect_ratio.denominator
        ? std::optional{Rational{s.sample_aspect_ratio.numerator, s.sample_aspect_ratio.denominator}} : std::nullopt);
    out << ",\"nominal_rate\":";
    ratio(out, video.nominal_frame_rate);
    out << ",\"average_rate\":";
    ratio(out, video.average_frame_rate);
    out << ",\"start_pts\":";
    if (video.start_pts) out << *video.start_pts; else out << "null";
    out << ",\"decoded_duration_seconds\":";
    if (result.decoded.decoded_duration_seconds) out << *result.decoded.decoded_duration_seconds; else out << "null";
    out << ",\"audio\":";
    array(out, result.audio, [&](const auto& audio) {
        out << "{\"stream_index\":" << audio.index << ",\"codec\":";
        json(out, audio.codec);
        out << ",\"disposition\":" << audio.disposition << ",\"pcm_copy_compatible\":" << audio.copy_compatible
            << ",\"start_ms\":" << audio.start_ms << ",\"end_ms\":" << audio.end_ms << '}';
    });
    out << '}';
}

void plan_json(std::ostream& out, const RepairPlan& plan)
{
    out << "{\"planner_version\":\"0.1.1\",\"repair_authorized\":false,\"input_rate\":";
    ratio(out, plan.input_rate);
    out << ",\"output_rate\":";
    ratio(out, plan.output_rate);
    out << ",\"verified_cfr\":" << plan.cfr << ",\"zero_origin\":" << plan.zero_origin
        << ",\"endpoint_compatible\":" << plan.endpoint_compatible
        << ",\"review_required\":" << plan.review_required << ",\"preserved_off_model_candidates\":"
        << plan.preserved_off_model << ",\"keep_indices\":";
    numbers(out, plan.keep);
    out << ",\"remove_indices\":";
    numbers(out, plan.remove);
    out << ",\"model_conflicts\":";
    numbers(out, plan.conflicts);
    out << ",\"unresolved_conflicts\":";
    numbers(out, plan.unresolved);
    out << ",\"possible_terminal_padding\":";
    numbers(out, plan.terminal_alternative);
    out << ",\"corrections\":";
    array(out, plan.corrections, [&](const auto& correction) {
        out << "{\"kind\":";
        json(out, correction.remove ? "adjacent_boundary_swap" : "leading_transition_preserved");
        out << ",\"keep\":" << correction.keep << ",\"remove\":";
        if (correction.remove) out << *correction.remove; else out << "null";
        out << ",\"contrast\":" << correction.contrast << ",\"review_required\":true}";
    });
    out << ",\"reasons\":";
    strings(out, plan.reasons);
    out << '}';
}

void metrics(std::ostream& out, const cr_pair_v1& p)
{
    out << p.mean << ',' << p.p20 << ',' << p.p50 << ',' << p.p90 << ',' << p.p99
        << ',' << p.peak << ',' << p.excess << ',' << p.changed_fraction << ','
        << p.candidate << ',' << p.valid;
}

}

void write_detection_json(std::ostream& destination, const DetectionResult& result)
{
    validate_detection(result);
    std::ostream out(destination.rdbuf());
    configure(out);
    out << "{\n\"schema\":\"cliprepair.duplicate-frames-analysis\",\"schema_version\":1,"
           "\"algorithm_abi\":1,\"frame_data_version\":1,\"raster_version\":1,\"pair_measurement_version\":1,"
           "\"cadence_data_version\":1,\n\"program_version\":";
    json(out, version());
    out << ",\n\"source\":";
    source(out, result);
    out << ",\n\"settings\":{\"group\":";
    json(out, result.settings.group);
    out << ",\"algorithm\":";
    json(out, result.settings.algorithm);
    out << ",\"raster_width\":" << result.settings.raster_width
        << ",\"thread_budget\":" << result.thread_budget << ",\"decoder_threads\":" << result.decoder_threads
        << "},\n\"coverage\":{\"decode\":\"sequential\",\"first_frame\":0,\"end_frame\":" << result.frames.size()
        << ",\"measurement_rows\":" << result.pairs.size() << ",\"validated_pairs\":"
        << (result.cadence && result.cadence->model.kind && !result.validation.empty()
                ? result.validation.back().end - 1 : 0)
        << ",\"decode_passes\":1,\"seeks_for_sampling\":0},\n\"algorithms\":";
    array(out, result.algorithms, [&](const auto& algorithm) {
        out << "{\"id\":";
        json(out, algorithm.id);
        for (const auto& [key, value] : {
            std::pair{"name", &algorithm.name}, {"version", &algorithm.version}, {"author", &algorithm.author},
            {"description", &algorithm.description}}) {
            out << ',';
            json(out, key);
            out << ':';
            json(out, *value);
        }
        out << ",\"elapsed_seconds\":" << algorithm.elapsed_seconds << ",\"parameters\":{";
        bool first = true;
        for (const auto& [key, value] : algorithm.settings) {
            if (!first) out << ',';
            first = false;
            json(out, key);
            out << ':' << value;
        }
        out << "}}";
    });
    out << ",\n\"frame_columns\":[\"index\",\"pts\",\"duration_ticks\",\"flags\",\"crc32_ieee\"],\n\"frames\":";
    array(out, result.frames, [&](const auto& frame) {
        out << '[' << frame.index << ',';
        if (frame.flags & CR_HAS_PTS) out << frame.pts; else out << "null";
        out << ',';
        if (frame.flags & CR_HAS_DURATION) out << frame.duration; else out << "null";
        out << ',' << frame.flags << ',' << result.decoded.frames[frame.index].checksum << ']';
    });
    out << ",\n\"pair_columns\":[\"index\",\"mean_abs\",\"p20\",\"p50\",\"p90\",\"p99\",\"max_abs\","
           "\"max_excess\",\"changed_fraction\",\"candidate\",\"valid\"],\n\"pairs\":";
    array(out, result.pairs, [&](const auto& pair) {
        out << '[' << pair.index << ',';
        metrics(out, pair);
        out << ']';
    });
    out << ",\n\"cadence\":";
    if (result.cadence) cadence(out, *result.cadence); else out << "null";
    out << ",\n\"score_semantics\":\"Correlation of normalized adjacent differences with predicted repeat labels.\","
           "\n\"validation\":";
    array(out, result.validation, [&](const auto& window) {
        out << "{\"first\":" << window.first << ",\"end\":" << window.end << ",\"status\":";
        json(out, status_name(window.status));
        out << ",\"score\":";
        if (window.status == CR_UNINFORMATIVE) out << "null"; else out << window.score;
        out << '}';
    });
    out << ",\n\"discovery_order\":";
    numbers(out, result.discovery);
    out << ",\n\"history\":";
    array(out, result.history, [&](const auto& h) { cadence(out, h); });
    out << ",\n\"alternatives\":";
    array(out, result.alternatives, [&](const auto& alternative) {
        out << "{\"model\":";
        model(out, alternative.model);
        out << ",\"score\":" << alternative.score << ",\"decision_disagreement\":" << alternative.disagreement << '}';
    });
    out << ",\n\"additional_measurements\":";
    array(out, result.additional_measurements, [&](const auto& measurement) {
        out << "{\"key\":";
        json(out, measurement.key);
        out << ",\"version\":" << measurement.version << ",\"type\":" << measurement.type << ",\"values\":";
        numbers(out, measurement.values);
        out << '}';
    });
    if (!result.signatures.empty()) {
        out << ",\n\"correspondence\":{\"version\":1,\"frames\":";
        array(out, result.signatures, [&](const auto& frame) {
            out << '[' << std::hex << std::setfill('0');
            bool first = true;
            for (const auto* words : {&frame.valid, &frame.positive}) {
                for (const auto value : *words) {
                    if (!first) out << ',';
                    first = false;
                    out << '"' << std::setw(16) << value << '"';
                }
            }
            out << std::dec << std::setfill(' ') << ']';
        });
        out << '}';
    }
    out << ",\n\"plan\":";
    plan_json(out, result.plan);
    out << ",\n\"command_restrictions\":";
    strings(out, result.command_restrictions);
    out << ",\n\"elapsed_decode_seconds\":" << result.decoded.elapsed_seconds << "\n}\n";
}

void write_detection_csv(std::ostream& destination, const DetectionResult& result)
{
    std::ostream out(destination.rdbuf());
    configure(out);
    out << "frame_index,mean_abs,p20,p50,p90,p99,max_abs,max_excess,changed_fraction,candidate,valid\n";
    for (const auto& pair : result.pairs) {
        out << pair.index << ',';
        metrics(out, pair);
        out << '\n';
    }
}

void write_plan(std::ostream& out, const DetectionResult& result)
{
    const auto& plan = result.plan;
    out << "Source SHA-256 " << result.sha256 << '\n' << "Video stream " << result.source.stream_index
        << " | " << result.frames.size() << " decoded frames\n";
    for (const auto& algorithm : result.algorithms)
        out << algorithm.id << ' ' << algorithm.version << '\n';
    if (result.cadence && result.cadence->model.kind) {
        const auto m = result.cadence->model;
        out << model_name(m.kind) << " cadence " << m.period << ':' << m.kept
            << " | phase " << m.phase << " | correlation " << result.cadence->score
            << " | margin " << result.cadence->margin << '\n';
    }
    if (!plan.keep.empty())
        out << plan.keep.size() << " retained | " << plan.remove.size() << " proposed removals\n";
    if (plan.input_rate && plan.output_rate)
        out << plan.input_rate->numerator << '/' << plan.input_rate->denominator << " input FPS -> "
            << plan.output_rate->numerator << '/' << plan.output_rate->denominator << " output FPS\n";
    for (const auto& reason : plan.reasons)
        out << reason << '\n';
    for (const auto& restriction : result.command_restrictions)
        out << restriction << '\n';
    out << "Standalone candidates use lossless FFV1 in Matroska. Sample audio is omitted.\n";
    if (!result.audio.empty())
        out << "Full export supports compatible PCM only and copies each compatible audio stream.\n";
    out << "No repair authorized. Audit any generated candidate before use.\n";
}

}
