#include "capture/magnifier_widget.h"

#include "capture/color_utils.h"
#include "ui/glass_controls.h"
#include "ui/theme.h"

#include <QFont>
#include <QPainterPath>
#include <algorithm>

void paintMagnifierHud(
    QPainter& p,
    const QRect& canvasLogicalRect,
    const QImage& snapshotImage,
    const MagnifierSample& sample,
    const QImage* blurredBackdrop) {
    if (snapshotImage.isNull()) return;

    constexpr int kGridCells = 11;
    constexpr int kHalfCells = kGridCells / 2;
    constexpr int kCellPx = 12;
    constexpr int kZoomSize = kGridCells * kCellPx;  // 132
    constexpr int kPad = 8;
    constexpr int kHudW = kZoomSize + kPad * 2;      // 148
    const int kInfoH = (sample.hoverStackCount > 1) ? 84 : 68;
    const int kHudH = kZoomSize + kPad * 2 + kInfoH;

    int hx = sample.cursorLogical.x() + 20;
    int hy = sample.cursorLogical.y() + 20;
    if (hx + kHudW > canvasLogicalRect.right() - 8) {
        hx = sample.cursorLogical.x() - kHudW - 20;
    }
    if (hy + kHudH > canvasLogicalRect.bottom() - 8) {
        hy = sample.cursorLogical.y() - kHudH - 20;
    }
    hx = std::clamp(hx, canvasLogicalRect.left() + 8, std::max(canvasLogicalRect.left() + 8, canvasLogicalRect.right() - kHudW - 8));
    hy = std::clamp(hy, canvasLogicalRect.top() + 8, std::max(canvasLogicalRect.top() + 8, canvasLogicalRect.bottom() - kHudH - 8));

    const QRect hudRect(hx, hy, kHudW, kHudH);
    const QRect zoomRect(hx + kPad, hy + kPad, kZoomSize, kZoomSize);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF blurSrc = mapBackdropSourceRect(hudRect, blurredBackdrop, canvasLogicalRect.size());
    theme::paintMacGlassPanel(p, hudRect, 7.0, blurredBackdrop, blurSrc);

    // 11x11 pixel zoom grid
    p.save();
    QPainterPath clipPath;
    clipPath.addRoundedRect(zoomRect, 4, 4);
    p.setClipPath(clipPath);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int imgW = snapshotImage.width();
    const int imgH = snapshotImage.height();
    p.fillRect(zoomRect, QColor(20, 22, 28));
    const QRect srcWant(
        sample.cursorPhysical.x() - kHalfCells,
        sample.cursorPhysical.y() - kHalfCells,
        kGridCells,
        kGridCells);
    const QRect srcValid = srcWant.intersected(QRect(0, 0, imgW, imgH));
    if (!srcValid.isEmpty()) {
        const QRect dstValid(
            zoomRect.x() + (srcValid.x() - srcWant.x()) * kCellPx,
            zoomRect.y() + (srcValid.y() - srcWant.y()) * kCellPx,
            srcValid.width() * kCellPx,
            srcValid.height() * kCellPx);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(dstValid, snapshotImage, srcValid);
    }

    // Pixel grid lines
    p.setPen(QColor(255, 255, 255, 26));
    for (int i = 1; i < kGridCells; ++i) {
        p.drawLine(zoomRect.x() + i * kCellPx, zoomRect.y(),
                   zoomRect.x() + i * kCellPx, zoomRect.bottom());
        p.drawLine(zoomRect.x(), zoomRect.y() + i * kCellPx,
                   zoomRect.right(), zoomRect.y() + i * kCellPx);
    }

    // Center crosshair bands + center pixel box
    const int midX = zoomRect.x() + kHalfCells * kCellPx;
    const int midY = zoomRect.y() + kHalfCells * kCellPx;
    p.fillRect(midX, zoomRect.y(), kCellPx, kZoomSize, QColor(76, 194, 255, 32));
    p.fillRect(zoomRect.x(), midY, kZoomSize, kCellPx, QColor(76, 194, 255, 32));
    p.setPen(QPen(theme::kAccent, 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawRect(midX, midY, kCellPx - 1, kCellPx - 1);
    p.restore();

    p.setPen(QPen(QColor(255, 255, 255, 34), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(zoomRect, 4, 4);

    // Info block below zoom area
    const int infoTop = zoomRect.bottom() + 8;
    QFont infoFont(theme::monoFontFamily());
    infoFont.setPixelSize(11);
    p.setFont(infoFont);

    const QString dimText = sample.hasSelection
        ? QStringLiteral("%1 × %2").arg(sample.selectionPhysical.width()).arg(sample.selectionPhysical.height())
        : QStringLiteral("%1, %2").arg(sample.cursorPhysical.x()).arg(sample.cursorPhysical.y());
    p.setPen(theme::kTextPrimary);
    p.drawText(QRect(hx + kPad, infoTop, kZoomSize, 16), Qt::AlignLeft | Qt::AlignVCenter, dimText);

    // Color swatch + value
    const int row2Y = infoTop + 19;
    const QRect swatchRect(hx + kPad, row2Y + 2, 12, 12);
    p.setPen(QPen(QColor(255, 255, 255, 160), 1.0));
    p.setBrush(sample.pixelColor);
    p.drawRoundedRect(swatchRect, 3, 3);

    const QString colorStr = sample.showRgb
        ? color_utils::formatRgb(sample.pixelColor)
        : color_utils::formatHex(sample.pixelColor);
    p.setPen(theme::kAccent);
    p.drawText(QRect(swatchRect.right() + 6, row2Y, kZoomSize - 18, 16),
               Qt::AlignLeft | Qt::AlignVCenter, colorStr);

    // Mini key hints
    QFont hintFont(theme::uiFontFamily());
    hintFont.setPixelSize(10);
    p.setFont(hintFont);
    p.setPen(theme::kTextMuted);
    p.drawText(QRect(hx + kPad, row2Y + 20, kZoomSize, 16),
               Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("[C]复制色值  [Shift]切换"));
    if (sample.hoverStackCount > 1) {
        p.drawText(QRect(hx + kPad, row2Y + 36, kZoomSize, 16),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("滚轮/Tab 层级 (%1/%2)").arg(sample.hoverDepthIndex + 1).arg(sample.hoverStackCount));
    }

    p.restore();
}
