// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cliprepair/version.hpp>

#include "analyse.hpp"
#include "detect.hpp"
#include "repair.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

#include <unistd.h>

namespace {

enum class Action { none, help, about, version };

bool terminal_supports_color()
{
    const char* no_color = std::getenv("NO_COLOR");
    const char* term = std::getenv("TERM");
    return isatty(STDOUT_FILENO) == 1
        && (no_color == nullptr || *no_color == '\0')
        && term != nullptr && *term != '\0' && std::string_view(term) != "dumb";
}

void print_banner(bool color)
{
    constexpr std::string_view logo = R"(   ____ _ _       ____                  _
  / ___| (_)_ __ |  _ \ ___ _ __   __ _(_)_ __
 | |   | | | '_ \| |_) / _ \ '_ \ / _` | | '__|
 | |___| | | |_) |  _ <  __/ |_) | (_| | | |
  \____|_|_| .__/|_| \_\___| .__/ \__,_|_|_|
           |_|             |_|
)";
    constexpr std::string_view reset = "\033[39m";

    std::cout << (color ? "\033[36m" : "") << logo
              << (color ? reset : "") << "\n  "
              << (color ? "\033[33m" : "") << "N A N O T A N K"
              << (color ? reset : "") << "                        v" << cliprepair::version()
              << "\n  Temporal Video Analysis & Repair Engine\n"
                 "  Licensed under GPL-3.0-or-later\n\n";
}

void print_help()
{
    std::cout << "Usage: cliprepair [--help | --about | --version] [--no-color] [--no-banner]\n"
                 "       cliprepair analyze INPUT [OPTION VALUE] ...\n"
                 "       cliprepair repair INPUT --analysis-file PATH --destination PATH [OPTION VALUE] ...\n"
                 "       cliprepair analyse INPUT [--report REPORT.json] [--csv FRAMES.csv]\n"
                 "                          [--analysis-width PIXELS] [--threads auto|N] [--quiet]\n\n"
                 "  --help       Show this help\n"
                 "  --about      Show copyright and license information\n"
                 "  --version    Print the version number\n"
                 "  --no-color   Disable terminal colors\n"
                 "  --no-banner  Hide the banner\n";
}

void print_about()
{
    std::cout << "NanoTank ClipRepair\n"
                 "Copyright (C) 2026 NanoTank\n"
                 "The core library and CLI are licensed under GPL-3.0-or-later.\n"
                 "See COPYING (GNU GPL v3).\n";
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc > 1 && std::string_view(argv[1]) == "repair") {
        return repair_command(argc - 2, argv + 2);
    }
    if (argc > 1 && std::string_view(argv[1]) == "analyze") {
        return detect_command(argc - 2, argv + 2);
    }
    if (argc > 1 && std::string_view(argv[1]) == "analyse") {
        return analyse_command(argc - 2, argv + 2);
    }

    Action action = Action::none;
    bool no_color = false;
    bool no_banner = false;

    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        Action requested;
        if (argument == "--help") {
            requested = Action::help;
        } else if (argument == "--about") {
            requested = Action::about;
        } else if (argument == "--version") {
            requested = Action::version;
        } else if (argument == "--no-color") {
            no_color = true;
            continue;
        } else if (argument == "--no-banner") {
            no_banner = true;
            continue;
        } else {
            std::cerr << "cliprepair: unknown argument '" << argument << "'. See --help.\n";
            return 2;
        }

        if (action != Action::none && action != requested) {
            std::cerr << "cliprepair: use only one of --help, --about, or --version.\n";
            return 2;
        }
        action = requested;
    }

    if (action == Action::version) {
        std::cout << cliprepair::version() << '\n';
        return 0;
    }

    if (!no_banner) {
        print_banner(!no_color && terminal_supports_color());
    }
    if (action == Action::about) {
        print_about();
    } else {
        print_help();
    }
    return 0;
}
