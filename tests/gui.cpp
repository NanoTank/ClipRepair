// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDockWidget>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include <array>
#include <random>

namespace desktop {

class GuiTest : public QObject {
    Q_OBJECT

    enum Fixture { original, edited, still, conflict, variable, offset };
    QTemporaryDir scratch;
    QString input, derivative, static_input, conflicted, vfr, delayed;

    void movie(const QString& path, Fixture kind)
    {
        constexpr int width = 96, height = 64, count = 480;
        QFile raw(scratch.filePath("frames.yuv"));
        QVERIFY(raw.open(QIODevice::WriteOnly | QIODevice::Truncate));
        for (int i = 0; i < count; ++i) {
            const int label = kind == still ? 5 : i - (i + 3) / 6 + (kind == conflict && i == 39 ? 1000 : 0);
            std::mt19937 rng(label ^ 0x5EED);
            std::array<int, 16 * 8> coarse;
            for (auto& sample : coarse)
                sample = 32 + int(rng() % 183);
            QByteArray frame(width * height * 3 / 2, char(147));
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x) {
                    const int value = coarse[y / 8 * 16 + x / 6];
                    frame[y * width + x] = char(kind != edited ? value : i >= 175 && i < 250 ? 175 :
                        y < 5 && x / 6 == i % 16 ? 232 : 8 + int(value * .92));
                }
            std::fill_n(frame.begin() + width * height, width * height / 4,
                        kind == conflict && i == 33 ? char(172) : char(112));
            QCOMPARE(raw.write(frame), frame.size());
        }
        raw.close();
        const auto start = kind == offset ? QStringLiteral("PTS+3") : kind == variable ?
            QStringLiteral("PTS+if(gte(N\\,160)\\,2\\,0)") : QStringLiteral("PTS");
        QStringList args{"-v", "error", "-nostdin", "-n", "-filter_threads", "1",
                         "-f", "rawvideo", "-pixel_format", "yuv420p", "-video_size", "96x64",
                         "-framerate", "30", "-i", raw.fileName(), "-f", "lavfi", "-i",
                         kind == edited ? "sine=frequency=680:duration=16.09:sample_rate=48000" :
                                          "sine=frequency=377:duration=16.09:sample_rate=48000",
                         "-map", "0:v", "-map", "1:a", "-vf", "setpts=" + start, "-fps_mode", "passthrough",
                         "-threads:v", "1", "-c:v", "ffv1", "-c:a", "pcm_s16le", "-avoid_negative_ts", "disabled", path};
        QProcess ffmpeg;
        ffmpeg.start(GUI_TEST_FFMPEG, args);
        QVERIFY(ffmpeg.waitForFinished(15000));
        QVERIFY2(ffmpeg.exitCode() == 0, ffmpeg.readAllStandardError());
        QVERIFY(raw.remove());
    }

    void open_and_analyze(MainWindow& window, const QString& file)
    {
        window.openSource(file);
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
        QVERIFY(window.source);
        QCOMPARE(window.source->name, file);
        window.analyze();
        QVERIFY(window.busy);
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 15000);
        QVERIFY2(window.report, qPrintable(window.activity->text()));
    }

    void approve(MainWindow& window, bool accept)
    {
        QTimer::singleShot(0, &window, [accept] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto* button = dialog->findChild<QPushButton*>("approveAndExecute");
            if (accept && button)
                QTest::mouseClick(button, Qt::LeftButton);
            else
                dialog->reject();
        });
        window.execute();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(scratch.isValid());
        QApplication::setOrganizationName("ClipRepairTest");
        QApplication::setApplicationName("GUI");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, scratch.path());
        QLocale::setDefault(QLocale::c());
        input = scratch.filePath("source.mkv");
        derivative = scratch.filePath("derivative.mkv");
        static_input = scratch.filePath("still.mkv");
        conflicted = scratch.filePath("conflict.mkv");
        vfr = scratch.filePath("variable.mkv");
        delayed = scratch.filePath("offset.mkv");
        movie(input, original);
        movie(derivative, edited);
        movie(static_input, still);
        movie(conflicted, conflict);
        movie(vfr, variable);
        movie(delayed, offset);
    }

    void frameRateFormatting()
    {
        const QJsonObject ratio{{"numerator", 30000}, {"denominator", 1001}};
        QCOMPARE(frame_rate(ratio), "29.970 FPS (30000/1001)");
        QCOMPARE(frame_rate(QJsonValue(QStringLiteral("30000/1001"))), "29.970 FPS (30000/1001)");
        QCOMPARE(frame_rate(cliprepair::Rational{25, 1}), "25.000 FPS (25/1)");
        QCOMPARE(frame_rate(QJsonValue(QStringLiteral("25/0"))), "Unknown");
        QLocale::setDefault(QLocale(QLocale::German));
        const auto german_rate = frame_rate(ratio);
        QLocale::setDefault(QLocale::c());
        QCOMPARE(german_rate, "29,970 FPS (30000/1001)");
    }

    void emptyMetadataAndGroups()
    {
        MainWindow window;
        window.show();
        QVERIFY(!window.source);
        QVERIFY(!window.report);
        QVERIFY(!window.analyze_button->isEnabled());
        QVERIFY(!window.execute_button->isEnabled());
        window.openSource(input);
        QVERIFY(window.busy);
        QVERIFY(!window.open_action->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
        QVERIFY(window.source);
        const auto& info = window.source->info;
        QCOMPARE(info.video.width, 96);
        QCOMPARE(info.video.height, 64);
        QCOMPARE(info.declared.depth.value_or(0), 8);
        QCOMPARE(info.declared.chroma_sampling, "4:2:0");
        QVERIFY(info.declared.primaries.empty());
        QCOMPARE(info.audio.size(), 1);
        QVERIFY(window.source_summary->text().contains("Not verified"));
        QVERIFY(window.source_summary->text().contains("30.000 FPS (30/1)"));
        QVERIFY(window.source_details->text().contains("Color primaries: Unknown"));
        QVERIFY(!window.report);
        window.group->setChecked(false);
        QVERIFY(!window.analyze_button->isEnabled());
        window.analyze();
        QVERIFY(!window.busy);
        window.group->setChecked(true);
        QVERIFY(window.analyze_button->isEnabled());
    }

    void asyncReportAndPreview()
    {
        MainWindow window;
        window.show();
        open_and_analyze(window, input);
        QVERIFY(window.report->supported);
        QVERIFY2(window.report->blocker.isEmpty(), qPrintable(window.report->blocker));
        QCOMPARE(window.report->count, 480);
        QCOMPARE(window.source_rate->text(), "30.000 FPS (30/1)");
        QCOMPARE(window.output_rate->text(), "25.000 FPS (25/1)");
        QCOMPARE(window.report->removed.size(), 80);
        QVERIFY(window.report->signatures);
        QVERIFY(window.source_summary->text().contains("CFR verified"));
        QVERIFY(window.log->toPlainText().contains("Analysis / source decode"));
        auto local = window.report;
        const auto hash = local->source.value("sha256").toString().toStdString();
        cliprepair::VideoPreview sequential(path(input), hash);
        cliprepair::VideoPreview indexed(path(input), hash, local->seek_pts);
        const auto reference = sequential.read(479, 1);
        const auto sought = indexed.read(479, 1);
        QCOMPARE(sought.current.rgb, reference.current.rgb);
        QCOMPARE(sought.previous->rgb, reference.previous->rgb);
        QVERIFY(sought.current.pts_seconds && *sought.current.pts_seconds > 15.);
        QVERIFY_EXCEPTION_THROWN(indexed.read(478, 1, [] { return true; }), std::runtime_error);
        const auto range = indexed.read_range(468, 479, 1);
        QCOMPARE(range.size(), 12);
        QCOMPARE(range.front().index, 468);
        QCOMPARE(range.back().rgb, reference.current.rgb);
        QVERIFY_EXCEPTION_THROWN(indexed.read_range(30, 29, 1), std::invalid_argument);
        QVERIFY_EXCEPTION_THROWN(indexed.read_range(0, 64, 1), std::invalid_argument);
        QVERIFY_EXCEPTION_THROWN(indexed.read_range(10, 20, 1, [] { return true; }), std::runtime_error);

        window.showPanel(MainWindow::framePanel);
        window.seek->setValue(479);
        window.queuePreview();
        QTRY_VERIFY_WITH_TIMEOUT(window.displayed && window.displayed->current.index == 479, 12000);
        QCOMPARE(window.displayed->previous->index, 478);
        QVERIFY(window.current_frame->hasImage());
        window.previous_removal->click();
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 477);
        QVERIFY(window.frame_decision->text().contains("Proposed removal"));
        window.next_removal->click();
        QCOMPARE(window.seek->value(), 3);
        window.previous_button->click();
        QCOMPARE(window.seek->value(), 2);
        window.next_button->click();
        QCOMPARE(window.seek->value(), 3);
        QVERIFY(!window.next_button->icon().isNull());
        QVERIFY(!window.next_button->accessibleName().isEmpty());
        window.jump_frame->setFocus();
        window.jump_frame->selectAll();
        QTest::keyClicks(window.jump_frame, "120");
        QTest::keyClick(window.jump_frame, Qt::Key_Return);
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 120);
        QCOMPARE(window.displayed->previous->index, 119);
        window.showPanel(MainWindow::planPanel);
        QTRY_VERIFY(!window.busy);

        const auto name = scratch.filePath("saved-report.json");
        auto bytes = Documents::read(local->snapshot, 32 * 1024 * 1024);
        bytes.append('\n');
        Documents::publish(name, bytes);
        QVERIFY_EXCEPTION_THROWN(Documents::publish(name, "unrelated"), std::runtime_error);
        window.log->clear();
        window.loadAnalysis(name);
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
        QCOMPARE(window.report->label, name);
        QVERIFY(window.report->seek_pts.empty());
        QCOMPARE(Documents::read(window.report->snapshot, 32 * 1024 * 1024), bytes);
        QVERIFY(!window.log->toPlainText().contains("Analysis /"));
        const auto bad = scratch.filePath("not-report.json");
        Documents::publish(bad, "{\"frames\":[0,1]}");
        const auto kept = window.report;
        window.loadAnalysis(bad);
        QTRY_VERIFY(!window.busy);
        QCOMPARE(window.report, kept);
        QVERIFY(window.activity->text().contains("not a complete"));
    }

    void conflictInspection()
    {
        MainWindow window;
        window.show();
        open_and_analyze(window, conflicted);
        QCOMPARE(window.report->conflicts, (std::vector<int>{33, 39}));
        QVERIFY(window.plan_conflicts->text().contains("href=\"33\""));
        QVERIFY(window.plan_conflicts->text().contains("href=\"39\""));

        const auto inspect = [&](int frame) {
            QVERIFY(QMetaObject::invokeMethod(window.plan_conflicts, "linkActivated",
                                             Q_ARG(QString, QString::number(frame))));
            QTRY_VERIFY(window.frame_visible);
            QTRY_VERIFY(window.displayed && window.displayed->current.index == std::uint64_t(frame));
            QCOMPARE(window.displayed->previous->index, std::uint64_t(frame - 1));
            QVERIFY(window.previous_frame->hasImage());
            QVERIFY(window.current_frame->hasImage());
            QVERIFY(window.displayed->previous->rgb != window.displayed->current.rgb);
        };
        inspect(39);
        QVERIFY(window.conflict_detail->text().contains("between source frames 38 and 39"));
        QVERIFY(window.conflict_detail->text().contains("A01 did not classify"));
        window.previous_conflict->click();
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 33);
        QCOMPARE(window.displayed->previous->index, 32);
        QVERIFY(window.conflict_detail->text().contains("native pixel samples"));
        window.next_conflict->click();
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 39);
        QVERIFY(!window.execute_button->isEnabled());

        window.showPanel(MainWindow::planPanel);
        QTRY_VERIFY(!window.busy);
        window.openTarget(derivative);
        QTRY_VERIFY(!window.busy);
        QVERIFY(window.target);
        inspect(33);
        QVERIFY(!window.prepare_button->isEnabled());
    }

    void timelineAndStablePreview()
    {
        MainWindow window;
        window.show();
        open_and_analyze(window, conflicted);
        window.showPanel(MainWindow::framePanel);
        window.seek->setValue(33);
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 33);
        const auto previous_rect = window.previous_frame->geometry();
        const auto current_rect = window.current_frame->geometry();
        QVERIFY(window.preview_cache && window.preview_cache->back().index > 33);

        window.seek->setValue(34);
        QVERIFY(window.displayed && window.displayed->current.index == 34);
        QVERIFY(window.current_caption->text().startsWith("Frame 34"));
        window.seek->setValue(300);
        QVERIFY(window.current_frame->hasImage() && window.previous_frame->hasImage());
        QVERIFY(window.current_caption->text().startsWith("Frame 34"));
        QVERIFY(window.frame_decision->text().contains("Loading frame 300"));
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 300);
        QCOMPARE(window.previous_frame->geometry(), previous_rect);
        QCOMPARE(window.current_frame->geometry(), current_rect);

        const auto y = window.seek->height() / 2;
        QTest::mousePress(window.seek, Qt::LeftButton, Qt::NoModifier, QPoint(window.seek->width() / 2, y));
        QVERIFY(window.seek->isSliderDown());
        QVERIFY(window.seek->value() > 0 && window.seek->value() < 479);
        QTest::mouseMove(window.seek, QPoint(0, y));
        QTest::mouseRelease(window.seek, Qt::LeftButton, Qt::NoModifier, QPoint(0, y));
        QCOMPARE(window.seek->value(), 0);
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 0);
        QCOMPARE(window.current_frame->geometry(), current_rect);
    }

    void manualConflictResolution()
    {
        using cliprepair::ConflictAction;
        MainWindow window;
        window.show();
        open_and_analyze(window, conflicted);
        const auto original = window.report;
        const auto original_bytes = Documents::read(original->snapshot, 32 * 1024 * 1024);
        window.log->clear();
        const auto inspect = [&](int frame) {
            window.inspectConflict(frame);
            QTRY_VERIFY(window.rendered_frame == frame && !window.busy);
            QVERIFY(window.canResolveConflict());
        };
        const auto record = [&](QPushButton* action, const QString& note = {}) {
            const auto previous = window.report;
            window.conflict_note->setText(note);
            QVERIFY(action->isEnabled());
            action->click();
            QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
            QVERIFY2(window.report != previous, qPrintable(window.activity->text()));
        };
        inspect(33);
        record(window.keep_conflict);
        QCOMPARE(window.report->unresolved, (std::vector<int>{39}));
        QCOMPARE(window.report->decision_history.back().action, ConflictAction::keep);
        QVERIFY(window.report->decision_history.back().note.empty());
        QVERIFY(window.frame_decision->text().contains("Manual decision"));
        QVERIFY(window.next_conflict->isEnabled());
        window.conflict_note->setText("This draft belongs to frame 33.");
        window.next_conflict->click();
        QTRY_VERIFY(window.rendered_frame == 39 && !window.busy);
        QVERIFY(window.conflict_note->text().isEmpty());
        record(window.keep_conflict, "Keep the visible change in the source.");
        QCOMPARE(window.report->decision_history.back().note, "Keep the visible change in the source.");
        QVERIFY(window.conflict_note->text().isEmpty());
        QVERIFY(window.report->unresolved.empty());
        QVERIFY(!window.report->endpoint_compatible);
        QVERIFY(!window.prepare_button->isEnabled());
        QVERIFY(window.plan_state->text().contains("duration difference"));

        record(window.remove_conflict);
        QCOMPARE(window.report->decision_history.back().action, ConflictAction::remove);
        QVERIFY(window.report->decision_history.back().note.empty());
        QVERIFY(window.report->endpoint_compatible);
        QVERIFY(window.prepare_button->isEnabled());
        QCOMPARE(window.report->kept.size(), 401);
        QCOMPARE(window.report->conflicts, original->conflicts);
        QCOMPARE(window.report->decision_history.size(), 3);
        QVERIFY(!window.log->toPlainText().contains("Analysis /"));
        const auto revised_bytes = Documents::read(window.report->snapshot, 32 * 1024 * 1024);
        auto revised = QJsonDocument::fromJson(revised_bytes).object();
        auto original_plan = revised.value("plan").toObject();
        QVERIFY(original_plan.take("manual_conflict_resolution").isObject());
        revised.insert("plan", original_plan);
        QCOMPARE(revised, QJsonDocument::fromJson(original_bytes).object());
        QCOMPARE(Documents::read(original->snapshot, 32 * 1024 * 1024), original_bytes);

        const auto saved = scratch.filePath("manual-plan.json");
        Documents::publish(saved, revised_bytes);
        window.loadAnalysis(saved);
        QTRY_VERIFY(!window.busy);
        QCOMPARE(window.report->decision_history.size(), 3);
        QVERIFY(window.report->unresolved.empty());
        QCOMPARE(Documents::read(window.report->snapshot, 32 * 1024 * 1024), revised_bytes);
        const cliprepair::ConflictDecision invalid{"duplicate-frames", 34, ConflictAction::remove, "Outside the conflict list."};
        QVERIFY_EXCEPTION_THROWN(cliprepair::record_conflict_decision(path(saved), invalid), std::runtime_error);
        auto tampered = QJsonDocument::fromJson(revised_bytes).object();
        auto saved_plan = tampered.value("plan").toObject();
        auto manual_block = saved_plan.value("manual_conflict_resolution").toObject();
        auto decisions = manual_block.value("decisions").toArray();
        auto entry = decisions[0].toObject();
        entry.remove("note");
        decisions.replace(0, entry);
        manual_block.insert("decisions", decisions);
        saved_plan.insert("manual_conflict_resolution", manual_block);
        tampered.insert("plan", saved_plan);
        const auto without_note = scratch.filePath("manual-plan-without-note.json");
        Documents::publish(without_note, QJsonDocument(tampered).toJson());
        QVERIFY(cliprepair::inspect_conflict_plan(path(without_note)).history.front().note.empty());
        entry.insert("frame_index", 34);
        decisions.replace(0, entry);
        manual_block.insert("decisions", decisions);
        saved_plan.insert("manual_conflict_resolution", manual_block);
        tampered.insert("plan", saved_plan);
        const auto altered = scratch.filePath("tampered-manual-plan.json");
        Documents::publish(altered, QJsonDocument(tampered).toJson());
        QVERIFY_EXCEPTION_THROWN(cliprepair::inspect_conflict_plan(path(altered)), std::runtime_error);

        window.destination->setText(scratch.filePath("manual-output.mkv"));
        QVERIFY(window.review_note.isEmpty());
        window.prepare();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
        QVERIFY2(window.prepared, qPrintable(window.activity->text()));
        const auto prior = *window.prepared;
        QVERIFY(prior.binding.value("manual_conflict_resolution").isObject());
        QVERIFY(prior.binding.value("review_note").toString().isEmpty());
        const auto prior_binding = scratch.filePath("prior-manual-binding.json");
        Documents::publish(prior_binding, QByteArray::fromStdString(prior.preparation.binding_json));

        inspect(39);
        window.reset_conflict->click();
        QTRY_VERIFY(!window.busy);
        QCOMPARE(window.report->unresolved, (std::vector<int>{39}));
        QVERIFY(!window.prepared && !window.execute_button->isEnabled());
        QCOMPARE(window.report->decision_history.back().action, ConflictAction::unresolved);
        record(window.remove_conflict);
        try {
            cliprepair::execute_repair(window.request(), path(prior_binding), prior.preparation.approval_sha256);
            QFAIL("An old approval authorized the revised manual history.");
        } catch (const std::runtime_error& error) {
            QVERIFY2(QByteArray(error.what()).contains("changed after approval"), error.what());
        }
        QVERIFY(!QFileInfo::exists(window.destination->text()));
        window.prepare();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
        QVERIFY(window.prepared);
        QVERIFY(window.prepared->preparation.approval_sha256 != prior.preparation.approval_sha256);
        approve(window, true);
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 20000);
        QVERIFY2(window.audit, qPrintable(window.activity->text()));
        const auto audit = QJsonDocument::fromJson(QByteArray::fromStdString(window.audit->json)).object();
        QVERIFY(window.audit->review_required);
        QVERIFY(audit.value("exact_frame_mapping").toBool());
        QCOMPARE(audit.value("output_frames").toInt(), 401);
        QCOMPARE(audit.value("manually_resolved_conflicts").toInt(), 2);
    }

    void inspectionPlayback()
    {
        MainWindow window;
        window.show();
        open_and_analyze(window, conflicted);
        window.showPanel(MainWindow::framePanel);
        window.seek->setValue(33);
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 33);
        const auto previous_rect = window.previous_frame->geometry();
        const auto current_rect = window.current_frame->geometry();
        QCOMPARE(window.playback_fps->value(), 3);
        QCOMPARE(window.playback_radius->value(), 5);
        QVERIFY(window.loop_playback->isChecked());

        window.play_pause->click();
        QTRY_VERIFY(window.playback && window.playback->frames);
        QCOMPARE(window.playback->center, 33);
        QCOMPARE(window.playback->first, 28);
        QCOMPARE(window.playback->last, 38);
        QCOMPARE(window.playback->frames->size(), 12);
        QCOMPARE(window.playback->frames->front().index, 27);
        QCOMPARE(window.seek->value(), 28);
        QVERIFY(window.previous_caption->text().startsWith("Frame 27"));
        QVERIFY(window.playback_timer->isActive());
        QCOMPARE(window.playback_timer->interval(), 333);

        window.play_pause->click();
        QVERIFY(!window.playback_timer->isActive());
        window.showPlaybackFrame(32);
        window.play_pause->click();
        QTRY_COMPARE(window.seek->value(), 33);
        QVERIFY(window.frame_decision->text().contains("Unresolved conflict"));
        QVERIFY(window.current_caption->text().contains("Unresolved conflict"));
        QCOMPARE(window.previous_frame->geometry(), previous_rect);
        QCOMPARE(window.current_frame->geometry(), current_rect);
        window.play_pause->click();
        window.showPlaybackFrame(38);
        window.playback_fps->setValue(5);
        window.play_pause->click();
        QCOMPARE(window.playback_timer->interval(), 200);
        QTRY_COMPARE(window.seek->value(), 28);
        QCOMPARE(window.playback->center, 33);
        window.stop_playback->click();
        QVERIFY(!window.playback);
        QCOMPARE(window.seek->value(), 33);
        QVERIFY(window.displayed && window.displayed->current.index == 33);

        window.seek->setValue(0);
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 0);
        window.playback_radius->setValue(2);
        window.loop_playback->setChecked(false);
        window.play_pause->click();
        QTRY_VERIFY(window.playback && window.playback->frames);
        QCOMPARE(window.playback->first, 0);
        QCOMPARE(window.playback->last, 2);
        QCOMPARE(window.playback->frames->front().index, 0);
        QVERIFY(window.playback->frames->back().index >= 2);
        QVERIFY(window.previous_caption->text().contains("No previous frame"));
        QTRY_VERIFY(!window.playback);
        QCOMPARE(window.seek->value(), 2);

        window.seek->setValue(479);
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 479);
        window.loop_playback->setChecked(true);
        window.play_pause->click();
        QTRY_VERIFY(window.playback && window.playback->frames);
        QCOMPARE(window.playback->first, 477);
        QCOMPARE(window.playback->last, 479);
        window.previous_button->click();
        QVERIFY(!window.playback);
        QTRY_VERIFY(window.displayed && window.displayed->current.index == 476);
    }

    void timingAndUnsafePlans()
    {
        MainWindow window;
        window.show();
        open_and_analyze(window, delayed);
        QVERIFY(window.report->plan.value("verified_cfr").toBool());
        QVERIFY(!window.report->plan.value("zero_origin").toBool());
        QVERIFY(window.source_summary->text().contains("CFR verified"));
        open_and_analyze(window, vfr);
        QVERIFY(!window.report->plan.value("verified_cfr").toBool());
        QCOMPARE(window.report->timing, cliprepair::FrameTiming::vfr_hint);
        QVERIFY(window.source_summary->text().contains("VFR evidence"));
        QVERIFY(!window.prepare_button->isEnabled());
        open_and_analyze(window, static_input);
        QVERIFY(!window.report->supported);
        QVERIFY(!window.execute_button->isEnabled());
        QVERIFY(window.plan_state->text().contains("No supported cadence"));
        open_and_analyze(window, conflicted);
        QVERIFY(!window.report->conflicts.empty());
        QVERIFY(!window.prepare_button->isEnabled());
        QVERIFY(!window.execute_button->isEnabled());
    }

    void exactApprovalAndPublication()
    {
        MainWindow window;
        window.show();
        open_and_analyze(window, input);
        const auto protected_path = scratch.filePath("protected.mkv");
        QVERIFY(QFile::link(input, protected_path));
        window.destination->setText(protected_path);
        window.prepare();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
        QVERIFY(!window.prepared);
        QVERIFY(QFileInfo(protected_path).isSymLink());
        const auto output = scratch.filePath("exact-output.mkv");
        window.destination->setText(output);
        window.prepare();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
        QVERIFY2(window.prepared, qPrintable(window.activity->text()));
        QVERIFY(window.execute_button->isEnabled());
        window.destination->setText(scratch.filePath("changed.mkv"));
        QVERIFY(!window.prepared);
        QVERIFY(!window.execute_button->isEnabled());
        window.destination->setText(output);
        window.prepare();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 10000);
        approve(window, false);
        QVERIFY(window.approved.isEmpty());
        QVERIFY(!QFileInfo::exists(output));
        approve(window, true);
        QVERIFY(window.busy);
        QVERIFY(!window.cancellation_allowed);
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 20000);
        QVERIFY2(window.audit, qPrintable(window.activity->text()));
        const auto metrics = QJsonDocument::fromJson(QByteArray::fromStdString(window.audit->json)).object();
        QVERIFY(metrics.value("exact_frame_mapping").toBool());
        QCOMPARE(metrics.value("output_frames").toInt(), 400);
        QVERIFY(window.audit_summary->text().contains("25.000 FPS (25/1)"));
        QVERIFY(metrics.value("unchanged_audio_packets").toInt() > 0);
        QVERIFY(QFileInfo::exists(output));
        window.validate();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 15000);
        QVERIFY(window.validation_failure.isEmpty());
        const auto renamed = scratch.filePath("original-audited-output.mkv");
        QVERIFY(QFile::rename(output, renamed));
        QVERIFY(QFile::copy(input, output));
        window.validate();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 15000);
        QVERIFY(!window.validation_failure.isEmpty());
        QVERIFY(QFileInfo::exists(output));
    }

    void transferAndCancellation()
    {
        MainWindow window;
        window.show();
        window.openSource(input);
        QTRY_VERIFY(!window.busy);
        window.analyze();
        QVERIFY(window.busy && window.cancellation_allowed);
        window.cancelJob();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 15000);
        QVERIFY(!window.report);
        QVERIFY(window.activity->text().contains("cancelled"));

        open_and_analyze(window, input);
        window.openSource(derivative);
        QTRY_VERIFY(!window.busy);
        window.destination->setText(scratch.filePath("mismatching-exact.mkv"));
        window.prepare();
        QTRY_VERIFY(!window.busy);
        QVERIFY(!window.target && !window.prepared);
        QVERIFY(window.preparation_failure.contains("SHA-256"));
        window.openTarget(derivative);
        QTRY_VERIFY(!window.busy);
        QVERIFY(window.target);
        QCOMPARE(window.transfer_mode->currentIndex(), 0);
        const auto output = scratch.filePath("transfer-output.mkv");
        window.destination->setText(output);
        window.prepare();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 15000);
        QVERIFY2(window.prepared, qPrintable(window.activity->text()));
        QCOMPARE(window.prepared->binding.value("correspondence").toString(), "supported");
        QVERIFY(window.prepared->binding.value("matching_anchors").toInt() > 0);
        QVERIFY(window.prepared->binding.value("unverified_frames").toInt() > 0);
        const auto assisted = window.prepared->preparation.approval_sha256;
        window.transfer_mode->setCurrentIndex(1);
        QVERIFY(!window.prepared && !window.execute_button->isEnabled() && !window.prepare_button->isEnabled());
        window.alignment->setChecked(true);
        QVERIFY(window.prepare_button->isEnabled());
        window.prepare();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 15000);
        QVERIFY(window.prepared);
        QCOMPARE(window.prepared->binding.value("correspondence").toString(), "operator-declared");
        QVERIFY(window.prepared->preparation.approval_sha256 != assisted);
        approve(window, true);
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy, 20000);
        QVERIFY2(window.audit, qPrintable(window.activity->text()));
        QVERIFY(window.audit->review_required);
    }

    void layoutLockPersistenceAndRecovery()
    {
        MainWindow window;
        window.show();
        QVERIFY(window.locked && window.lock_action->isChecked());
        auto* panel = window.docks[MainWindow::sourcePanel];
        QCOMPARE(panel->features(), QDockWidget::NoDockWidgetFeatures);
        QVERIFY(!panel->close());
        auto* visibility = window.findChild<QAction*>("sourceDockVisibility");
        QVERIFY(visibility && visibility->isChecked());
        visibility->trigger();
        QVERIFY(panel->isHidden());
        visibility->trigger();
        QVERIFY(!panel->isHidden());

        window.lock_action->setChecked(false);
        QVERIFY(panel->features().testFlag(QDockWidget::DockWidgetMovable));
        panel->setFloating(true);
        panel->move(QPoint(-20000, -20000));
        QVERIFY(panel->isFloating());
        window.lock_action->setChecked(true);
        QVERIFY(panel->isFloating());
        window.recoverWindows();
        QVERIFY(qApp->primaryScreen()->availableGeometry().intersects(panel->frameGeometry()));
        window.dockPanel(MainWindow::sourcePanel);
        QVERIFY(!panel->isFloating());

        panel->hide();
        window.lock_action->setChecked(false);
        window.saveLayout();
        MainWindow restored;
        restored.show();
        QVERIFY(!restored.locked);
        QVERIFY(restored.docks[MainWindow::sourcePanel]->isHidden());
        restored.resetLayout();
        QVERIFY(restored.locked);
        for (auto* dock : restored.docks) {
            QVERIFY(!dock->isHidden());
            QVERIFY(!dock->isFloating());
        }
        restored.settings.setValue("layout/docks", QByteArray("invalid"));
        MainWindow fallback;
        QVERIFY(fallback.locked);
        QVERIFY(!fallback.docks[MainWindow::sourcePanel]->isFloating());
    }
};

}

QTEST_MAIN(desktop::GuiTest)
#include "gui.moc"
