// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/analysis.hpp>
#include <cliprepair/plugin.h>
#include <cliprepair/progress.hpp>

#include <array>
#include <iosfwd>
#include <map>
#include <string_view>

namespace cliprepair {

inline constexpr std::size_t maximum_frames = 524289;
inline constexpr std::array supported_problem_groups{std::string_view{"duplicate-frames"}};

struct FrameSignature {
    std::array<std::uint64_t, 4> valid{}, positive{};
};

struct DetectionOptions {
    std::filesystem::path plugin_directory;
    std::string group = "duplicate-frames";
    std::string algorithm = "auto";
    std::map<std::string, double> parameters;
    unsigned raster_width = 320;
    unsigned threads = 0;
    bool signatures = false;
};

struct AlgorithmRun {
    std::string id, name, version, author, description;
    std::map<std::string, double> settings;
    double elapsed_seconds = 0;
};

struct MeasurementSet {
    std::string key;
    std::uint32_t version, type;
    std::vector<double> values;
};

struct Correction {
    std::uint32_t keep;
    std::optional<std::uint32_t> remove;
    double contrast = 0;
};

struct RepairPlan {
    std::optional<Rational> input_rate, output_rate;
    std::vector<std::uint32_t> keep, remove, conflicts, unresolved, terminal_alternative;
    std::vector<Correction> corrections;
    std::vector<std::string> reasons;
    unsigned preserved_off_model = 0;
    bool cfr = false;
    bool zero_origin = false;
    bool endpoint_compatible = false;
    bool review_required = false;
};

struct AudioStream {
    int index;
    std::string codec;
    unsigned disposition = 0;
    std::int64_t start_ms = 0, end_ms = 0;
    bool copy_compatible = false;
};

struct DetectionResult {
    DetectionOptions settings;
    AnalysisResult decoded;
    cr_source_v1 source{};
    std::vector<cr_frame_v1> frames;
    std::vector<FrameSignature> signatures;
    std::vector<cr_pair_v1> pairs;
    std::optional<cr_cadence_v1> cadence;
    std::vector<cr_window_v1> validation;
    std::vector<std::uint32_t> discovery;
    std::vector<cr_alternative_v1> alternatives;
    std::vector<cr_cadence_v1> history;
    std::vector<AlgorithmRun> algorithms;
    std::vector<MeasurementSet> additional_measurements;
    std::string sha256;
    std::vector<std::string> command_restrictions;
    std::vector<AudioStream> audio;
    unsigned thread_budget = 1;
    unsigned decoder_threads = 1;
    RepairPlan plan;
};

[[nodiscard]] DetectionResult analyze_video(const std::filesystem::path&, DetectionOptions,
                                            const AnalysisProgress& = {});
[[nodiscard]] DetectionResult analyze_video(const std::filesystem::path&, DetectionOptions,
                                            const AnalysisProgress&, const ProcessingProgress&);
void write_detection_json(std::ostream&, const DetectionResult&);
void write_detection_csv(std::ostream&, const DetectionResult&);
void write_plan(std::ostream&, const DetectionResult&);

enum class CommandScope { both, sample, full };

struct CommandOptions {
    std::filesystem::path sample_output = "cliprepair-sample.mkv";
    std::filesystem::path full_output = "cliprepair-full.mkv";
    unsigned sample_seconds = 20;
    CommandScope scope = CommandScope::both;
};

void write_ffmpeg_script(std::ostream&, const DetectionResult&, const std::filesystem::path&,
                         const CommandOptions& = {});

} // namespace cliprepair
