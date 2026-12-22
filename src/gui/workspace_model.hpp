// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cliprepair/detection.hpp>
#include <cliprepair/repair.hpp>

#include <QByteArray>
#include <QCoreApplication>
#include <QJsonObject>
#include <QJsonArray>
#include <QTemporaryDir>

#include <map>
#include <memory>

namespace desktop {

struct Report {
    struct ConflictEvidence {
        bool color_motion = false;
        std::optional<bool> duplicate_candidate;
    };
    QTemporaryDir storage;
    QString snapshot, label, evidence_source, blocker;
    QJsonObject source, plan, cadence;
    QJsonArray algorithms, warnings, alternatives, validation;
    std::vector<int> kept, removed, conflicts, unresolved, terminal;
    std::vector<ConflictEvidence> conflict_evidence;
    std::vector<cliprepair::ConflictDecision> decision_history;
    std::map<int, std::size_t> current_decisions;
    std::vector<std::int64_t> seek_pts;
    int count = 0;
    int scan_flags = 0;
    bool signatures = false;
    bool supported = false;
    bool conflict_review_available = false;
    bool endpoint_compatible = false, trim_terminal_compatible = false;
    bool observed_timing = false;
    cliprepair::FrameTiming timing = cliprepair::FrameTiming::insufficient;
    std::uint64_t missing_pts = 0, conflicting_pts = 0;
};

using ReportPtr = std::shared_ptr<Report>;

struct PreparedRepair {
    cliprepair::RepairRequest request;
    cliprepair::RepairPreparation preparation;
    std::vector<cliprepair::RepairReview::AudioOffset> audio_offsets;
    std::shared_ptr<const std::vector<std::int64_t>> target_pts;
    QJsonObject binding;
    QString binding_path;
};

class Documents {
    Q_DECLARE_TR_FUNCTIONS(Documents)
public:
    static ReportPtr analyze(const QString&, cliprepair::DetectionOptions, const cliprepair::AnalysisProgress&,
                             const cliprepair::ProcessingProgress&);
    static ReportPtr load(const QString&);
    static ReportPtr record(const Report&, const cliprepair::ConflictDecision&);
    static QByteArray read(const QString&, std::size_t limit);
    static void publish(const QString&, const QByteArray&);
};

std::filesystem::path path(const QString&);
QString text(std::string_view);
QString rate(const QJsonValue&);
QString rate(cliprepair::Rational);
QString frame_rate(std::optional<cliprepair::Rational>);
QString frame_rate(const QJsonValue&);
std::optional<cliprepair::Rational> rational(const QJsonValue&);
double seconds(const QJsonValue&, const QJsonValue&);

}
