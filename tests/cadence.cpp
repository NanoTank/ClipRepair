// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "planner.hpp"
#include "selection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>

#include <dlfcn.h>

namespace {

void require(bool ok, const char* message)
{
    if (!ok)
        throw std::runtime_error(message);
}

struct Harness {
    std::vector<cr_pair_v1> pairs;
    std::vector<cr_window_v1> windows;
    std::vector<cr_alternative_v1> alternatives;
    std::vector<std::uint32_t> order;
    cr_cadence_v1 cadence{};
    std::array<cr_raster_v1, 2> raster{};
    bool full = false;

    static cr_status read(void* opaque, const char* key, uint32_t version, uint32_t type,
                          uint64_t first, uint64_t count, cr_block* data)
    {
        const auto& self = *static_cast<Harness*>(opaque);
        if (version != 1 || first != 0)
            return CR_INVALID;
        if (std::string_view(key) == CR_KEY_PAIR && type == CR_PAIR && count == CR_ALL) {
            *data = {self.pairs.data(), self.pairs.size()};
            return CR_OK;
        }
        if (std::string_view(key) == CR_KEY_RASTER && type == CR_RASTER && count == 2) {
            *data = {self.raster.data(), self.raster.size()};
            return CR_OK;
        }
        return CR_UNKNOWN_KEY;
    }

    static cr_status write(void* opaque, const char* key, uint32_t version, uint32_t type,
                           const void* input, uint64_t count)
    {
        auto& self = *static_cast<Harness*>(opaque);
        if (version != 1)
            return CR_INVALID;
        if (!count)
            return CR_OK;
        const auto copy = [input, count](auto& vector) {
            using Entry = typename std::decay_t<decltype(vector)>::value_type;
            const auto* begin = static_cast<const Entry*>(input);
            vector.assign(begin, begin + count);
        };
        switch (type) {
        case CR_CADENCE:
            if (std::string_view(key) == CR_KEY_CADENCE && count == 1)
                self.cadence = *static_cast<const cr_cadence_v1*>(input);
            break;
        case CR_PAIR: copy(self.pairs); break;
        case CR_U32: copy(self.order); break;
        case CR_WINDOW: copy(self.windows); break;
        case CR_ALTERNATIVE: copy(self.alternatives); break;
        default: return CR_INVALID;
        }
        return CR_OK;
    }

    static cr_status parameter(void* opaque, const char* name, uint32_t type, double* value)
    {
        const std::string_view key(name);
        const auto& self = *static_cast<Harness*>(opaque);
        for (const auto& p : {cr_parameter{"window", CR_U32, 900}, {"seed", CR_U32, 42},
             {"max_period", CR_U32, 32}, {"max_denominator", CR_U32, 5000}, {"full", CR_U32, double(self.full)},
             {"block", CR_U32, 8}, {"mean_limit", CR_F64, 2}, {"peak_limit", CR_F64, 4}, {"noise_cap", CR_F64, 2}}) {
            if (key == p.key && type == p.type) {
                *value = p.default_value;
                return CR_OK;
            }
        }
        return CR_UNKNOWN_KEY;
    }

    static void error(void*, const char* message) { std::cerr << message << '\n'; }

    void run(const cr_plugin_v1& plugin, uint64_t argument)
    {
        const cr_provider_v1 provider{sizeof(cr_provider_v1), CR_ABI_V1, this, read, write, parameter, error};
        void* instance = nullptr;
        require(plugin.create(&provider, &instance) == CR_OK, "Cannot create test instance.");
        const auto status = plugin.process(instance, &provider, argument);
        plugin.destroy(instance);
        require(status == CR_OK, "Test instance failed.");
    }
};

class Module {
public:
    explicit Module(const char* path) : handle(dlopen(path, RTLD_NOW | RTLD_LOCAL))
    {
        require(handle, "Cannot load plugin.");
        auto query = reinterpret_cast<cr_query_fn>(dlsym(handle, "cliprepair_algorithm_query"));
        require(query && !query(2, sizeof(cr_provider_v1)) && !query(1, sizeof(cr_provider_v1) - 1),
                "ABI negotiation did not fail closed.");
        plugin = query(1, sizeof(cr_provider_v1));
        require(plugin, "Compatible plugin rejected.");
    }

    ~Module() { dlclose(handle); }
    const cr_plugin_v1* plugin;

private:
    void* handle;
};

void block_test(const cr_plugin_v1& a01)
{
    Harness host;
    std::array<std::uint8_t, 9 * 12> previous{}, current{};
    const auto test = [&](unsigned edge, unsigned other, double mean, double peak, bool candidate) {
        for (unsigned y = 0; y < 9; ++y)
            for (unsigned x = 0; x < 9; ++x)
                current[y * 12 + x] = y == 8 && x == 8 ? edge : other;
        host.raster = {{{0, previous.data(), 9, 9, 12, 0}, {1, current.data(), 9, 9, 12, 0}}};
        host.run(a01, 1);
        require(host.pairs.size() == 1 && host.pairs.front().index == 1, "A01 pair index mismatch.");
        const auto& pair = host.pairs.front();
        require(std::abs(pair.mean - mean) < 1e-12 && pair.peak == peak && pair.p20 == other &&
                pair.p99 == other && pair.candidate == candidate, "A01 block statistics differ from reference.");
    };
    test(0, 0, 0, 0, true);
    test(5, 1, 85. / 81., 5, true);
    test(100, 0, 100. / 81., 100, false);
}

void textured_sequence(const cr_plugin_v1& a01)
{
    constexpr unsigned width = 320, height = 180, length = 100;
    std::vector<std::uint8_t> background(width * height), previous, current;
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x)
            background[y * width + x] = 45 + x / 16 % 2 * 30 + y / 12 % 2 * 20;
    unsigned unique = 0;
    for (unsigned i = 0; i < length; ++i) {
        const bool repeat = i % 5 == 4;
        if (repeat) {
            current = previous;
        } else {
            current = background;
            const unsigned left = 8 + (unique * 5) % 240;
            const unsigned top = 55 + unique / 48 * 28;
            for (unsigned y = top; y < top + 40; ++y)
                std::fill_n(current.begin() + y * width + left, 48, 200);
            ++unique;
        }
        if (i) {
            Harness host;
            host.raster = {{{0, previous.data(), width, height, width, 0},
                            {1, current.data(), width, height, width, 0}}};
            host.run(a01, 1);
            require(host.pairs.size() == 1 && host.pairs.front().candidate == repeat,
                    "A01 textured reference sequence differs from known slot labels.");
        }
        std::swap(previous, current);
    }
}

void numeric_tests(const cr_plugin_v1& a05)
{
    struct Case { const char* name; cr_model_v1 model; size_t length; bool expected; };
    const Case cases[] = {
        {"fixed", {CR_FIXED, 6, 5, 3}, 9000, true},
        {"slow", {CR_FIXED, 6, 5, 3}, 9000, true},
        {"legacy rational", {CR_ALTERNATING, 1001, 500, 0}, 9000, true},
        {"noise", {}, 9000, false},
        {"static", {}, 9000, false},
        {"mixed", {CR_FIXED, 6, 5, 3}, 9000, false},
        {"5:2", {CR_RATIONAL, 5, 2, 1}, 6000, true},
        {"7:3", {CR_RATIONAL, 7, 3, 2}, 6000, true},
        {"12:5", {CR_RATIONAL, 12, 5, 4}, 6000, true},
        {"17:12", {CR_RATIONAL, 17, 12, 8}, 9000, true},
        {"2400:1001", {CR_RATIONAL, 2400, 1001, 173}, 12000, true},
        {"short", {CR_FIXED, 6, 5, 3}, 71, false},
        {"rare", {CR_FIXED, 53, 52, 23}, 3000, false},
    };
    for (const auto& item : cases) {
        const std::string_view name = item.name;
        std::mt19937 rng(18);
        const auto random = [&] { return double(rng()) / (1. + UINT32_MAX); };
        Harness host;
        for (size_t i = 1; i <= item.length; ++i) {
            const bool duplicate = name == "mixed" && i >= 4500 ? i % 5 == 1 :
                item.model.kind && cr_model_duplicates(item.model, i);
            double value = duplicate ? .015 + random() * .025 : .7 + random() * 3;
            if (name == "static") value = .005 + random() * .01;
            if (name == "slow") value *= .1;
            host.pairs.push_back({i, value, 0, 0, 0, 0, 0, 0, 0, uint32_t(duplicate), 1});
        }
        host.run(a05, item.length + 1);
        const auto m = host.cadence.model;
        if (host.cadence.supported != item.expected || (item.expected &&
            (m.kind != item.model.kind || m.period != item.model.period || m.kept != item.model.kept ||
             m.phase != item.model.phase))) {
            std::cerr << name << " kind " << m.kind << " period " << m.period << " phase " << m.phase
                      << " score " << host.cadence.score << '\n';
            throw std::runtime_error("A05 reference case failed.");
        }
        require(!host.windows.empty() && host.windows.front().first == 1 &&
                host.windows.back().end == item.length + 1, "Incomplete A05 validation intervals.");
        if (name == "fixed") {
            const auto order = host.order;
            host.run(a05, item.length + 1);
            require(order == host.order, "A05 sampling is not deterministic.");
        }
    }

    // Independent sparse reference fixture. Its fixed-period score and margin were
    // calculated with the reference Python analyze(..., strategy='full').
    Harness golden;
    golden.full = true;
    for (unsigned i = 1; i <= 360; ++i) {
        const bool duplicate = i % 6 == 3;
        const double mean = duplicate ? .02 + (i % 7) * .001 : 1. + (i % 13) * .11;
        golden.pairs.push_back({i, mean, 0, 0, 0, 0, 0, 0, 0, uint32_t(duplicate), 1});
    }
    golden.run(a05, 361);
    require(golden.cadence.supported && std::abs(golden.cadence.score - 0.984175855872544) < 1e-10 &&
            std::abs(golden.cadence.margin - 0.32038463735182) < 1e-10, "A05 numerical regression.");
}

cliprepair::DetectionResult hypothesis(cr_model_v1 m, unsigned count)
{
    cliprepair::DetectionResult r;
    r.decoded.source.time_base = {1, 60};
    r.decoded.source.nominal_frame_rate = cliprepair::Rational{60, 1};
    r.cadence = cr_cadence_v1{m, .9, .3, .3, .3, 1};
    r.validation.push_back({1, count, .9, CR_SUPPORTS, 0});
    for (unsigned i = 0; i < count; ++i) {
        r.frames.push_back({i, i, 1, CR_HAS_PTS | CR_HAS_DURATION, 0});
        if (i) {
            const bool duplicate = cr_model_duplicates(m, i);
            r.pairs.push_back({i, duplicate ? .02 : 3., 0, 0, 0, 0, 0, 0, 0, uint32_t(duplicate), 1});
        }
    }
    return r;
}

void planner_tests()
{
    using cliprepair::make_repair_plan;
    const auto change = [](auto& r, unsigned i, bool candidate) {
        r.pairs[i - 1].candidate = candidate;
        r.pairs[i - 1].mean = candidate ? .02 : 3.;
    };
    const auto contains = [](const auto& values, unsigned value) {
        return std::ranges::binary_search(values, value);
    };
    const cr_model_v1 fixed{CR_FIXED, 6, 5, 3};
    auto r = hypothesis(fixed, 61);
    change(r, 8, true);
    auto plan = make_repair_plan(r);
    require(contains(plan.keep, 8) && plan.preserved_off_model == 1 &&
            cliprepair::complete_partition(plan, 61), "Natural repeat was dropped.");
    change(r, 9, false);
    plan = make_repair_plan(r);
    require(contains(plan.remove, 8) && contains(plan.keep, 9) && plan.corrections.size() == 1 &&
            plan.unresolved.empty() && plan.review_required, "Unique local swap was not proposed.");
    change(r, 8, false);
    require(make_repair_plan(r).unresolved == std::vector<std::uint32_t>{9}, "Missing conflict.");
    change(r, 8, true);
    change(r, 10, true);
    require(make_repair_plan(r).unresolved == std::vector<std::uint32_t>{9}, "Guessed an ambiguous swap.");
    change(r, 15, false);
    require(make_repair_plan(r).unresolved == std::vector<std::uint32_t>{9, 15}, "Lost multiple conflicts.");
    r = hypothesis({CR_RATIONAL, 5, 2, 2}, 101);
    for (unsigned i = 96; i < 101; ++i) change(r, i, true);
    plan = make_repair_plan(r);
    require(plan.terminal_alternative == std::vector<std::uint32_t>{97, 99} &&
            contains(plan.keep, 97) && contains(plan.keep, 99), "Terminal alternative changed the default.");
    for (unsigned i = 75; i < 101; ++i) change(r, i, true);
    require(make_repair_plan(r).terminal_alternative.empty(), "Long static tail is not padding.");
    r = hypothesis({CR_RATIONAL, 5, 2, 0}, 101);
    change(r, 1, false);
    plan = make_repair_plan(r);
    require(contains(plan.keep, 1) && plan.corrections.size() == 1 && !plan.corrections[0].remove,
            "Leading transition was not preserved.");
    r.cadence->supported = false;
    require(make_repair_plan(r).remove.empty(), "Unsupported cadence produced removals.");
    r = hypothesis(fixed, 61);
    r.frames[21].pts += 3;
    require(!make_repair_plan(r).cfr, "Invalid decoded PTS passed CFR verification.");
    r = hypothesis(fixed, 61);
    r.frames[3].flags |= CR_COLOR_MOTION;
    require(contains(make_repair_plan(r).keep, 3), "Original color/detail veto was ignored.");
}

void selection_tests()
{
    constexpr unsigned count = 600;
    for (const auto model : {cr_model_v1{CR_FIXED, 6, 5, 3}, {CR_ALTERNATING, 5, 2, 1}, {CR_RATIONAL, 32, 25, 30}}) {
        std::vector<std::uint32_t> keep;
        for (unsigned i = 0; i < count; ++i)
            if (!cr_model_duplicates(model, i))
                keep.push_back(i);
        const auto periodic = cliprepair::frame_selection(keep, count, model);
        require(periodic.find("mod(") != periodic.npos && periodic.size() < 60, "Expected a compact cadence expression.");

        keep.erase(std::ranges::lower_bound(keep, 100), std::ranges::lower_bound(keep, 106));
        if (keep.front() != 0)
            keep.insert(keep.begin(), 0);
        keep.pop_back();
        const auto exceptions = cliprepair::frame_selection(keep, count, model);
        require(exceptions.starts_with("not(eq(") && exceptions.find("between(") != exceptions.npos &&
                exceptions.size() < 320, "The compact expression lost an approved exception.");
    }

    std::vector<std::uint32_t> irregular;
    for (unsigned i = 0; i < count; i += 2)
        irregular.push_back(i);
    const auto fallback = cliprepair::frame_selection(irregular, count, {CR_FIXED, 6, 5, 3});
    require(fallback.starts_with("if(lt(n,") && fallback.find("mod(") == fallback.npos,
            "Expected the original decision tree for too many exceptions.");
}

}

int main(int argc, char** argv) try {
    require(argc == 3, "Missing test module paths.");
    const Module a01(argv[1]), a05(argv[2]);
    block_test(*a01.plugin);
    textured_sequence(*a01.plugin);
    numeric_tests(*a05.plugin);
    planner_tests();
    selection_tests();
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
