#include "capture/color_utils.h"

#include <QRegularExpression>

namespace color_utils {

QString formatHex(const QColor& c) {
    if (!c.isValid()) return {};
    return QStringLiteral("#%1%2%3")
        .arg(c.red(), 2, 16, QLatin1Char('0'))
        .arg(c.green(), 2, 16, QLatin1Char('0'))
        .arg(c.blue(), 2, 16, QLatin1Char('0'))
        .toUpper();
}

QString formatRgb(const QColor& c) {
    if (!c.isValid()) return {};
    return QStringLiteral("rgb(%1, %2, %3)")
        .arg(c.red())
        .arg(c.green())
        .arg(c.blue());
}

bool tryParseColorText(const QString& text, QColor* outColor) {
    const QString s = text.trimmed();
    if (s.isEmpty() || s.size() > 64) return false;

    static const QRegularExpression hexRe(
        QStringLiteral("^#(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$"));
    if (hexRe.match(s).hasMatch()) {
        const QColor c(s);
        if (c.isValid()) {
            if (outColor) *outColor = c;
            return true;
        }
        return false;
    }

    static const QRegularExpression rgbRe(
        QStringLiteral(R"(^(?:rgba?\s*\(\s*)?(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3})(?:\s*,\s*([0-9]*\.?[0-9]+))?\s*\)?$)"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = rgbRe.match(s);
    if (!m.hasMatch()) return false;

    bool okR = false, okG = false, okB = false;
    const int r = m.captured(1).toInt(&okR);
    const int g = m.captured(2).toInt(&okG);
    const int b = m.captured(3).toInt(&okB);
    if (!okR || !okG || !okB || r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) {
        return false;
    }

    int a = 255;
    if (!m.captured(4).isEmpty()) {
        bool okA = false;
        const double rawA = m.captured(4).toDouble(&okA);
        if (!okA || rawA < 0.0) return false;
        if (rawA <= 1.0 && m.captured(4).contains(QLatin1Char('.'))) {
            a = qBound(0, qRound(rawA * 255.0), 255);
        } else if (rawA <= 255.0) {
            a = qBound(0, qRound(rawA), 255);
        } else {
            return false;
        }
    }

    if (outColor) {
        *outColor = QColor(r, g, b, a);
    }
    return true;
}

}  // namespace color_utils
