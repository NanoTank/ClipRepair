// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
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
#include <QVBoxLayout>
#include <QTextCursor>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace desktop {
namespace {

void check_cancel(const std::shared_ptr<std::atomic_bool>& cancelled)
{
    if (cancelled->load())
        throw std::runtime_error("Operation cancelled.");
}

void plain_dialog(QWidget* parent, const QString& title, const QString& contents)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.resize(720, 490);
    QVBoxLayout layout(&dialog);
    QPlainTextEdit details(contents);
    details.setReadOnly(true);
    layout.addWidget(&details);
    QDialogButtonBox buttons(QDialogButtonBox::Close);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout.addWidget(&buttons);
    dialog.exec();
}

QString absolute_file(const QString& name)
{
    return QFileInfo(name).absoluteFilePath();
}

QString display_file(const std::filesystem::path& name)
{
    return text(name.native());
}

}

bool MainWindow::canResolveConflict() const
{
    return !busy && report && report->conflict_review_available && rendered_frame == seek->value() &&
        !playback_timer->isActive() && std::ranges::binary_search(report->conflicts, seek->value());
}

void MainWindow::updateConflictActions()
{
    if (conflict_note_frame != seek->value()) {
        conflict_note_frame = seek->value();
        conflict_note->clear();
    }
    const bool ready = canResolveConflict();
    keep_conflict->setEnabled(ready);
    remove_conflict->setEnabled(ready);
    reset_conflict->setEnabled(ready && report->current_decisions.contains(seek->value()));
    conflict_note->setEnabled(ready);
    conflict_history->setEnabled(!busy && report && !report->decision_history.empty());
}

void MainWindow::resolveConflict(cliprepair::ConflictAction action)
{
    if (!canResolveConflict() ||
        (action == cliprepair::ConflictAction::unresolved && !report->current_decisions.contains(seek->value())))
        return;
    const cliprepair::ConflictDecision decision{group->objectName().toStdString(), std::uint32_t(seek->value()),
                                               action, conflict_note->text().trimmed().toUtf8().toStdString()};
    run(tr("Revalidating the frame selection"), Job::other, false, [current = report, decision](const Cancel&) {
        return Documents::record(*current, decision);
    }, [this, action](ReportPtr revised) {
        report = std::move(revised);
        conflict_note->clear();
        invalidate();
        if (action != cliprepair::ConflictAction::unresolved && next_conflict->isEnabled())
            next_conflict->setFocus(Qt::OtherFocusReason);
        queuePreview();
    });
}

void MainWindow::showConflictHistory()
{
    if (!report || report->decision_history.empty())
        return;
    QStringList lines;
    std::size_t step = 0;
    for (const auto& decision : report->decision_history) {
        const auto action = decision.action == cliprepair::ConflictAction::keep ? tr("Keep") :
            decision.action == cliprepair::ConflictAction::remove ? tr("Remove") : tr("Reset to unresolved");
        lines << tr("%1. Frame %2 · %3 · %4").arg(++step).arg(decision.frame_index)
            .arg(text(decision.problem_group), action);
        if (!decision.note.empty())
            lines << text(decision.note);
        lines << QString{};
    }
    plain_dialog(this, tr("Conflict Decision History"), lines.join(u'\n'));
}

void MainWindow::chooseSource()
{
    if (busy)
        return;
    const auto name = QFileDialog::getOpenFileName(this, tr("Open local video"), {},
        tr("Video files (*.mkv *.mp4 *.mov *.avi *.webm *.m4v);;All files (*)"));
    if (!name.isEmpty())
        openSource(name);
}

void MainWindow::openSource(const QString& name)
{
    if (busy || name.isEmpty())
        return;
    const auto file = absolute_file(name);
    run(tr("Reading source metadata"), Job::other, false, [file](const Cancel&) {
        return Clip{file, cliprepair::probe_video(path(file))};
    }, [this](Clip clip) { installClip(std::move(clip), false); });
}

void MainWindow::openTarget(const QString& name)
{
    if (busy || !report || name.isEmpty())
        return;
    const auto file = absolute_file(name);
    run(tr("Reading derivative metadata"), Job::other, false, [file](const Cancel&) {
        return Clip{file, cliprepair::probe_video(path(file))};
    }, [this](Clip clip) { installClip(std::move(clip), true); });
}

void MainWindow::installClip(Clip clip, bool transfer)
{
    {
        const QSignalBlocker mode_block(transfer_mode), alignment_block(alignment), reference_block(original);
        transfer_mode->setCurrentIndex(0);
        alignment->setChecked(false);
        original->setText(transfer && report && !report->signatures ? report->evidence_source : QString{});
    }
    if (transfer) {
        target = std::move(clip);
    } else {
        source = std::move(clip);
        target.reset();
    }
    suggestProfile(transfer ? *target : *source);
    defaultDestination(true);
    clearPreview();
    invalidate();
    showPanel(planPanel);
}

void MainWindow::suggestProfile(const Clip& clip)
{
    const bool aac = !clip.info.audio.empty() && std::ranges::all_of(clip.info.audio, [](const auto& audio) {
        return audio.codec == "aac";
    });
    const QSignalBlocker encoder_block(encoder), quality_block(quality);
    encoder->setCurrentIndex(aac ? 1 : 0);
    quality->setValue(0);
}

void MainWindow::defaultDestination(bool replace)
{
    const auto& clip = target ? target : source;
    if (!clip || (!replace && !destination->text().isEmpty() && destination->text() != default_path))
        return;
    const QFileInfo file(clip->name);
    const auto base = file.completeBaseName() + QStringLiteral("-repaired");
    const auto suffix = encoder->currentIndex() ? QStringLiteral(".mp4") : QStringLiteral(".mkv");
    const auto dir = file.dir();
    auto candidate = dir.filePath(base + suffix);
    for (int i = 2; QFileInfo::exists(candidate) || QFileInfo(candidate).isSymLink(); ++i)
        candidate = dir.filePath(base + QStringLiteral("-%1").arg(i) + suffix);
    default_path = candidate;
    const QSignalBlocker guard(destination);
    destination->setText(default_path);
}

void MainWindow::chooseAnalysis()
{
    if (busy)
        return;
    const auto name = QFileDialog::getOpenFileName(this, tr("Load full analysis"), {}, tr("ClipRepair analysis (*.json)"));
    if (!name.isEmpty())
        loadAnalysis(name);
}

void MainWindow::loadAnalysis(const QString& name)
{
    const auto file = absolute_file(name);
    run(tr("Reading saved analysis"), Job::other, false, [file](const Cancel&) {
        return Documents::load(file);
    }, [this](ReportPtr loaded) {
        report = std::move(loaded);
        if (target)
            useExactSource();
        variant = cliprepair::PlanVariant::conservative;
        review_note.clear();
        confirm_rate = confirm_phase = false;
        clearPreview();
        seek->setValue(0);
        invalidate();
        showPanel(planPanel);
    });
}

void MainWindow::saveAnalysis()
{
    if (busy || !report)
        return;
    const auto file = QFileDialog::getSaveFileName(this, tr("Save full analysis"), QStringLiteral("analysis.json"),
                                                  tr("ClipRepair analysis (*.json)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (!file.isEmpty()) {
        run(tr("Saving analysis"), Job::other, false, [file, current = report](const Cancel&) {
            Documents::publish(absolute_file(file), Documents::read(current->snapshot, 256 * 1024 * 1024));
            return true;
        }, [](bool) {});
    }
}

void MainWindow::chooseTransfer()
{
    if (busy || !report)
        return;
    const auto file = QFileDialog::getOpenFileName(this, tr("Open edited derivative"), {},
        tr("Video files (*.mkv *.mp4 *.mov *.avi *.webm *.m4v);;All files (*)"));
    if (!file.isEmpty())
        openTarget(file);
}

void MainWindow::useExactSource()
{
    target.reset();
    if (source)
        suggestProfile(*source);
    defaultDestination(true);
    clearPreview();
    invalidate();
}

void MainWindow::analyze()
{
    if (busy || !source || target || !group->isChecked())
        return;
    cliprepair::DetectionOptions options;
    options.group = group->objectName().toStdString();
    options.threads = threads;
    options.signatures = signatures;
    const auto file = source->name;
    run(tr("Analyzing duplicate frames"), Job::backend, true, [this, file, options](const Cancel& cancelled) {
        return Documents::analyze(file, options,
            [cancelled](const auto&, auto, auto) { check_cancel(cancelled); }, progress(cancelled, true));
    }, [this](ReportPtr result) {
        report = std::move(result);
        variant = cliprepair::PlanVariant::conservative;
        review_note.clear();
        confirm_rate = confirm_phase = false;
        clearPreview();
        seek->setValue(0);
        invalidate();
        showPanel(planPanel);
        log->appendPlainText(plan_state->text());
        if (!report->blocker.isEmpty())
            log->appendPlainText(report->blocker);
    });
}

void MainWindow::invalidate()
{
    if (prepared && !prepared->binding_path.isEmpty())
        QFile::remove(prepared->binding_path);
    prepared.reset();
    approved.clear();
    audit.reset();
    preparation_failure.clear();
    validation_failure.clear();
    if (target)
        clearPreview();
    updateTimelineMarkers();
    refresh();
}

void MainWindow::settingsDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Preferences"));
    QFormLayout form(&dialog);
    QSpinBox budget;
    budget.setRange(0, 64);
    budget.setSpecialValueText(tr("Auto"));
    budget.setValue(int(threads));
    QCheckBox structure(tr("Include structural signatures for assisted transfer"));
    structure.setChecked(signatures);
    QComboBox language;
    language.addItem(tr("System language"), "system");
    language.addItem(tr("English"), "en");
    language.addItem(tr("German"), "de");
    const auto previous = settings.value("preferences/language", QStringLiteral("system")).toString();
    language.setCurrentIndex(std::max(0, language.findData(previous)));
    form.addRow(tr("CPU threads"), &budget);
    form.addRow(&structure);
    form.addRow(tr("Language (after restart)"), &language);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form.addRow(&buttons);
    if (dialog.exec() == QDialog::Accepted) {
        threads = unsigned(budget.value());
        signatures = structure.isChecked();
        settings.setValue("processing/threads", threads);
        settings.setValue("processing/signatures", signatures);
        settings.setValue("preferences/language", language.currentData());
        refresh();
    }
}

void MainWindow::modifyPlan()
{
    if (busy || !report)
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Modify Plan"));
    QFormLayout form(&dialog);
    QComboBox selection;
    selection.addItem(tr("Conservative selection"));
    if (!report->terminal.empty())
        selection.addItem(tr("Use saved terminal padding alternative"));
    selection.setCurrentIndex(variant == cliprepair::PlanVariant::trim_terminal ? 1 : 0);
    QPlainTextEdit note(review_note);
    note.setPlaceholderText(tr("Optional plan review note"));
    note.setMaximumHeight(note.fontMetrics().height() * 6);
    QCheckBox rate_check(tr("Confirm the proposed rate %1").arg(frame_rate(report->plan.value("output_rate"))));
    rate_check.setChecked(confirm_rate);
    QCheckBox phase_check(tr("Confirm the proposed phase %1").arg(
        report->cadence.value("model").toObject().value("phase").toInt()));
    phase_check.setChecked(confirm_phase);
    form.addRow(tr("Saved variant"), &selection);
    form.addRow(tr("Review note"), &note);
    if (report->cadence.value("exact_ratio_ambiguous").toBool())
        form.addRow(&rate_check);
    if (report->cadence.value("phase_ambiguous").toBool())
        form.addRow(&phase_check);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form.addRow(&buttons);
    if (dialog.exec() == QDialog::Accepted) {
        variant = selection.currentIndex() ? cliprepair::PlanVariant::trim_terminal : cliprepair::PlanVariant::conservative;
        review_note = note.toPlainText().trimmed();
        confirm_rate = rate_check.isChecked();
        confirm_phase = phase_check.isChecked();
        invalidate();
    }
}

cliprepair::RepairRequest MainWindow::request() const
{
    cliprepair::RepairRequest value;
    value.source = path(target ? target->name : source->name);
    value.analysis = path(report->snapshot);
    value.destination = path(absolute_file(destination->text()));
    value.encoder = encoder->currentIndex() ? cliprepair::Encoder::h264 : cliprepair::Encoder::ffv1;
    value.quality = value.encoder == cliprepair::Encoder::h264 ? unsigned(quality->value()) : 0;
    value.policy = target ? cliprepair::SourcePolicy::transfer : cliprepair::SourcePolicy::exact;
    if (target) {
        value.transfer = transfer_mode->currentIndex() ? cliprepair::TransferCheck::timeline : cliprepair::TransferCheck::assisted;
        value.alignment_declared = value.transfer == cliprepair::TransferCheck::timeline && alignment->isChecked();
        if (value.transfer == cliprepair::TransferCheck::assisted)
            value.original = path(original->text());
    }
    value.variant = variant;
    value.review_note = review_note.toUtf8().toStdString();
    if (confirm_rate)
        value.confirmed_rate = rational(report->plan.value("output_rate"));
    if (confirm_phase)
        value.confirmed_phase = report->cadence.value("model").toObject().value("phase").toInt();
    value.threads = threads;
    return value;
}

void MainWindow::prepare()
{
    if (busy || !prepare_button->isEnabled())
        return;
    if (!session.isValid()) {
        showError(tr("Cannot create local session storage."));
        return;
    }
    const auto value = request();
    invalidate();
    const auto binding = session.filePath(QStringLiteral("binding-%1.json").arg(++binding_counter));
    run(tr("Preparing and verifying the saved plan"), Job::preparation, true,
        [this, value, binding, current = report](const Cancel& cancelled) {
            auto result = cliprepair::prepare_repair_review(value, progress(cancelled, true));
            const auto bytes = QByteArray::fromStdString(result.preparation.binding_json);
            auto parsed = QJsonDocument::fromJson(bytes).object();
            check_cancel(cancelled);
            const auto status = parsed.value("correspondence").toString();
            if (status == QStringLiteral("exact") || status == QStringLiteral("supported") ||
                status == QStringLiteral("operator-declared"))
                Documents::publish(binding, bytes);
            return PreparedRepair{value, std::move(result.preparation), std::move(result.audio_offsets),
                std::make_shared<const std::vector<std::int64_t>>(std::move(result.target_pts)), std::move(parsed), binding};
        }, [this](PreparedRepair result) {
            prepared = std::move(result);
            clearPreview();
            refresh();
            const auto state = prepared->binding.value("correspondence").toString();
            if (state == QStringLiteral("conflict") || state == QStringLiteral("inconclusive"))
                setStatus(tr("The transfer evidence blocks approval."));
            else
                setStatus(tr("Binding prepared. Review the selection and approve explicitly to execute."));
            queuePreview();
        });
}

void MainWindow::execute()
{
    if (busy || !prepared || !execute_button->isEnabled())
        return;
    const auto& review = *prepared;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Approve Repair"));
    dialog.resize(720, 510);
    QVBoxLayout layout(&dialog);
    QLabel intro(tr("Review this exact binding. Approval starts encoding with the saved frame selection and these settings."));
    intro.setWordWrap(true);
    layout.addWidget(&intro);
    const auto json = QJsonDocument(review.binding).toJson(QJsonDocument::Indented);
    const auto rates = tr("Input: %1 · Output: %2").arg(frame_rate(review.binding.value("input_rate")),
                                                       frame_rate(review.binding.value("output_rate")));
    QPlainTextEdit details(tr("Binding SHA-256: %1\nWorking file: %2\n%3\n\n%4\n\n%5")
        .arg(text(review.preparation.approval_sha256), display_file(review.request.source), rates,
             text(review.preparation.summary), QString::fromUtf8(json)));
    details.setReadOnly(true);
    details.moveCursor(QTextCursor::Start);
    layout.addWidget(&details);
    QDialogButtonBox buttons(QDialogButtonBox::Cancel);
    auto* approve = buttons.addButton(tr("Approve and Execute"), QDialogButtonBox::AcceptRole);
    approve->setObjectName("approveAndExecute");
    approve->setAutoDefault(false);
    buttons.button(QDialogButtonBox::Cancel)->setDefault(true);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout.addWidget(&buttons);
    if (dialog.exec() == QDialog::Accepted) {
        approved = text(review.preparation.approval_sha256);
        executeApproved();
    }
}

void MainWindow::executeApproved()
{
    if (busy || !prepared || approved.isEmpty() || approved != text(prepared->preparation.approval_sha256))
        return;
    auto repair = *prepared;
    repair.request.threads = threads;
    run(tr("Executing approved repair (wait for safe completion)"), Job::backend, false,
        [this, repair, current = report](const Cancel& cancelled) {
            return cliprepair::execute_repair(repair.request, path(repair.binding_path),
                repair.preparation.approval_sha256, progress(cancelled));
        }, [this](cliprepair::RepairAudit result) { showAudit(result); });
}

void MainWindow::validate()
{
    if (busy || !prepared || !audit || approved.isEmpty())
        return;
    auto repair = *prepared;
    repair.request.threads = threads;
    run(tr("Independently validating published output"), Job::validation, true,
        [this, repair, current = report](const Cancel& cancelled) {
            return cliprepair::validate_repair(repair.request, path(repair.binding_path),
                repair.preparation.approval_sha256, progress(cancelled, true));
        }, [this](cliprepair::RepairAudit result) { showAudit(result); });
}

void MainWindow::showBinding()
{
    if (!prepared)
        return;
    const auto rates = tr("Input: %1 · Output: %2").arg(frame_rate(prepared->binding.value("input_rate")),
                                                       frame_rate(prepared->binding.value("output_rate")));
    plain_dialog(this, tr("Prepared Binding"), tr("Binding SHA-256: %1\n%2\n\n%3")
        .arg(text(prepared->preparation.approval_sha256), rates,
             QString::fromUtf8(QJsonDocument(prepared->binding).toJson(QJsonDocument::Indented))));
}

void MainWindow::showCommand()
{
    if (!prepared || !command_button->isEnabled())
        return;
    QStringList args;
    for (const auto& argument : prepared->preparation.command_preview)
        args << text(argument);
    plain_dialog(this, tr("Informational FFmpeg Arguments"),
                 tr("One argument per line. The guarded executor creates its own staging files.\n\n%1")
                     .arg(args.join(u'\n')));
}

void MainWindow::saveBinding()
{
    if (busy || !prepared || !save_binding_button->isEnabled())
        return;
    const auto file = QFileDialog::getSaveFileName(this, tr("Save prepared binding"), QStringLiteral("repair.binding.json"),
                                                  tr("JSON (*.json)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (!file.isEmpty()) {
        const auto bytes = QByteArray::fromStdString(prepared->preparation.binding_json);
        run(tr("Saving binding"), Job::other, false, [file, bytes](const Cancel&) {
            Documents::publish(absolute_file(file), bytes);
            return true;
        }, [](bool) {});
    }
}

void MainWindow::saveAudit()
{
    if (busy || !audit)
        return;
    const auto file = QFileDialog::getSaveFileName(this, tr("Save technical audit"), QStringLiteral("repair.audit.json"),
                                                  tr("JSON (*.json)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (!file.isEmpty()) {
        const auto bytes = QByteArray::fromStdString(audit->json);
        run(tr("Saving audit"), Job::other, false, [file, bytes](const Cancel&) {
            Documents::publish(absolute_file(file), bytes);
            return true;
        }, [](bool) {});
    }
}

void MainWindow::cancelJob()
{
    if (busy && cancellation_allowed) {
        cancel->store(true);
        cancel_button->setEnabled(false);
        setStatus(tr("Cancellation requested. Waiting for the worker."));
    }
}

void MainWindow::setStatus(const QString& message)
{
    activity->setText(message);
    activity->setToolTip(message);
    log->appendPlainText(message);
}

void MainWindow::showError(const QString& message)
{
    if (job == Job::preparation) {
        preparation_failure = message;
        showPlan();
    } else if (job == Job::validation) {
        if (validation_failure.isEmpty())
            audit_summary->setText(tr("Latest validation failed. Prior audit:\n%1").arg(audit_summary->text()));
        validation_failure = message;
        showPlan();
    } else if (job == Job::preview) {
        frame_decision->setText(tr("Frame %1 could not be displayed.").arg(seek->value()));
        frame_decision->setToolTip(message);
    }
    setStatus(tr("Operation failed: %1").arg(message));
}

cliprepair::ProcessingProgress MainWindow::progress(const Cancel& flag, bool cancellable)
{
    return [this, flag, cancellable](const cliprepair::ProgressUpdate& update) {
        if (cancellable)
            check_cancel(flag);
        QMetaObject::invokeMethod(this, [this, update] { if (busy) showProgress(update); }, Qt::QueuedConnection);
    };
}

void MainWindow::showProgress(const cliprepair::ProgressUpdate& update)
{
    const auto locale = QLocale();
    QString message = text(update.phase);
    message += tr(" · %1 s").arg(locale.toString(update.seconds, 'f', 1));
    const bool estimated_total = update.phase == "Analysis / source decode and measurements" ||
        update.phase == "Preparation / reference decode";
    if (update.frames) {
        message += tr(" · %1 frames").arg(locale.toString(qulonglong(*update.frames)));
        if (update.seconds > 0) {
            const double fps = double(*update.frames) / update.seconds;
            message += tr(" · %1 FPS").arg(locale.toString(fps, 'f', 1));
            if (!estimated_total && update.total && *update.total > *update.frames && fps > 0)
                message += tr(" · %1 s remaining").arg(locale.toString((*update.total - *update.frames) / fps, 'f', 0));
        }
    }
    if (update.finished) {
        progress_bar->setRange(0, 100);
        progress_bar->setValue(100);
        setStatus(message);
    } else if (!estimated_total && update.total && *update.total && update.frames) {
        progress_bar->setRange(0, 100);
        progress_bar->setValue(int(std::min(100., 100. * double(*update.frames) / *update.total)));
        if (!cancel->load())
            activity->setText(message);
    } else {
        progress_bar->setRange(0, 0);
        if (!cancel->load())
            activity->setText(message);
    }
}

}
