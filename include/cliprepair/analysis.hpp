// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace cliprepair {

struct Rational {
    int numerator;
    int denominator;
};

struct AnalysisOptions {
    int analysis_width = 640;
    unsigned threads = 0;
};

struct VideoSource {
    std::string container;
    std::string codec;
    std::string pixel_format;
    int stream_index = 0;
    int width = 0;
    int height = 0;
    Rational time_base{};
    std::optional<Rational> nominal_frame_rate;
    std::optional<Rational> average_frame_rate;
    std::optional<std::int64_t> start_pts;
    std::optional<double> duration_seconds;
    std::optional<std::uint64_t> reported_frames;
    std::uintmax_t file_size = 0;
};

struct FrameMeasurements {
    std::uint64_t index = 0;
    std::optional<std::int64_t> pts;
    std::optional<std::int64_t> best_effort_timestamp;
    std::optional<double> position_seconds;
    std::optional<std::int64_t> duration_ticks;
    std::optional<double> duration_seconds;
    std::optional<double> delta_seconds;
    bool timestamps_disagree = false;
    bool non_increasing_timestamp = false;
    bool decode_warning = false;
    std::uint32_t checksum = 0;
    std::optional<bool> pixel_identical;
    std::optional<double> mean_luma_difference;
    bool image_layout_changed = false;
};

enum class FrameTiming { insufficient, cfr_hint, vfr_hint, inconclusive };

struct AnalysisResult {
    AnalysisOptions options;
    VideoSource source;
    std::vector<FrameMeasurements> frames;
    std::uint64_t identical_pairs = 0;
    std::uint64_t missing_timestamps = 0;
    std::uint64_t conflicting_timestamps = 0;
    FrameTiming timing = FrameTiming::insufficient;
    std::optional<double> decoded_duration_seconds;
    double elapsed_seconds = 0;
};

using AnalysisProgress = std::function<void(const VideoSource&, std::uint64_t,
                                           std::optional<double>)>;

// Selects the best video stream in a local file and reports frames in decoder output order.
[[nodiscard]] AnalysisResult analyse_video(const std::filesystem::path& input,
                                           AnalysisOptions options = {},
                                           const AnalysisProgress& progress = {});

void write_json_report(std::ostream& output, const AnalysisResult& result);
void write_frame_csv(std::ostream& output, const AnalysisResult& result);

} // namespace cliprepair
