// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

namespace cliprepair {

struct ProgressUpdate {
    std::string_view phase;
    double seconds = 0;
    std::optional<std::uint64_t> frames, total;
    std::optional<double> fraction;
    bool finished = false;
    std::optional<std::uint64_t> bytes;
};

// Called synchronously on the calling thread. The phase name has static storage.
using ProcessingProgress = std::function<void(const ProgressUpdate&)>;

}
