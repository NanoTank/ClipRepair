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
    std::function<void(const AVFormatContext&, const VideoSource&)> stream;
    std::function<void(const AVFrame&, const FrameMeasurements&)> frame;
    std::function<void(const AVPacket&)> packet;
};

AnalysisResult decode_video(const std::filesystem::path&, AnalysisOptions, const AnalysisProgress&,
                            const DecodeHooks&);

}
