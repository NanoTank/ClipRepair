// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/analysis.hpp>

#include <memory>
#include <string_view>

namespace cliprepair {

enum class ScanType { unknown, progressive, interlaced };

struct MediaVideoProperties {
    std::string pixel_format, primaries, transfer, matrix, color_range, chroma_location;
    std::string chroma_sampling;
    std::optional<int> depth;
    std::vector<int> component_depths;
    std::optional<Rational> sample_aspect, display_aspect;
    std::optional<double> mastering_min_nits, mastering_max_nits;
    std::optional<unsigned> max_content_light, max_average_light;
    ScanType scan = ScanType::unknown;
    bool conflicting_sample_aspect = false;
    bool hdr = false;
    bool mastering_display = false;
    bool content_light = false;
    bool dynamic_hdr = false;
    bool dolby_vision = false;
};

struct MediaAudioInfo {
    int index;
    std::string codec, layout;
    int sample_rate, channels;
    std::optional<double> start_seconds;
};

struct MediaInfo {
    VideoSource video;
    MediaVideoProperties declared;
    std::vector<MediaAudioInfo> audio;
    bool ancillary_streams = false;
    bool chapters_or_programs = false;
};

// Opens one local file with pinned I/O and the same stream selection as analysis.
MediaInfo probe_video(const std::filesystem::path&);

// Derives depth and sampling from the actual FFmpeg pixel-format descriptor.
MediaVideoProperties describe_pixel_format(std::string_view);

struct PreviewFrame {
    std::uint64_t index;
    std::optional<double> pts_seconds;
    int width, height, stride;
    bool hdr;
    std::vector<std::uint8_t> rgb;
};

struct PreviewPair {
    std::optional<PreviewFrame> previous;
    PreviewFrame current;
};

// A preview owns a pinned source, checks it for changes and is used by one
// worker at a time. Only pass trusted_seek_pts from a local sequential scan
// of the SHA-256-bound file. Imported timestamps are not a seek index.
class VideoPreview {
public:
    VideoPreview(const std::filesystem::path&, std::string_view expected_sha256,
                 std::vector<std::int64_t> trusted_seek_pts = {});
    ~VideoPreview();
    PreviewPair read(std::uint64_t index, unsigned threads = 0,
                     const std::function<bool()>& cancelled = {});
    // Decodes up to 64 consecutive presentation frames in a single pass.
    std::vector<PreviewFrame> read_range(std::uint64_t first, std::uint64_t last, unsigned threads = 0,
                                         const std::function<bool()>& cancelled = {});

private:
    struct State;
    std::unique_ptr<State> state;
};

}
