// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: LGPL-3.0-or-later

#include <cliprepair/plugin.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace {

struct Measurement {
    unsigned block = 0;
    double mean = 0, peak = 0, cap = 0;
    std::vector<double> blocks;
};

cr_status create(const cr_provider_v1* host, void** instance) noexcept try
{
    auto state = std::make_unique<Measurement>();
    double block;
    if (host->parameter(host->context, "block", CR_U32, &block) != CR_OK ||
        host->parameter(host->context, "mean_limit", CR_F64, &state->mean) != CR_OK ||
        host->parameter(host->context, "peak_limit", CR_F64, &state->peak) != CR_OK ||
        host->parameter(host->context, "noise_cap", CR_F64, &state->cap) != CR_OK) {
        return CR_INVALID;
    }
    state->block = static_cast<unsigned>(block);
    *instance = state.release();
    return CR_OK;
} catch (...) {
    return CR_FAILED;
}

cr_status measure(void* instance, const cr_provider_v1* host, uint64_t index) noexcept try
{
    if (!index)
        return host->publish(host->context, CR_KEY_PAIR, 1, CR_PAIR, nullptr, 0);

    cr_pair_v1 pair{};
    pair.index = index;
    cr_block input{};
    const auto status = host->get(host->context, CR_KEY_RASTER, 1, CR_RASTER, index - 1, 2, &input);
    if (status == CR_MISSING)
        return host->publish(host->context, CR_KEY_PAIR, 1, CR_PAIR, &pair, 1);
    if (status != CR_OK || input.count != 2)
        return CR_INVALID;

    const auto* rasters = static_cast<const cr_raster_v1*>(input.data);
    const auto& a = rasters[0];
    const auto& b = rasters[1];
    if (a.index != index - 1 || b.index != index || !a.pixels || !b.pixels ||
        !a.width || !a.height || a.width > 8192 || a.height > 8192 ||
        a.width != b.width || a.height != b.height || a.stride < a.width || b.stride < b.width) {
        return CR_INVALID;
    }

    auto& state = *static_cast<Measurement*>(instance);
    auto& values = state.blocks;
    values.clear();
    uint64_t total = 0;
    for (unsigned y = 0; y < a.height; y += state.block) {
        for (unsigned x = 0; x < a.width; x += state.block) {
            const unsigned width = std::min(state.block, a.width - x);
            const unsigned height = std::min(state.block, a.height - y);
            unsigned sum = 0;
            for (unsigned row = 0; row < height; ++row) {
                const auto* p = a.pixels + size_t(y + row) * a.stride + x;
                const auto* q = b.pixels + size_t(y + row) * b.stride + x;
                for (unsigned column = 0; column < width; ++column)
                    sum += std::abs(int(p[column]) - int(q[column]));
            }
            const double mad = double(sum) / (width * height);
            values.push_back(mad);
            total += sum;
            pair.peak = std::max(pair.peak, mad);
        }
    }

    const auto quantile = [&](double q) {
        const auto position = values.begin() + size_t(q * (values.size() - 1));
        std::nth_element(values.begin(), position, values.end());
        return *position;
    };
    pair.p20 = quantile(.2);
    pair.p50 = quantile(.5);
    pair.p90 = quantile(.9);
    pair.p99 = quantile(.99);
    pair.mean = double(total) / (size_t(a.width) * a.height);
    pair.excess = pair.peak - pair.p20;
    const double threshold = state.peak + std::min(pair.p20, state.cap);
    pair.changed_fraction = double(std::ranges::count_if(values, [&](double v) { return v > threshold; }))
        / values.size();
    pair.candidate = pair.mean <= state.mean && pair.peak <= threshold;
    pair.valid = 1;
    return host->publish(host->context, CR_KEY_PAIR, 1, CR_PAIR, &pair, 1);
} catch (...) {
    host->error(host->context, "A01 measurement failed.");
    return CR_FAILED;
}

void destroy(void* instance) noexcept { delete static_cast<Measurement*>(instance); }

constexpr const char* groups[] = {"duplicate-frames"};
constexpr cr_data_spec inputs[] = {{CR_KEY_RASTER, 1, CR_RASTER, 0}};
constexpr cr_data_spec outputs[] = {{CR_KEY_PAIR, 1, CR_PAIR, 0}};
constexpr cr_parameter parameters[] = {
    {"block", CR_U32, 8, 1, 256, "Block edge in pixels."},
    {"mean_limit", CR_F64, 2, 0, 255, "Maximum whole-raster mean difference."},
    {"peak_limit", CR_F64, 4, 0, 255, "Base maximum block difference."},
    {"noise_cap", CR_F64, 2, 0, 255, "Maximum addition from the p20 noise estimate."}
};
constexpr cr_plugin_v1 descriptor{
    sizeof(cr_plugin_v1), CR_ABI_V1, "nanotank.a01", "Adaptive Block Difference", "0.1.0", "NanoTank",
    "Measures adjacent gray8 frames in blocks.", groups, 1, CR_STREAM, CR_REENTRANT | CR_STATEFUL,
    100, 1, 0, 1, inputs, outputs, 1, 1, parameters, 4, create, measure, destroy
};
}

extern "C" CR_EXPORT const cr_plugin_v1* cliprepair_algorithm_query(uint32_t abi, uint32_t size)
{
    return abi == CR_ABI_V1 && size >= sizeof(cr_provider_v1) ? &descriptor : nullptr;
}
