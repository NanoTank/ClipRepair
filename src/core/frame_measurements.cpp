// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_measurements.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>

extern "C" {
#include <libavutil/crc.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
}

namespace cliprepair {
namespace {

int component_extent(int extent, int subsampling)
{
    return (extent - 1) / (1 << subsampling) + 1;
}

bool chroma_component(int component)
{
    return component == 1 || component == 2;
}

// Whole-byte planes with no gaps can be copied by rows, without stride padding.
bool has_tight_samples(const AVPixFmtDescriptor& format, int width)
{
    if (format.flags & AV_PIX_FMT_FLAG_BITSTREAM) {
        return false;
    }
    if (format.flags & AV_PIX_FMT_FLAG_BAYER) {
        return true;
    }
    std::array<int, 4> steps{}, occupied{}, widths{};
    for (int component = 0; component < format.nb_components; ++component) {
        const auto& sample = format.comp[component];
        const int bytes = sample.depth / 8;
        const int plane = sample.plane;
        const int samples = component_extent(width, chroma_component(component) ? format.log2_chroma_w : 0);
        if (sample.shift || sample.depth % 8 || sample.offset < 0 || sample.offset + bytes > sample.step) {
            return false;
        }
        if (steps[plane] && (sample.step != steps[plane] || samples != widths[plane])) {
            return false;
        }
        steps[plane] = sample.step;
        widths[plane] = samples;
        occupied[plane] += bytes;
    }
    return steps == occupied;
}

void active_pixels(const AVFrame& frame, std::vector<std::uint8_t>& pixels,
                   std::vector<std::uint32_t>& row)
{
    const auto pixel_format = static_cast<AVPixelFormat>(frame.format);
    const auto* format = av_pix_fmt_desc_get(pixel_format);
    if (!format || (format->flags & AV_PIX_FMT_FLAG_HWACCEL)) {
        throw std::runtime_error("Decoded frame has no supported software pixel layout.");
    }

    const std::uint8_t* planes[] = {frame.data[0], frame.data[1], frame.data[2], frame.data[3]};
    if (format->flags & AV_PIX_FMT_FLAG_PAL) {
        // Resolve indices against the palette, ignoring every unused palette entry.
        pixels.clear();
        pixels.reserve(static_cast<std::size_t>(frame.width) * frame.height * 4);
        for (int y = 0; y < frame.height; ++y) {
            const auto* indexed = planes[0] + static_cast<std::ptrdiff_t>(y) * frame.linesize[0];
            for (int x = 0; x < frame.width; ++x) {
                const auto* color = planes[1] + 4 * indexed[x];
                pixels.insert(pixels.end(), color, color + 4);
            }
        }
        return;
    }

    if (has_tight_samples(*format, frame.width)) {
        const int size = av_image_get_buffer_size(pixel_format, frame.width, frame.height, 1);
        if (size < 0) {
            throw std::runtime_error("Invalid decoded image dimensions.");
        }
        pixels.resize(size);
        if (av_image_copy_to_buffer(pixels.data(), size, planes, frame.linesize,
                                    pixel_format, frame.width, frame.height, 1) != size) {
            throw std::runtime_error("Cannot read the active pixels of a decoded frame.");
        }
        return;
    }

    // Component extraction drops unused bits, filler channels and partial packed groups.
    pixels.clear();
    for (int component = 0; component < format->nb_components; ++component) {
        const bool chroma = chroma_component(component);
        const int width = component_extent(frame.width, chroma ? format->log2_chroma_w : 0);
        const int height = component_extent(frame.height, chroma ? format->log2_chroma_h : 0);
        const int bytes = (format->comp[component].depth + 7) / 8;
        const auto offset = pixels.size();
        pixels.resize(offset + static_cast<std::size_t>(width) * height * bytes);
        auto* destination = pixels.data() + offset;
        row.resize(width);
        for (int y = 0; y < height; ++y) {
            av_read_image_line2(row.data(), planes, frame.linesize, format, 0, y, component, width, 0, 4);
            for (const auto sample : row) {
                for (int byte = 0; byte < bytes; ++byte) {
                    *destination++ = static_cast<std::uint8_t>(sample >> (byte * 8));
                }
            }
        }
    }
}

int coefficient_set(AVColorSpace space)
{
    switch (space) {
    case AVCOL_SPC_BT709: return SWS_CS_ITU709;
    case AVCOL_SPC_FCC: return SWS_CS_FCC;
    case AVCOL_SPC_SMPTE240M: return SWS_CS_SMPTE240M;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL: return SWS_CS_BT2020;
    default: return SWS_CS_DEFAULT;
    }
}

double mean_luma_difference(const AVFrame& current, const AVFrame& previous)
{
    std::uint64_t difference = 0;
    for (int y = 0; y < current.height; ++y) {
        const auto* a = current.data[0] + static_cast<std::ptrdiff_t>(y) * current.linesize[0];
        const auto* b = previous.data[0] + static_cast<std::ptrdiff_t>(y) * previous.linesize[0];
        for (int x = 0; x < current.width; ++x) {
            difference += std::abs(a[x] - b[x]);
        }
    }
    return static_cast<double>(difference) / (static_cast<double>(current.width) * current.height);
}

} // namespace

void read_active_pixels(const AVFrame& frame, std::vector<std::uint8_t>& pixels,
                        std::vector<std::uint32_t>& scratch)
{
    active_pixels(frame, pixels, scratch);
}

bool within_native_quantization(const AVFrame& current, const AVFrame& previous)
{
    if (current.format != previous.format || current.width != previous.width ||
        current.height != previous.height || current.width < 1 || current.height < 1)
        return false;
    const auto* format = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(current.format));
    constexpr auto unsupported = AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_BAYER |
        AV_PIX_FMT_FLAG_BITSTREAM | AV_PIX_FMT_FLAG_FLOAT | AV_PIX_FMT_FLAG_HWACCEL;
    if (!format || !format->nb_components || (format->flags & unsupported))
        return false;

    const std::uint8_t* a[] = {current.data[0], current.data[1], current.data[2], current.data[3]};
    const std::uint8_t* b[] = {previous.data[0], previous.data[1], previous.data[2], previous.data[3]};
    std::vector<std::uint16_t> first, second;
    for (int component = 0; component < format->nb_components; ++component) {
        const auto& sample = format->comp[component];
        const int plane = sample.plane;
        if (sample.depth < 8 || sample.depth > 16 || !a[plane] || !b[plane])
            return false;
        const bool chroma = chroma_component(component);
        const int width = component_extent(current.width, chroma ? format->log2_chroma_w : 0);
        const int height = component_extent(current.height, chroma ? format->log2_chroma_h : 0);
        const bool alpha = (format->flags & AV_PIX_FMT_FLAG_ALPHA) && component == format->nb_components - 1;
        const int maximum = alpha ? 0 : 1;
        const auto within_limit = [maximum](auto x, auto y) {
            return std::abs(int(x) - int(y)) <= maximum;
        };
        if (sample.depth == 8 && sample.step == 1 && !sample.shift && !sample.offset) {
            for (int y = 0; y < height; ++y) {
                const auto* row = a[plane] + std::ptrdiff_t(y) * current.linesize[plane];
                const auto* other = b[plane] + std::ptrdiff_t(y) * previous.linesize[plane];
                if (!std::equal(row, row + width, other, within_limit))
                    return false;
            }
        } else {
            first.resize(width);
            second.resize(width);
            for (int y = 0; y < height; ++y) {
                av_read_image_line2(first.data(), a, current.linesize, format, 0, y, component, width, 0, 2);
                av_read_image_line2(second.data(), b, previous.linesize, format, 0, y, component, width, 0, 2);
                if (!std::equal(first.begin(), first.end(), second.begin(), within_limit))
                    return false;
            }
        }
    }
    return true;
}

bool LumaRaster::convert(const AVFrame& frame, bool reconfigure, FramePtr& destination)
{
    const auto format = static_cast<AVPixelFormat>(frame.format);
    if (!sws_isSupportedInput(format)) {
        return false;
    }
    const int width = std::min(requested_width, frame.width);
    const int height = std::max<std::int64_t>(1,
        (static_cast<std::int64_t>(frame.height) * width + frame.width / 2) / frame.width);

    if (reconfigure || !scaler) {
        scaler.reset(sws_getContext(frame.width, frame.height, format, width, height,
                                    AV_PIX_FMT_GRAY8, SWS_AREA, nullptr, nullptr, nullptr));
        if (!scaler) {
            throw std::runtime_error("Cannot initialize the luminance conversion.");
        }
        int *input_coefficients, *output_coefficients;
        int range, output_range, brightness, contrast, saturation;
        if (sws_getColorspaceDetails(scaler.get(), &input_coefficients, &range,
                                     &output_coefficients, &output_range,
                                     &brightness, &contrast, &saturation) >= 0) {
            if (frame.color_range != AVCOL_RANGE_UNSPECIFIED) {
                range = frame.color_range == AVCOL_RANGE_JPEG;
            }
            const auto* coefficients = sws_getCoefficients(coefficient_set(frame.colorspace));
            if (sws_setColorspaceDetails(scaler.get(), coefficients, range, coefficients, 1,
                                         brightness, contrast, saturation) < 0) {
                throw std::runtime_error("Cannot configure the luminance conversion.");
            }
        }
    }
    if (!destination || destination->width != width || destination->height != height) {
        destination.reset(av_frame_alloc());
        if (!destination) {
            throw std::bad_alloc();
        }
        destination->format = AV_PIX_FMT_GRAY8;
        destination->width = width;
        destination->height = height;
        if (av_frame_get_buffer(destination.get(), 32) < 0) {
            throw std::runtime_error("Cannot allocate the luminance analysis image.");
        }
    }
    if (sws_scale(scaler.get(), frame.data, frame.linesize, 0, frame.height,
                  destination->data, destination->linesize) != height) {
        throw std::runtime_error("Cannot convert a frame to luminance.");
    }
    return true;
}

void ImageMeasurements::measure(const AVFrame& frame, FrameMeasurements& measurements, bool measure_luma)
{
    const Layout layout{frame.width, frame.height, frame.format};
    const Color color{frame.color_range, frame.colorspace, frame.color_primaries,
                      frame.color_trc, frame.chroma_location};
    measurements.image_layout_changed = has_previous && layout != previous_layout;
    const bool conversion_changed = !has_previous || measurements.image_layout_changed || color != previous_color;

    active_pixels(frame, current_pixels, component_row);
    const auto* crc_table = av_crc_get_table(AV_CRC_32_IEEE_LE);
    measurements.checksum = ~av_crc(crc_table, ~std::uint32_t{0}, current_pixels.data(), current_pixels.size());

    if (has_previous) {
        measurements.pixel_identical = !measurements.image_layout_changed
            && measurements.checksum == previous_checksum && current_pixels == previous_pixels;
    }

    if (measure_luma) {
        if (measurements.pixel_identical.value_or(false) && !conversion_changed && previous_luma) {
            measurements.mean_luma_difference = 0.0;
        } else if (luma.convert(frame, conversion_changed, current_luma)) {
            if (previous_luma && !measurements.image_layout_changed) {
                measurements.mean_luma_difference = mean_luma_difference(*current_luma, *previous_luma);
            }
            previous_luma.swap(current_luma);
        } else {
            previous_luma.reset();
            luma.reset();
        }
    }

    previous_pixels.swap(current_pixels);
    previous_checksum = measurements.checksum;
    previous_layout = layout;
    previous_color = color;
    has_previous = true;
}

} // namespace cliprepair
