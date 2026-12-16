#pragma once

#include <QColor>
#include <QImage>
#include <QString>

namespace card_renderer {

QImage renderTextCard(const QString& text);
QImage renderColorCard(const QColor& color, const QString& originalText = QString());
QImage applyRoundedCorners(const QImage& src, int logicalRadiusPx);
QImage flattenOpaqueBackground(const QImage& src, const QColor& bg = Qt::white);
bool saveImageFile(const QImage& img, const QString& chosenPath, int jpegQuality = 92);

}  // namespace card_renderer
