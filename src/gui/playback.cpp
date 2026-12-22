// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include <QApplication>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace desktop {

void MainWindow::togglePlayback()
{
    if (busy || !frame_visible || previewFile().isEmpty())
        return;
    if (playback) {
        if (playback_timer->isActive())
            playback_timer->stop();
        else
            playback_timer->start(qRound(1000. / playback_fps->value()));
        updatePlaybackControls();
        updateConflictActions();
        return;
    }

    const int center = seek->value();
    const int radius = playback_radius->value();
    const int first = std::max(seek->minimum(), center - radius);
    const int last = std::min(seek->maximum(), center + radius);
    const auto budget = threads;
    playback = PlaybackRange{center, first, last, {}};
    preview_timer->stop();
    preview_pending = false;
    if (preview_cache && preview_cache->front().index <= std::uint64_t(std::max(0, first - 1)) &&
        preview_cache->back().index >= std::uint64_t(last)) {
        playback->frames = preview_cache;
        displayed.reset();
        playback_timer->start(qRound(1000. / playback_fps->value()));
        updatePlaybackControls();
        showPlaybackFrame(first);
        return;
    }
    run(tr("Caching inspection frames"), Job::playback, true,
        [reader = previewReader(), first, last, budget](const Cancel& cancelled) {
            auto source = reader();
            // The first comparison still shows its real predecessor, outside the playback range.
            auto frames = source->read_range(std::max(0, first - 1), last, budget,
                                             [cancelled] { return cancelled->load(); });
            return std::pair{std::move(source), std::make_shared<const std::vector<cliprepair::PreviewFrame>>(std::move(frames))};
        }, [this](auto result) {
            if (!playback)
                return;
            preview_source = std::move(result.first);
            playback->frames = std::move(result.second);
            displayed.reset();
            playback_timer->start(qRound(1000. / playback_fps->value()));
            updatePlaybackControls();
            showPlaybackFrame(playback->first);
        });
}

void MainWindow::advancePlayback()
{
    if (!playback || !playback->frames || QApplication::activeModalWidget())
        return;
    if (seek->value() < playback->last)
        showPlaybackFrame(seek->value() + 1);
    else if (loop_playback->isChecked())
        showPlaybackFrame(playback->first);
    else
        stopPlayback(false);
}

void MainWindow::showPlaybackFrame(int frame)
{
    const auto& frames = *playback->frames;
    const auto offset = std::size_t(frame - int(frames.front().index));
    const QSignalBlocker guard(seek);
    seek->setValue(frame);
    showPreview(offset ? &frames[offset - 1] : nullptr, frames[offset]);
    showFrameDecision();
}

void MainWindow::stopPlayback(bool restore_center)
{
    if (!playback)
        return;

    playback_timer->stop();
    if (busy && job == Job::playback)
        cancelJob();
    const auto ended = std::move(*playback);
    playback.reset();
    const int frame = restore_center ? ended.center : seek->value();
    {
        const QSignalBlocker guard(seek);
        seek->setValue(frame);
    }

    if (ended.frames && frame >= ended.first && frame <= ended.last) {
        const auto& frames = *ended.frames;
        const auto offset = std::size_t(frame - int(frames.front().index));
        displayed = cliprepair::PreviewPair{offset ? std::optional{frames[offset - 1]} : std::nullopt, frames[offset]};
        showPreview(*displayed);
    }
    showFrameDecision();
}

void MainWindow::updatePlaybackControls()
{
    const bool running = playback_timer && playback_timer->isActive();
    const bool can_play = !previewFile().isEmpty();
    const auto description = running ? tr("Pause inspection playback") :
        playback && playback->frames ? tr("Resume inspection playback") : tr("Play inspection range");
    play_pause->setIcon(style()->standardIcon(running ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
    play_pause->setToolTip(description);
    play_pause->setAccessibleName(description);
    play_pause->setEnabled(can_play && !busy);
    stop_playback->setEnabled(playback.has_value());
    loop_playback->setEnabled(can_play);
    playback_fps->setEnabled(can_play);
    playback_radius->setEnabled(can_play && !playback);
    if (playback)
        seek->setInspectionRange(std::pair{playback->first, playback->last});
    else
        seek->setInspectionRange(std::nullopt);

    if (can_play) {
        const int center = seek->value();
        const int radius = playback_radius->value();
        const int first = playback ? playback->first : std::max(seek->minimum(), center - radius);
        const int last = playback ? playback->last : std::min(seek->maximum(), center + radius);
        const auto locale = QLocale();
        playback_range->setText(tr("Playback range: %1–%2").arg(locale.toString(first), locale.toString(last)));
    } else {
        playback_range->clear();
    }
}

}
