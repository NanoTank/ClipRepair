// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "planner.hpp"
#include "processing.hpp"

#include <algorithm>
#include <locale>
#include <ostream>
#include <span>
#include <stdexcept>

namespace cliprepair {
namespace {

std::string shell_quote(std::string_view value)
{
    std::string quoted = "'";
    for (const char ch : value) {
        if (ch == '\0')
            throw std::invalid_argument("A command path contains NUL.");
        if (ch == '\'')
            quoted += "'\"'\"'";
        else
            quoted += ch;
    }
    quoted += '\'';
    return quoted;
}

std::string absolute_path(const std::filesystem::path& path)
{
    if (path.empty())
        throw std::invalid_argument("A command requires nonempty file paths.");
    return std::filesystem::absolute(path).string();
}

std::string_view demuxer(std::string_view container)
{
    const auto primary = container.substr(0, container.find(','));
    if (primary == "matroska" || primary == "mov" || primary == "avi")
        return primary;
    throw std::runtime_error("Standalone export supports Matroska, MOV/MP4 and AVI sources.");
}

struct Run {
    std::uint32_t first;
    bool keep;
};

void expression(std::ostream& out, std::span<const Run> runs)
{
    if (runs.size() == 1) {
        out << (runs.front().keep ? '1' : '0');
        return;
    }
    const size_t middle = runs.size() / 2;
    out << "if(lt(n," << runs[middle].first << "),";
    expression(out, runs.first(middle));
    out << ',';
    expression(out, runs.subspan(middle));
    out << ')';
}

struct Range {
    std::uint32_t first, end;
    std::vector<Run> runs;
    std::size_t kept;
};

Range selection(const RepairPlan& plan, std::uint32_t first, std::uint32_t end)
{
    Range range{first, end, {}, 0};
    auto removed = std::ranges::lower_bound(plan.remove, first);
    for (auto i = first; i < end; ++i) {
        const bool keep = removed == plan.remove.end() || *removed != i;
        if (!keep)
            ++removed;
        if (range.runs.empty() || range.runs.back().keep != keep)
            range.runs.push_back({i - first, keep});
        range.kept += keep;
    }
    if (!compatible_duration(end - first, *plan.input_rate, range.kept, *plan.output_rate))
        throw std::runtime_error("Selected command range exceeds the duration tolerance.");
    return range;
}

void emit_case(std::ostream& out, std::string_view mode, const Range& range, Rational rate,
               const DetectionResult& result, std::string_view destination, std::string_view format)
{
    const auto threads = encoding_threads(result.thread_budget);
    const auto slices = ffv1_slices(threads.encoder, result.decoded.source.width, result.decoded.source.height);
    out << "  " << mode << ")\n    destination=" << shell_quote(destination) << "\n    prepare\n"
           "    cat > \"$scratch/select.filter\" <<'CLIPREPAIR_FILTER'\n"
        << "trim=start_frame=" << range.first << ":end_frame=" << range.end << ",select='";
    expression(out, range.runs);
    out << "',settb=" << rate.denominator << '/' << rate.numerator << ",setpts=N\n"
           "CLIPREPAIR_FILTER\n"
           "    ffmpeg -hide_banner -loglevel warning -xerror -nostdin -n -copyts"
           " -protocol_whitelist file -noautorotate -threads:v " << threads.decoder << " -f "
        << format << " -i /proc/self/fd/3 -map 0:" << result.source.stream_index
        << " -map_metadata 0 -map_chapters -1 -filter_threads " << threads.filter
        << " -filter_script:v \"$scratch/select.filter\" -c:v ffv1 -threads:v "
        << (slices ? slices : threads.encoder);
    if (slices)
        out << " -slices " << slices;
    out << " -level 3 -pix_fmt + -fps_mode cfr -r "
        << rate.numerator << '/' << rate.denominator << " -enc_time_base "
        << rate.denominator << '/' << rate.numerator << " -disposition:v:0 " << result.source.disposition;
    if (mode == "sample") {
        out << " -frames:v " << range.kept << " -an";
    } else {
        for (size_t i = 0; i < result.audio.size(); ++i)
            out << " -map 0:" << result.audio[i].index << " -disposition:a:" << i << ' '
                << result.audio[i].disposition;
        if (!result.audio.empty())
            out << " -c:a copy";
    }
    out << " -avoid_negative_ts disabled -f matroska \"$scratch/candidate.mkv\"\n"
           "    publish\n    ;;\n";
}

}

void write_ffmpeg_script(std::ostream& destination, const DetectionResult& result,
                         const std::filesystem::path& input, const CommandOptions& options)
{
    std::ostream out(destination.rdbuf());
    out.imbue(std::locale::classic());
    out.exceptions(std::ios::badbit | std::ios::failbit);
    validate_detection(result);
    const auto plan = make_repair_plan(result);
    if (!plan.cfr || !plan.endpoint_compatible || plan.review_required ||
        !complete_partition(plan, result.frames.size()))
        throw std::runtime_error("FFmpeg export requires a complete, unambiguous and timing-compatible plan. Inspect --output plan.");
    if (!plan.zero_origin)
        throw std::runtime_error("FFmpeg export requires a verified zero video origin to preserve stream timing.");
    if (!result.command_restrictions.empty())
        throw std::runtime_error(result.command_restrictions.front());

    const bool sample = options.scope != CommandScope::full;
    const bool full = options.scope != CommandScope::sample;
    if (sample && (options.sample_seconds < 1 || options.sample_seconds > 86400))
        throw std::invalid_argument("Sample duration must be in 1–86400 seconds.");
    if (full && std::ranges::any_of(result.audio, [](const auto& audio) { return !audio.copy_compatible; }))
        throw std::runtime_error("Full FFV1/MKV export requires compatible PCM audio. AAC or other audio needs a reviewed container workflow.");
    const auto& rate = *plan.output_rate;
    if (std::int64_t(rate.numerator) >= 1000LL * rate.denominator)
        throw std::runtime_error("Output rate exceeds the Matroska timestamp precision supported by this export.");
    const auto& input_rate = *plan.input_rate;
    const auto count = static_cast<std::uint32_t>(result.frames.size());
    const auto source = absolute_path(input);
    const auto sample_path = sample ? absolute_path(options.sample_output) : std::string{};
    const auto full_path = full ? absolute_path(options.full_output) : std::string{};
    if ((sample && sample_path == source) || (full && full_path == source) ||
        (sample && full && sample_path == full_path))
        throw std::invalid_argument("Source, sample and full candidate destinations must be different.");
    const auto format = demuxer(result.decoded.source.container);

    std::optional<Range> sample_range, full_range;
    if (sample) {
        const auto length = std::min<std::uint64_t>(count,
            (std::uint64_t(options.sample_seconds) * input_rate.numerator + input_rate.denominator / 2)
                / input_rate.denominator);
        if (!length)
            throw std::runtime_error("Sample interval contains no frames.");
        const auto first = (count - length) / 2;
        sample_range = selection(plan, first, first + length);
    }
    if (full)
        full_range = selection(plan, 0, count);

    out << "#!/bin/sh\n"
           "# Review the saved plan and this script before approval. Output is an audit candidate.\n"
           "# Verify every retained decoded frame, timestamps and copied audio before using it.\n"
           "set -eu\nPATH=/usr/bin:/bin\nexport PATH\numask 077\n"
           "fail() { printf '%s\\n' \"$*\" >&2; exit 1; }\n"
           "[ \"$#\" -eq 2 ] && [ \"$2\" = --approve ] || fail 'Specify sample or full and --approve after review.'\n"
           "case \"$1\" in ";
    if (sample)
        out << "sample";
    if (sample && full)
        out << '|';
    if (full)
        out << "full";
    out << ") ;; *) fail 'Unavailable command scope.' ;; esac\n"
           "source=" << shell_quote(source) << "\n"
           "[ -f \"$source\" ] || fail 'Source is not a regular file.'\n"
           "exec 3< \"$source\"\n"
           "identity() { stat -Lc '%d %i %s %y %z' /proc/self/fd/3; }\n"
           "verify() {\n"
           "    [ \"$(stat -Lc %s /proc/self/fd/3)\" = " << result.decoded.source.file_size << " ] || fail 'Source size mismatch.'\n"
           "    sum=$(sha256sum /proc/self/fd/3)\n"
           "    [ \"${sum%% *}\" = " << result.sha256 << " ] || fail 'Source SHA-256 mismatch.'\n"
           "    [ \"$(identity)\" = \"$original\" ] || fail 'Source changed.'\n"
           "}\n"
           "original=$(identity)\nverify\n"
           "scratch=\n"
           "cleanup() { if [ -n \"$scratch\" ]; then rm -f -- \"$scratch/select.filter\" \"$scratch/candidate.mkv\"; rmdir -- \"$scratch\"; fi; }\n"
           "trap cleanup EXIT\n"
           "trap 'exit 1' HUP INT TERM\n"
           "prepare() {\n"
           "    [ ! -e \"$destination\" ] && [ ! -L \"$destination\" ] || fail 'Candidate destination already exists.'\n"
           "    scratch=$(mktemp -d -- \"${destination%/*}/.cliprepair-XXXXXXXX\")\n"
           "}\n"
           "publish() {\n"
           "    verify\n"
           "    ln -T -- \"$scratch/candidate.mkv\" \"$destination\" || fail 'Cannot publish candidate without overwriting.'\n"
           "    printf '%s\\n' 'Candidate created. Output audit is still required.' >&2\n"
           "}\n"
           "case \"$1\" in\n";
    if (sample)
        emit_case(out, "sample", *sample_range, rate, result, sample_path, format);
    if (full)
        emit_case(out, "full", *full_range, rate, result, full_path, format);
    out << "esac\n";
}

}
