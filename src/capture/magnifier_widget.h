#pragma once

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QPoint>
#include <QRect>

struct MagnifierSample {
    QPoint cursorLogical;
    QPoint cursorPhysical;
    QColor pixelColor;
    QRect selectionPhysical;
    bool hasSelection = false;
    bool showRgb = false;
    int hoverDepthIndex = 0;
    int hoverStackCount = 0;
};

void paintMagnifierHud(
    QPainter& p,
    const QRect& canvasLogicalRect,
    const QImage& snapshotImage,
    const MagnifierSample& sample,
    const QImage* blurredBackdrop = nullptr);
