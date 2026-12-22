// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/analysis.hpp>
#include <cliprepair/progress.hpp>

#include <string_view>

namespace cliprepair {

enum class SourcePolicy { exact, transfer };
enum class TransferCheck { assisted, timeline };
enum class Encoder { ffv1, h264 };
enum class PlanVariant { conservative, trim_terminal };

struct RepairRequest {
    std::filesystem::path source, analysis, destination, original;
    SourcePolicy policy = SourcePolicy::exact;
    TransferCheck transfer = TransferCheck::assisted;
    Encoder encoder = Encoder::ffv1;
    PlanVariant variant = PlanVariant::conservative;
    unsigned quality = 0;
    bool alignment_declared = false;
    std::string review_note;
    std::optional<Rational> confirmed_rate;
    std::optional<unsigned> confirmed_phase;
    unsigned threads = 0;
};

struct RepairPreparation {
    std::string binding_json, approval_sha256, summary;
    std::vector<std::string> command_preview;
};

struct RepairAudit {
    std::string json;
    bool review_required = false;
};

RepairPreparation prepare_repair(const RepairRequest&, const ProcessingProgress& = {});
RepairAudit execute_repair(const RepairRequest&, const std::filesystem::path& binding,
                           std::string_view approved_sha256, const ProcessingProgress& = {});
RepairAudit validate_repair(const RepairRequest&, const std::filesystem::path& binding,
                            std::string_view approved_sha256, const ProcessingProgress& = {});

}
