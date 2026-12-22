// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QGroupBox>
#include <QImage>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <span>

namespace desktop {
namespace {

QString unsigned_text(std::uint64_t number)
{
    return QLocale().toString(qulonglong(number));
}

QString decimal(double number, int places = 3)
{
    return QLocale().toString(number, 'f', places);
}

bool rate_equal(cliprepair::Rational a, cliprepair::Rational b)
{
    return qint64(a.numerator) * b.denominator == qint64(b.numerator) * a.denominator;
}

bool binding_ready(const std::optional<PreparedRepair>& prepared)
{
    if (!prepared)
        return false;
    const auto state = prepared->binding.value("correspondence").toString();
    return state == QStringLiteral("exact") || state == QStringLiteral("supported") ||
           state == QStringLiteral("operator-declared");
}

bool unverified_slot(const std::optional<PreparedRepair>& prepared, int index)
{
    if (!prepared)
        return false;
    for (const auto& range : prepared->binding.value("unverified_intervals").toArray()) {
        const auto bounds = range.toArray();
        if (bounds.size() == 2 && index >= bounds[0].toInt() && index < bounds[1].toInt())
            return true;
    }
    return false;
}

bool lossy(const std::optional<PreparedRepair>& binding)
{
    return binding && binding->request.quality > 0;
}

bool profile_matches(const cliprepair::MediaInfo& info, bool mp4)
{
    return std::ranges::all_of(info.audio, [mp4](const auto& audio) {
        return mp4 ? audio.codec == "aac" : audio.codec.starts_with("pcm_");
    });
}

}

void MainWindow::refresh()
{
    const bool ready = binding_ready(prepared);
    const auto& clip = target ? target : source;
    const bool can_inspect = !previewFile().isEmpty();
    const bool preview_work = busy && job == Job::preview;
    const bool h264 = encoder->currentIndex() == 1;
    const bool profile = clip && profile_matches(clip->info, h264);
    const bool plan_ok = report && report->supported && report->blocker.isEmpty();
    const bool duration_ok = report && (variant == cliprepair::PlanVariant::trim_terminal ?
        report->trim_terminal_compatible : report->endpoint_compatible);
    const bool timeline = transfer_mode->currentIndex() == 1;
    const bool known_unsupported = clip && (clip->info.ancillary_streams || clip->info.chapters_or_programs ||
        clip->info.declared.hdr || clip->info.declared.scan == cliprepair::ScanType::interlaced);
    open_action->setEnabled(!busy);
    load_action->setEnabled(!busy);
    save_action->setEnabled(!busy && bool(report));
    settings_action->setEnabled(!busy);
    group->setEnabled(!busy);
    analyze_button->setEnabled(!busy && source && !target && group->isChecked());
    transfer_button->setEnabled(!busy && bool(report));
    selection_hint->setText(!group->isChecked() ? tr("Select a problem group to start.") :
                            target ? tr("The derivative uses the loaded plan.") :
                            source ? tr("Analyze this source explicitly to look for duplicate-frame cadence.") :
                                     tr("Open a video to start."));
    transfer_settings->setVisible(target.has_value());
    transfer_settings->setEnabled(!busy);
    original->setEnabled(!timeline);
    alignment->setVisible(timeline);
    output_settings->setEnabled(!busy && bool(clip));
    quality->setEnabled(h264);
    modify_button->setEnabled(plan_ok);
    prepare_button->setEnabled(!busy && clip && group->isChecked() && plan_ok && duration_ok && profile &&
        !known_unsupported && !destination->text().trimmed().isEmpty() && (!target || !timeline || alignment->isChecked()));
    execute_button->setEnabled(!busy && ready && !audit);
    binding_button->setEnabled(!busy && prepared.has_value());
    command_button->setEnabled(!busy && ready);
    save_binding_button->setEnabled(!busy && ready);
    validate_button->setEnabled(!busy && audit && !approved.isEmpty());
    save_audit_button->setEnabled(!busy && audit.has_value());
    audit_box->setVisible(audit.has_value());
    cancel_button->setVisible(busy && !preview_work && cancellation_allowed);
    cancel_button->setEnabled(cancellation_allowed && cancel && !cancel->load());
    progress_bar->setVisible(busy && !preview_work);
    cpu_status->setText(tr("CPU: %1").arg(threads ? QString::number(threads) : tr("Auto")));

    const QSignalBlocker seek_guard(seek), jump_guard(jump_frame), intervals_guard(unverified);
    seek->setRange(0, report ? std::max(0, report->count - 1) : 0);
    seek->setEnabled(can_inspect && (!busy || preview_work));
    jump_frame->setRange(seek->minimum(), seek->maximum());
    jump_frame->setEnabled(seek->isEnabled());
    previous_button->setEnabled(seek->isEnabled());
    next_button->setEnabled(seek->isEnabled());
    previous_removal->setEnabled(seek->isEnabled() && (!report->removed.empty() ||
        (variant == cliprepair::PlanVariant::trim_terminal && !report->terminal.empty())));
    next_removal->setEnabled(previous_removal->isEnabled());
    previous_conflict->setEnabled(seek->isEnabled() && !report->unresolved.empty());
    next_conflict->setEnabled(previous_conflict->isEnabled());
    unverified->clear();
    unverified->addItem(tr("Select an interval to inspect"));
    if (prepared) {
        for (const auto& entry : prepared->binding.value("unverified_intervals").toArray()) {
            const auto range = entry.toArray();
            if (range.size() == 2)
                unverified->addItem(tr("Frames %1–%2").arg(range[0].toInt()).arg(range[1].toInt() - 1), range[0].toInt());
        }
    }
    unverified->setEnabled(!busy && unverified->count() > 1 && can_inspect);

    if (!clip) {
        profile_note->setText(tr("A local source or derivative is needed before preparing a binding."));
    } else if (known_unsupported) {
        profile_note->setText(tr("The source declares HDR, interlacing, or unsupported additional streams, chapters or programs."));
    } else if (!profile) {
        profile_note->setText(h264 ? tr("This profile can copy AAC only.") :
            tr("This profile requires compatible PCM audio. Choose H.264/MP4 for AAC."));
    } else {
        profile_note->setText(tr("The engine checks compatibility and copies supported audio packets. "
                                 "Video is re-encoded at the original resolution; validated source properties and A/V timing are preserved. "
                                 "Container bookkeeping may change."));
        if (h264 && quality->value())
            profile_note->setText(profile_note->text() + u' ' + tr("Lossy output requires visual review."));
    }
    showMetadata();
    showPlan();
    showFrameDecision();
    if (playback)
        updatePlaybackControls();
}

void MainWindow::showMetadata()
{
    const auto& clip = target ? target : source;
    if (!clip) {
        source_path->setText(tr("No source open"));
        source_summary->clear();
        source_details->clear();
        return;
    }
    source_path->setText(target ? tr("Edited derivative\n%1").arg(clip->name) : clip->name);
    const auto& video = clip->info.video;
    const auto& declared = clip->info.declared;
    const auto unknown = tr("Unknown");
    const auto known = [&](const std::string& value) { return value.empty() ? unknown : text(value); };
    const auto optional_rate = [&](const std::optional<cliprepair::Rational>& value) {
        return value ? rate(*value) : unknown;
    };
    const auto depth = [&](const cliprepair::MediaVideoProperties& properties) {
        if (!properties.depth)
            return unknown;
        if (std::ranges::all_of(properties.component_depths, [&](int bits) { return bits == *properties.depth; }))
            return tr("%1 bit").arg(*properties.depth);
        QStringList components;
        for (const int bits : properties.component_depths)
            components << QString::number(bits);
        return tr("%1 bits per component").arg(components.join(u'/'));
    };
    QStringList summary;
    summary << tr("Container / codec: %1 / %2").arg(known(video.container), known(video.codec));
    summary << tr("Coded resolution: %1").arg(video.width && video.height ?
        QStringLiteral("%1 × %2").arg(video.width).arg(video.height) : unknown);
    summary << tr("Reported frame rate: %1").arg(frame_rate(video.nominal_frame_rate));
    if (video.average_frame_rate && (!video.nominal_frame_rate || !rate_equal(*video.average_frame_rate, *video.nominal_frame_rate)))
        summary << tr("Reported average rate: %1").arg(frame_rate(video.average_frame_rate));
    summary << tr("Reported duration: %1").arg(video.duration_seconds ?
        tr("%1 s").arg(decimal(*video.duration_seconds)) : unknown);
    summary << tr("Reported frames: %1").arg(video.reported_frames ? unsigned_text(*video.reported_frames) : unknown);
    summary << tr("Declared depth / sampling: %1 / %2").arg(
        depth(declared), known(declared.chroma_sampling));
    summary << tr("Declared matrix / dynamic range: %1 / %2").arg(known(declared.matrix),
        declared.hdr ? tr("HDR indicated") : unknown);
    QStringList audio;
    for (const auto& stream : clip->info.audio)
        audio << text(stream.codec);
    summary << tr("Audio: %1").arg(audio.empty() ? tr("None") : audio.join(QStringLiteral(", ")));

    const bool associated = report && ((target && binding_ready(prepared)) ||
        (!target && ((report->evidence_source == clip->name) || binding_ready(prepared))));
    QString timing = tr("Not verified");
    if (associated) {
        if (report->plan.value("verified_cfr").toBool())
            timing = tr("CFR verified");
        else if (report->observed_timing && report->timing == cliprepair::FrameTiming::vfr_hint)
            timing = tr("VFR evidence");
        else if (report->count < 3)
            timing = tr("Insufficient timestamps");
        else
            timing = tr("Inconclusive");
        summary << tr("Decoded frames: %1").arg(unsigned_text(report->count));
    }
    summary << tr("Frame timing: %1").arg(timing);
    source_summary->setText(summary.join(u'\n'));

    QStringList details;
    details << tr("Declared stream %1 · time base %2").arg(video.stream_index).arg(rate(video.time_base));
    details << tr("Pixel format: %1").arg(known(declared.pixel_format));
    details << tr("Color primaries: %1").arg(known(declared.primaries));
    details << tr("Transfer characteristic: %1").arg(known(declared.transfer));
    details << tr("Matrix coefficients: %1").arg(known(declared.matrix));
    details << tr("Color range: %1").arg(declared.color_range == "pc" ? tr("Full") :
                                        declared.color_range == "tv" ? tr("Limited") : known(declared.color_range));
    details << tr("Chroma location: %1").arg(known(declared.chroma_location));
    details << tr("Sample / display aspect: %1 / %2").arg(optional_rate(declared.sample_aspect), optional_rate(declared.display_aspect));
    if (declared.conflicting_sample_aspect)
        details << tr("The stream and codec declare conflicting sample aspect ratios.");
    details << tr("Declared scan: %1").arg(declared.scan == cliprepair::ScanType::progressive ? tr("Progressive") :
        declared.scan == cliprepair::ScanType::interlaced ? tr("Interlaced") : unknown);
    if (video.start_pts)
        details << tr("Declared start: %1 ticks").arg(*video.start_pts);
    if (declared.mastering_display)
        details << tr("HDR mastering-display metadata present");
    if (declared.content_light)
        details << tr("HDR content-light metadata present");
    if (declared.mastering_min_nits && declared.mastering_max_nits)
        details << tr("HDR mastering luminance: %1–%2 cd/m²")
            .arg(decimal(*declared.mastering_min_nits, 4), decimal(*declared.mastering_max_nits, 4));
    if (declared.max_content_light || declared.max_average_light)
        details << tr("HDR MaxCLL / MaxFALL: %1 / %2 cd/m²")
            .arg(declared.max_content_light ? QString::number(*declared.max_content_light) : unknown,
                 declared.max_average_light ? QString::number(*declared.max_average_light) : unknown);
    if (declared.dynamic_hdr)
        details << tr("Dynamic HDR metadata present");
    if (declared.dolby_vision)
        details << tr("Dolby Vision metadata present");
    for (const auto& stream : clip->info.audio) {
        details << tr("Audio stream %1: %2, %3 channels, %4 Hz (%5)")
            .arg(stream.index).arg(known(stream.codec))
            .arg(stream.channels > 0 ? QString::number(stream.channels) : unknown,
                 stream.sample_rate > 0 ? QString::number(stream.sample_rate) : unknown, known(stream.layout));
        if (stream.start_seconds)
            details << tr("Declared audio start: %1 s").arg(decimal(*stream.start_seconds));
    }
    if (associated) {
        details << tr("Observed timing: %1").arg(timing);
        if (!target) {
            const auto observed = cliprepair::describe_pixel_format(report->source.value("pixel_format").toString().toStdString());
            details << tr("First decoded format: %1 · %2 / %3").arg(known(observed.pixel_format),
                depth(observed), known(observed.chroma_sampling));
            const auto read = [&](const char* key) {
                const auto value = report->source.value(key).toString();
                return value.isEmpty() || value == QStringLiteral("unknown") ? unknown : value;
            };
            details << tr("Decoded primaries / transfer / matrix: %1 / %2 / %3")
                .arg(read("color_primaries"), read("color_transfer"), read("color_space"));
            details << tr("Decoded range / chroma location: %1 / %2")
                .arg(read("color_range"), read("chroma_location"));
            details << tr("Decoded sample aspect: %1").arg(rate(report->source.value("sample_aspect_ratio")));
            details << tr("Decoded scan evidence: %1").arg(report->scan_flags & CR_INTERLACED ?
                                                           tr("Interlaced frames observed") : tr("No interlaced frames flagged"));
            if (report->observed_timing) {
                details << tr("Missing / conflicting timestamps: %1 / %2")
                    .arg(unsigned_text(report->missing_pts), unsigned_text(report->conflicting_pts));
            }
            if (report->scan_flags & CR_LAYOUT_CHANGE)
                details << tr("Decoded layout or color properties change within this clip.");
            if (report->source.value("hdr").toBool())
                details << tr("HDR metadata or transfer observed in decoded video.");
        }
    } else if (report && !target) {
        details << tr("The loaded report is separate from the selected file until identity is checked.");
    }
    source_details->setText(details.join(u'\n'));
}

void MainWindow::showPlan()
{
    showConflictLinks();
    if (!report) {
        plan_state->setText(tr("No analysis loaded"));
        report_identity->clear();
        source_rate->setText(QStringLiteral("—"));
        output_rate->setText(QStringLiteral("—"));
        plan_notes->clear();
        frame_counts->clear();
        selection_bar->setValue(0);
        alternatives_section->hide();
        return;
    }
    const auto binding_state = prepared ? prepared->binding.value("correspondence").toString() : QString{};
    const auto list = [](const QJsonArray& values) {
        QStringList result;
        for (const auto& value : values)
            result << value.toString();
        return result;
    };
    const auto condition = [&] {
        if (!report->supported)
            return tr("No supported cadence");
        if (!report->blocker.isEmpty())
            return tr("Unsafe for repair");
        if (variant == cliprepair::PlanVariant::trim_terminal ? !report->trim_terminal_compatible : !report->endpoint_compatible)
            return tr("Selection exceeds the allowed duration difference");
        if (binding_state == QStringLiteral("conflict"))
            return tr("Transfer blocked: contradictory mapping");
        if (binding_state == QStringLiteral("inconclusive"))
            return tr("Transfer blocked: inconclusive correspondence");
        if (!validation_failure.isEmpty())
            return tr("Independent validation failed");
        if (audit)
            return audit->review_required ? tr("Published · review required") : tr("Published · technical checks passed");
        if (!preparation_failure.isEmpty())
            return tr("Preparation blocked");
        if (binding_ready(prepared))
            return tr("Prepared · explicit approval required");
        if (report->plan.value("review_required").toBool())
            return tr("Review required before preparation");
        return tr("Cadence supported · prepare to verify compatibility");
    };
    plan_state->setText(condition());
    QString identity = tr("Evidence: %1").arg(report->evidence_source.isEmpty() ? report->label : report->evidence_source);
    if (target)
        identity += u'\n' + tr("Derivative to repair: %1").arg(target->name);
    else if (source && report->evidence_source != source->name)
        identity += u'\n' + tr("Exact-source candidate: %1").arg(source->name);
    report_identity->setText(identity);
    const auto padding = variant == cliprepair::PlanVariant::trim_terminal ? report->terminal.size() : 0;
    const auto retained = report->kept.size() >= padding ? report->kept.size() - padding : 0;
    const auto removed = report->removed.size() + padding;
    const auto input = report->plan.value("input_rate");
    const auto output = report->plan.value("output_rate");
    source_rate->setText(frame_rate(input));
    output_rate->setText(output.isObject() ? frame_rate(output) : QStringLiteral("—"));
    if (!report->kept.empty()) {
        frame_counts->setText(tr("%1 input frames · %2 retained · %3 removed").arg(
            unsigned_text(report->count), unsigned_text(retained), unsigned_text(removed)));
        selection_bar->setValue(int(100. * retained / report->count));
    } else {
        frame_counts->setText(tr("%1 decoded frames · no executable selection").arg(unsigned_text(report->count)));
        selection_bar->setValue(0);
    }

    QStringList notes;
    const auto model = report->cadence.value("model").toObject();
    if (model.value("period").toInt() > 0)
        notes << tr("Cadence %1:%2 · phase %3 · correlation evidence score %4")
            .arg(model.value("period").toInt()).arg(model.value("kept_per_period").toInt())
            .arg(model.value("phase").toInt()).arg(decimal(report->cadence.value("score").toDouble(), 4));
    if (!report->validation.empty()) {
        int supports = 0, uninformative = 0;
        for (const auto& value : report->validation) {
            const auto state = value.toObject().value("status").toString();
            supports += state == QStringLiteral("supports");
            uninformative += state == QStringLiteral("uninformative");
        }
        notes << tr("Validation windows: %1 supporting · %2 uninformative · %3 contrary or inconclusive")
            .arg(supports).arg(uninformative).arg(report->validation.size() - supports - uninformative);
    }
    QStringList alternatives;
    for (const auto& item : report->alternatives) {
        const auto alternative = item.toObject();
        const auto alt_model = alternative.value("model").toObject();
        alternatives << tr("Alternative %1:%2 · phase %3 · score %4")
            .arg(alt_model.value("period").toInt()).arg(alt_model.value("kept_per_period").toInt())
            .arg(alt_model.value("phase").toInt()).arg(decimal(alternative.value("score").toDouble(), 4));
    }
    cadence_alternatives->setText(alternatives.join(u'\n'));
    alternatives_section->setVisible(!alternatives.empty());
    QStringList algorithms;
    for (const auto& item : report->algorithms) {
        const auto algorithm = item.toObject();
        algorithms << tr("%1 %2 (%3)").arg(algorithm.value("name").toString(),
            algorithm.value("version").toString(), algorithm.value("id").toString());
    }
    notes << algorithms.join(QStringLiteral(" · "));
    if (auto fps = rational(output); fps && report->source.value("decoded_duration_seconds").isDouble()) {
        const double duration = double(retained) * fps->denominator / fps->numerator;
        const double delta = duration - report->source.value("decoded_duration_seconds").toDouble();
        notes << tr("Estimated output interval: %1 s · duration change %2 s").arg(decimal(duration), decimal(delta));
    }
    if (report->plan.value("verified_cfr").toBool())
        notes << tr("Verified CFR · %1 · %2").arg(report->plan.value("zero_origin").toBool() ?
            tr("zero video origin") : tr("nonzero or unverified video origin"),
            (variant == cliprepair::PlanVariant::trim_terminal ? report->trim_terminal_compatible : report->endpoint_compatible) ?
                tr("compatible endpoint") : tr("endpoint needs verification"));
    if (!report->current_decisions.empty())
        notes << tr("%1 manually resolved conflicts. The original analysis is preserved.")
            .arg(unsigned_text(report->current_decisions.size()));
    if (report->cadence.value("exact_ratio_ambiguous").toBool())
        notes << tr("The proposed rate requires explicit confirmation.");
    if (report->cadence.value("phase_ambiguous").toBool())
        notes << tr("The proposed phase requires explicit confirmation.");
    if (!report->terminal.empty())
        notes << tr("The saved plan has a terminal-padding alternative for %1 frames.").arg(unsigned_text(report->terminal.size()));
    if (!review_note.isEmpty())
        notes << tr("Review note: %1").arg(review_note);
    const auto findings = list(report->plan.value("reasons").toArray());
    if (!findings.empty() && !report->decision_history.empty())
        notes << tr("Original planner findings: %1").arg(findings.join(QStringLiteral(" ")));
    else
        notes << findings;
    if (!report->blocker.isEmpty() && report->supported)
        notes << report->blocker;
    if (!preparation_failure.isEmpty())
        notes << preparation_failure;
    if (!report->warnings.isEmpty())
        notes << tr("Standalone export cautions: %1").arg(list(report->warnings).join(QStringLiteral(" ")));
    if (prepared) {
        notes << tr("Binding SHA-256: %1").arg(text(prepared->preparation.approval_sha256));
        const auto& binding = prepared->binding;
        if (target) {
            notes << tr("Matching anchors: %1 · frames without visual verification: %2 · displaced evidence: %3")
                .arg(binding.value("matching_anchors").toInt()).arg(binding.value("unverified_frames").toInt())
                .arg(binding.value("displaced_evidence").toInt());
        }
        for (const auto& audio : prepared->audio_offsets)
            notes << tr("Audio stream %1: packet start minus video start %2 s")
                .arg(audio.stream_index).arg(decimal(audio.audio_minus_video_seconds, 6));
    }
    plan_notes->setText(notes.join(u'\n'));
}

void MainWindow::showConflictLinks()
{
    const bool has_conflicts = report && !report->conflicts.empty();
    plan_conflicts->setVisible(has_conflicts);
    if (!has_conflicts) {
        plan_conflicts->clear();
        return;
    }
    const auto link = [](int frame, const QString& caption) {
        return QStringLiteral("<a href=\"%1\">%2</a>").arg(frame).arg(caption.toHtmlEscaped());
    };
    const auto title = report->unresolved.empty() ? tr("All frame conflicts reviewed") :
        report->unresolved.size() == 1 ? tr("1 unresolved frame conflict") :
        tr("%1 unresolved frame conflicts").arg(unsigned_text(report->unresolved.size()));
    QStringList links;
    for (const int frame : std::span(report->conflicts).first(std::min(std::size_t(8), report->conflicts.size()))) {
        const auto decision = report->current_decisions.find(frame);
        const auto prefix = decision == report->current_decisions.end() ? QStringLiteral("! ") :
            report->decision_history[decision->second].action == cliprepair::ConflictAction::keep ? QStringLiteral("✓ ") : QStringLiteral("× ");
        links << link(frame, prefix + tr("Frame %1").arg(unsigned_text(frame)));
    }
    if (links.size() < qsizetype(report->conflicts.size()))
        links << QStringLiteral("…");
    const int first = report->unresolved.empty() ? report->conflicts.front() : report->unresolved.front();
    plan_conflicts->setText(link(first, title) + QStringLiteral(" · ") +
                            links.join(QStringLiteral(" · ")));
    plan_conflicts->setToolTip(tr("Inspect the conflicting frame pair. Unresolved conflicts block repair."));
}

void MainWindow::inspectConflict(int frame)
{
    if (!report || (busy && job != Job::preview) || !std::ranges::binary_search(report->conflicts, frame))
        return;
    seek->setValue(frame);
    showPanel(framePanel);
    queuePreview();
}

QString MainWindow::frameDecision(int index) const
{
    if (!report)
        return tr("Unverified");
    if (std::ranges::binary_search(report->unresolved, index))
        return tr("Unresolved conflict");
    QString decision = tr("Unverified");
    if (std::ranges::binary_search(report->removed, index) ||
        (variant == cliprepair::PlanVariant::trim_terminal && std::ranges::binary_search(report->terminal, index)))
        decision = tr("Proposed removal");
    else if (std::ranges::binary_search(report->kept, index))
        decision = tr("Keep");
    if (report->current_decisions.contains(index))
        decision += QStringLiteral(" · ") + tr("Manual decision");
    if (unverified_slot(prepared, index))
        decision += QStringLiteral(" · ") + tr("Visually unverified");
    return decision;
}

void MainWindow::showFrameDecision()
{
    const auto frame = seek->value();
    if (jump_frame->value() != frame) {
        const QSignalBlocker guard(jump_frame);
        jump_frame->setValue(frame);
    }
    if (!playback)
        updatePlaybackControls();
    const auto description = !report ? tr("Load or run an analysis to inspect frame indices.") :
        rendered_frame != frame && !previewFile().isEmpty() ? tr("Loading frame %1 · %2").arg(frame).arg(frameDecision(frame)) :
        tr("Frame %1 of %2 · %3").arg(frame).arg(report->count - 1).arg(frameDecision(frame));
    frame_decision->setText(description);
    frame_decision->setToolTip(description);

    QString detail;
    if (report) {
        const auto conflict = std::ranges::lower_bound(report->conflicts, frame);
        if (conflict != report->conflicts.end() && *conflict == frame) {
            const auto& evidence = report->conflict_evidence[conflict - report->conflicts.begin()];
            QString reason = tr("The report does not include a specific reason for this pair.");
            if (evidence.color_motion)
                reason = tr("Differences in native pixel samples blocked removal even though the reduced luma matched.");
            else if (evidence.duplicate_candidate == false)
                reason = tr("The cadence predicted a repeat, but A01 did not classify the pair as a duplicate candidate.");
            detail = tr("Conflict between source frames %1 and %2. %3")
                .arg(unsigned_text(frame - 1), unsigned_text(frame), reason);
            if (const auto decision = report->current_decisions.find(frame); decision != report->current_decisions.end())
                detail += u'\n' + tr("Manual review note: %1").arg(text(report->decision_history[decision->second].note));
            if (previewFile().isEmpty())
                detail += u'\n' + tr("Open the matching source to display this pair.");
        }
    }
    conflict_detail->setText(detail);
    conflict_detail->setToolTip(detail);
    updateConflictActions();
    if (target && (!report || report->conflicts.empty()) && !binding_ready(prepared))
        frame_decision->setText(tr("Prepare the transfer to verify which derivative is being inspected."));

    const int first = std::max(0, std::min(frame - 3, report ? report->count - int(strip.size()) : 0));
    for (int i = 0; i < int(strip.size()); ++i) {
        auto* slot = strip[i];
        const int index = first + i;
        slot->setVisible(report && index < report->count);
        if (!report || index >= report->count)
            continue;
        const auto decision = frameDecision(index);
        const bool conflict = decision == tr("Unresolved conflict");
        const bool drop = decision.startsWith(tr("Proposed removal"));
        const bool keep = decision.startsWith(tr("Keep"));
        const bool unverified = unverified_slot(prepared, index);
        QString symbol = conflict ? QStringLiteral("!") : drop ? QStringLiteral("×") :
            keep ? QStringLiteral("✓") : QStringLiteral("?");
        if (unverified && symbol != QStringLiteral("?"))
            symbol += QStringLiteral("?");
        const bool dark = palette().color(QPalette::Base).lightness() < 128;
        const auto color = conflict || unverified ? (dark ? "#e8ba70" : "#83531b") :
            drop ? (dark ? "#ed9294" : "#a12434") : keep ? (dark ? "#78cba2" : "#176545") : "";
        const auto style = *color ? QStringLiteral("QPushButton { color: %1; }").arg(QLatin1String(color)) : QString();
        if (slot->styleSheet() != style)
            slot->setStyleSheet(style);
        slot->setText(QStringLiteral("%1 %2").arg(symbol).arg(index));
        slot->setAccessibleName(tr("Frame %1 · %2").arg(index).arg(decision));
        slot->setToolTip(slot->accessibleName());
        slot->setProperty("frameIndex", index);
        slot->setEnabled(seek->isEnabled());
    }
}

void MainWindow::navigateRemovals(bool forward)
{
    if (!report)
        return;
    if (variant == cliprepair::PlanVariant::conservative) {
        navigate(report->removed, forward);
    } else {
        auto combined = report->removed;
        combined.insert(combined.end(), report->terminal.begin(), report->terminal.end());
        std::ranges::sort(combined);
        navigate(combined, forward);
    }
}

void MainWindow::navigate(const std::vector<int>& indices, bool forward)
{
    if (indices.empty() || !seek->isEnabled())
        return;
    if (forward) {
        auto found = std::ranges::upper_bound(indices, seek->value());
        seek->setValue(found == indices.end() ? indices.front() : *found);
    } else {
        auto found = std::ranges::lower_bound(indices, seek->value());
        seek->setValue(found == indices.begin() ? indices.back() : *std::prev(found));
    }
}

void MainWindow::clearPreview()
{
    stopPlayback(false);
    conflict_note->clear();
    preview_source.reset();
    preview_cache.reset();
    rendered_frame = -1;
    displayed.reset();
    preview_pending = false;
    if (preview_timer)
        preview_timer->stop();
    previous_frame->clear();
    current_frame->clear();
    previous_caption->clear();
    current_caption->clear();
}

void MainWindow::updateTimelineMarkers()
{
    if (!report) {
        seek->setFrameMarkers({}, {});
    } else if (variant == cliprepair::PlanVariant::trim_terminal) {
        auto removals = report->removed;
        removals.insert(removals.end(), report->terminal.begin(), report->terminal.end());
        std::ranges::sort(removals);
        seek->setFrameMarkers(removals, report->unresolved);
    } else {
        seek->setFrameMarkers(report->removed, report->unresolved);
    }
}

QString MainWindow::previewFile() const
{
    if (!report)
        return {};
    // Unresolved conflicts refer to the evidence source, including while a derivative is selected.
    if (target && report->conflicts.empty())
        return binding_ready(prepared) ? target->name : QString{};
    return source ? source->name : report->evidence_source;
}

void MainWindow::queuePreview()
{
    if (!preview_timer || playback || resetting || !frame_visible || previewFile().isEmpty())
        return;
    const int frame = seek->value();
    const bool cached = showCachedPreview(frame);
    if (cached && (preview_cache->front().index == 0 || frame - int(preview_cache->front().index) > 2) &&
        (preview_cache->back().index == std::uint64_t(seek->maximum()) || int(preview_cache->back().index) - frame > 1)) {
        preview_pending = false;
        return;
    }
    preview_pending = true;
    if (busy) {
        if (job == Job::preview && cancellation_allowed && pending_preview_range && !cached &&
            (frame < pending_preview_range->first || frame > pending_preview_range->second))
            cancel->store(true);
    } else {
        preview_timer->start();
    }
}

bool MainWindow::showCachedPreview(int frame)
{
    if (!preview_cache || frame < int(preview_cache->front().index) || frame > int(preview_cache->back().index))
        return false;
    const auto offset = std::size_t(frame - int(preview_cache->front().index));
    if (!offset && frame != 0)
        return false;
    if (rendered_frame != frame || !displayed) {
        const auto& frames = *preview_cache;
        displayed = cliprepair::PreviewPair{offset ? std::optional{frames[offset - 1]} : std::nullopt, frames[offset]};
        showPreview(*displayed);
        showFrameDecision();
    }
    return true;
}

std::function<std::shared_ptr<cliprepair::VideoPreview>()> MainWindow::previewReader() const
{
    const auto file = previewFile();
    const bool derivative = target && report->conflicts.empty();
    const auto sha = derivative ? prepared->binding.value("target_sha256").toString() : report->source.value("sha256").toString();
    const auto verified_pts = binding_ready(prepared) ? prepared->target_pts : nullptr;
    const auto fast_seek = !derivative && !report->seek_pts.empty() && file == report->evidence_source;
    return [current = report, file, sha, verified_pts, fast_seek, existing = preview_source] {
        if (existing)
            return existing;
        auto times = verified_pts ? *verified_pts : fast_seek ? current->seek_pts : std::vector<std::int64_t>{};
        return std::make_shared<cliprepair::VideoPreview>(path(file), sha.toStdString(), std::move(times));
    };
}

void MainWindow::preview()
{
    preview_pending = false;
    if (busy || playback || QApplication::activeModalWidget() || !frame_visible || previewFile().isEmpty())
        return;
    const auto index = seek->value();
    constexpr int ahead = 5;
    const int first = std::max(0, index - ahead - 1);
    const int last = std::min(seek->maximum(), index + ahead);
    const auto budget = threads;
    pending_preview_range = {first == 0 ? 0 : first + 1, last};
    run(tr("Decoding presentation frames"), Job::preview, true,
        [reader = previewReader(), first, last, budget](const Cancel& cancelled) {
            auto source = reader();
            auto frames = source->read_range(first, last, budget, [cancelled] { return cancelled->load(); });
            return std::pair{std::move(source), std::make_shared<const std::vector<cliprepair::PreviewFrame>>(std::move(frames))};
        }, [this](auto result) {
            preview_source = std::move(result.first);
            preview_cache = std::move(result.second);
            showCachedPreview(seek->value());
        });
}

void MainWindow::showPreview(const cliprepair::PreviewPair& pair)
{
    showPreview(pair.previous ? &*pair.previous : nullptr, pair.current);
}

void MainWindow::showPreview(const cliprepair::PreviewFrame* previous, const cliprepair::PreviewFrame& current)
{
    const auto apply = [&](PreviewImage* view, QLabel* caption, const cliprepair::PreviewFrame& frame) {
        QImage image(frame.rgb.data(), frame.width, frame.height, frame.stride, QImage::Format_RGB888);
        view->setImage(image);
        caption->setText(tr("Frame %1 · PTS %2").arg(unsigned_text(frame.index), frame.pts_seconds ?
            tr("%1 s").arg(decimal(*frame.pts_seconds, 6)) : tr("Unknown")));
        caption->setText(caption->text() + QStringLiteral(" · ") + frameDecision(int(frame.index)));
        if (frame.hdr)
            caption->setText(caption->text() + u'\n' + tr("HDR preview without tone mapping"));
        caption->setToolTip(caption->text());
    };
    if (previous) {
        apply(previous_frame, previous_caption, *previous);
    } else {
        previous_frame->clear();
        previous_caption->setText(tr("No previous frame"));
    }
    apply(current_frame, current_caption, current);
    rendered_frame = int(current.index);
}

void MainWindow::showAudit(const cliprepair::RepairAudit& result)
{
    audit = result;
    validation_failure.clear();
    const auto record = QJsonDocument::fromJson(QByteArray::fromStdString(result.json)).object();
    const auto cadence = record.value("residual_cadence").toString();
    const auto residual = cadence == QStringLiteral("supported") ? tr("supported cadence remains") :
        cadence == QStringLiteral("uninformative") ? tr("uninformative output") : tr("no supported residual cadence");
    QStringList lines;
    lines << (result.review_required ? tr("Published output requires review") : tr("Technical checks passed"));
    lines << tr("Output: %1").arg(text(prepared->request.destination.native()));
    lines << tr("%1 frames at %2 · video from %3 to %4 s")
        .arg(record.value("output_frames").toInt()).arg(frame_rate(record.value("output_rate")))
        .arg(decimal(seconds(record.value("video_first_pts"), record.value("video_time_base")), 6),
             decimal(seconds(record.value("video_end_pts"), record.value("video_time_base")), 6));
    lines << (lossy(prepared) ? tr("Lossy encoding: frame similarity is diagnostic only.") :
        record.value("exact_frame_mapping").toBool() ? tr("Exact decoded frame mapping verified.") :
                                                       tr("Exact decoded frame mapping unavailable."));
    lines << tr("%1 unchanged audio packets in %2 streams; timing and trim checked.")
        .arg(unsigned_text(record.value("unchanged_audio_packets").toInteger())).arg(record.value("audio_streams").toInt());
    lines << tr("Residual cadence: %1.").arg(residual);
    if (target)
        lines << tr("Review the edited output, including visually unverified intervals and animated edits.");
    if (const auto count = record.value("manually_resolved_conflicts").toInt(); count > 0)
        lines << tr("Review the output around the %1 manually resolved conflicts.").arg(count);
    lines << tr("Technical checks cannot establish the historically correct frame rate or subjective lip sync.");
    audit_summary->setText(lines.join(u'\n'));
    setStatus(lines.front());
    refresh();
}

}
