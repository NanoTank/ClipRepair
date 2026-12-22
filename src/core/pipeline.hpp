// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/detection.hpp>

#include <memory>
#include <span>

namespace cliprepair {

class Pipeline {
public:
    explicit Pipeline(DetectionResult&);
    ~Pipeline();
    bool needs_raster() const;
    void frame(std::span<const cr_raster_v1>);
    bool unchanged_raster() const;
    void finish();

private:
    struct State;
    std::unique_ptr<State> state;
};

}
