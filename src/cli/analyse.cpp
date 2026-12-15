// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "analyse.hpp"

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
    options.input = argv[0];
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--quiet") {
            options.quiet = true;
            continue;
        }
        if (argument != "--report" && argument != "--csv" && argument != "--analysis-width") {
            throw std::invalid_argument("unknown analyse option '" + std::string(argument) + "'. See --help.");
        }
        if (++i == argc || std::string_view(argv[i]).empty() || std::string_view(argv[i]).starts_with("--")) {
            throw std::invalid_argument(std::string(argument) + " requires a value.");
        }
        if (argument == "--analysis-width") {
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

class ReportFile {
public:
    explicit ReportFile(const std::filesystem::path& destination) : destination(destination)
    {
        std::error_code error;
        const auto status = std::filesystem::symlink_status(destination, error);
        if (status.type() != std::filesystem::file_type::not_found || destination.filename().empty()) {
            throw std::runtime_error("Report destination already exists or is inaccessible.");
        }
        auto name = (destination.parent_path() / ".cliprepair-XXXXXX").string();
        const int file = mkstemp(name.data());
        if (file < 0) {
            throw std::runtime_error("Cannot create a temporary report file.");
        }
        close(file);
        temporary = std::move(name);
    }

    ReportFile(const ReportFile&) = delete;
    ReportFile& operator=(const ReportFile&) = delete;

    ~ReportFile()
    {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
    }

    void write(void (*serialize)(std::ostream&, const cliprepair::AnalysisResult&),
               const cliprepair::AnalysisResult& analysis) const
    {
        std::ofstream output(temporary, std::ios::binary);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        serialize(output, analysis);
        output.close();
    }

    void publish() const
    {
        // A hard link publishes a complete file and fails atomically if the target exists.
        std::error_code error;
        std::filesystem::create_hard_link(temporary, destination, error);
        if (error) {
            throw std::runtime_error("Cannot publish report at its destination.");
        }
    }

private:
    std::filesystem::path destination;
    std::filesystem::path temporary;
};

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
        if (fraction) {
            std::cerr << '\r' << std::setw(3) << static_cast<int>(std::clamp(*fraction * 100, 0.0, 100.0))
                      << "% | " << frames << " frames" << std::flush;
            last_update = now;
            progress_shown = true;
        }
    }

    void finish()
    {
        if (progress_shown) {
            std::cerr << '\n';
            progress_shown = false;
        }
    }

    bool source_shown = false;

private:
    std::chrono::steady_clock::time_point last_update = std::chrono::steady_clock::now();
    bool progress_shown = false;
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
        std::optional<ReportFile> json;
        std::optional<ReportFile> csv;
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
        terminal.finish();
        if (json) {
            json->write(cliprepair::write_json_report, result);
        }
        if (csv) {
            csv->write(cliprepair::write_frame_csv, result);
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
        terminal.finish();
        std::cerr << "cliprepair: cannot access input or report path.\n";
        return 1;
    } catch (const std::exception& error) {
        terminal.finish();
        std::cerr << "cliprepair: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
