#pragma once

#include <QColor>
#include <QString>

namespace color_utils {

QString formatHex(const QColor& c);
QString formatRgb(const QColor& c);
bool tryParseColorText(const QString& text, QColor* outColor);

}  // namespace color_utils
