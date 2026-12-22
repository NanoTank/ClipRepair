// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPixmap>
#include <QSlider>

#include <optional>
#include <utility>
#include <vector>

namespace desktop {

class PreviewImage final : public QWidget {
public:
    using QWidget::QWidget;
    void setImage(const QImage&);
    void clear();
    bool hasImage() const { return !image.isNull(); }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QPixmap image;
};

class FrameTimeline final : public QSlider {
public:
    using QSlider::QSlider;
    void setFrameMarkers(const std::vector<int>& removals, const std::vector<int>& conflicts);
    void setInspectionRange(std::optional<std::pair<int, int>>);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    std::pair<int, int> track(const QStyleOptionSlider&) const;
    void movePlayhead(int x);

    std::vector<int> removal_frames, conflict_frames, removal_pixels, conflict_pixels;
    std::optional<std::pair<int, int>> inspection_range;
    int cached_span = -1, cached_minimum = 0, cached_maximum = 0;
    bool cached_reverse = false;
};

}
