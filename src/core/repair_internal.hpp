// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "source_file.hpp"

#include <cliprepair/detection.hpp>
#include <cliprepair/repair.hpp>

#include <array>
#include <span>

namespace cliprepair { class Phase; }

namespace cliprepair::repair_detail {

void require(bool, const char*);
std::string sha256(std::string_view);
void quote(std::ostream&, std::string_view);
bool is_digest(std::string_view);

using Digest = std::array<std::uint8_t, 32>;
Digest digest(std::span<const std::uint8_t>);

struct SavedAnalysis {
    std::string digest;
    DetectionResult evidence;
    std::vector<ConflictDecision> decisions;
    std::optional<RepairPlan> reviewed;

    const RepairPlan& selection() const { return reviewed ? *reviewed : evidence.plan; }
    size_t resolved_conflicts() const { return evidence.plan.unresolved.size() - selection().unresolved.size(); }
};

SavedAnalysis read_analysis(SourceFile&);
std::string selection_blocker(const RepairPlan&);
bool valid_terminal_trim(const RepairPlan&);
void write_conflict_decisions(std::ostream&, const std::vector<ConflictDecision>&);
std::string read_bound_file(SourceFile&, size_t maximum);

struct AudioPacket {
    Digest payload;
    std::int64_t pts, dts, duration;
    std::uint32_t skip, discard;
    std::uint32_t side_flags, flags;
};

struct Stream {
    int index = 0;
    unsigned disposition = 0;
    Rational time_base{};
    std::string codec, layout;
    int sample_rate = 0, channels = 0, initial_padding = 0, trailing_padding = 0;
    Digest codec_configuration{};
    std::map<std::string, std::string> metadata;
    std::vector<AudioPacket> packets;
};

struct Media {
    VideoSource video;
    unsigned disposition = 0;
    std::string color_range, color_space, primaries, transfer, chroma_location;
    Rational aspect{};
    std::vector<cr_frame_v1> frames;
    std::vector<Digest> hashes;
    std::vector<FrameSignature> signatures;
    std::vector<std::array<std::uint8_t, 128>> perceptual;
    std::map<std::string, std::string> metadata, video_metadata;
    std::vector<Stream> audio;
    bool residual_supported = false;
    bool residual_informative = false;
};

struct ScanOptions {
    bool signatures = false, perceptual = false, residual = false;
    const std::vector<std::uint32_t>* selection = nullptr;
    bool all_hashes = false;
    unsigned thread_budget = 1;
    Phase* progress = nullptr;
};

Media scan(SourceFile&, const ScanOptions& = {});
Rational verified_rate(const Media&);
void check_timeline(const Media&, const SavedAnalysis&, Rational, bool exact);
bool equal_rate(Rational, Rational);

struct Correspondence {
    enum class Status { exact, supported, inconclusive, conflict, declared };
    Status status = Status::exact;
    size_t anchors = 0, unverified = 0, displaced = 0;
    std::vector<std::pair<size_t, size_t>> unverified_ranges;
};

Correspondence compare(std::span<const FrameSignature>, std::span<const FrameSignature>);
std::string_view name(Correspondence::Status);
FrameSignature structural_signature(const AVFrame&);
std::array<std::uint8_t, 128> luma_cells(const AVFrame&, unsigned columns, unsigned rows);

struct Execution {
    std::vector<std::uint32_t> keep;
    Rational rate{};
    int clock = 0;
    std::int64_t start = 0, step = 0;
};

RepairAudit audit(const Media&, const Media&, const Execution&, const RepairRequest&,
                  std::string_view original_sha256, std::string_view target_sha256,
                  std::string_view approval_sha256, std::string_view output_sha256, size_t manual_conflicts);

}
