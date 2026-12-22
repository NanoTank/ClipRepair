// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "selection.hpp"

#include <locale>
#include <memory>
#include <sstream>
#include <vector>

extern "C" {
#include <libavutil/eval.h>
}

namespace cliprepair {
namespace {

struct Run { std::uint32_t first; bool keep; };

void expression(std::ostream& out, std::span<const Run> runs)
{
    if (runs.size() == 1) {
        out << (runs.front().keep ? 1 : 0);
        return;
    }
    const size_t middle = runs.size() / 2;
    out << "if(lt(n," << runs[middle].first << "),";
    expression(out, runs.first(middle));
    out << ',';
    expression(out, runs.subspan(middle));
    out << ')';
}

struct ExceptionRange { std::uint32_t first, end; };

void exception_expression(std::ostream& out, std::span<const ExceptionRange> ranges)
{
    if (ranges.empty()) {
        out << '0';
        return;
    }
    if (ranges.size() == 1) {
        out << "between(n," << ranges.front().first << ',' << ranges.front().end - 1 << ')';
        return;
    }
    const size_t middle = ranges.size() / 2;
    out << "if(lt(n," << ranges[middle].first << "),";
    exception_expression(out, ranges.first(middle));
    out << ',';
    exception_expression(out, ranges.subspan(middle));
    out << ')';
}

std::string compact_selection(cr_model_v1 model, std::span<const ExceptionRange> exceptions)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (!exceptions.empty())
        out << "not(eq(";
    switch (model.kind) {
    case CR_FIXED:
        out << "not(eq(mod(n," << model.period << ")," << model.phase << "))";
        break;
    case CR_ALTERNATING:
        out << "mod(mod(n+" << model.period - model.phase << ',' << model.period << "),2)";
        break;
    case CR_RATIONAL:
        out << "lt(mod(n*" << model.kept << '+' << model.phase << ',' << model.period << ")," << model.kept << ')';
        break;
    default:
        return {};
    }
    if (!exceptions.empty()) {
        out << ',';
        exception_expression(out, exceptions);
        out << "))";
    }
    return out.str();
}

bool matches_recipe(const std::string& candidate, std::span<const std::uint32_t> keep_indices, size_t count)
{
    const char* names[] = {"n", nullptr};
    AVExpr* parsed = nullptr;
    const auto status = av_expr_parse(&parsed, candidate.c_str(), names, nullptr, nullptr, nullptr, nullptr, 0, nullptr);
    const std::unique_ptr<AVExpr, decltype(&av_expr_free)> tree(parsed, av_expr_free);
    if (status < 0)
        return false;
    auto kept = keep_indices.begin();
    for (size_t i = 0; i < count; ++i) {
        const bool keep = kept != keep_indices.end() && *kept == i;
        const double n = static_cast<double>(i);
        if (av_expr_eval(tree.get(), &n, nullptr) != double(keep))
            return false;
        if (keep)
            ++kept;
    }
    return kept == keep_indices.end();
}

}

std::string frame_selection(std::span<const std::uint32_t> keep_indices, std::uint32_t count, cr_model_v1 model)
{
    constexpr size_t max_exceptions = 32;
    std::vector<Run> runs;
    std::vector<ExceptionRange> exceptions;
    auto kept = keep_indices.begin();
    for (std::uint32_t i = 0; i < count; ++i) {
        const bool keep = kept != keep_indices.end() && *kept == i;
        if (keep) ++kept;
        if (runs.empty() || runs.back().keep != keep)
            runs.push_back({i, keep});
        if (exceptions.size() <= max_exceptions && keep == bool(cr_model_duplicates(model, i))) {
            if (!exceptions.empty() && exceptions.back().end == i)
                exceptions.back().end = i + 1;
            else
                exceptions.push_back({i, i + 1});
        }
    }
    std::ostringstream fallback;
    fallback.imbue(std::locale::classic());
    expression(fallback, runs);
    auto selection = std::move(fallback).str();
    if (exceptions.size() <= max_exceptions) {
        auto candidate = compact_selection(model, exceptions);
        if (!candidate.empty() && candidate.size() < selection.size() &&
            matches_recipe(candidate, keep_indices, count))
            selection = std::move(candidate);
    }
    return selection;
}

}
