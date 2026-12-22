// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "planner.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace cliprepair {
namespace {

bool valid_model(cr_model_v1 m)
{
    if (m.kind < CR_FIXED || m.kind > CR_RATIONAL || m.period < 2 || m.period > 20000 ||
        m.phase >= m.period || !m.kept || m.kept >= m.period)
        return false;
    switch (m.kind) {
    case CR_FIXED: return m.kept == m.period - 1;
    case CR_ALTERNATING: return m.period % 2 && m.kept == m.period / 2;
    case CR_RATIONAL: return std::gcd(m.period, m.kept) == 1;
    default: return false;
    }
}

bool scalar(double value, double minimum, double maximum)
{
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

bool valid_cadence(const cr_cadence_v1& c)
{
    return (c.model.kind ? valid_model(c.model) : !c.supported) && scalar(c.score, -1, 1) &&
        scalar(c.margin, 0, 2) && scalar(c.exact_margin, 0, 2) && scalar(c.phase_margin, 0, 3) &&
        c.supported <= 1 && c.rational_search <= 1 && c.ratio_ambiguous <= 1 && c.phase_ambiguous <= 1;
}

using Wide = __int128_t;
Wide magnitude(Wide v) { return v < 0 ? -v : v; }

bool positive(Rational r) { return r.numerator > 0 && r.denominator > 0; }

Rational reduced(int numerator, int denominator)
{
    const int divisor = std::gcd(numerator, denominator);
    return {numerator / divisor, denominator / divisor};
}

std::optional<Rational> infer_cfr(const DetectionResult& result)
{
    const auto& frames = result.frames;
    const auto& source = result.decoded.source;
    const auto time = source.time_base;
    if (frames.size() < 3 || !positive(time) || !(frames.front().flags & CR_HAS_PTS) ||
        (source.reported_frames && *source.reported_frames != frames.size()))
        return std::nullopt;
    const Wide origin = frames.front().pts;
    const auto matches = [&](Rational rate) {
        if (!positive(rate))
            return false;
        const Wide ticks_denominator = Wide{rate.numerator} * time.numerator;
        const Wide ticks_numerator = Wide{rate.denominator} * time.denominator;
        if (ticks_numerator <= ticks_denominator)
            return false;

        // A muxer may round each frame boundary by a single source tick.
        std::int64_t last = frames.front().pts;
        for (const auto& frame : frames) {
            constexpr auto unsafe = CR_DECODE_WARNING | CR_LAYOUT_CHANGE | CR_INTERLACED | CR_TIMESTAMP_CONFLICT;
            if (!(frame.flags & CR_HAS_PTS) || (frame.flags & unsafe) || (frame.index && frame.pts <= last) ||
                magnitude((Wide{frame.pts} - origin) * ticks_denominator - frame.index * ticks_numerator) >
                    ticks_denominator ||
                ((frame.flags & CR_HAS_DURATION) &&
                 magnitude(frame.duration * ticks_denominator - ticks_numerator) > ticks_denominator))
                return false;
            last = frame.pts;
        }
        const auto& end = frames.back();
        return (end.flags & CR_HAS_DURATION) &&
            magnitude((Wide{end.pts} - origin + end.duration) * ticks_denominator - frames.size() * ticks_numerator)
                <= ticks_denominator;
    };
    const bool nominal = source.nominal_frame_rate && matches(*source.nominal_frame_rate);
    const bool average = source.average_frame_rate && matches(*source.average_frame_rate);
    if (!nominal && !average)
        return std::nullopt;
    if (nominal && average) {
        const auto a = *source.nominal_frame_rate;
        const auto b = *source.average_frame_rate;
        if (Wide{a.numerator} * b.denominator != Wide{b.numerator} * a.denominator)
            return std::nullopt;
    }
    const auto rate = nominal ? *source.nominal_frame_rate : *source.average_frame_rate;
    return reduced(rate.numerator, rate.denominator);
}

std::optional<Rational> corrected_rate(Rational input, cr_model_v1 model)
{
    const std::int64_t numerator = std::int64_t(input.numerator) * model.kept;
    const std::int64_t denominator = std::int64_t(input.denominator) * model.period;
    const auto common = std::gcd(numerator, denominator);
    if (numerator / common > std::numeric_limits<int>::max() || denominator / common > std::numeric_limits<int>::max())
        return std::nullopt;
    return Rational{int(numerator / common), int(denominator / common)};
}

bool covered(const DetectionResult& result)
{
    std::uint64_t cursor = 1;
    bool supported = false;
    for (const auto& window : result.validation) {
        if (window.first != cursor || (window.status != CR_SUPPORTS && window.status != CR_UNINFORMATIVE))
            return false;
        cursor = window.end;
        supported |= window.status == CR_SUPPORTS;
    }
    return cursor == result.frames.size() && supported;
}

}

void validate_detection(const DetectionResult& result)
{
    const auto count = result.frames.size();
    if (!count || count > maximum_frames || result.decoded.frames.size() != count ||
        result.sha256.size() != 64 || result.sha256.find_first_not_of("0123456789abcdef") != std::string::npos ||
        !result.decoded.source.file_size || !positive(result.decoded.source.time_base))
        throw std::runtime_error("Invalid analysis source, coverage or SHA-256.");
    for (size_t i = 0; i < count; ++i)
        if (result.frames[i].index != i)
            throw std::runtime_error("Invalid decoded frame index.");
    if (!result.pairs.empty() && result.pairs.size() != count - 1)
        throw std::runtime_error("Incomplete A01 comparison data.");
    for (size_t i = 0; i < result.pairs.size(); ++i) {
        const auto& p = result.pairs[i];
        if (p.index != i + 1 || p.valid > 1 || p.candidate > p.valid ||
            !scalar(p.mean, 0, 255) || !scalar(p.peak, 0, 255) || !scalar(p.excess, 0, 255) ||
            !scalar(p.changed_fraction, 0, 1) || !scalar(p.p20, 0, p.peak) ||
            !scalar(p.p50, p.p20, p.peak) || !scalar(p.p90, p.p50, p.peak) || !scalar(p.p99, p.p90, p.peak))
            throw std::runtime_error("Invalid A01 comparison data.");
    }
    if (result.cadence && !valid_cadence(*result.cadence))
        throw std::runtime_error("Invalid A05 cadence model.");
    std::uint64_t last = 1;
    for (const auto& w : result.validation) {
        if (w.first != last || w.end <= w.first || w.end > count ||
            w.status > CR_CONTRADICTS || !scalar(w.score, -1, 1))
            throw std::runtime_error("Invalid A05 validation window.");
        last = w.end;
    }
    std::vector<bool> visited(result.validation.size());
    for (const auto window : result.discovery) {
        if (window >= visited.size() || visited[window])
            throw std::runtime_error("Invalid A05 discovery order.");
        visited[window] = true;
    }
    if (result.alternatives.size() > 8 || result.history.size() > result.discovery.size())
        throw std::runtime_error("Invalid A05 result size.");
    for (const auto& a : result.alternatives)
        if (!valid_model(a.model) || !scalar(a.score, -1, 1) || !scalar(a.disagreement, 0, 1))
            throw std::runtime_error("Invalid A05 alternative.");
    for (const auto& history : result.history)
        if (!valid_cadence(history))
            throw std::runtime_error("Invalid A05 history.");
    for (const auto& field : result.additional_measurements)
        if (!std::ranges::all_of(field.values, [](double value) { return std::isfinite(value); }))
            throw std::runtime_error("Nonfinite plugin measurement.");
}

bool complete_partition(const RepairPlan& plan, size_t count)
{
    if (plan.keep.empty() || plan.keep.front() != 0 || plan.remove.empty() ||
        plan.keep.size() + plan.remove.size() != count)
        return false;
    auto kept = plan.keep.begin();
    auto removed = plan.remove.begin();
    for (size_t i = 0; i < count; ++i) {
        if (kept != plan.keep.end() && *kept == i)
            ++kept;
        else if (removed != plan.remove.end() && *removed == i)
            ++removed;
        else
            return false;
    }
    return kept == plan.keep.end() && removed == plan.remove.end();
}

bool compatible_duration(size_t input, Rational source, size_t output, Rational target)
{
    if (!input || !output || !positive(source) || !positive(target))
        return false;
    // Allow at most one output frame at the boundary, with exact rational arithmetic.
    return magnitude(Wide{input} * source.denominator * target.numerator -
                     Wide{output} * target.denominator * source.numerator) <=
           Wide{target.denominator} * source.numerator;
}

RepairPlan make_repair_plan(const DetectionResult& result)
{
    RepairPlan plan;
    plan.input_rate = infer_cfr(result);
    plan.cfr = plan.input_rate.has_value();
    plan.zero_origin = !result.frames.empty() && (result.frames.front().flags & CR_HAS_PTS) &&
        result.frames.front().pts == 0 && result.decoded.source.start_pts.value_or(0) == 0;
    if (!plan.cfr)
        plan.reasons.emplace_back("Progressive CFR with a complete relative presentation timeline could not be established.");
    if (!plan.zero_origin)
        plan.reasons.emplace_back("Standalone export requires a verified zero video origin to preserve stream timing.");
    if (result.settings.algorithm != "auto" || !result.cadence || !result.cadence->supported ||
        !covered(result) || result.pairs.size() + 1 != result.frames.size() ||
        std::ranges::any_of(result.pairs, [](const auto& pair) { return !pair.valid; })) {
        plan.reasons.emplace_back("A supported global cadence with full comparison coverage is required.");
        return plan;
    }

    const auto model = result.cadence->model;
    if (plan.input_rate)
        plan.output_rate = corrected_rate(*plan.input_rate, model);
    const auto count = result.frames.size();
    std::vector<bool> expected(count), drop(count), candidate(count);
    for (std::uint32_t i = 1; i < count; ++i) {
        expected[i] = cr_model_duplicates(model, i);
        const auto& pair = result.pairs[i - 1];
        candidate[i] = pair.candidate && !(result.frames[i].flags & CR_COLOR_MOTION);
        drop[i] = expected[i] && candidate[i];
        if (expected[i] && !candidate[i])
            plan.conflicts.push_back(i);
    }
    const auto contrast = [&](unsigned a, unsigned b) {
        return (result.pairs[a - 1].mean + .003) / (result.pairs[b - 1].mean + .003);
    };
    for (size_t index = 0; index < plan.conflicts.size(); ++index) {
        const auto i = plan.conflicts[index];
        if (i == 1) {
            plan.corrections.push_back({i, std::nullopt, 0});
            continue;
        }
        const bool isolated = (!index || i - plan.conflicts[index - 1] > 2) &&
            (index + 1 == plan.conflicts.size() || plan.conflicts[index + 1] - i > 2);
        unsigned adjacent = 0;
        unsigned options = 0;
        for (auto neighbor : {i - 1, i + 1}) {
            if (neighbor < count && !expected[neighbor] && !drop[neighbor] && candidate[neighbor] &&
                contrast(i, neighbor) >= 8) {
                adjacent = neighbor;
                ++options;
            }
        }
        if (isolated && options == 1) {
            drop[adjacent] = true;
            plan.corrections.push_back({i, adjacent, contrast(i, adjacent)});
        } else {
            plan.unresolved.push_back(i);
        }
    }

    size_t tail = count;
    while (tail > 1 && candidate[tail - 1])
        --tail;
    if (count - tail <= (3 * model.period + model.kept - 1) / model.kept) {
        for (size_t i = tail; i < count; ++i)
            if (!drop[i])
                plan.terminal_alternative.push_back(i);
        if (plan.terminal_alternative.size() < 2)
            plan.terminal_alternative.clear();
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        (drop[i] ? plan.remove : plan.keep).push_back(i);
        plan.preserved_off_model += candidate[i] && !expected[i] && !drop[i];
    }
    if (!complete_partition(plan, count))
        throw std::runtime_error("Invalid repair plan partition.");

    plan.endpoint_compatible = plan.input_rate && plan.output_rate &&
        compatible_duration(count, *plan.input_rate, plan.keep.size(), *plan.output_rate);
    if (!plan.endpoint_compatible)
        plan.reasons.emplace_back("Proposed output duration or rational rate is unsupported.");
    const auto review = [&](bool required, const char* reason) {
        if (required) {
            plan.review_required = true;
            plan.reasons.emplace_back(reason);
        }
    };
    review(!plan.unresolved.empty(), "Unresolved model conflicts; conflicting frames were retained.");
    review(result.cadence->ratio_ambiguous, "Near-tied rational ratios require justified selection and review.");
    review(result.cadence->phase_ambiguous, "Near-tied phases require review.");
    review(!plan.corrections.empty(), "Local boundary corrections require review.");
    review(!plan.terminal_alternative.empty(), "Optional terminal padding requires review.");
    review(std::ranges::any_of(result.validation, [](const auto& w) { return w.status == CR_UNINFORMATIVE; }),
           "Uninformative windows require review.");
    return plan;
}

}
