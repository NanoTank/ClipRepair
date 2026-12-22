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
enum class ConflictAction { keep, remove, unresolved };

struct ConflictDecision {
    std::string problem_group;
    std::uint32_t frame_index;
    ConflictAction action;
    std::string note;
};

struct ConflictPlanReview {
    std::vector<ConflictDecision> history;
    std::vector<std::uint32_t> keep, remove, unresolved;
    bool endpoint_compatible = false;
    bool trim_terminal_compatible = false;
    std::string blocker;
};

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

struct RepairReview {
    RepairPreparation preparation;
    struct AudioOffset { int stream_index; double audio_minus_video_seconds; };
    std::vector<AudioOffset> audio_offsets;
    std::vector<std::int64_t> target_pts;
};

struct RepairAudit {
    std::string json;
    bool review_required = false;
};

// Checks the saved report and its selection using the same rules as preparation.
// This does not read media or authorize repair.
void check_repair_analysis(const std::filesystem::path&);
ConflictPlanReview inspect_conflict_plan(const std::filesystem::path&);
// Appends a decision to a copy of the saved analysis. No media is opened or authorized.
std::string record_conflict_decision(const std::filesystem::path&, const ConflictDecision&);

RepairPreparation prepare_repair(const RepairRequest&, const ProcessingProgress& = {});
RepairReview prepare_repair_review(const RepairRequest&, const ProcessingProgress& = {});
RepairAudit execute_repair(const RepairRequest&, const std::filesystem::path& binding,
                           std::string_view approved_sha256, const ProcessingProgress& = {});
RepairAudit validate_repair(const RepairRequest&, const std::filesystem::path& binding,
                            std::string_view approved_sha256, const ProcessingProgress& = {});

}
