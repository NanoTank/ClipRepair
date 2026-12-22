// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: LGPL-3.0-or-later

#include <cliprepair/plugin.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <map>
#include <memory>
#include <numbers>
#include <numeric>
#include <random>
#include <set>
#include <span>
#include <vector>

namespace {

struct Settings {
    unsigned window, max_period, seed, max_denominator, full;
};

struct Ranking {
    double score;
    cr_model_v1 model;
    double next_phase = -1;
};

struct Stats {
    double total = 0, squares = 0;
    size_t count = 0;

    void add(double value)
    {
        total += value;
        squares += value * value;
        ++count;
    }

    double variance_sum() const { return count ? squares - total * total / count : 0; }

    double correlation(size_t duplicates, double sum, bool general = false) const
    {
        const double weight = variance_sum() * duplicates * (1.0 - double(duplicates) / count);
        const double denominator = std::sqrt(std::max(0., weight));
        if (general ? denominator <= 1e-12 : weight <= 1e-12)
            return 0;
        return std::clamp((sum - duplicates * total / count) / denominator, -1., 1.);
    }
};

struct Window {
    size_t begin, end;
    Stats stats;
    bool informative;
};

struct Evidence {
    std::vector<double> differences, features;
    std::vector<Window> windows;

    Evidence(std::span<const cr_pair_v1> pairs, unsigned width)
    {
        std::vector<double> logs, prefix{0};
        for (const auto& pair : pairs) {
            differences.push_back(pair.mean);
            logs.push_back(std::log(pair.mean + .003));
        }
        for (size_t i = 0; i < logs.size() + 16; ++i) {
            const size_t j = i < 8 ? 0 : std::min(logs.size() - 1, i - 8);
            prefix.push_back(prefix.back() + logs[j]);
        }
        for (size_t i = 0; i < logs.size(); ++i)
            features.push_back(std::clamp((prefix[i + 17] - prefix[i]) / 17 - logs[i], -4., 4.));

        for (size_t begin = 0; begin < logs.size();) {
            size_t end = std::min(logs.size(), begin + width);
            if (logs.size() - end < 60)
                end = logs.size();
            Window window{begin, end, {}, false};
            for (size_t i = begin; i < end; ++i)
                window.stats.add(features[i]);
            if (window.stats.count >= 60 && window.stats.variance_sum() >= .04 * window.stats.count) {
                std::vector<double> values(differences.begin() + begin, differences.begin() + end);
                const auto p75 = values.begin() + (3 * (values.size() - 1)) / 4;
                std::nth_element(values.begin(), p75, values.end());
                window.informative = *p75 >= .025;
            }
            windows.push_back(window);
            begin = end;
        }
    }

    double correlation(const Window& window, cr_model_v1 model) const
    {
        size_t count = 0;
        double sum = 0;
        for (size_t i = window.begin; i < window.end; ++i) {
            if (cr_model_duplicates(model, i + 1)) {
                ++count;
                sum += features[i];
            }
        }
        return window.stats.correlation(count, sum);
    }

    std::vector<cr_window_v1> validate(cr_model_v1 model) const
    {
        std::vector<cr_window_v1> validation;
        for (const auto& window : windows) {
            const double score = window.informative ? correlation(window, model) : 0;
            uint32_t status = CR_UNINFORMATIVE;
            if (window.informative)
                status = score >= .55 ? CR_SUPPORTS : (score <= -.35 ? CR_CONTRADICTS : CR_UNRESOLVED);
            validation.push_back({window.begin + 1, window.end + 1, score, status, 0});
        }
        return validation;
    }
};

bool supports(std::span<const cr_window_v1> windows)
{
    return std::ranges::any_of(windows, [](const auto& w) { return w.status == CR_SUPPORTS; }) &&
        std::ranges::all_of(windows, [](const auto& w) {
            return w.status == CR_SUPPORTS || w.status == CR_UNINFORMATIVE;
        });
}

void rank(std::vector<Ranking>& candidates)
{
    std::ranges::stable_sort(candidates, std::greater{}, &Ranking::score);
}

struct Residues {
    std::vector<size_t> counts;
    std::vector<double> sums;

    explicit Residues(size_t period) : counts(period), sums(period) {}
    void add(size_t residue, double value)
    {
        ++counts[residue];
        sums[residue] += value;
    }
};

class LegacySearch {
public:
    LegacySearch(const Evidence& evidence, unsigned limit) : data(evidence), maximum(limit)
    {
        for (unsigned p = 2; p <= maximum; ++p)
            fixed.emplace_back(p);
    }

    void add(unsigned id)
    {
        const auto& w = data.windows[id];
        if (!w.informative)
            return;
        chosen.push_back(id);
        for (size_t i = w.begin; i < w.end; ++i) {
            const double v = data.features[i];
            statistics.add(v);
            for (unsigned p = 2; p <= maximum; ++p)
                fixed[p - 2].add((i + 1) % p, v);
        }
        for (size_t i = w.begin + 2; i + 1 < w.end; ++i) {
            const auto& x = data.differences;
            const double motion = std::min(x[i - 2], x[i + 1]);
            if (motion > .025 && (motion + .003) / (std::max(x[i - 1], x[i]) + .003) > 4)
                events.push_back(i + 1);
        }
    }

    std::vector<Ranking> discover() const
    {
        std::vector<Ranking> candidates;
        if (statistics.variance_sum() <= 1e-12)
            return candidates;
        for (unsigned p = 2; p <= maximum; ++p) {
            const auto& bins = fixed[p - 2];
            for (unsigned h = 0; h < p; ++h) {
                if (bins.counts[h] && bins.counts[h] < statistics.count)
                    candidates.push_back({statistics.correlation(bins.counts[h], bins.sums[h]),
                                          {CR_FIXED, p, p - 1, h}});
            }
        }

        auto ordered = events;
        std::ranges::sort(ordered);
        std::map<unsigned, size_t> gaps;
        for (size_t i = 0; i < ordered.size(); ++i) {
            for (size_t j = i + 1; j < std::min(i + 5, ordered.size()); ++j) {
                const auto gap = ordered[j] - ordered[i];
                if (gap > maximum && gap <= 5001 && gap % 2)
                    ++gaps[gap];
            }
        }
        for (const auto& [p, count] : popular(gaps, 12)) {
            std::map<unsigned, size_t> phases;
            for (const auto event : ordered)
                ++phases[event % p];
            for (const auto& [h, votes] : popular(phases, 3)) {
                if (votes < 3)
                    continue;
                const cr_model_v1 model{CR_ALTERNATING, p, p / 2, h};
                size_t duplicates = 0;
                double sum = 0;
                for (const auto id : chosen) {
                    const auto& w = data.windows[id];
                    for (size_t i = w.begin; i < w.end; ++i) {
                        if (cr_model_duplicates(model, i + 1)) {
                            ++duplicates;
                            sum += data.features[i];
                        }
                    }
                }
                candidates.push_back({statistics.correlation(duplicates, sum), model});
            }
        }
        rank(candidates);
        return candidates;
    }

    size_t count() const { return statistics.count; }

private:
    static std::vector<std::pair<unsigned, size_t>> popular(const std::map<unsigned, size_t>& counts,
                                                             size_t maximum)
    {
        std::vector<std::pair<unsigned, size_t>> order(counts.begin(), counts.end());
        std::ranges::stable_sort(order, std::greater{}, &std::pair<unsigned, size_t>::second);
        order.resize(std::min(order.size(), maximum));
        return order;
    }

    const Evidence& data;
    unsigned maximum;
    Stats statistics;
    std::vector<Residues> fixed;
    std::vector<unsigned> chosen;
    std::vector<size_t> events;
};

// Radix-2 Cooley-Tukey transform. Twiddle values are reset at every block.
void fft(std::span<std::complex<double>> data)
{
    const size_t count = data.size();
    for (size_t i = 1, j = 0; i < count; ++i) {
        size_t bit = count / 2;
        for (; j & bit; bit /= 2)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(data[i], data[j]);
    }
    for (size_t width = 2; width <= count; width *= 2) {
        const auto step = std::polar(1., -2 * std::numbers::pi / width);
        for (size_t start = 0; start < count; start += width) {
            std::complex<double> twiddle{1.};
            for (size_t j = start; j < start + width / 2; ++j) {
                const size_t right = j + width / 2;
                const auto contribution = data[right] * twiddle;
                data[right] = data[j] - contribution;
                data[j] += contribution;
                twiddle *= step;
            }
        }
    }
}

std::set<std::pair<unsigned, unsigned>> propose_slopes(std::span<const double> y,
                                                       double mean, unsigned max_denominator)
{
    const size_t count = y.size();
    const size_t fft_size = std::bit_ceil(count) * 8;
    std::vector<std::complex<double>> spectrum(fft_size);
    for (size_t i = 0; i < count; ++i)
        spectrum[i] = (y[i] - mean) * (.5 - .5 * std::cos(2 * std::numbers::pi * i / (count - 1)));
    fft(spectrum);
    std::vector<double> power(fft_size / 2 + 1);
    std::transform(spectrum.begin(), spectrum.begin() + power.size(), power.begin(),
                   [](auto value) { return std::abs(value); });
    std::vector<size_t> peaks;
    for (size_t i = 1; i + 1 < power.size(); ++i) {
        if (power[i] >= power[i - 1] && power[i] >= power[i + 1])
            peaks.push_back(i);
    }
    peaks.push_back(power.size() - 1);
    const auto end = peaks.begin() + std::min<size_t>(5, peaks.size());
    std::partial_sort(peaks.begin(), end, peaks.end(), [&](size_t a, size_t b) {
        return power[a] == power[b] ? a < b : power[a] > power[b];
    });

    std::set<std::pair<unsigned, unsigned>> slopes;
    for (auto i : std::ranges::subrange(peaks.begin(), end)) {
        double delta = 0;
        if (i + 1 < power.size()) {
            const double a = std::log(std::max(power[i - 1], 1e-12));
            const double b = std::log(std::max(power[i], 1e-12));
            const double c = std::log(std::max(power[i + 1], 1e-12));
            const double d = a - 2 * b + c;
            if (d < 0)
                delta = std::clamp(.5 * (a - c) / d, -.5, .5);
        }
        const double frequency = (i + delta) / fft_size;
        for (double slope : {frequency, 1 - frequency}) {
            for (unsigned p = 2; p <= std::min<size_t>(max_denominator, count / 2); ++p) {
                const auto k = unsigned(std::round(slope * p));
                if (k > 0 && k < p && std::abs(double(k) / p - slope) <= .35 / count && std::gcd(k, p) == 1)
                    slopes.emplace(p, k);
            }
        }
    }
    for (unsigned p = 2; p <= 32; ++p)
        for (unsigned k = 1; k < p; ++k)
            if (std::gcd(p, k) == 1)
                slopes.emplace(p, k);
    return slopes;
}

std::vector<Ranking> general_search(std::span<const double> y, unsigned max_denominator)
{
    Stats stats;
    for (double v : y)
        stats.add(v);
    if (y.size() < 180 || stats.variance_sum() < .04 * y.size())
        return {};

    std::vector<Ranking> ranked;
    for (const auto& [p, k] : propose_slopes(y, stats.total / y.size(), max_denominator)) {
        Residues bins(p);
        for (size_t i = 0; i < y.size(); ++i)
            bins.add(((i + 1) * k) % p, y[i]);
        size_t kept = std::accumulate(bins.counts.begin(), bins.counts.begin() + k, size_t{});
        double sum = std::accumulate(bins.sums.begin(), bins.sums.begin() + k, 0.);
        Ranking best{-2, {CR_RATIONAL, p, k, 0}, -2};
        for (unsigned j = 0; j < p; ++j) {
            const double score = stats.correlation(y.size() - kept, stats.total - sum, true);
            if (score > best.score) {
                best.next_phase = best.score;
                best.score = score;
                best.model.phase = (p - j) % p;
            } else {
                best.next_phase = std::max(best.next_phase, score);
            }
            kept = kept - bins.counts[j] + bins.counts[(j + k) % p];
            sum += bins.sums[(j + k) % p] - bins.sums[j];
        }
        ranked.push_back(best);
    }
    rank(ranked);
    return ranked;
}

struct Result {
    cr_cadence_v1 cadence{};
    std::vector<cr_window_v1> validation;
    std::vector<uint32_t> order;
    std::vector<cr_alternative_v1> alternatives;
    std::vector<cr_cadence_v1> history;
};

double disagreement(cr_model_v1 a, cr_model_v1 b, size_t count)
{
    size_t different = 0;
    for (size_t i = 1; i <= count; ++i)
        different += cr_model_duplicates(a, i) != cr_model_duplicates(b, i);
    return double(different) / count;
}

// Draws from mt19937 with explicit rejection, independent of library distribution implementations.
size_t draw(std::mt19937& rng, size_t bound)
{
    const uint64_t limit = (uint64_t{1} << 32) / bound * bound;
    uint64_t value;
    do { value = rng(); } while (value >= limit);
    return value % bound;
}

std::vector<uint32_t> sampling_order(size_t count, const Settings& settings)
{
    std::vector<uint32_t> order, rest;
    if (settings.full) {
        order.resize(count);
        std::iota(order.begin(), order.end(), 0);
        return order;
    }
    std::mt19937 rng(settings.seed);
    for (size_t i = 0; i < 3; ++i) {
        const size_t begin = i * count / 3;
        const size_t end = (i + 1) * count / 3;
        if (begin < end)
            order.push_back(begin + draw(rng, end - begin));
    }
    for (size_t i = 0; i < count; ++i)
        if (std::ranges::find(order, i) == order.end())
            rest.push_back(i);
    for (size_t i = rest.size(); i > 1; --i)
        std::swap(rest[i - 1], rest[draw(rng, i)]);
    order.insert(order.end(), rest.begin(), rest.end());
    return order;
}

void describe(Result& result, std::span<const Ranking> ranked, const Evidence& data, bool general)
{
    auto& summary = result.cadence;
    const auto& best = ranked.front();
    summary = {};
    summary.model = best.model;
    summary.score = best.score;
    summary.rational_search = general;
    summary.candidate_ratios = general ? ranked.size() : 0;
    summary.exact_margin = best.score - (ranked.size() > 1 ? ranked[1].score : 0.);
    summary.margin = summary.exact_margin;
    result.alternatives.clear();
    bool distinct_found = false;
    for (const auto& other : ranked.subspan(1)) {
        const double fraction = disagreement(best.model, other.model, data.features.size());
        if (result.alternatives.size() < 8)
            result.alternatives.push_back({other.model, other.score, fraction});
        if (!distinct_found && fraction >= .05) {
            if (general)
                summary.margin = best.score - other.score;
            distinct_found = true;
        }
        if (result.alternatives.size() == 8 && (distinct_found || !general))
            break;
    }
    if (general && !distinct_found)
        summary.margin = best.score;
    summary.ratio_ambiguous = general && summary.exact_margin < .01;
    summary.phase_margin = best.score - best.next_phase;
    summary.phase_ambiguous = general && summary.phase_margin < .01;
    result.validation = data.validate(best.model);
}

Result analyze(std::span<const cr_pair_v1> pairs, const Settings& settings)
{
    Result result;
    if (pairs.empty())
        return result;
    const Evidence data(pairs, settings.window);
    const auto order = sampling_order(data.windows.size(), settings);
    LegacySearch legacy(data, settings.max_period);
    std::vector<Ranking> last;
    for (auto index : order) {
        const size_t previously_informative = legacy.count();
        legacy.add(index);
        result.order.push_back(index);
        const size_t chosen = result.order.size();
        if ((settings.full && chosen != order.size()) ||
            chosen < std::min<size_t>(3, order.size()) ||
            (!settings.full && previously_informative == legacy.count() && !last.empty()))
            continue;
        last = legacy.discover();
        if (last.empty())
            continue;
        const double margin = last[0].score - (last.size() > 1 ? last[1].score : 0);
        if (last[0].score >= .70 && margin >= .12 && legacy.count() >= 180) {
            describe(result, last, data, false);
            result.cadence.supported = supports(result.validation);
            result.history.push_back(result.cadence);
            if (result.cadence.supported)
                return result;
        }
    }
    const auto general = general_search(data.features, settings.max_denominator);
    if (!general.empty()) {
        describe(result, general, data, true);
        result.order.resize(order.size());
        std::iota(result.order.begin(), result.order.end(), 0);
        result.cadence.supported = result.cadence.score >= .70 && result.cadence.margin >= .10 &&
            supports(result.validation);
    } else if (!last.empty()) {
        describe(result, last, data, false);
    } else {
        for (const auto& w : data.windows)
            result.validation.push_back({w.begin + 1, w.end + 1, 0,
                                         w.informative ? CR_UNRESOLVED : CR_UNINFORMATIVE, 0});
    }
    return result;
}

cr_status create(const cr_provider_v1* host, void** instance) noexcept try
{
    auto settings = std::make_unique<Settings>();
    const auto read = [&](const char* name, unsigned& field) {
        double value;
        if (host->parameter(host->context, name, CR_U32, &value) != CR_OK)
            return false;
        field = unsigned(value);
        return true;
    };
    if (!read("window", settings->window) || !read("max_period", settings->max_period) ||
        !read("seed", settings->seed) || !read("max_denominator", settings->max_denominator) ||
        !read("full", settings->full))
        return CR_INVALID;
    *instance = settings.release();
    return CR_OK;
} catch (...) {
    return CR_FAILED;
}

cr_status process(void* instance, const cr_provider_v1* host, uint64_t count) noexcept try
{
    cr_block block{};
    if (!count || count > 524289 ||
        host->get(host->context, CR_KEY_PAIR, 1, CR_PAIR, 0, CR_ALL, &block) != CR_OK ||
        block.count != count - 1)
        return CR_INVALID;
    const std::span pairs(static_cast<const cr_pair_v1*>(block.data), block.count);
    Result result;
    if (std::ranges::all_of(pairs, [](const auto& pair) { return pair.valid != 0; })) {
        for (size_t i = 0; i < pairs.size(); ++i)
            if (pairs[i].index != i + 1 || !std::isfinite(pairs[i].mean) || pairs[i].mean < 0 || pairs[i].mean > 255)
                return CR_INVALID;
        result = analyze(pairs, *static_cast<const Settings*>(instance));
    }
    const auto publish = [&](const char* key, uint32_t type, const auto& values) {
        return host->publish(host->context, key, 1, type, values.data(), values.size()) == CR_OK;
    };
    if (!publish(CR_KEY_CADENCE, CR_CADENCE, std::span(&result.cadence, 1)) ||
        !publish(CR_KEY_VALIDATION, CR_WINDOW, result.validation) ||
        !publish(CR_KEY_DISCOVERY, CR_U32, result.order) ||
        !publish(CR_KEY_ALTERNATIVE, CR_ALTERNATIVE, result.alternatives) ||
        !publish(CR_KEY_HISTORY, CR_CADENCE, result.history))
        return CR_FAILED;
    return CR_OK;
} catch (...) {
    host->error(host->context, "A05 cadence discovery failed.");
    return CR_FAILED;
}

void destroy(void* instance) noexcept { delete static_cast<Settings*>(instance); }

constexpr const char* groups[] = {"duplicate-frames"};
constexpr cr_data_spec inputs[] = {{CR_KEY_PAIR, 1, CR_PAIR, 0}};
constexpr cr_data_spec outputs[] = {
    {CR_KEY_CADENCE, 1, CR_CADENCE, 0}, {CR_KEY_VALIDATION, 1, CR_WINDOW, 0},
    {CR_KEY_DISCOVERY, 1, CR_U32, 0}, {CR_KEY_ALTERNATIVE, 1, CR_ALTERNATIVE, 0},
    {CR_KEY_HISTORY, 1, CR_CADENCE, 0}
};
constexpr cr_parameter parameters[] = {
    {"window", CR_U32, 900, 60, 524288, "Discovery window size in comparisons."},
    {"max_period", CR_U32, 32, 2, 128, "Largest fixed period."},
    {"seed", CR_U32, 42, 0, UINT32_MAX, "Deterministic discovery seed."},
    {"max_denominator", CR_U32, 5000, 32, 20000, "Largest general rational period."},
    {"full", CR_U32, 0, 0, 1, "Use all windows for legacy discovery."}
};
constexpr cr_plugin_v1 descriptor{
    sizeof(cr_plugin_v1), CR_ABI_V1, "nanotank.a05", "Statistical Cadence", "0.2.0", "NanoTank",
    "Finds and validates fixed and rational global cadence.", groups, 1, CR_BATCH, CR_REENTRANT,
    90, 0, 0, 1, inputs, outputs, 1, 5, parameters, 5, create, process, destroy
};
}

extern "C" CR_EXPORT const cr_plugin_v1* cliprepair_algorithm_query(uint32_t abi, uint32_t size)
{
    return abi == CR_ABI_V1 && size >= sizeof(cr_provider_v1) ? &descriptor : nullptr;
}
