// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/plugin.h>

#include <cstdint>
#include <span>
#include <string>

namespace cliprepair {

// The cadence model, frame count and sorted keep indices must have been validated.
std::string frame_selection(std::span<const std::uint32_t> keep_indices, std::uint32_t count, cr_model_v1 model);

}
