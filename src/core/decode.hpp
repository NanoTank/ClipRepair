// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/analysis.hpp>

extern "C" {
#include <libavformat/avformat.h>
}

namespace cliprepair {

struct DecodeHooks {
    AVIOContext* io = nullptr;
    std::uintmax_t size = 0;
    int threads = 0;
    bool p1_luma = true;
    bool measure_pixels = true;
    bool probe_only = false;
    bool collect_frames = true;
    std::optional<std::int64_t> seek_pts;
    std::function<void(const AVFormatContext&, const VideoSource&)> stream;
    std::function<void(const AVFrame&, const FrameMeasurements&)> frame;
    std::function<void(const AVPacket&)> packet;
    std::function<bool()> stop;
};

struct VideoSeekError {};

AnalysisResult decode_video(const std::filesystem::path&, AnalysisOptions, const AnalysisProgress&,
                            const DecodeHooks&);

}
