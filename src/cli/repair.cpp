// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "repair.hpp"
#include "progress.hpp"
#include "report_file.hpp"

#include <cliprepair/repair.hpp>

#include <charconv>
#include <iomanip>
#include <iostream>
#include <set>
#include <stdexcept>
#include <unistd.h>

namespace {

using namespace cliprepair;
struct Options {
    RepairRequest request;
    std::filesystem::path binding;
    std::string action = "prepare";
    std::string output = "plan";
    std::string approval;
};

unsigned number(std::string_view text, unsigned limit)
{
    unsigned number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (error != std::errc{} || end != text.data() + text.size() || number > limit)
        throw std::invalid_argument("Invalid numeric repair option.");
    return number;
}

Rational ratio(std::string_view text)
{
    const auto split = text.find('/');
    if (split == text.npos)
        throw std::invalid_argument("Use numerator/denominator for --confirm-rate.");
    const auto n = number(text.substr(0, split), INT32_MAX);
    const auto d = number(text.substr(split + 1), INT32_MAX);
    if (!n || !d)
        throw std::invalid_argument("A confirmed rate must be positive.");
    return {int(n), int(d)};
}

void help()
{
    std::cout << "Usage: cliprepair repair INPUT --analysis-file PATH --destination PATH [OPTION VALUE] ...\n"
                 "  --action prepare|execute|validate     Prepare and review, execute, or audit (default prepare)\n"
                 "  --output plan|json|command|interactive  Preparation display (default plan)\n"
                 "  --binding-file PATH                    Save/load the approval binding (default none)\n"
                 "  --approval SHA256                      Explicit approval of the binding (default none)\n"
                 "  --encoder ffv1|h264                    Choose FFV1/MKV or H.264/MP4 (default ffv1)\n"
                 "  --quality 0–51                         H.264 CRF, zero for lossless (default 0)\n"
                 "  --threads auto|1–64                    CPU thread budget (default auto)\n"
                 "  --variant conservative|trim-terminal   Select the saved variant (default conservative)\n"
                 "  --review-note TEXT                     Justification for a reviewed selection (default empty)\n"
                 "  --confirm-rate N/D                     Confirm the proposed ambiguous rate (default none)\n"
                 "  --confirm-phase INDEX                  Confirm the proposed ambiguous phase (default none)\n"
                 "  --source-policy exact|transfer         Choose the source trust policy (default exact)\n"
                 "  --transfer-check assisted|timeline     Transfer correspondence method (default assisted)\n"
                 "  --original PATH                        Verified reference for missing signatures (default none)\n"
                 "  --declare-frame-alignment yes|no       Confirm unchanged frame slots and acknowledge timing-only limits (default no)\n";
}

Options parse(int argc, char* argv[])
{
    if (!argc || !*argv[0] || std::string_view(argv[0]).starts_with("--"))
        throw std::invalid_argument("repair requires a local input. See repair --help.");
    Options options;
    auto& r = options.request;
    r.source = argv[0];
    std::set<std::string_view> used;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (++i == argc || !*argv[i] || !used.insert(option).second)
            throw std::invalid_argument("Repair options require unique nonempty values.");
        const std::string_view value = argv[i];
        if (option == "--action") {
            if (value != "prepare" && value != "execute" && value != "validate")
                throw std::invalid_argument("Unknown repair action.");
            options.action = value;
        } else if (option == "--output") {
            if (value != "plan" && value != "json" && value != "command" && value != "interactive")
                throw std::invalid_argument("Unknown preparation output.");
            options.output = value;
        } else if (option == "--analysis-file") {
            r.analysis = value;
        } else if (option == "--destination") {
            r.destination = value;
        } else if (option == "--binding-file") {
            options.binding = value;
        } else if (option == "--approval") {
            options.approval = value;
        } else if (option == "--encoder") {
            if (value != "ffv1" && value != "h264")
                throw std::invalid_argument("Unknown video encoder.");
            r.encoder = value == "ffv1" ? Encoder::ffv1 : Encoder::h264;
        } else if (option == "--quality") {
            r.quality = number(value, 51);
        } else if (option == "--threads") {
            r.threads = cliprepair::cli::parse_threads(value);
        } else if (option == "--variant") {
            if (value != "conservative" && value != "trim-terminal")
                throw std::invalid_argument("Unknown recipe variant.");
            r.variant = value == "conservative" ? PlanVariant::conservative : PlanVariant::trim_terminal;
        } else if (option == "--review-note") {
            r.review_note = value;
        } else if (option == "--confirm-rate") {
            r.confirmed_rate = ratio(value);
        } else if (option == "--confirm-phase") {
            r.confirmed_phase = number(value, 20000);
        } else if (option == "--source-policy") {
            if (value != "exact" && value != "transfer")
                throw std::invalid_argument("Unknown source policy.");
            r.policy = value == "exact" ? SourcePolicy::exact : SourcePolicy::transfer;
        } else if (option == "--transfer-check") {
            if (value != "assisted" && value != "timeline")
                throw std::invalid_argument("Unknown transfer check.");
            r.transfer = value == "assisted" ? TransferCheck::assisted : TransferCheck::timeline;
        } else if (option == "--original") {
            r.original = value;
        } else if (option == "--declare-frame-alignment") {
            if (value != "yes" && value != "no")
                throw std::invalid_argument("Invalid alignment declaration.");
            r.alignment_declared = value == "yes";
        } else {
            throw std::invalid_argument("Unknown repair option. See repair --help.");
        }
    }
    if (r.analysis.empty() || r.destination.empty())
        throw std::invalid_argument("--analysis-file and --destination are required.");
    if (!options.binding.empty() && std::filesystem::weakly_canonical(options.binding) ==
        std::filesystem::weakly_canonical(r.destination))
        throw std::invalid_argument("The approval binding and video must have different destinations.");
    if (options.action != "prepare" && (options.binding.empty() || options.approval.empty() || used.contains("--output")))
        throw std::invalid_argument("Execution and audit require --binding-file and --approval.");
    if (options.action == "prepare" && !options.approval.empty())
        throw std::invalid_argument("Prepare the binding before approving it.");
    if (r.policy == SourcePolicy::exact && (used.contains("--transfer-check") || used.contains("--original") ||
        used.contains("--declare-frame-alignment")))
        throw std::invalid_argument("Transfer options require --source-policy transfer.");
    if (r.policy == SourcePolicy::transfer &&
        ((r.transfer == TransferCheck::timeline && !r.original.empty()) ||
         (r.transfer == TransferCheck::assisted && used.contains("--declare-frame-alignment"))))
        throw std::invalid_argument("The requested evidence option does not apply to the selected transfer mode.");
    return options;
}

void save(const std::filesystem::path& path, const RepairPreparation& preparation)
{
    if (path.empty())
        return;
    cliprepair::cli::ReportFile file(path);
    file.write([&](auto& stream) { stream << preparation.binding_json; });
    file.publish();
}

void command(const RepairPreparation& preparation)
{
    std::cout << "Encoder argument preview. The guarded executor generates the selection file and stages the candidate.\n";
    for (const auto& argument : preparation.command_preview)
        std::cout << std::quoted(argument) << '\n';
}

int present(const RepairAudit& audit)
{
    std::cout << audit.json;
    return audit.review_required ? 3 : 0;
}

int interactive(Options options)
{
    if (!isatty(STDIN_FILENO) || options.binding.empty())
        throw std::invalid_argument("Interactive mode requires a terminal and --binding-file for the reviewed approval.");
    auto preparation = prepare_repair(options.request, cliprepair::cli::print_progress);
    for (;;) {
        std::cout << preparation.summary << "Approval SHA-256 " << preparation.approval_sha256 << '\n'
                  << "Choose execute, modify, export, or cancel.\n" << std::flush;
        std::string action;
        if (!std::getline(std::cin, action) || action == "cancel")
            return 0;
        if (action == "export") {
            command(preparation);
        } else if (action == "modify") {
            std::cout << "Choose conservative or trim-terminal, then give your review justification on the next line.\n"
                      << std::flush;
            std::string variant, justification;
            if (!std::getline(std::cin, variant) || !std::getline(std::cin, justification))
                return 0;
            if (variant == "conservative" || variant == "trim-terminal") {
                options.request.variant = variant == "conservative" ? PlanVariant::conservative : PlanVariant::trim_terminal;
                options.request.review_note = std::move(justification);
                preparation = prepare_repair(options.request, cliprepair::cli::print_progress);
            }
        } else if (action == "execute") {
            save(options.binding, preparation);
            return present(execute_repair(options.request, options.binding, preparation.approval_sha256,
                                          cliprepair::cli::print_progress));
        }
    }
}

}

int repair_command(int argc, char* argv[])
{
    if (argc == 1 && std::string_view(argv[0]) == "--help") {
        help();
        return 0;
    }
    try {
        const auto options = parse(argc, argv);
        if (options.action == "execute")
            return present(execute_repair(options.request, options.binding, options.approval, cliprepair::cli::print_progress));
        if (options.action == "validate")
            return present(validate_repair(options.request, options.binding, options.approval, cliprepair::cli::print_progress));
        if (options.output == "interactive")
            return interactive(options);
        const auto preparation = prepare_repair(options.request, cliprepair::cli::print_progress);
        save(options.binding, preparation);
        if (options.output == "json") {
            std::cout << preparation.binding_json;
            std::cerr << "Approval SHA-256 " << preparation.approval_sha256 << '\n';
        } else {
            if (options.output == "command")
                command(preparation);
            else
                std::cout << preparation.summary;
            std::cout << "Approval SHA-256 " << preparation.approval_sha256 << '\n';
        }
        return 0;
    } catch (const std::invalid_argument& error) {
        std::cerr << "cliprepair: " << error.what() << '\n';
        return 2;
    } catch (const std::filesystem::filesystem_error&) {
        std::cerr << "cliprepair: cannot access repair paths.\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "cliprepair: " << error.what() << '\n';
        return 1;
    }
}
