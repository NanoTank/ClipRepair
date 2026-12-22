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

void read_active_pixels(const AVFrame&, std::vector<std::uint8_t>&, std::vector<std::uint32_t>&);

// Compares active component samples at their native precision. Alpha must match exactly.
bool within_native_quantization(const AVFrame& current, const AVFrame& previous);

class LumaRaster {
public:
    explicit LumaRaster(int width) : requested_width(width) {}
    bool convert(const AVFrame& frame, bool reconfigure, FramePtr& destination);
    void reset() { scaler.reset(); }

private:
    struct SwsDeleter {
        void operator()(SwsContext* context) const { sws_freeContext(context); }
    };

    int requested_width;
    std::unique_ptr<SwsContext, SwsDeleter> scaler;
};

// Pixel measurements need only the current frame and internal scratch buffers.
class ImageMeasurements {
public:
    explicit ImageMeasurements(int width) : luma(width) {}
    void measure(const AVFrame& frame, FrameMeasurements& measurements, bool measure_luma);

private:
    using Layout = std::tuple<int, int, int>;
    using Color = std::tuple<int, int, int, int, int>;

    LumaRaster luma;
    bool has_previous = false;
    Layout previous_layout{};
    Color previous_color{};
    std::vector<std::uint8_t> previous_pixels;
    std::vector<std::uint8_t> current_pixels;
    std::vector<std::uint32_t> component_row;
    std::uint32_t previous_checksum = 0;
    FramePtr previous_luma;
    FramePtr current_luma;
};

} // namespace cliprepair
