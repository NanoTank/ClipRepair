// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/analysis.hpp>
#include <cliprepair/progress.hpp>

#include <algorithm>
#include <chrono>
#include <stdexcept>

extern "C" {
#include <libavutil/cpu.h>
}

namespace cliprepair {

inline constexpr unsigned maximum_threads = 64;

inline unsigned thread_budget(unsigned requested)
{
    if (requested > maximum_threads)
        throw std::invalid_argument("The thread budget must be auto or 1–64.");
    return requested ? requested : std::clamp(unsigned(std::max(1, av_cpu_count())), 1u, maximum_threads);
}

inline unsigned scan_decoder_threads(unsigned budget)
{
    // Leave room for the ordered frame consumer while the decoder is running.
    return budget > 1 ? std::min(budget - 1, 16u) : 1;
}

struct EncodingThreads {
    unsigned decoder, filter, encoder;
};

inline EncodingThreads encoding_threads(unsigned budget, bool lookahead = false)
{
    // The selection and timestamp filters evaluate ordered frame state.
    const unsigned decoder = std::clamp(budget / 3, 1u, 16u);
    const unsigned reserved = decoder + 1 + unsigned(lookahead);
    return {decoder, 1, budget > reserved ? budget - reserved : 1};
}

inline unsigned ffv1_slices(unsigned threads, int width, int height)
{
    const auto pixels = std::int64_t(width) * height;
    if (threads >= 16 && pixels >= 1920 * 1080 && std::min(width, height) >= 128)
        return 16;
    if (threads >= 9 && pixels >= 1280 * 720 && std::min(width, height) >= 96)
        return 9;
    return 0; // Use the encoder's default slice layout.
}

class Phase {
public:
    Phase(const ProcessingProgress& progress, std::string_view name,
          std::optional<std::uint64_t> total = {}) : observer(progress), fixed_total(total.has_value())
    {
        event.phase = name;
        event.total = total;
        if (observer)
            observer(event);
    }

    void update(std::uint64_t frames, std::optional<std::uint64_t> reported_frames = {},
                std::optional<double> fraction = {})
    {
        if (!observer)
            return;
        event.frames = frames;
        const auto now = Clock::now();
        if (now - last < std::chrono::milliseconds(400))
            return;
        last = now;
        if (!event.total)
            event.total = reported_frames;
        event.fraction = fraction;
        event.seconds = std::chrono::duration<double>(now - start).count();
        observer(event);
    }

    void decoded(const VideoSource& source, std::uint64_t frames, std::optional<double> elapsed)
    {
        std::optional<double> fraction;
        if (elapsed && source.duration_seconds && *source.duration_seconds > 0)
            fraction = *elapsed / *source.duration_seconds;
        update(frames, source.reported_frames, fraction);
    }

    void finish(std::optional<std::uint64_t> bytes = {})
    {
        if (!observer)
            return;
        event.seconds = std::chrono::duration<double>(Clock::now() - start).count();
        if (!fixed_total)
            event.total = event.frames;
        event.fraction.reset();
        event.finished = true;
        event.bytes = bytes;
        observer(event);
    }

private:
    using Clock = std::chrono::steady_clock;
    const ProcessingProgress& observer;
    const bool fixed_total;
    const Clock::time_point start = Clock::now();
    Clock::time_point last = start;
    ProgressUpdate event{};
};

}
