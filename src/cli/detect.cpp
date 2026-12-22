// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "detect.hpp"
#include "progress.hpp"
#include "report_file.hpp"

#include <cliprepair/detection.hpp>

#include <charconv>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {

struct Options {
    std::filesystem::path input;
    std::filesystem::path output_file, analysis_output;
    std::string output = "plan";
    cliprepair::DetectionOptions detection;
    cliprepair::CommandOptions command;
};

template<class T>
T number(std::string_view input)
{
    T value{};
    const auto [end, status] = std::from_chars(input.data(), input.data() + input.size(), value);
    if (status != std::errc{} || end != input.data() + input.size())
        throw std::invalid_argument("Expected a numeric option value.");
    return value;
}

Options parse(int argc, char* argv[])
{
    if (!argc || std::string_view(argv[0]).empty() || std::string_view(argv[0]).starts_with("--"))
        throw std::invalid_argument("analyze requires a local input video. See analyze --help.");

    Options options;
    options.input = argv[0];
    std::set<std::string_view> used;
    for (int i = 1; i < argc; ++i) {
        const std::string_view key = argv[i];
        if (!key.starts_with("--") || i + 1 == argc || std::string_view(argv[i + 1]).starts_with("--"))
            throw std::invalid_argument("Each analyze option requires a value. See analyze --help.");
        const std::string_view value = argv[++i];
        if (value.empty() || (key != "--parameter" && !used.insert(key).second))
            throw std::invalid_argument("Empty or repeated analyze option.");
        if (key == "--group") {
            options.detection.group = value;
        } else if (key == "--algorithm") {
            options.detection.algorithm = value;
        } else if (key == "--plugin-directory") {
            options.detection.plugin_directory = value;
        } else if (key == "--threads") {
            options.detection.threads = cliprepair::cli::parse_threads(value, true);
        } else if (key == "--signatures") {
            if (value != "yes" && value != "no")
                throw std::invalid_argument("--signatures must be yes or no.");
            options.detection.signatures = value == "yes";
        } else if (key == "--raster-width") {
            options.detection.raster_width = number<unsigned>(value);
        } else if (key == "--output") {
            options.output = value;
        } else if (key == "--output-file") {
            options.output_file = value;
        } else if (key == "--analysis-output") {
            options.analysis_output = value;
        } else if (key == "--sample-seconds") {
            options.command.sample_seconds = number<unsigned>(value);
        } else if (key == "--sample-output") {
            options.command.sample_output = value;
        } else if (key == "--full-output") {
            options.command.full_output = value;
        } else if (key == "--command-scope") {
            if (value == "sample")
                options.command.scope = cliprepair::CommandScope::sample;
            else if (value == "full")
                options.command.scope = cliprepair::CommandScope::full;
            else if (value != "both")
                throw std::invalid_argument("--command-scope must be both, sample or full.");
        } else if (key == "--parameter") {
            const auto eq = value.find('=');
            if (!eq || eq == value.npos ||
                !options.detection.parameters.emplace(std::string(value.substr(0, eq)),
                                                      number<double>(value.substr(eq + 1))).second)
                throw std::invalid_argument("--parameter requires a unique ALGORITHM.KEY=VALUE.");
        } else {
            throw std::invalid_argument("Unknown analyze option. See analyze --help.");
        }
    }
    if (options.output != "plan" && options.output != "json" && options.output != "csv" && options.output != "command")
        throw std::invalid_argument("--output must be plan, json, csv or command.");
    if (!options.analysis_output.empty() && (options.output == "json" ||
        (!options.output_file.empty() && std::filesystem::weakly_canonical(options.analysis_output) ==
             std::filesystem::weakly_canonical(options.output_file))))
        throw std::invalid_argument("--analysis-output requires a separate destination and a non-JSON primary output.");
    if (options.output != "command" && (used.contains("--command-scope") || used.contains("--sample-seconds") ||
        used.contains("--sample-output") || used.contains("--full-output")))
        throw std::invalid_argument("Command options require --output command.");
    if (options.command.scope == cliprepair::CommandScope::sample && used.contains("--full-output"))
        throw std::invalid_argument("--full-output requires full command scope.");
    if (options.command.scope == cliprepair::CommandScope::full &&
        (used.contains("--sample-output") || used.contains("--sample-seconds")))
        throw std::invalid_argument("Sample options require sample command scope.");
    if (options.command.sample_seconds < 1 || options.command.sample_seconds > 86400)
        throw std::invalid_argument("--sample-seconds must be between 1 and 86400.");
    return options;
}

}

void print_detection_help(std::ostream& out)
{
    out << "Usage: cliprepair analyze INPUT [OPTION VALUE] ...\n"
           "  --group duplicate-frames          Select the problem group (default duplicate-frames)\n"
           "  --algorithm auto|ID               Select an algorithm and its dependencies (default auto)\n"
           "  --plugin-directory PATH           Use a trusted directory (default plugins/algorithms beside the executable)\n"
           "  --threads auto|1–64              CPU thread budget (default auto)\n"
           "  --signatures yes|no               Include transfer signatures in JSON (default no)\n"
           "  --raster-width 1–8192             Maximum luma raster width (default 320)\n"
           "  --parameter ALGORITHM.KEY=VALUE   Set a declared parameter; may be repeated\n"
           "  --output plan|json|csv|command    Choose the representation (default plan)\n"
           "  --output-file PATH                Write a new file (default stdout)\n"
           "  --analysis-output PATH            Also save complete JSON (default disabled)\n"
           "  --command-scope both|sample|full   Choose commands to export (default both)\n"
           "  --sample-seconds 1–86400          Middle sample length (default 20)\n"
           "  --sample-output PATH              Sample candidate (default cliprepair-sample.mkv)\n"
           "  --full-output PATH                Full candidate (default cliprepair-full.mkv)\n";
}

int detect_command(int argc, char* argv[])
{
    if (argc == 1 && std::string_view(argv[0]) == "--help") {
        print_detection_help(std::cout);
        return 0;
    }
    try {
        const auto options = parse(argc, argv);
        std::optional<cliprepair::cli::ReportFile> file, report;
        if (!options.output_file.empty())
            file.emplace(options.output_file);
        if (!options.analysis_output.empty())
            report.emplace(options.analysis_output);
        const auto analysis = cliprepair::analyze_video(options.input, options.detection, {},
                                                        cliprepair::cli::print_progress);
        const auto write = [&](std::ostream& out) {
            if (options.output == "json")
                cliprepair::write_detection_json(out, analysis);
            else if (options.output == "csv")
                cliprepair::write_detection_csv(out, analysis);
            else if (options.output == "command")
                cliprepair::write_ffmpeg_script(out, analysis, options.input, options.command);
            else
                cliprepair::write_plan(out, analysis);
        };
        if (report)
            report->write([&](auto& out) { cliprepair::write_detection_json(out, analysis); });
        if (file) {
            file->write(write);
            file->publish();
        } else {
            write(std::cout);
            if (!std::cout)
                throw std::runtime_error("Cannot write analysis output.");
        }
        if (report)
            report->publish();
    } catch (const std::invalid_argument& error) {
        std::cerr << "cliprepair: " << error.what() << '\n';
        return 2;
    } catch (const std::filesystem::filesystem_error&) {
        std::cerr << "cliprepair: cannot access input, trusted plugin directory or output path.\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "cliprepair: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
