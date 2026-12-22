// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "analyse.hpp"
#include "progress.hpp"
#include "report_file.hpp"

#include <cliprepair/analysis.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

#include <unistd.h>

namespace {

struct Options {
    std::filesystem::path input;
    std::filesystem::path json;
    std::filesystem::path csv;
    cliprepair::AnalysisOptions analysis;
    bool quiet = false;
};

Options parse_options(int argc, char* argv[])
{
    if (argc == 0 || std::string_view(argv[0]).empty() || std::string_view(argv[0]).starts_with("--")) {
        throw std::invalid_argument("analyse requires an input video. See --help.");
    }

    Options options;
    bool threads_set = false;
    options.input = argv[0];
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--quiet") {
            options.quiet = true;
            continue;
        }
        if (argument != "--report" && argument != "--csv" && argument != "--analysis-width" &&
            argument != "--threads") {
            throw std::invalid_argument("unknown analyse option '" + std::string(argument) + "'. See --help.");
        }
        if (++i == argc || std::string_view(argv[i]).empty() || std::string_view(argv[i]).starts_with("--")) {
            throw std::invalid_argument(std::string(argument) + " requires a value.");
        }
        if (argument == "--threads") {
            if (threads_set)
                throw std::invalid_argument("--threads can only be specified once.");
            options.analysis.threads = cliprepair::cli::parse_threads(argv[i]);
            threads_set = true;
        } else if (argument == "--analysis-width") {
            const std::string_view width = argv[i];
            const auto [end, error] = std::from_chars(width.data(), width.data() + width.size(),
                                                      options.analysis.analysis_width);
            if (error != std::errc{} || end != width.data() + width.size() || options.analysis.analysis_width < 1) {
                throw std::invalid_argument("--analysis-width requires a positive integer.");
            }
        } else {
            auto& destination = argument == "--report" ? options.json : options.csv;
            if (!destination.empty()) {
                throw std::invalid_argument(std::string(argument) + " can only be specified once.");
            }
            destination = argv[i];
        }
    }
    return options;
}

void print_source(const cliprepair::VideoSource& source)
{
    std::cerr << source.container << " | stream " << source.stream_index << " | " << source.codec
              << " | " << source.width << 'x' << source.height << " | " << source.pixel_format;
    if (source.nominal_frame_rate) {
        std::cerr << " | " << source.nominal_frame_rate->numerator << '/'
                  << source.nominal_frame_rate->denominator << " nominal FPS";
    }
    if (source.duration_seconds) {
        std::cerr << " | " << std::fixed << std::setprecision(2) << *source.duration_seconds << " s";
    }
    std::cerr << '\n';
}

class TerminalProgress {
public:
    void update(const cliprepair::VideoSource& source, std::uint64_t frames, std::optional<double> elapsed)
    {
        if (frames == 1) {
            print_source(source);
            source_shown = true;
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - last_update < std::chrono::milliseconds(400)) {
            return;
        }
        std::optional<double> fraction;
        if (source.reported_frames) {
            fraction = static_cast<double>(frames) / *source.reported_frames;
        } else if (elapsed && source.duration_seconds) {
            fraction = *elapsed / *source.duration_seconds;
        }
        cliprepair::ProgressUpdate event{
            "Analysis / source decode and measurements", std::chrono::duration<double>(now - start).count(),
            frames, source.reported_frames, fraction};
        cliprepair::cli::print_progress(event);
        last_update = now;
    }

    bool source_shown = false;

private:
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_update = start;
};

void print_summary(const cliprepair::AnalysisResult& result)
{
    std::cerr << result.frames.size() << " frames analysed | " << result.identical_pairs
              << " pixel-identical pairs | " << std::fixed << std::setprecision(2)
              << result.elapsed_seconds << " s";
    if (result.elapsed_seconds > 0) {
        std::cerr << " | " << result.frames.size() / result.elapsed_seconds << " FPS";
        const auto duration = result.decoded_duration_seconds ? result.decoded_duration_seconds
                                                              : result.source.duration_seconds;
        if (duration) {
            std::cerr << " | " << *duration / result.elapsed_seconds << "x realtime";
        }
    }
    std::cerr << '\n';
}

} // namespace

int analyse_command(int argc, char* argv[])
{
    Options options;
    try {
        options = parse_options(argc, argv);
    } catch (const std::invalid_argument& error) {
        std::cerr << "cliprepair: " << error.what() << '\n';
        return 2;
    }

    TerminalProgress terminal;
    try {
        std::optional<cliprepair::cli::ReportFile> json;
        std::optional<cliprepair::cli::ReportFile> csv;
        if (!options.json.empty()) {
            json.emplace(options.json);
        }
        if (!options.csv.empty()) {
            if (json && std::filesystem::weakly_canonical(options.json) == std::filesystem::weakly_canonical(options.csv)) {
                throw std::runtime_error("JSON and CSV require different destinations.");
            }
            csv.emplace(options.csv);
        }

        cliprepair::AnalysisProgress progress;
        if (!options.quiet && isatty(STDERR_FILENO) == 1) {
            progress = [&](const auto& source, auto frames, auto elapsed) { terminal.update(source, frames, elapsed); };
        }
        const auto result = cliprepair::analyse_video(options.input, options.analysis, progress);
        if (json) {
            json->write([&](auto& out) { cliprepair::write_json_report(out, result); });
        }
        if (csv) {
            csv->write([&](auto& out) { cliprepair::write_frame_csv(out, result); });
        }
        if (json) {
            json->publish();
        }
        if (csv) {
            csv->publish();
        }
        if (!options.quiet) {
            if (!terminal.source_shown) {
                print_source(result.source);
            }
            print_summary(result);
        }
    } catch (const std::filesystem::filesystem_error&) {
        std::cerr << "cliprepair: cannot access input or report path.\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "cliprepair: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
