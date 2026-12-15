// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/analysis.hpp>

#include <memory>
#include <tuple>

extern "C" {
#include <libavutil/frame.h>
#include <libswscale/swscale.h>
}

namespace cliprepair {

struct FrameDeleter {
    void operator()(AVFrame* frame) const { av_frame_free(&frame); }
};

using FramePtr = std::unique_ptr<AVFrame, FrameDeleter>;

// Pixel measurements need only the current frame and internal scratch buffers.
class ImageMeasurements {
public:
    explicit ImageMeasurements(int width) : requested_width(width) {}
    void measure(const AVFrame& frame, FrameMeasurements& measurements);

private:
    struct SwsDeleter {
        void operator()(SwsContext* context) const { sws_freeContext(context); }
    };

    using Layout = std::tuple<int, int, int>;
    using Color = std::tuple<int, int, int, int, int>;

    bool scale_luma(const AVFrame& frame, bool reconfigure);

    int requested_width;
    bool has_previous = false;
    Layout previous_layout{};
    Color previous_color{};
    std::vector<std::uint8_t> previous_pixels;
    std::vector<std::uint8_t> current_pixels;
    std::vector<std::uint32_t> component_row;
    std::uint32_t previous_checksum = 0;
    FramePtr previous_luma;
    FramePtr current_luma;
    std::unique_ptr<SwsContext, SwsDeleter> scaler;
};

} // namespace cliprepair
