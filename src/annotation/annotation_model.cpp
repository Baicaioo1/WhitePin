#include "annotation/annotation_model.h"
#include "ui/theme.h"

#include <QFont>
#include <QFontMetricsF>
#include <QHash>
#include <QLinearGradient>
#include <QMutex>
#include <QMutexLocker>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPen>
#include <QPolygonF>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {

qreal distanceToSegment(const QPointF& p, const QPointF& a, const QPointF& b) {
    const QPointF ab = b - a;
    const qreal lenSq = ab.x() * ab.x() + ab.y() * ab.y();
    if (lenSq <= 1e-6) {
        const QPointF ap = p - a;
        return std::hypot(ap.x(), ap.y());
    }
    const qreal t = std::clamp(((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / lenSq, 0.0, 1.0);
    const QPointF proj = a + ab * t;
    return std::hypot(p.x() - proj.x(), p.y() - proj.y());
}

QPainterPath buildSmoothPath(const QVector<QPointF>& pts) {
    QPainterPath path;
    if (pts.isEmpty()) return path;
    path.moveTo(pts.first());
    if (pts.size() == 1) {
        path.lineTo(pts.first() + QPointF(0.5, 0.5));
        return path;
    }
    if (pts.size() == 2) {
        path.lineTo(pts[1]);
        return path;
    }
    for (int i = 1; i < pts.size() - 1; ++i) {
        const QPointF mid = (pts[i] + pts[i + 1]) * 0.5;
        path.quadTo(pts[i], mid);
    }
    path.lineTo(pts.last());
    return path;
}

QImage makeMosaicRoi(const QImage& baseImage, const QRect& roi, int blockSize) {
    if (roi.isEmpty() || baseImage.isNull()) return {};
    const QImage src = baseImage.copy(roi).convertToFormat(QImage::Format_ARGB32);
    QImage out(src.size(), QImage::Format_ARGB32);
    const int w = src.width();
    const int h = src.height();
    const int bs = std::clamp(blockSize, 4, 32);

    for (int by = 0; by < h; by += bs) {
        const int yEnd = std::min(h, by + bs);
        for (int bx = 0; bx < w; bx += bs) {
            const int xEnd = std::min(w, bx + bs);
            uint64_t sumR = 0, sumG = 0, sumB = 0, count = 0;
            for (int y = by; y < yEnd; ++y) {
                const QRgb* row = reinterpret_cast<const QRgb*>(src.constScanLine(y));
                for (int x = bx; x < xEnd; ++x) {
                    const QRgb px = row[x];
                    sumR += qRed(px);
                    sumG += qGreen(px);
                    sumB += qBlue(px);
                    ++count;
                }
            }
            const QRgb avg = (count > 0)
                ? qRgba(static_cast<int>(sumR / count),
                        static_cast<int>(sumG / count),
                        static_cast<int>(sumB / count),
                        255)
                : qRgba(0, 0, 0, 255);
            for (int y = by; y < yEnd; ++y) {
                QRgb* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
                for (int x = bx; x < xEnd; ++x) {
                    dst[x] = avg;
                }
            }
        }
    }
    return out;
}

void boxBlurPass(const QImage& src, QImage& dst, int radius, bool horizontal) {
    const int w = src.width();
    const int h = src.height();
    const int diam = radius * 2 + 1;

    if (horizontal) {
        for (int y = 0; y < h; ++y) {
            const QRgb* s = reinterpret_cast<const QRgb*>(src.constScanLine(y));
            QRgb* d = reinterpret_cast<QRgb*>(dst.scanLine(y));
            int sumR = 0, sumG = 0, sumB = 0;
            for (int k = -radius; k <= radius; ++k) {
                const QRgb px = s[std::clamp(k, 0, w - 1)];
                sumR += qRed(px);
                sumG += qGreen(px);
                sumB += qBlue(px);
            }
            for (int x = 0; x < w; ++x) {
                d[x] = qRgba(sumR / diam, sumG / diam, sumB / diam, 255);
                const QRgb outPx = s[std::clamp(x - radius, 0, w - 1)];
                const QRgb inPx = s[std::clamp(x + radius + 1, 0, w - 1)];
                sumR += qRed(inPx) - qRed(outPx);
                sumG += qGreen(inPx) - qGreen(outPx);
                sumB += qBlue(inPx) - qBlue(outPx);
            }
        }
    } else {
        std::vector<int> sumR(w, 0), sumG(w, 0), sumB(w, 0);
        for (int k = -radius; k <= radius; ++k) {
            const QRgb* s = reinterpret_cast<const QRgb*>(src.constScanLine(std::clamp(k, 0, h - 1)));
            for (int x = 0; x < w; ++x) {
                sumR[x] += qRed(s[x]);
                sumG[x] += qGreen(s[x]);
                sumB[x] += qBlue(s[x]);
            }
        }
        for (int y = 0; y < h; ++y) {
            QRgb* d = reinterpret_cast<QRgb*>(dst.scanLine(y));
            for (int x = 0; x < w; ++x) {
                d[x] = qRgba(sumR[x] / diam, sumG[x] / diam, sumB[x] / diam, 255);
            }
            const QRgb* outRow = reinterpret_cast<const QRgb*>(src.constScanLine(std::clamp(y - radius, 0, h - 1)));
            const QRgb* inRow = reinterpret_cast<const QRgb*>(src.constScanLine(std::clamp(y + radius + 1, 0, h - 1)));
            for (int x = 0; x < w; ++x) {
                sumR[x] += qRed(inRow[x]) - qRed(outRow[x]);
                sumG[x] += qGreen(inRow[x]) - qGreen(outRow[x]);
                sumB[x] += qBlue(inRow[x]) - qBlue(outRow[x]);
            }
        }
    }
}

QImage makeBlurRoi(const QImage& baseImage, const QRect& roi, int radius) {
    if (roi.isEmpty() || baseImage.isNull()) return {};
    const int r = std::clamp(radius, 4, 22);
    const int pad = r * 2;
    const QRect padded = roi.adjusted(-pad, -pad, pad, pad).intersected(baseImage.rect());
    if (padded.isEmpty()) return {};

    QImage bufA = baseImage.copy(padded).convertToFormat(QImage::Format_ARGB32);
    QImage bufB(bufA.size(), QImage::Format_ARGB32);
    boxBlurPass(bufA, bufB, r, true);
    boxBlurPass(bufB, bufA, r, false);
    boxBlurPass(bufA, bufB, r, true);
    boxBlurPass(bufB, bufA, r, false);

    const QRect crop(roi.x() - padded.x(), roi.y() - padded.y(), roi.width(), roi.height());
    return bufA.copy(crop);
}

void drawArrow(QPainter& p, const AnnotationItem& item) {
    const QPointF d = item.end - item.start;
    const qreal len = std::hypot(d.x(), d.y());
    if (len < 2.0) return;

    const qreal ux = d.x() / len;
    const qreal uy = d.y() / len;
    const qreal nx = -uy;
    const qreal ny = ux;

    const qreal sw = std::max<qreal>(2.0, item.style.strokeWidth);
    const qreal headLen = std::min(len * 0.55, 12.0 + sw * 3.0);
    const qreal headHalfW = headLen * 0.52;
    const qreal neckHalfW = sw * 0.85;
    const qreal tailHalfW = sw * 0.35;

    const QPointF headBase = item.end - QPointF(ux * headLen, uy * headLen);

    QPolygonF poly;
    poly << item.start + QPointF(nx * tailHalfW, ny * tailHalfW)
         << headBase + QPointF(nx * neckHalfW, ny * neckHalfW)
         << headBase + QPointF(nx * headHalfW, ny * headHalfW)
         << item.end
         << headBase - QPointF(nx * headHalfW, ny * headHalfW)
         << headBase - QPointF(nx * neckHalfW, ny * neckHalfW)
         << item.start - QPointF(nx * tailHalfW, ny * tailHalfW);

    p.setPen(Qt::NoPen);
    p.setBrush(item.style.color);
    p.drawPolygon(poly);
}

struct EffectCacheKey {
    qint64 imgKey = 0;
    QRect roi;
    int block = 0;
    bool isBlur = false;
    bool operator==(const EffectCacheKey& o) const {
        return imgKey == o.imgKey && roi == o.roi && block == o.block && isBlur == o.isBlur;
    }
};

inline size_t qHash(const EffectCacheKey& k, size_t seed = 0) noexcept {
    return qHashMulti(seed, k.imgKey, k.roi.x(), k.roi.y(), k.roi.width(), k.roi.height(), k.block, k.isBlur);
}

void drawPixelEffect(QPainter& p, const QImage& baseImage, const AnnotationItem& item, bool isBlur) {
    if (baseImage.isNull()) return;
    const QRect imgBounds = baseImage.rect();
    const QRectF rawBounds = boundingRectOf(item);
    const QRect roi = rawBounds.toAlignedRect().intersected(imgBounds);
    if (roi.isEmpty()) return;

    const int block = std::max(6, item.style.mosaicBlockSize);
    static QMutex cacheMu;
    static QHash<EffectCacheKey, QImage> effectCache;
    const EffectCacheKey key{baseImage.cacheKey(), roi, block, isBlur};
    QImage effectImg;
    {
        QMutexLocker lock(&cacheMu);
        auto it = effectCache.constFind(key);
        if (it != effectCache.constEnd()) {
            effectImg = it.value();
        }
    }
    if (effectImg.isNull()) {
        effectImg = isBlur ? makeBlurRoi(baseImage, roi, block) : makeMosaicRoi(baseImage, roi, item.style.mosaicBlockSize);
        if (!effectImg.isNull()) {
            QMutexLocker lock(&cacheMu);
            if (effectCache.size() > 64) {
                effectCache.clear();
            }
            effectCache.insert(key, effectImg);
        }
    }
    if (effectImg.isNull()) return;

    p.save();
    if (item.strokeMosaic && !item.points.isEmpty()) {
        QPainterPathStroker stroker;
        stroker.setWidth(std::max<qreal>(14.0, item.style.strokeWidth * 4.5));
        stroker.setCapStyle(Qt::RoundCap);
        stroker.setJoinStyle(Qt::RoundJoin);
        p.setClipPath(stroker.createStroke(buildSmoothPath(item.points)), Qt::IntersectClip);
    } else {
        p.setClipRect(item.rect.normalized(), Qt::IntersectClip);
    }
    p.drawImage(roi.topLeft(), effectImg);
    p.restore();
}

void drawSingleItem(QPainter& p, const QImage& baseImage, const AnnotationItem& item) {
    switch (item.type) {
        case ToolType::Mosaic:
            drawPixelEffect(p, baseImage, item, false);
            break;
        case ToolType::Blur:
            drawPixelEffect(p, baseImage, item, true);
            break;
        case ToolType::Rect: {
            const QRectF r = item.rect.normalized();
            QPen pen(item.style.color, item.style.strokeWidth, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
            p.setPen(pen);
            if (item.style.filled) {
                QColor fill = item.style.color;
                fill.setAlpha(60);
                p.setBrush(fill);
            } else {
                p.setBrush(Qt::NoBrush);
            }
            p.drawRect(r);
            break;
        }
        case ToolType::Ellipse: {
            const QRectF r = item.rect.normalized();
            QPen pen(item.style.color, item.style.strokeWidth);
            p.setPen(pen);
            if (item.style.filled) {
                QColor fill = item.style.color;
                fill.setAlpha(60);
                p.setBrush(fill);
            } else {
                p.setBrush(Qt::NoBrush);
            }
            p.drawEllipse(r);
            break;
        }
        case ToolType::Arrow:
            drawArrow(p, item);
            break;
        case ToolType::Brush: {
            QPen pen(item.style.color, item.style.strokeWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(buildSmoothPath(item.points));
            break;
        }
        case ToolType::Highlighter: {
            QColor col = item.style.color;
            col.setAlpha(105);
            QPen pen(col, item.style.strokeWidth * 4 + 8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(buildSmoothPath(item.points));
            break;
        }
        case ToolType::NumberBadge: {
            const QRectF body = numberBadgeRect(item);
            const qreal r = body.height() * 0.5;

            // Soft dual-layer ambient + drop shadow
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 32));
            const QRectF sh1 = body.translated(0.0, r * 0.15).adjusted(-r * 0.10, -r * 0.06, r * 0.10, r * 0.12);
            p.drawRoundedRect(sh1, sh1.height() * 0.5, sh1.height() * 0.5);
            p.setBrush(QColor(0, 0, 0, 56));
            const QRectF sh2 = body.translated(0.0, r * 0.06).adjusted(-r * 0.03, -r * 0.02, r * 0.03, r * 0.04);
            p.drawRoundedRect(sh2, sh2.height() * 0.5, sh2.height() * 0.5);

            // Crisp dark outer hairline + clean white ring
            p.setPen(QPen(QColor(0, 0, 0, 52), 1.0));
            p.setBrush(QColor(255, 255, 255, 248));
            p.drawRoundedRect(body, r, r);

            // Inner gradient badge core
            const qreal ringW = std::clamp(r * 0.16, 1.8, 3.6);
            const QRectF inner = body.adjusted(ringW, ringW, -ringW, -ringW);
            const qreal rIn = inner.height() * 0.5;
            const QColor baseCol = item.style.color;
            QLinearGradient grad(inner.topLeft(), inner.bottomLeft());
            grad.setColorAt(0.0, baseCol.lighter(116));
            grad.setColorAt(0.55, baseCol);
            grad.setColorAt(1.0, baseCol.darker(110));
            p.setPen(Qt::NoPen);
            p.setBrush(grad);
            p.drawRoundedRect(inner, rIn, rIn);

            // Subtle top specular highlight clipped to inner badge
            p.save();
            QPainterPath innerClip;
            innerClip.addRoundedRect(inner, rIn, rIn);
            p.setClipPath(innerClip);
            const QRectF sheen(
                inner.left() + inner.width() * 0.14,
                inner.top() + 0.5,
                inner.width() * 0.72,
                inner.height() * 0.42);
            QLinearGradient sheenGrad(sheen.topLeft(), sheen.bottomLeft());
            sheenGrad.setColorAt(0.0, QColor(255, 255, 255, 68));
            sheenGrad.setColorAt(1.0, QColor(255, 255, 255, 0));
            p.setBrush(sheenGrad);
            p.drawRoundedRect(sheen, sheen.height() * 0.5, sheen.height() * 0.5);
            p.restore();

            // Optically centered auto-contrast number
            const QString numStr = QString::number(item.badgeNumber);
            const qreal scaleK = (numStr.size() >= 3) ? 0.88 : ((numStr.size() == 2) ? 1.02 : 1.16);
            QFont f(theme::uiFontFamily());
            f.setPixelSize(std::max(11, qRound(r * scaleK)));
            f.setWeight(QFont::Bold);
            p.setFont(f);

            const int lum = qRound(0.299 * baseCol.red() + 0.587 * baseCol.green() + 0.114 * baseCol.blue());
            const QColor fg = (lum > 188) ? QColor(22, 24, 32) : Qt::white;
            const QRectF tb = QFontMetricsF(f).tightBoundingRect(numStr);
            if (!tb.isEmpty()) {
                const QPointF baseline = body.center() - tb.center();
                if (lum <= 188) {
                    p.setPen(QColor(0, 0, 0, 75));
                    p.drawText(baseline + QPointF(0.0, 0.8), numStr);
                }
                p.setPen(fg);
                p.drawText(baseline, numStr);
            } else {
                p.setPen(fg);
                p.drawText(body, Qt::AlignCenter, numStr);
            }
            break;
        }
        case ToolType::Text: {
            if (item.text.isEmpty()) break;
            QFont f(theme::uiFontFamily());
            f.setPixelSize(std::max(12, item.style.fontSize));
            f.setWeight(QFont::DemiBold);
            p.setFont(f);

            const QRectF box = item.rect.isEmpty()
                ? QRectF(item.start.x(), item.start.y(), 2000.0, 2000.0)
                : item.rect;
            const int flags = Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap;

            p.setPen(QColor(0, 0, 0, 145));
            p.drawText(box.translated(1.2, 1.2), flags, item.text);
            p.setPen(item.style.color);
            p.drawText(box, flags, item.text);
            break;
        }
        case ToolType::Select:
            break;
    }
}

bool hitTestPolyline(const QVector<QPointF>& pts, const QPointF& p, qreal tol) {
    if (pts.isEmpty()) return false;
    if (pts.size() == 1) {
        return std::hypot(p.x() - pts[0].x(), p.y() - pts[0].y()) <= tol;
    }
    for (int i = 0; i < pts.size() - 1; ++i) {
        if (distanceToSegment(p, pts[i], pts[i + 1]) <= tol) {
            return true;
        }
    }
    return false;
}

}  // namespace

void AnnotationModel::push(const AnnotationItem& item) {
    m_undoStack.push_back(m_items);
    m_redoStack.clear();
    m_items.push_back(item);
}

void AnnotationModel::recordUndoState() {
    m_undoStack.push_back(m_items);
    m_redoStack.clear();
}

bool AnnotationModel::undo() {
    if (m_undoStack.isEmpty()) return false;
    m_redoStack.push_back(m_items);
    m_items = m_undoStack.takeLast();
    return true;
}

bool AnnotationModel::redo() {
    if (m_redoStack.isEmpty()) return false;
    m_undoStack.push_back(m_items);
    m_items = m_redoStack.takeLast();
    return true;
}

void AnnotationModel::clear() {
    m_items.clear();
    m_undoStack.clear();
    m_redoStack.clear();
}

AnnotationItem* AnnotationModel::itemAt(int index) {
    if (index < 0 || index >= m_items.size()) return nullptr;
    return &m_items[index];
}

int AnnotationModel::nextBadgeNumber() const {
    int maxNum = 0;
    for (const auto& item : m_items) {
        if (item.type == ToolType::NumberBadge) {
            maxNum = std::max(maxNum, item.badgeNumber);
        }
    }
    return maxNum + 1;
}

int AnnotationModel::hitTest(const QPointF& imgPt, qreal tolerance) const {
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const AnnotationItem& item = m_items[i];
        const qreal tol = std::max(tolerance, item.style.strokeWidth * 1.5 + 4.0);
        switch (item.type) {
            case ToolType::Rect: {
                const QRectF r = item.rect.normalized();
                if (item.style.filled) {
                    if (r.adjusted(-tol, -tol, tol, tol).contains(imgPt)) return i;
                } else {
                    const QRectF outer = r.adjusted(-tol, -tol, tol, tol);
                    const QRectF inner = r.adjusted(tol, tol, -tol, -tol);
                    if (outer.contains(imgPt) && (!inner.isValid() || !inner.contains(imgPt))) {
                        return i;
                    }
                }
                break;
            }
            case ToolType::Ellipse: {
                const QRectF r = item.rect.normalized();
                if (r.width() < 1.0 || r.height() < 1.0) break;
                const QPointF c = r.center();
                const qreal rx = r.width() * 0.5;
                const qreal ry = r.height() * 0.5;
                const qreal norm = std::hypot((imgPt.x() - c.x()) / rx, (imgPt.y() - c.y()) / ry);
                if (item.style.filled) {
                    if (norm <= 1.0 + tol / std::min(rx, ry)) return i;
                } else {
                    const qreal radTol = tol / std::max<qreal>(4.0, std::min(rx, ry));
                    if (std::abs(norm - 1.0) <= radTol) return i;
                }
                break;
            }
            case ToolType::Arrow:
                if (distanceToSegment(imgPt, item.start, item.end) <= tol + 4.0) return i;
                break;
            case ToolType::Brush:
                if (hitTestPolyline(item.points, imgPt, tol)) return i;
                break;
            case ToolType::Highlighter:
                if (hitTestPolyline(item.points, imgPt, tol + item.style.strokeWidth * 2.0 + 4.0)) return i;
                break;
            case ToolType::Mosaic:
            case ToolType::Blur:
                if (item.strokeMosaic && !item.points.isEmpty()) {
                    if (hitTestPolyline(item.points, imgPt, std::max<qreal>(10.0, item.style.strokeWidth * 2.5))) {
                        return i;
                    }
                } else {
                    if (item.rect.normalized().contains(imgPt)) return i;
                }
                break;
            case ToolType::NumberBadge: {
                if (numberBadgeRect(item).adjusted(-4, -4, 4, 4).contains(imgPt)) return i;
                break;
            }
            case ToolType::Text:
                if (boundingRectOf(item).adjusted(-4, -4, 4, 4).contains(imgPt)) return i;
                break;
            case ToolType::Select:
                break;
        }
    }
    return -1;
}

void AnnotationModel::moveItem(int index, const QPointF& delta) {
    if (index < 0 || index >= m_items.size()) return;
    AnnotationItem& item = m_items[index];
    item.rect.translate(delta);
    item.start += delta;
    item.end += delta;
    for (QPointF& pt : item.points) {
        pt += delta;
    }
}

void AnnotationModel::removeItem(int index) {
    if (index < 0 || index >= m_items.size()) return;
    m_undoStack.push_back(m_items);
    m_redoStack.clear();
    m_items.removeAt(index);
}

void AnnotationModel::renderItem(QPainter& painter, const QImage& baseImage, const AnnotationItem& item) {
    drawSingleItem(painter, baseImage, item);
}

void AnnotationModel::render(QPainter& painter, const QImage& baseImage, int selectedIndex) const {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    for (int i = 0; i < m_items.size(); ++i) {
        drawSingleItem(painter, baseImage, m_items[i]);
        if (i == selectedIndex) {
            const QRectF br = boundingRectOf(m_items[i]).adjusted(-4, -4, 4, 4);
            if (!br.isEmpty()) {
                QPen selPen(QColor(76, 194, 255), 1.5, Qt::DashLine);
                painter.setPen(selPen);
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(br);
            }
        }
    }

    painter.restore();
}

QImage AnnotationModel::bake(const QImage& baseImage) const {
    if (baseImage.isNull() || m_items.isEmpty()) return baseImage;
    QImage rawBase = baseImage;
    rawBase.setDevicePixelRatio(1.0);
    QImage out = rawBase.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    out.setDevicePixelRatio(1.0);
    // Items are stored in raw physical image pixels; paint at DPR=1.0 then restore DPR.
    QPainter p(&out);
    render(p, rawBase, -1);
    p.end();
    out.setDevicePixelRatio(baseImage.devicePixelRatio());
    return out;
}
