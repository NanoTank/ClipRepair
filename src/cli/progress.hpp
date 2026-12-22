// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/progress.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace cliprepair::cli {

inline unsigned parse_threads(std::string_view input, bool legacy_zero = false)
{
    if (input == "auto" || (legacy_zero && input == "0"))
        return 0;
    unsigned threads = 0;
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), threads);
    if (error != std::errc{} || end != input.data() + input.size() || threads < 1 || threads > 64)
        throw std::invalid_argument("--threads requires auto or an integer from 1 to 64.");
    return threads;
}

inline void print_progress(const ProgressUpdate& event)
{
    std::ostringstream line;
    line.imbue(std::locale::classic());
    line << event.phase;
    if (!event.finished && !event.frames) {
        std::cerr << event.phase << " started\n";
        return;
    }
    line << (event.finished ? " completed" : "") << " | " << std::fixed << std::setprecision(3)
         << event.seconds << " s";
    if (event.bytes)
        line << " | " << *event.bytes << " bytes";
    if (event.frames) {
        line << " | " << *event.frames;
        if (event.total)
            line << '/' << *event.total;
        line << " frames";
        if (event.seconds > 0)
            line << " | " << std::setprecision(1) << *event.frames / event.seconds << " FPS";
        auto fraction = event.fraction;
        if (event.total && *event.total > 0)
            fraction = double(*event.frames) / *event.total;
        const bool complete = event.finished && (!event.total || *event.frames == *event.total);
        if (complete)
            fraction = 1.0;
        if (fraction && std::isfinite(*fraction) && *fraction >= 0) {
            const auto part = std::min(*fraction, complete ? 1.0 : 0.999);
            line << " | " << std::setprecision(1) << 100 * part << '%';
            const double eta = part > 0 ? event.seconds * (1 - part) / part : 0;
            if (complete || (!event.finished && part > 0 && *fraction < 1 && std::isfinite(eta)))
                line << " | ETA " << std::setprecision(0) << eta << " s";
        }
    }
    std::cerr << line.str() << '\n';
}

}
