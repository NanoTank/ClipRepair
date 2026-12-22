// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "preview_widgets.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QStyleOptionSlider>

#include <algorithm>

namespace desktop {

void PreviewImage::setImage(const QImage& frame)
{
    image = QPixmap::fromImage(frame);
    update();
}

void PreviewImage::clear()
{
    image = {};
    update();
}

void PreviewImage::paintEvent(QPaintEvent*)
{
    if (image.isNull())
        return;
    const auto scaled = image.deviceIndependentSize().toSize().scaled(contentsRect().size(), Qt::KeepAspectRatio);
    QRect target(QPoint(), scaled);
    target.moveCenter(contentsRect().center());
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawPixmap(target, image);
}

void FrameTimeline::setFrameMarkers(const std::vector<int>& removals, const std::vector<int>& conflicts)
{
    if (removal_frames == removals && conflict_frames == conflicts)
        return;
    removal_frames = removals;
    conflict_frames = conflicts;
    cached_span = -1;
    update();
}

void FrameTimeline::setInspectionRange(std::optional<std::pair<int, int>> range)
{
    if (inspection_range == range)
        return;
    inspection_range = range;
    update();
}

QSize FrameTimeline::sizeHint() const
{
    return QSlider::sizeHint() + QSize(0, 20);
}

QSize FrameTimeline::minimumSizeHint() const
{
    return QSlider::minimumSizeHint() + QSize(0, 20);
}

std::pair<int, int> FrameTimeline::track(const QStyleOptionSlider& option) const
{
    const auto groove = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, this);
    const auto handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
    return {groove.x() + handle.width() / 2, std::max(0, groove.width() - handle.width())};
}

void FrameTimeline::paintEvent(QPaintEvent* event)
{
    QSlider::paintEvent(event);
    QStyleOptionSlider option;
    initStyleOption(&option);
    const auto [start, span] = track(option);
    if (!span)
        return;

    const auto position = [&](int frame) {
        return QStyle::sliderPositionFromValue(minimum(), maximum(), frame, span, option.upsideDown);
    };
    if (cached_span != span || cached_minimum != minimum() || cached_maximum != maximum() ||
        cached_reverse != option.upsideDown) {
        const auto project = [&](const std::vector<int>& frames, std::vector<int>& pixels) {
            pixels.clear();
            for (const int frame : frames) {
                if (frame < minimum() || frame > maximum())
                    continue;
                const int pixel = position(frame);
                if (pixels.empty() || pixels.back() != pixel)
                    pixels.push_back(pixel);
            }
        };
        project(removal_frames, removal_pixels);
        project(conflict_frames, conflict_pixels);
        cached_span = span;
        cached_minimum = minimum();
        cached_maximum = maximum();
        cached_reverse = option.upsideDown;
    }

    QPainter painter(this);
    const auto handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
    const int top = std::max(4, handle.top() - 3);
    const int bottom = std::min(height() - 5, handle.bottom() + 2);
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    painter.setPen(dark ? QColor("#ed9294") : QColor("#a12434"));
    for (const auto pixel : removal_pixels)
        painter.drawLine(start + pixel, bottom, start + pixel, bottom + 3);
    painter.setPen(dark ? QColor("#e8ba70") : QColor("#83531b"));
    for (const auto pixel : conflict_pixels) {
        const int x = start + pixel;
        painter.drawLine(x - 2, top - 3, x, top);
        painter.drawLine(x, top, x + 2, top - 3);
    }
    if (inspection_range) {
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        const int left = start + position(inspection_range->first);
        const int right = start + position(inspection_range->second);
        const int y = height() - 2;
        painter.drawLine(left, y, right, y);
        painter.drawLine(left, y - 2, left, y);
        painter.drawLine(right, y - 2, right, y);
    }
}

void FrameTimeline::movePlayhead(int x)
{
    QStyleOptionSlider option;
    initStyleOption(&option);
    const auto [start, span] = track(option);
    if (span > 0)
        setSliderPosition(QStyle::sliderValueFromPosition(minimum(), maximum(),
                          std::clamp(x - start, 0, span), span, option.upsideDown));
}

void FrameTimeline::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || maximum() == minimum()) {
        QSlider::mousePressEvent(event);
        return;
    }
    setSliderDown(true);
    movePlayhead(qRound(event->position().x()));
    event->accept();
}

void FrameTimeline::mouseMoveEvent(QMouseEvent* event)
{
    if (isSliderDown()) {
        movePlayhead(qRound(event->position().x()));
        event->accept();
    } else {
        QSlider::mouseMoveEvent(event);
    }
}

void FrameTimeline::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && isSliderDown()) {
        movePlayhead(qRound(event->position().x()));
        setSliderDown(false);
        event->accept();
    } else {
        QSlider::mouseReleaseEvent(event);
    }
}

}
