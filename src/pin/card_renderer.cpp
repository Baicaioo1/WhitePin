#include "pin/card_renderer.h"

#include "capture/color_utils.h"
#include "ui/theme.h"

#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <QTextOption>
#include <algorithm>

namespace card_renderer {

QImage renderTextCard(const QString& text) {
    QString clipped = text;
    if (clipped.size() > 6000) {
        clipped = clipped.left(6000) + QStringLiteral("\n…");
    }

    constexpr qreal kDpr = 2.0;
    constexpr int kPadX = 18;
    constexpr int kPadY = 14;
    constexpr int kMaxW = 620;
    constexpr int kMaxH = 740;

    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(14);
    const QFontMetrics fm(font);

    const QRect probe = fm.boundingRect(
        QRect(0, 0, kMaxW - kPadX * 2, kMaxH - kPadY * 2),
        Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
        clipped);

    const int logW = std::clamp(probe.width() + kPadX * 2 + 4, 140, kMaxW);
    const int logH = std::clamp(probe.height() + kPadY * 2 + 4, 48, kMaxH);

    QImage img(qRound(logW * kDpr), qRound(logH * kDpr), QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(28, 31, 40, 255));
    img.setDevicePixelRatio(kDpr);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    // Accent bar on left
    p.fillRect(QRectF(0, 0, 3.5, logH), theme::kAccent);

    p.setFont(font);
    p.setPen(theme::kTextPrimary);
    p.drawText(
        QRect(kPadX, kPadY, logW - kPadX * 2, logH - kPadY * 2),
        Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
        clipped);
    p.end();

    return img;
}

QImage renderColorCard(const QColor& color, const QString& originalText) {
    Q_UNUSED(originalText);
    constexpr qreal kDpr = 2.0;
    constexpr int logW = 240;
    constexpr int logH = 128;

    QImage img(qRound(logW * kDpr), qRound(logH * kDpr), QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(26, 29, 38, 255));
    img.setDevicePixelRatio(kDpr);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    p.fillRect(QRect(0, 0, logW, 68), color);
    p.fillRect(QRect(0, 68, logW, 1), QColor(255, 255, 255, 45));

    const int lum = qRound(0.299 * color.red() + 0.587 * color.green() + 0.114 * color.blue());
    QFont badgeFont(QStringLiteral("Consolas"));
    badgeFont.setPixelSize(11);
    badgeFont.setBold(true);
    p.setFont(badgeFont);
    p.setPen(lum > 150 ? QColor(24, 24, 30, 210) : QColor(250, 252, 255, 230));
    p.drawText(QRect(12, 8, logW - 24, 20), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("COLOR SWATCH"));

    QFont codeFont(QStringLiteral("Consolas"));
    codeFont.setPixelSize(13);
    codeFont.setBold(true);
    p.setFont(codeFont);
    p.setPen(theme::kTextPrimary);
    p.drawText(QRect(12, 76, logW - 24, 20), Qt::AlignLeft | Qt::AlignVCenter,
               color_utils::formatHex(color));

    codeFont.setBold(false);
    codeFont.setPixelSize(11);
    p.setFont(codeFont);
    p.setPen(theme::kTextMuted);
    p.drawText(QRect(12, 99, logW - 24, 18), Qt::AlignLeft | Qt::AlignVCenter,
               color_utils::formatRgb(color));
    p.end();

    return img;
}

QImage applyRoundedCorners(const QImage& src, int logicalRadiusPx) {
    if (src.isNull() || logicalRadiusPx <= 0) {
        return src;
    }
    const qreal dpr = (src.devicePixelRatio() > 0.0) ? src.devicePixelRatio() : 1.0;
    const qreal physR = std::min<qreal>(
        logicalRadiusPx * dpr,
        std::min(src.width(), src.height()) * 0.5);
    if (physR < 0.5) {
        return src;
    }

    QImage srcRaw = src;
    srcRaw.setDevicePixelRatio(1.0);

    QImage out(srcRaw.size(), QImage::Format_ARGB32_Premultiplied);
    if (out.isNull()) return src;
    out.fill(Qt::transparent);
    out.setDevicePixelRatio(1.0);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    path.addRoundedRect(QRectF(0, 0, srcRaw.width(), srcRaw.height()), physR, physR);
    p.setClipPath(path);
    p.drawImage(0, 0, srcRaw);
    p.end();

    out.setDevicePixelRatio(src.devicePixelRatio());
    return out;
}

QImage flattenOpaqueBackground(const QImage& src, const QColor& bg) {
    if (src.isNull() || !src.hasAlphaChannel()) {
        return src;
    }
    QImage srcRaw = src;
    srcRaw.setDevicePixelRatio(1.0);

    QImage out(srcRaw.size(), QImage::Format_RGB32);
    if (out.isNull()) return src;
    out.fill(bg);
    out.setDevicePixelRatio(1.0);

    QPainter p(&out);
    p.drawImage(0, 0, srcRaw);
    p.end();

    out.setDevicePixelRatio(src.devicePixelRatio());
    return out;
}

bool saveImageFile(const QImage& img, const QString& chosenPath, int jpegQuality) {
    if (img.isNull() || chosenPath.isEmpty()) return false;
    QImage toSave = img;
    toSave.setDevicePixelRatio(1.0);
    const QString ext = QFileInfo(chosenPath).suffix().toLower();
    if (ext == QLatin1String("jpg") || ext == QLatin1String("jpeg")) {
        toSave = flattenOpaqueBackground(toSave, Qt::white);
        return toSave.save(chosenPath, "JPG", std::clamp(jpegQuality, 50, 100));
    }
    if (ext == QLatin1String("bmp")) {
        toSave = flattenOpaqueBackground(toSave, Qt::white);
        return toSave.save(chosenPath, "BMP");
    }
    return toSave.save(chosenPath, "PNG");
}

}  // namespace card_renderer
