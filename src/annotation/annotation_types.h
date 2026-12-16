#pragma once

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>
#include <algorithm>

enum class ToolType {
    Select,
    Rect,
    Ellipse,
    Arrow,
    Brush,
    Highlighter,
    Mosaic,
    Blur,
    NumberBadge,
    Text
};

struct AnnotationStyle {
    QColor color = QColor(255, 59, 48);
    int strokeWidth = 3;
    int fontSize = 18;
    bool filled = false;
    int mosaicBlockSize = 10;
};

struct AnnotationItem {
    ToolType type = ToolType::Rect;
    AnnotationStyle style;
    QRectF rect;
    QPointF start;
    QPointF end;
    QVector<QPointF> points;
    QString text;
    int badgeNumber = 1;
    bool strokeMosaic = false;
};

inline qreal numberBadgeRadius(int strokeWidth) {
    return std::clamp<qreal>(strokeWidth * 2.2 + 9.0, 12.0, 36.0);
}

inline QRectF numberBadgeRect(const AnnotationItem& item) {
    const qreal r = numberBadgeRadius(item.style.strokeWidth);
    const qreal halfW = (item.badgeNumber >= 100) ? (r * 1.44)
                      : ((item.badgeNumber >= 10) ? (r * 1.24) : r);
    return QRectF(item.start.x() - halfW, item.start.y() - r, halfW * 2.0, r * 2.0);
}

inline QRectF boundingRectOf(const AnnotationItem& item) {
    switch (item.type) {
        case ToolType::Rect:
        case ToolType::Ellipse:
            return item.rect.normalized();
        case ToolType::Mosaic:
        case ToolType::Blur: {
            if (!item.strokeMosaic || item.points.isEmpty()) {
                return item.rect.normalized();
            }
            [[fallthrough]];
        }
        case ToolType::Brush:
        case ToolType::Highlighter: {
            if (item.points.isEmpty()) return {};
            qreal minX = item.points[0].x(), maxX = minX;
            qreal minY = item.points[0].y(), maxY = minY;
            for (const QPointF& pt : item.points) {
                minX = std::min(minX, pt.x());
                maxX = std::max(maxX, pt.x());
                minY = std::min(minY, pt.y());
                maxY = std::max(maxY, pt.y());
            }
            const qreal pad = std::max<qreal>(8.0, item.style.strokeWidth * 3.0);
            return QRectF(minX - pad, minY - pad, (maxX - minX) + 2.0 * pad, (maxY - minY) + 2.0 * pad);
        }
        case ToolType::Arrow: {
            const qreal minX = std::min(item.start.x(), item.end.x()) - 12.0;
            const qreal minY = std::min(item.start.y(), item.end.y()) - 12.0;
            const qreal maxX = std::max(item.start.x(), item.end.x()) + 12.0;
            const qreal maxY = std::max(item.start.y(), item.end.y()) + 12.0;
            return QRectF(minX, minY, maxX - minX, maxY - minY);
        }
        case ToolType::NumberBadge: {
            return numberBadgeRect(item);
        }
        case ToolType::Text: {
            if (!item.rect.isEmpty()) return item.rect;
            return QRectF(item.start.x(), item.start.y(), 120.0, 32.0);
        }
        case ToolType::Select:
            return {};
    }
    return {};
}
