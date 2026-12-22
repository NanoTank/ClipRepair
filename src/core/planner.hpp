// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/detection.hpp>

namespace cliprepair {

void validate_detection(const DetectionResult&);
RepairPlan make_repair_plan(const DetectionResult&);
bool complete_partition(const RepairPlan&, std::size_t count);
bool compatible_duration(std::size_t input, Rational input_rate, std::size_t output, Rational output_rate);

}
