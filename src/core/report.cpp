// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cliprepair/analysis.hpp>
#include <cliprepair/version.hpp>

#include <iomanip>
#include <limits>
#include <locale>
#include <ostream>
#include <string_view>

namespace cliprepair {
namespace {

void configure(std::ostream& output)
{
    output.imbue(std::locale::classic());
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output << std::boolalpha << std::setprecision(std::numeric_limits<double>::max_digits10);
}

void json_string(std::ostream& output, std::string_view value)
{
    constexpr char hex[] = "0123456789abcdef";
    output << '"';
    for (const unsigned char character : value) {
        if (character == '"' || character == '\\') {
            output << '\\' << static_cast<char>(character);
        } else if (character < 32) {
            output << "\\u00" << hex[character / 16] << hex[character % 16];
        } else {
            output << static_cast<char>(character);
        }
    }
    output << '"';
}

std::ostream& operator<<(std::ostream& output, Rational rate)
{
    return output << "{\"numerator\":" << rate.numerator << ",\"denominator\":" << rate.denominator << '}';
}

template<class Value>
std::ostream& operator<<(std::ostream& output, const std::optional<Value>& value)
{
    if (value) {
        return output << *value;
    }
    return output << "null";
}

template<class Write>
void frame_fields(const FrameMeasurements& frame, Write write)
{
    write("index", frame.index);
    write("pts", frame.pts);
    write("best_effort_timestamp", frame.best_effort_timestamp);
    write("position_seconds", frame.position_seconds);
    write("duration_ticks", frame.duration_ticks);
    write("duration_seconds", frame.duration_seconds);
    write("delta_seconds", frame.delta_seconds);
    write("timestamps_disagree", frame.timestamps_disagree);
    write("non_increasing_timestamp", frame.non_increasing_timestamp);
    write("decode_warning", frame.decode_warning);
    write("checksum", frame.checksum);
    write("pixel_identical", frame.pixel_identical);
    write("mean_luma_difference", frame.mean_luma_difference);
    write("image_layout_changed", frame.image_layout_changed);
}

template<class Value>
void csv_value(std::ostream& output, const Value& value)
{
    output << value;
}

template<class Value>
void csv_value(std::ostream& output, const std::optional<Value>& value)
{
    if (value) {
        output << *value;
    }
}

std::string_view timing_name(FrameTiming timing)
{
    switch (timing) {
    case FrameTiming::cfr_hint: return "cfr_hint";
    case FrameTiming::vfr_hint: return "vfr_hint";
    case FrameTiming::inconclusive: return "inconclusive";
    case FrameTiming::insufficient: return "insufficient";
    }
    return "insufficient";
}

} // namespace

void write_json_report(std::ostream& destination, const AnalysisResult& result)
{
    std::ostream output(destination.rdbuf());
    configure(output);
    const auto& source = result.source;
    const auto duration = result.decoded_duration_seconds ? result.decoded_duration_seconds : source.duration_seconds;
    const auto fps = result.elapsed_seconds > 0
        ? std::optional{result.frames.size() / result.elapsed_seconds} : std::nullopt;
    const auto realtime = duration && result.elapsed_seconds > 0
        ? std::optional{*duration / result.elapsed_seconds} : std::nullopt;
    const auto start_seconds = source.start_pts
        ? std::optional{static_cast<double>(*source.start_pts) * source.time_base.numerator / source.time_base.denominator}
        : std::nullopt;

    output << "{\n  \"schema_version\": 1,\n  \"program_version\": ";
    json_string(output, version());
    output << ",\n  \"analysis_parameters\": {\"analysis_width\":" << result.options.analysis_width
           << ",\"checksum\":\"crc32-ieee\",\"luma_metric\":\"mean_absolute_difference_gray8\"},"
              "\n  \"source\": {\n    \"container\": ";
    json_string(output, source.container);
    output << ",\n    \"codec\": ";
    json_string(output, source.codec);
    output << ",\n    \"pixel_format\": ";
    json_string(output, source.pixel_format);
    output << ",\n    \"file_size_bytes\": " << source.file_size
           << ",\n    \"stream_index\": " << source.stream_index
           << ",\n    \"width\": " << source.width
           << ",\n    \"height\": " << source.height
           << ",\n    \"nominal_frame_rate\": " << source.nominal_frame_rate
           << ",\n    \"average_frame_rate\": " << source.average_frame_rate
           << ",\n    \"time_base\": " << source.time_base
           << ",\n    \"start_pts\": " << source.start_pts
           << ",\n    \"start_seconds\": " << start_seconds
           << ",\n    \"declared_duration_seconds\": " << source.duration_seconds
           << ",\n    \"reported_frame_count\": " << source.reported_frames
           << "\n  },\n  \"summary\": {\n    \"decoded_frame_count\": " << result.frames.size()
           << ",\n    \"pixel_identical_pairs\": " << result.identical_pairs
           << ",\n    \"duration_seconds\": " << duration
           << ",\n    \"decoded_duration_seconds\": " << result.decoded_duration_seconds
           << ",\n    \"frames_without_timestamp\": " << result.missing_timestamps
           << ",\n    \"frames_with_timestamp_conflict\": " << result.conflicting_timestamps
           << ",\n    \"timing_hint\": ";
    json_string(output, timing_name(result.timing));
    output << ",\n    \"elapsed_seconds\": " << result.elapsed_seconds
           << ",\n    \"analysis_fps\": " << fps
           << ",\n    \"realtime_factor\": " << realtime
           << "\n  },\n  \"frames\": [";

    const char* between_frames = "\n";
    for (const auto& frame : result.frames) {
        output << between_frames << "    {";
        const char* between_fields = "";
        frame_fields(frame, [&](std::string_view key, const auto& value) {
            output << between_fields << '"' << key << "\":" << value;
            between_fields = ",";
        });
        output << '}';
        between_frames = ",\n";
    }
    output << "\n  ]\n}\n";
}

void write_frame_csv(std::ostream& destination, const AnalysisResult& result)
{
    std::ostream output(destination.rdbuf());
    configure(output);
    const char* separator = "";
    frame_fields(FrameMeasurements{}, [&](std::string_view key, const auto&) {
        output << separator << key;
        separator = ",";
    });
    output << '\n';
    for (const auto& frame : result.frames) {
        separator = "";
        frame_fields(frame, [&](std::string_view, const auto& value) {
            output << separator;
            csv_value(output, value);
            separator = ",";
        });
        output << '\n';
    }
}

} // namespace cliprepair
