// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "repair_internal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

extern "C" {
#include <libavutil/pixfmt.h>
}

namespace cliprepair::repair_detail {

std::array<std::uint8_t, 128> luma_cells(const AVFrame& frame, unsigned columns, unsigned rows)
{
    require(frame.format == AV_PIX_FMT_GRAY8 && frame.width > 0 && frame.height > 0 &&
            columns && rows && columns * rows == 128, "Invalid structural raster.");
    std::array<std::uint8_t, 128> cells{};
    for (unsigned y = 0; y < rows; ++y) {
        const auto top = y * frame.height / rows;
        const auto end_y = std::max(top + 1, (y + 1) * frame.height / rows);
        for (unsigned x = 0; x < columns; ++x) {
            const auto left = x * frame.width / columns;
            const auto end_x = std::max(left + 1, (x + 1) * frame.width / columns);
            std::uint64_t total = 0;
            const auto count = (end_y - top) * (end_x - left);
            for (auto line = top; line < end_y; ++line) {
                const auto* row = frame.data[0] + std::ptrdiff_t(line) * frame.linesize[0];
                for (auto column = left; column < end_x; ++column)
                    total += row[column];
            }
            cells[y * columns + x] = (total + count / 2) / count;
        }
    }
    return cells;
}

FrameSignature structural_signature(const AVFrame& frame)
{
    const auto cells = luma_cells(frame, 16, 8);
    FrameSignature result;
    for (unsigned tile = 0; tile < 4; ++tile) {
        const auto base = (tile / 2) * 64 + (tile % 2) * 8;
        const auto value = [&](unsigned x, unsigned y) { return int(cells[base + y * 16 + x]); };
        int minimum = 255, maximum = 0;
        for (unsigned y = 0; y < 4; ++y) {
            for (unsigned x = 0; x < 8; ++x) {
                minimum = std::min(minimum, value(x, y));
                maximum = std::max(maximum, value(x, y));
            }
        }
        const int cutoff = std::max(4, (maximum - minimum + 11) / 12);
        unsigned bit = 0;
        const auto edge = [&](int delta) {
            if (std::abs(delta) >= cutoff) {
                result.valid[tile] |= std::uint64_t{1} << bit;
                if (delta > 0) result.positive[tile] |= std::uint64_t{1} << bit;
            }
            ++bit;
        };
        for (unsigned y = 0; y < 4; ++y)
            for (unsigned x = 0; x < 7; ++x)
                edge(value(x + 1, y) - value(x, y));
        for (unsigned y = 0; y < 3; ++y)
            for (unsigned x = 0; x < 8; ++x)
                edge(value(x, y + 1) - value(x, y));
    }
    return result;
}

namespace {

// Use the strongest two independent image tiles so an overlay can obscure others.
double distance(const FrameSignature& a, const FrameSignature& b)
{
    std::array<double, 4> distances{1, 1, 1, 1};
    for (size_t i = 0; i < 4; ++i) {
        const auto shared = a.valid[i] & b.valid[i];
        const auto count = std::popcount(shared);
        if (count >= 12)
            distances[i] = double(std::popcount((a.positive[i] ^ b.positive[i]) & shared)) / count;
    }
    std::ranges::sort(distances);
    return distances[1];
}

}

Correspondence compare(std::span<const FrameSignature> original, std::span<const FrameSignature> target)
{
    Correspondence result;
    const auto size = target.size();
    require(original.size() == size && size, "Incomplete correspondence inputs.");
    unsigned thirds = 0;
    size_t consecutive_displaced = 0;
    int direction = 0;
    bool conflict = false;
    for (size_t i = 0; i < size; ++i) {
        const double aligned = distance(original[i], target[i]);
        const auto first = i < 4 ? 0 : i - 4;
        const auto end = std::min(size, i + 5);
        double earlier = 1, later = 1;
        bool varying = false;
        for (auto other = first; other < end; ++other) {
            if (other == i)
                continue;
            const auto d = distance(original[other], target[i]);
            auto& closest = other < i ? earlier : later;
            closest = std::min(closest, d);
            varying |= distance(original[other], original[i]) >= .24;
        }
        const bool anchor = aligned <= .12 && varying && aligned <= std::min(earlier, later) + .04;
        if (anchor) {
            ++result.anchors;
            thirds |= 1u << (i * 3 / size);
        } else {
            ++result.unverified;
            if (result.unverified_ranges.empty() || result.unverified_ranges.back().second != i)
                result.unverified_ranges.emplace_back(i, i + 1);
            else
                ++result.unverified_ranges.back().second;
        }

        const int displacement = aligned >= .28 && std::min(earlier, later) <= .10 &&
            std::abs(earlier - later) >= .12 && varying ? (earlier < later ? -1 : 1) : 0;
        if (displacement) {
            ++result.displaced;
            consecutive_displaced = direction == displacement ? consecutive_displaced + 1 : 1;
            conflict |= consecutive_displaced >= 3;
        } else {
            consecutive_displaced = 0;
        }
        direction = displacement;
    }
    result.status = conflict ? Correspondence::Status::conflict :
        result.anchors >= 8 && std::popcount(thirds) >= 2 ? Correspondence::Status::supported :
        Correspondence::Status::inconclusive;
    return result;
}

std::string_view name(Correspondence::Status status)
{
    switch (status) {
    case Correspondence::Status::exact: return "exact";
    case Correspondence::Status::supported: return "supported";
    case Correspondence::Status::inconclusive: return "inconclusive";
    case Correspondence::Status::conflict: return "conflict";
    case Correspondence::Status::declared: return "operator-declared";
    }
    return "inconclusive";
}

}
