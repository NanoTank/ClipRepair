// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "workspace_model.hpp"

#include "repair_internal.hpp"
#include "report_file.hpp"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <stdexcept>
#include <sstream>

namespace desktop {
namespace {

void require(bool valid, const QString& error)
{
    if (!valid)
        throw std::runtime_error(error.toUtf8().toStdString());
}

std::vector<int> indices(const QJsonValue& value, int count, const QString& error)
{
    require(value.isArray(), error);
    std::vector<int> result;
    for (const auto& entry : value.toArray()) {
        const auto index = entry.toInt(-1);
        require(index >= 0 && index < count, error);
        result.push_back(index);
    }
    std::ranges::sort(result);
    require(std::ranges::adjacent_find(result) == result.end(), error);
    return result;
}

void decode_report(Report& report, const QByteArray& bytes)
{
    const auto doc = QJsonDocument::fromJson(bytes);
    const auto root = doc.object();
    const auto err = QCoreApplication::translate("Documents", "This is not a complete ClipRepair analysis JSON.");
    require(root.value("schema") == QStringLiteral("cliprepair.duplicate-frames-analysis") &&
            root.value("schema_version").toInt() == 1, err);
    for (const auto* key : {"algorithm_abi", "frame_data_version", "raster_version",
                            "pair_measurement_version", "cadence_data_version"})
        require(root.value(key).toInt() == 1, err);
    const auto settings = root.value("settings").toObject();
    require(settings.value("group") == QStringLiteral("duplicate-frames") &&
            settings.value("algorithm") == QStringLiteral("auto"), err);
    report.source = root.value("source").toObject();
    report.plan = root.value("plan").toObject();
    report.cadence = root.value("cadence").toObject();
    report.algorithms = root.value("algorithms").toArray();
    report.validation = root.value("validation").toArray();
    report.alternatives = root.value("alternatives").toArray();
    report.warnings = root.value("command_restrictions").toArray();
    const QRegularExpression digest(QStringLiteral("^[a-f0-9]{64}$"));
    require(digest.match(report.source.value("sha256").toString()).hasMatch() &&
            report.source.value("digest_algorithm") == QStringLiteral("sha256") &&
            report.source.value("digest_scope") == QStringLiteral("complete-file") &&
            report.source.value("file_size_bytes").toDouble() > 0 &&
            rational(report.source.value("time_base")).has_value(), err);

    const auto coverage = root.value("coverage").toObject();
    const auto frames = root.value("frames").toArray();
    const auto pairs = root.value("pairs").toArray();
    report.count = coverage.value("end_frame").toInt();
    require(report.count >= 1 && report.count <= int(cliprepair::maximum_frames) &&
            coverage.value("decode") == QStringLiteral("sequential") &&
            coverage.value("first_frame").toInt(-1) == 0 &&
            root.value("frame_columns").toArray().size() == 5 && frames.size() == report.count &&
            root.value("pair_columns").toArray().size() == 11 &&
            coverage.value("measurement_rows").toInt(-1) == pairs.size() &&
            pairs.size() == report.count - 1 && !report.algorithms.empty(), err);
    int expected_index = 0;
    for (const auto& value : frames) {
        const auto row = value.toArray();
        require(row.size() == 5 && row[0].toInt(-1) == expected_index++ && row[3].isDouble(), err);
        report.scan_flags |= row[3].toInt();
    }
    for (const auto& value : pairs)
        require(value.toArray().size() == 11, err);

    report.kept = indices(report.plan.take("keep_indices"), report.count, err);
    report.removed = indices(report.plan.take("remove_indices"), report.count, err);
    report.conflicts = indices(report.plan.take("unresolved_conflicts"), report.count, err);
    report.unresolved = report.conflicts;
    const auto frame_columns = root.value("frame_columns").toArray();
    const auto pair_columns = root.value("pair_columns").toArray();
    for (const int index : report.conflicts) {
        // Comparison i in the saved plan refers to presentation frames i - 1 and i.
        require(index > 0, err);
        Report::ConflictEvidence evidence;
        if (frame_columns[3] == QStringLiteral("flags"))
            evidence.color_motion = frames[index].toArray()[3].toInt() & CR_COLOR_MOTION;
        const auto pair = pairs[index - 1].toArray();
        if (pair_columns[0] == QStringLiteral("index") && pair_columns[9] == QStringLiteral("candidate") &&
            pair_columns[10] == QStringLiteral("valid") && pair[0].toInt(-1) == index && pair[10].toInt() == 1) {
            const auto candidate = pair[9].toInt(-1);
            if (candidate == 0 || candidate == 1)
                evidence.duplicate_candidate = candidate == 1;
        }
        report.conflict_evidence.push_back(evidence);
    }
    report.terminal = indices(report.plan.take("possible_terminal_padding"), report.count, err);
    report.supported = report.cadence.value("supported").toBool();
    const auto correspondence = root.value("correspondence");
    if (!correspondence.isUndefined()) {
        const auto object = correspondence.toObject();
        require(object.value("version").toInt() == 1 && object.value("frames").toArray().size() == report.count, err);
        report.signatures = true;
    }
}

ReportPtr snapshot(const QByteArray& bytes)
{
    auto report = std::make_shared<Report>();
    decode_report(*report, bytes);
    require(report->storage.isValid(), QCoreApplication::translate("Documents", "Cannot create local session storage."));
    report->snapshot = report->storage.filePath(QStringLiteral("analysis.json"));
    Documents::publish(report->snapshot, bytes);
    try {
        auto review = cliprepair::inspect_conflict_plan(path(report->snapshot));
        report->kept.assign(review.keep.begin(), review.keep.end());
        report->removed.assign(review.remove.begin(), review.remove.end());
        report->unresolved.assign(review.unresolved.begin(), review.unresolved.end());
        report->decision_history = std::move(review.history);
        for (std::size_t i = 0; i < report->decision_history.size(); ++i) {
            const auto& decision = report->decision_history[i];
            if (decision.action == cliprepair::ConflictAction::unresolved)
                report->current_decisions.erase(decision.frame_index);
            else
                report->current_decisions[decision.frame_index] = i;
        }
        report->endpoint_compatible = review.endpoint_compatible;
        report->trim_terminal_compatible = review.trim_terminal_compatible;
        report->blocker = text(review.blocker);
        report->conflict_review_available = true;
    } catch (const std::exception& error) {
        report->blocker = text(error.what());
    }
    return report;
}

}

std::filesystem::path path(const QString& name)
{
    return name.toUtf8().toStdString();
}

QString text(std::string_view input)
{
    return QString::fromUtf8(input.data(), qsizetype(input.size()));
}

std::optional<cliprepair::Rational> rational(const QJsonValue& value)
{
    const auto record = value.toObject();
    const int numerator = record.value("numerator").toInt();
    const int denominator = record.value("denominator").toInt();
    if (numerator > 0 && denominator > 0)
        return cliprepair::Rational{numerator, denominator};
    return {};
}

QString rate(cliprepair::Rational value)
{
    return QStringLiteral("%1/%2").arg(value.numerator).arg(value.denominator);
}

QString rate(const QJsonValue& value)
{
    const auto ratio = rational(value);
    return ratio ? rate(*ratio) : QCoreApplication::translate("Documents", "Unknown");
}

QString frame_rate(std::optional<cliprepair::Rational> value)
{
    if (!value || value->numerator <= 0 || value->denominator <= 0)
        return QCoreApplication::translate("Documents", "Unknown");
    const auto decimal = QLocale().toString(double(value->numerator) / value->denominator, 'f', 3);
    return QStringLiteral("%1 FPS (%2)").arg(decimal, rate(*value));
}

QString frame_rate(const QJsonValue& value)
{
    if (!value.isString())
        return frame_rate(rational(value));
    // The binding schema represents rational rates as numerator/denominator strings.
    const auto parts = value.toString().split(u'/');
    if (parts.size() != 2)
        return frame_rate(std::nullopt);
    return frame_rate(cliprepair::Rational{parts[0].toInt(), parts[1].toInt()});
}

double seconds(const QJsonValue& ticks, const QJsonValue& time_base)
{
    const auto basis = rational(time_base);
    return basis ? double(ticks.toInteger()) * basis->numerator / basis->denominator : 0.;
}

ReportPtr Documents::analyze(const QString& source, cliprepair::DetectionOptions options,
                             const cliprepair::AnalysisProgress& frames, const cliprepair::ProcessingProgress& phases)
{
    const auto result = cliprepair::analyze_video(path(source), std::move(options), frames, phases);
    std::ostringstream stream;
    cliprepair::write_detection_json(stream, result);
    const auto bytes = std::move(stream).str();
    auto report = snapshot(QByteArray::fromRawData(bytes.data(), qsizetype(bytes.size())));
    report->evidence_source = source;
    report->label = tr("Current analysis");
    report->observed_timing = true;
    report->timing = result.decoded.timing;
    report->missing_pts = result.decoded.missing_timestamps;
    report->conflicting_pts = result.decoded.conflicting_timestamps;
    for (const auto& frame : result.frames) {
        if (!(frame.flags & CR_HAS_PTS) || frame.flags & (CR_TIMESTAMP_CONFLICT | CR_DECODE_WARNING) ||
            (!report->seek_pts.empty() && report->seek_pts.back() >= frame.pts)) {
            report->seek_pts.clear();
            break;
        }
        report->seek_pts.push_back(frame.pts);
    }
    return report;
}

ReportPtr Documents::load(const QString& source)
{
    auto report = snapshot(read(source, 256 * 1024 * 1024));
    report->label = source;
    return report;
}

ReportPtr Documents::record(const Report& current, const cliprepair::ConflictDecision& decision)
{
    const auto bytes = cliprepair::record_conflict_decision(path(current.snapshot), decision);
    auto revised = snapshot(QByteArray::fromRawData(bytes.data(), qsizetype(bytes.size())));
    revised->label = current.label;
    revised->evidence_source = current.evidence_source;
    revised->seek_pts = current.seek_pts;
    revised->observed_timing = current.observed_timing;
    revised->timing = current.timing;
    revised->missing_pts = current.missing_pts;
    revised->conflicting_pts = current.conflicting_pts;
    return revised;
}

QByteArray Documents::read(const QString& name, std::size_t limit)
{
    cliprepair::SourceFile file(path(name));
    const auto bytes = cliprepair::repair_detail::read_bound_file(file, limit);
    file.verify_stable();
    return QByteArray(bytes.data(), qsizetype(bytes.size()));
}

void Documents::publish(const QString& name, const QByteArray& bytes)
{
    cliprepair::ReportFile file(path(name));
    file.write([&](std::ostream& out) { out.write(bytes.constData(), bytes.size()); });
    file.publish();
}

}
