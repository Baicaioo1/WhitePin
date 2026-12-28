#include "translate/overlay_translator.h"

#include "translate/translator.h"
#include "ui/glass_controls.h"
#include "ui/theme.h"

#include <QColor>
#include <QComboBox>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMoveEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalBlocker>
#include <QTextLayout>
#include <QTextOption>
#include <algorithm>
#include <cmath>
#include <vector>

namespace overlay_translator {
namespace {

int colorManhattanDiff(const QColor& a, const QColor& b) {
    return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
}

int colorLuminance(const QColor& c) {
    return qRound(0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue());
}

QColor sampleHorizontalEdgeColor(const QImage& img, const QRect& roi, bool topEdge) {
    const int w = img.width();
    const int h = img.height();
    if (w <= 0 || h <= 0) return QColor(24, 26, 33);
    const QRect clamped = roi.intersected(QRect(0, 0, w, h));
    if (clamped.isEmpty()) return QColor(24, 26, 33);
    const int y = topEdge ? std::max(0, clamped.top() - 2) : std::min(h - 1, clamped.bottom() + 2);
    const int x0 = std::max(0, clamped.left() - 2);
    const int x1 = std::min(w - 1, clamped.right() + 2);
    const int stepX = std::max(1, (x1 - x0) / 14);
    std::vector<int> rs, gs, bs;
    rs.reserve(24);
    gs.reserve(24);
    bs.reserve(24);
    for (int x = x0; x <= x1; x += stepX) {
        const QRgb px = img.pixel(x, y);
        if (qAlpha(px) < 128) continue;
        rs.push_back(qRed(px));
        gs.push_back(qGreen(px));
        bs.push_back(qBlue(px));
    }
    if (rs.empty()) return QColor(24, 26, 33);
    const size_t mid = rs.size() / 2;
    std::nth_element(rs.begin(), rs.begin() + mid, rs.end());
    std::nth_element(gs.begin(), gs.begin() + mid, gs.end());
    std::nth_element(bs.begin(), bs.begin() + mid, bs.end());
    return QColor(rs[mid], gs[mid], bs[mid]);
}

QColor sampleForegroundInkColor(const QImage& img, const QRect& roi, const QColor& bgRgb) {
    const QRect r = roi.intersected(img.rect());
    const int bgLum = colorLuminance(bgRgb);
    const QColor fallback = (bgLum >= 122 && bgLum <= 148)
        ? ((bgLum > 134) ? QColor(16, 18, 24) : QColor(248, 250, 255))
        : ((bgLum > 142) ? QColor(20, 22, 29) : QColor(246, 248, 252));
    if (r.isEmpty()) return fallback;

    const int stepX = std::max(1, r.width() / 80);
    const int stepY = std::max(1, r.height() / 32);
    std::vector<int> rs, gs, bs;
    rs.reserve(128);
    gs.reserve(128);
    bs.reserve(128);
    for (int y = r.top(); y <= r.bottom(); y += stepY) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = r.left(); x <= r.right(); x += stepX) {
            const QRgb px = row[x];
            if (qAlpha(px) < 128) continue;
            const int diff = std::abs(qRed(px) - bgRgb.red()) +
                             std::abs(qGreen(px) - bgRgb.green()) +
                             std::abs(qBlue(px) - bgRgb.blue());
            if (diff >= 65) {
                rs.push_back(qRed(px));
                gs.push_back(qGreen(px));
                bs.push_back(qBlue(px));
            }
        }
    }
    if (rs.size() < 6) {
        return fallback;
    }
    const size_t mid = rs.size() / 2;
    std::nth_element(rs.begin(), rs.begin() + mid, rs.end());
    std::nth_element(gs.begin(), gs.begin() + mid, gs.end());
    std::nth_element(bs.begin(), bs.begin() + mid, bs.end());
    const QColor sampled(rs[mid], gs[mid], bs[mid]);
    if (std::abs(colorLuminance(sampled) - bgLum) < 85) {
        return fallback;
    }
    return sampled;
}

bool sameOcrRect(const QRectF& a, const QRectF& b) {
    return std::abs(a.left() - b.left()) <= 2.0 &&
           std::abs(a.top() - b.top()) <= 2.0 &&
           std::abs(a.right() - b.right()) <= 2.0 &&
           std::abs(a.bottom() - b.bottom()) <= 2.0;
}

bool isCjkGlyph(QChar ch) {
    const ushort u = ch.unicode();
    return (u >= 0x4E00 && u <= 0x9FFF) ||
           (u >= 0x3400 && u <= 0x4DBF) ||
           (u >= 0xF900 && u <= 0xFAFF) ||
           (u >= 0x3040 && u <= 0x30FF);
}

bool endsWithSentencePunct(const QString& s) {
    if (s.isEmpty()) return false;
    const QChar last = s.trimmed().back();
    return last == QLatin1Char('.') || last == QLatin1Char('?') || last == QLatin1Char('!') ||
           last == QStringLiteral("。").at(0) || last == QStringLiteral("？").at(0) ||
           last == QStringLiteral("！").at(0) || last == QLatin1Char(':');
}

QString joinMergedLineText(const QString& prev, const QString& next) {
    const QString a = prev.trimmed();
    const QString b = next.trimmed();
    if (a.isEmpty()) return b;
    if (b.isEmpty()) return a;
    if (a.endsWith(QLatin1Char('-')) && a.size() >= 2 && a.at(a.size() - 2).isLetter() && b.front().isLetter()) {
        return a.left(a.size() - 1) + b;
    }
    if (isCjkGlyph(a.back()) && isCjkGlyph(b.front())) {
        return a + b;
    }
    return a + QLatin1Char(' ') + b;
}

bool isIgnoredTechToken(const QString& word) {
    static const QSet<QString> kIgnore = {
        QStringLiteral("px"), QStringLiteral("pt"), QStringLiteral("ms"), QStringLiteral("fps"),
        QStringLiteral("kb"), QStringLiteral("mb"), QStringLiteral("gb"), QStringLiteral("tb"),
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("bmp"),
        QStringLiteral("gif"), QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("svg"),
        QStringLiteral("webp"), QStringLiteral("rgb"), QStringLiteral("rgba"), QStringLiteral("hsl"),
        QStringLiteral("hex"), QStringLiteral("utf"), QStringLiteral("json"), QStringLiteral("xml"),
        QStringLiteral("html"), QStringLiteral("css"), QStringLiteral("http"), QStringLiteral("https"),
        QStringLiteral("api"), QStringLiteral("url"), QStringLiteral("cli"), QStringLiteral("sdk"),
        QStringLiteral("ide"), QStringLiteral("gui"), QStringLiteral("ocr"), QStringLiteral("ai"),
        QStringLiteral("ui"), QStringLiteral("ux"), QStringLiteral("id"), QStringLiteral("ip"),
        QStringLiteral("dns"), QStringLiteral("tcp"), QStringLiteral("udp"), QStringLiteral("tls"),
        QStringLiteral("ssl"), QStringLiteral("ssh"), QStringLiteral("cpu"), QStringLiteral("gpu"),
        QStringLiteral("ram"), QStringLiteral("dpi"), QStringLiteral("dpr"), QStringLiteral("macos"),
        QStringLiteral("ios"), QStringLiteral("windows"), QStringLiteral("linux"), QStringLiteral("github"),
        QStringLiteral("pdf"), QStringLiteral("zip"), QStringLiteral("wifi")
    };
    return kIgnore.contains(word.toLower());
}

void paintSeamlessBackdrop(QPainter& p, const QImage& rawBase, const QRectF& rect, const QColor& fallbackBg) {
    const QRect roi = rect.toAlignedRect();
    const QColor topBg = sampleHorizontalEdgeColor(rawBase, roi, true);
    const QColor botBg = sampleHorizontalEdgeColor(rawBase, roi, false);
    const int diff = colorManhattanDiff(topBg, botBg);
    p.save();
    p.setPen(Qt::NoPen);
    if (diff <= 12) {
        QColor solid = fallbackBg;
        solid.setAlpha(255);
        p.setBrush(solid);
    } else if (diff <= 48) {
        QLinearGradient grad(rect.topLeft(), rect.bottomLeft());
        grad.setColorAt(0.0, topBg);
        grad.setColorAt(1.0, botBg);
        p.setBrush(grad);
    } else {
        QColor solid = fallbackBg;
        solid.setAlpha(255);
        p.setBrush(solid);
    }
    p.drawRect(rect);
    p.restore();
}

int layoutParagraphHeight(
    const QString& text,
    const QFont& font,
    qreal availW,
    Qt::Alignment align,
    qreal desiredPitch,
    int* lineCountOut = nullptr) {
    QTextOption opt;
    opt.setAlignment(align);
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QTextLayout layout(text, font);
    layout.setTextOption(opt);
    const QFontMetricsF fm(font);
    const qreal pitch = std::clamp(desiredPitch, fm.height() * 1.12, fm.height() * 1.55);
    qreal y = 0.0;
    int lines = 0;
    layout.beginLayout();
    while (true) {
        QTextLine tl = layout.createLine();
        if (!tl.isValid()) break;
        tl.setLineWidth(std::max<qreal>(12.0, availW));
        tl.setPosition(QPointF(0.0, y));
        y += pitch;
        ++lines;
    }
    layout.endLayout();
    if (lineCountOut) *lineCountOut = lines;
    return lines > 0 ? qCeil(y - (pitch - fm.height())) : qCeil(fm.height());
}

void drawParagraphLayout(
    QPainter& p,
    const QString& text,
    const QFont& font,
    const QRectF& textBox,
    Qt::Alignment align,
    qreal desiredPitch,
    const QColor& fgCol) {
    QTextOption opt;
    opt.setAlignment(align);
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QTextLayout layout(text, font);
    layout.setTextOption(opt);
    const QFontMetricsF fm(font);
    const qreal pitch = std::clamp(desiredPitch, fm.height() * 1.12, fm.height() * 1.55);
    qreal y = 0.0;
    int lines = 0;
    layout.beginLayout();
    while (true) {
        QTextLine tl = layout.createLine();
        if (!tl.isValid()) break;
        tl.setLineWidth(std::max<qreal>(12.0, textBox.width()));
        tl.setPosition(QPointF(0.0, y));
        y += pitch;
        ++lines;
    }
    layout.endLayout();
    const qreal totalH = lines > 0 ? (y - (pitch - fm.height())) : fm.height();
    const qreal offsetY = (totalH <= textBox.height())
        ? textBox.top() + (textBox.height() - totalH) * 0.5
        : textBox.top();
    p.save();
    p.setClipRect(textBox.adjusted(-1.0, -1.0, 1.0, 1.0));
    p.setPen(fgCol);
    layout.draw(&p, QPointF(textBox.left(), offsetY));
    p.restore();
}

QColor samplePerimeterBackground(const QImage& img, const QRect& roi) {
    const int w = img.width();
    const int h = img.height();
    if (w <= 0 || h <= 0) return QColor(24, 26, 33);

    const QRect clamped = roi.intersected(QRect(0, 0, w, h));
    if (clamped.isEmpty()) return QColor(24, 26, 33);

    std::vector<int> rs;
    std::vector<int> gs;
    std::vector<int> bs;
    rs.reserve(64);
    gs.reserve(64);
    bs.reserve(64);

    auto samplePt = [&](int x, int y) {
        if (x < 0 || x >= w || y < 0 || y >= h) return;
        const QRgb px = img.pixel(x, y);
        if (qAlpha(px) < 128) return;
        rs.push_back(qRed(px));
        gs.push_back(qGreen(px));
        bs.push_back(qBlue(px));
    };

    const int x0 = std::max(0, clamped.left() - 2);
    const int x1 = std::min(w - 1, clamped.right() + 2);
    const int y0 = std::max(0, clamped.top() - 2);
    const int y1 = std::min(h - 1, clamped.bottom() + 2);
    const int stepX = std::max(1, (x1 - x0) / 14);
    const int stepY = std::max(1, (y1 - y0) / 6);

    for (int x = x0; x <= x1; x += stepX) {
        samplePt(x, y0);
        samplePt(x, y1);
    }
    for (int y = y0; y <= y1; y += stepY) {
        samplePt(x0, y);
        samplePt(x1, y);
    }

    if (rs.empty()) {
        return QColor(24, 26, 33);
    }

    const size_t mid = rs.size() / 2;
    std::nth_element(rs.begin(), rs.begin() + mid, rs.end());
    std::nth_element(gs.begin(), gs.begin() + mid, gs.end());
    std::nth_element(bs.begin(), bs.begin() + mid, bs.end());
    return QColor(rs[mid], gs[mid], bs[mid]);
}

QString normalizeCompareText(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        if (ch.isLetterOrNumber()) {
            out.append(ch.toLower());
        }
    }
    return out;
}

int measureForegroundInkHeight(const QImage& img, const QRect& roi, const QColor& bgRgb) {
    const QRect r = roi.intersected(img.rect());
    if (r.isEmpty()) return 0;
    const int bgR = bgRgb.red();
    const int bgG = bgRgb.green();
    const int bgB = bgRgb.blue();
    const int stepX = std::max(1, r.width() / 96);
    int minY = r.bottom() + 1;
    int maxY = r.top() - 1;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = r.left(); x <= r.right(); x += stepX) {
            const QRgb px = row[x];
            const int diff = std::abs(qRed(px) - bgR) + std::abs(qGreen(px) - bgG) + std::abs(qBlue(px) - bgB);
            if (diff >= 75) {
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
                break;
            }
        }
    }
    return (maxY >= minY) ? (maxY - minY + 1) : 0;
}

int fitOverlayFont(
    const QString& text,
    int availW,
    int availH,
    int maxPx,
    int minPx,
    bool* needWrapOut,
    int* requiredHeightOut = nullptr) {
    QFont f(theme::uiFontFamily());
    const int safeW = std::max(12, availW);
    for (int px = maxPx; px >= minPx; --px) {
        f.setPixelSize(px);
        const QFontMetrics fm(f);
        if (fm.horizontalAdvance(text) <= safeW && fm.height() <= availH + 2) {
            if (needWrapOut) *needWrapOut = false;
            if (requiredHeightOut) *requiredHeightOut = fm.height();
            return px;
        }
    }
    int minWrappedH = availH;
    for (int px = maxPx; px >= minPx; --px) {
        f.setPixelSize(px);
        const QFontMetrics fm(f);
        const QRect br = fm.boundingRect(
            QRect(0, 0, safeW, 4000),
            Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap | Qt::TextWrapAnywhere,
            text);
        if (px == minPx) minWrappedH = br.height();
        if (br.height() <= availH) {
            if (needWrapOut) *needWrapOut = true;
            if (requiredHeightOut) *requiredHeightOut = br.height();
            return px;
        }
    }
    if (needWrapOut) *needWrapOut = true;
    if (requiredHeightOut) *requiredHeightOut = minWrappedH;
    return minPx;
}

}  // namespace

QString normalizeTranslateDisplayMode(const QString& mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QLatin1String("compare")) return QStringLiteral("compare");
    if (m == QLatin1String("popup")) return QStringLiteral("popup");
    return QStringLiteral("overlay");
}

bool canPlaceComparePanelOneToOne(
    const QRectF& selectionRect,
    const QRectF& canvasBounds,
    qreal gap,
    qreal margin) {
    if (selectionRect.isEmpty() || canvasBounds.isEmpty()) {
        return false;
    }
    const QRectF safe = canvasBounds.adjusted(margin, margin, -margin, -margin);
    if (safe.isEmpty()) {
        return false;
    }
    const qreal w = selectionRect.width();
    const qreal h = selectionRect.height();
    const bool fitAbove = (w <= safe.width() + 0.5) && (selectionRect.top() - gap - h >= safe.top() - 0.5);
    const bool fitBelow = (w <= safe.width() + 0.5) && (selectionRect.bottom() + gap + h <= safe.bottom() + 0.5);
    const bool fitRight = (h <= safe.height() + 0.5) && (selectionRect.right() + gap + w <= safe.right() + 0.5);
    const bool fitLeft = (h <= safe.height() + 0.5) && (selectionRect.left() - gap - w >= safe.left() - 0.5);
    return fitAbove || fitBelow || fitRight || fitLeft;
}

QRectF computeComparePanelRect(
    const QRectF& selectionRect,
    const QRectF& canvasBounds,
    qreal gap,
    qreal margin) {
    if (selectionRect.isEmpty() || canvasBounds.isEmpty()) {
        return {};
    }
    const QRectF safe = canvasBounds.adjusted(margin, margin, -margin, -margin);
    if (safe.isEmpty()) {
        return selectionRect;
    }

    const qreal w = selectionRect.width();
    const qreal h = selectionRect.height();
    const qreal clampedX = std::clamp(selectionRect.left(), safe.left(), std::max(safe.left(), safe.right() - w));
    const qreal clampedY = std::clamp(selectionRect.top(), safe.top(), std::max(safe.top(), safe.bottom() - h));

    // 1. Preferred: directly above selection with identical dimensions & layout
    const qreal aboveY = selectionRect.top() - gap - h;
    if (w <= safe.width() + 0.5 && aboveY >= safe.top() - 0.5) {
        return QRectF(clampedX, aboveY, w, h);
    }
    // 2. Fallback: directly below selection
    const qreal belowY = selectionRect.bottom() + gap;
    if (w <= safe.width() + 0.5 && belowY + h <= safe.bottom() + 0.5) {
        return QRectF(clampedX, belowY, w, h);
    }
    // 3. Fallback: right side
    const qreal rightX = selectionRect.right() + gap;
    if (h <= safe.height() + 0.5 && rightX + w <= safe.right() + 0.5) {
        return QRectF(rightX, clampedY, w, h);
    }
    // 4. Fallback: left side
    const qreal leftX = selectionRect.left() - gap - w;
    if (h <= safe.height() + 0.5 && leftX >= safe.left() - 0.5) {
        return QRectF(leftX, clampedY, w, h);
    }

    // 5. Scaled fallback preserving exact aspect ratio in the best available region around selection
    auto fitInSlot = [&](const QRectF& slot, bool anchorBottom, bool anchorRight) -> QRectF {
        if (slot.width() < 40.0 || slot.height() < 32.0) return {};
        const qreal scale = std::min({1.0, slot.width() / w, slot.height() / h});
        const qreal fw = std::max<qreal>(1.0, w * scale);
        const qreal fh = std::max<qreal>(1.0, h * scale);
        const qreal fx = anchorRight
            ? (slot.right() - fw)
            : std::clamp(selectionRect.left(), slot.left(), std::max(slot.left(), slot.right() - fw));
        const qreal fy = anchorBottom
            ? (slot.bottom() - fh)
            : std::clamp(selectionRect.top(), slot.top(), std::max(slot.top(), slot.bottom() - fh));
        return QRectF(fx, fy, fw, fh);
    };

    const QRectF topSlot(safe.left(), safe.top(), safe.width(), std::max<qreal>(0.0, selectionRect.top() - gap - safe.top()));
    const QRectF botSlot(safe.left(), std::min(safe.bottom(), selectionRect.bottom() + gap), safe.width(), std::max<qreal>(0.0, safe.bottom() - (selectionRect.bottom() + gap)));
    const QRectF rSlot(std::min(safe.right(), selectionRect.right() + gap), safe.top(), std::max<qreal>(0.0, safe.right() - (selectionRect.right() + gap)), safe.height());
    const QRectF lSlot(safe.left(), safe.top(), std::max<qreal>(0.0, selectionRect.left() - gap - safe.left()), safe.height());

    const QRectF topFit = fitInSlot(topSlot, true, false);
    const QRectF botFit = fitInSlot(botSlot, false, false);
    const QRectF rFit = fitInSlot(rSlot, false, false);
    const QRectF lFit = fitInSlot(lSlot, false, true);

    auto area = [](const QRectF& r) { return r.isEmpty() ? 0.0 : r.width() * r.height(); };
    if (!topFit.isEmpty() && topSlot.height() >= 90.0 && topSlot.height() >= botSlot.height() &&
        area(topFit) >= area(rFit) * 0.85 && area(topFit) >= area(lFit) * 0.85) {
        return topFit;
    }

    QRectF best = topFit;
    qreal bestArea = area(topFit);
    for (const QRectF& cand : {botFit, rFit, lFit}) {
        const qreal a = area(cand);
        if (a > bestArea) {
            best = cand;
            bestArea = a;
        }
    }
    if (!best.isEmpty()) {
        return best;
    }

    // 6. Full-screen selection fallback: floating card anchored near top safe area
    const qreal scale = std::min({1.0, (safe.width() - 16.0) / w, (safe.height() * 0.45) / h});
    const qreal fw = std::max<qreal>(1.0, w * scale);
    const qreal fh = std::max<qreal>(1.0, h * scale);
    return QRectF(safe.left() + (safe.width() - fw) * 0.5, safe.top() + 8.0, fw, fh);
}

QImage renderCompareStackedImage(const QImage& originalImg, const QImage& translatedImg) {
    if (translatedImg.isNull()) return originalImg;
    if (originalImg.isNull()) return translatedImg;
    const qreal dpr = (translatedImg.devicePixelRatio() > 0.0) ? translatedImg.devicePixelRatio() : 1.0;
    QImage top = translatedImg.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage bottom = originalImg.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    top.setDevicePixelRatio(1.0);
    bottom.setDevicePixelRatio(1.0);
    if (bottom.size() != top.size()) {
        bottom = bottom.scaled(top.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    constexpr int kDividerPx = 4;
    QImage out(top.width(), top.height() + kDividerPx + bottom.height(), QImage::Format_ARGB32_Premultiplied);
    out.fill(QColor(22, 24, 30));
    out.setDevicePixelRatio(1.0);
    QPainter p(&out);
    p.drawImage(0, 0, top);
    p.fillRect(0, top.height(), out.width(), kDividerPx, QColor(76, 194, 255, 220));
    p.drawImage(0, top.height() + kDividerPx, bottom);
    p.end();
    out.setDevicePixelRatio(dpr);
    return out;
}

bool shouldTranslateLine(const QString& text, const QString& targetLang) {
    const QString t = text.trimmed();
    if (t.isEmpty()) return false;

    // Skip URLs, domains, file paths, and color/hex literals
    if (t.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) ||
        t.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive) ||
        t.startsWith(QStringLiteral("ftp://"), Qt::CaseInsensitive) ||
        t.startsWith(QStringLiteral("www."), Qt::CaseInsensitive)) {
        return false;
    }
    if (!t.contains(QLatin1Char(' ')) &&
        (t.contains(QStringLiteral(":\\")) || t.contains(QStringLiteral(":/")) ||
         t.startsWith(QStringLiteral("~/")) ||
         (t.startsWith(QLatin1Char('/')) && t.count(QLatin1Char('/')) >= 2) ||
         (t.startsWith(QLatin1Char('#')) && t.size() <= 16))) {
        return false;
    }

    int latinCount = 0;
    int cjkCount = 0;
    int kanaCount = 0;
    int hangulCount = 0;
    int cyrillicCount = 0;
    int otherLetters = 0;

    for (const QChar ch : t) {
        const ushort u = ch.unicode();
        if ((u >= 0x4E00 && u <= 0x9FFF) || (u >= 0x3400 && u <= 0x4DBF) || (u >= 0xF900 && u <= 0xFAFF)) {
            ++cjkCount;
        } else if ((u >= 0x3040 && u <= 0x309F) || (u >= 0x30A0 && u <= 0x30FF)) {
            ++kanaCount;
        } else if ((u >= 0xAC00 && u <= 0xD7AF) || (u >= 0x1100 && u <= 0x11FF)) {
            ++hangulCount;
        } else if (u >= 0x0400 && u <= 0x04FF) {
            ++cyrillicCount;
        } else if ((u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= 0x00C0 && u <= 0x024F)) {
            ++latinCount;
        } else if (ch.isLetter()) {
            ++otherLetters;
        }
    }

    const int totalLetters = latinCount + cjkCount + kanaCount + hangulCount + cyrillicCount + otherLetters;
    if (totalLetters == 0) {
        return false;
    }

    const int nonLatinLetters = totalLetters - latinCount;
    if (nonLatinLetters == 0 && latinCount <= 1) {
        return false;
    }

    const QString tgt = targetLang.trimmed().toLower();
    if (tgt.startsWith(QStringLiteral("zh"))) {
        if (cjkCount > 0 && kanaCount == 0 && hangulCount == 0 && cyrillicCount == 0) {
            static const QRegularExpression kMultiLatinPhrase(QStringLiteral(R"([A-Za-z]{2,}\s+[A-Za-z]{2,})"));
            if (kMultiLatinPhrase.match(t).hasMatch()) {
                return true;
            }
            static const QRegularExpression kLatinWord(QStringLiteral(R"([A-Za-z]{2,})"));
            QRegularExpressionMatchIterator it = kLatinWord.globalMatch(t);
            while (it.hasNext()) {
                const QString w = it.next().captured(0);
                if (!isIgnoredTechToken(w)) {
                    return true;
                }
            }
            return false;
        }
    } else if (tgt.startsWith(QStringLiteral("en"))) {
        if (latinCount >= 2 && nonLatinLetters == 0) return false;
    } else if (tgt.startsWith(QStringLiteral("ja"))) {
        if (kanaCount > 0 && latinCount < 3) return false;
    } else if (tgt.startsWith(QStringLiteral("ko"))) {
        if (hangulCount > 0 && latinCount < 3) return false;
    } else if (tgt.startsWith(QStringLiteral("ru"))) {
        if (cyrillicCount > 0 && latinCount < 3) return false;
    }
    return true;
}

bool isMeaningfullyTranslated(const QString& source, const QString& translated) {
    const QString nSrc = normalizeCompareText(source);
    const QString nDst = normalizeCompareText(translated);
    if (nDst.isEmpty()) return false;
    return nSrc != nDst;
}

QVector<OcrQtLine> filterTranslatableLines(const QVector<OcrQtLine>& lines, const QString& targetLang) {
    QVector<OcrQtLine> out;
    out.reserve(lines.size());
    for (const OcrQtLine& ln : lines) {
        if (ln.rect.width() >= 6.0 && ln.rect.height() >= 6.0 && shouldTranslateLine(ln.text, targetLang)) {
            out.push_back(ln);
        }
    }
    return out;
}

QString suggestFallbackTargetLang(const QVector<OcrQtLine>& lines, const QString& currentTargetLang) {
    const QString cur = currentTargetLang.trimmed().toLower();
    const QString alt = cur.startsWith(QStringLiteral("zh"))
        ? QStringLiteral("en")
        : QStringLiteral("zh-CN");
    if (!filterTranslatableLines(lines, alt).isEmpty()) {
        return alt;
    }
    return {};
}

QVector<TranslationBlock> buildTranslationBlocks(
    const QImage& baseImage,
    const QVector<OcrQtLine>& translatableLines,
    const QVector<OcrQtLine>& allContextLines) {
    QVector<TranslationBlock> blocks;
    if (translatableLines.isEmpty()) return blocks;

    QImage rawBase;
    if (!baseImage.isNull()) {
        rawBase = baseImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        rawBase.setDevicePixelRatio(1.0);
    }

    QVector<OcrQtLine> sorted = translatableLines;
    std::sort(sorted.begin(), sorted.end(), [](const OcrQtLine& a, const OcrQtLine& b) {
        const qreal minH = std::max<qreal>(1.0, std::min(a.rect.height(), b.rect.height()));
        if (std::abs(a.rect.center().y() - b.rect.center().y()) <= minH * 0.45) {
            return a.rect.left() < b.rect.left();
        }
        return a.rect.top() < b.rect.top();
    });

    const QVector<OcrQtLine>& context = allContextLines.isEmpty() ? sorted : allContextLines;
    QVector<QColor> blockBgs;

    auto wordCount = [](const QString& s) -> int {
        return static_cast<int>(s.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts).size());
    };

    for (const OcrQtLine& cand : sorted) {
        const QColor candBg = rawBase.isNull()
            ? QColor(24, 26, 33)
            : samplePerimeterBackground(rawBase, cand.rect.toAlignedRect());

        int mergeIdx = -1;
        for (int bi = blocks.size() - 1; bi >= 0; --bi) {
            const TranslationBlock& blk = blocks[bi];
            const OcrQtLine& prev = blk.sourceLines.back();
            const qreal maxH = std::max(prev.rect.height(), cand.rect.height());
            const qreal avgH = (prev.rect.height() + cand.rect.height()) * 0.5;
            if (maxH <= 1.0) continue;

            // 1. Consistent font height (never merge headings with body text)
            if (std::abs(prev.rect.height() - cand.rect.height()) > maxH * 0.25) continue;

            // 2. Tight vertical line gap
            const qreal gapY = cand.rect.top() - prev.rect.bottom();
            if (gapY < -avgH * 0.25 || gapY > avgH * 0.90) continue;

            // 3. Matching background color (never merge across cards/buttons)
            if (!rawBase.isNull() && colorManhattanDiff(blockBgs[bi], candBg) > 45) continue;

            // 4. Horizontal overlap & column alignment (left / center / right)
            const qreal hOverlap = std::min(blk.boundingRect.right(), cand.rect.right()) -
                                   std::max(blk.boundingRect.left(), cand.rect.left());
            if (hOverlap <= 0.0) continue;
            const bool leftAligned = std::abs(cand.rect.left() - blk.boundingRect.left()) <= std::max<qreal>(18.0, avgH * 1.4);
            const bool firstLineIndent = (blk.sourceLines.size() == 1 && prev.rect.left() > cand.rect.left() &&
                                          prev.rect.left() - cand.rect.left() <= avgH * 3.0);
            const bool centerAligned = std::abs(cand.rect.center().x() - blk.boundingRect.center().x()) <= std::max<qreal>(16.0, avgH);
            const bool rightAligned = std::abs(cand.rect.right() - blk.boundingRect.right()) <= std::max<qreal>(16.0, avgH);
            if (!leftAligned && !firstLineIndent && !centerAligned && !rightAligned) continue;

            // 5. Distinguish wrapped natural paragraphs from vertical menus / short labels
            const int prevWords = wordCount(prev.text);
            const int candWords = wordCount(cand.text);
            const bool prevWideEnough = (prev.rect.width() >= avgH * 6.5) &&
                                        (blk.sourceLines.size() < 2 || prev.rect.width() >= blk.boundingRect.width() * 0.65);
            const bool startsLower = !cand.text.trimmed().isEmpty() && cand.text.trimmed().front().isLower();
            const bool looksLikeWrappedParagraph =
                (prevWords >= 4) || prevWideEnough ||
                (!endsWithSentencePunct(prev.text) && startsLower && prevWords >= 2 && candWords >= 1);
            if (!looksLikeWrappedParagraph) continue;

            // 6. No unrelated obstacle line inside the corridor between prev and cand
            const QRectF corridor = prev.rect.united(cand.rect);
            bool blocked = false;
            for (const OcrQtLine& other : context) {
                if (sameOcrRect(other.rect, cand.rect)) continue;
                bool inBlk = false;
                for (const OcrQtLine& ml : blk.sourceLines) {
                    if (sameOcrRect(other.rect, ml.rect)) {
                        inBlk = true;
                        break;
                    }
                }
                if (inBlk) continue;
                if (other.rect.intersects(corridor.adjusted(2.0, 2.0, -2.0, -2.0))) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;

            mergeIdx = bi;
            break;
        }

        if (mergeIdx >= 0) {
            TranslationBlock& blk = blocks[mergeIdx];
            blk.sourceLines.push_back(cand);
            blk.mergedText = joinMergedLineText(blk.mergedText, cand.text);
            blk.boundingRect = blk.boundingRect.united(cand.rect);
        } else {
            TranslationBlock blk;
            blk.sourceLines.push_back(cand);
            blk.mergedText = cand.text.trimmed().replace(QLatin1Char('\n'), QLatin1Char(' '));
            blk.boundingRect = cand.rect;
            blk.alignment = Qt::AlignLeft;
            blocks.push_back(std::move(blk));
            blockBgs.push_back(candBg);
        }
    }

    // Infer paragraph alignment from member lines (ignoring a short trailing last line for left/right spread).
    for (TranslationBlock& blk : blocks) {
        if (blk.sourceLines.size() < 2) {
            blk.alignment = Qt::AlignLeft;
            continue;
        }
        qreal maxW = 0.0;
        qreal sumH = 0.0;
        for (const OcrQtLine& ml : blk.sourceLines) {
            maxW = std::max(maxW, ml.rect.width());
            sumH += ml.rect.height();
        }
        const qreal avgH = sumH / blk.sourceLines.size();
        const int endIdx = (blk.sourceLines.size() >= 3 && blk.sourceLines.back().rect.width() < maxW * 0.75)
            ? (blk.sourceLines.size() - 1)
            : blk.sourceLines.size();

        qreal minL = blk.sourceLines[0].rect.left(), maxL = minL;
        qreal minC = blk.sourceLines[0].rect.center().x(), maxC = minC;
        qreal minR = blk.sourceLines[0].rect.right(), maxR = minR;
        for (int i = 1; i < endIdx; ++i) {
            const QRectF& r = blk.sourceLines[i].rect;
            minL = std::min(minL, r.left());
            maxL = std::max(maxL, r.left());
            minC = std::min(minC, r.center().x());
            maxC = std::max(maxC, r.center().x());
            minR = std::min(minR, r.right());
            maxR = std::max(maxR, r.right());
        }
        const qreal spreadL = maxL - minL;
        const qreal spreadC = maxC - minC;
        const qreal spreadR = maxR - minR;
        const qreal tightTol = std::max<qreal>(10.0, avgH * 0.5);
        if (spreadC < std::min(spreadL, spreadR) * 0.65 && spreadC <= tightTol) {
            blk.alignment = Qt::AlignHCenter;
        } else if (spreadR < spreadL * 0.60 && spreadR <= tightTol) {
            blk.alignment = Qt::AlignRight;
        } else {
            blk.alignment = Qt::AlignLeft;
        }
    }
    return blocks;
}

QString packBlocksForTranslation(const QVector<TranslationBlock>& blocks, bool useLineMarkers) {
    QStringList out;
    out.reserve(blocks.size());
    for (int i = 0; i < blocks.size(); ++i) {
        QString t = blocks[i].mergedText.trimmed();
        t.replace(QLatin1Char('\n'), QLatin1Char(' '));
        if (useLineMarkers) {
            out.push_back(QStringLiteral("[[[%1]]] %2").arg(i).arg(t));
        } else {
            out.push_back(t);
        }
    }
    return out.join(QLatin1Char('\n'));
}

QString packOcrLinesForTranslation(const QVector<OcrQtLine>& lines, bool useLineMarkers) {
    QStringList out;
    out.reserve(lines.size());
    for (int i = 0; i < lines.size(); ++i) {
        const QString t = lines[i].text.trimmed();
        if (useLineMarkers) {
            out.push_back(QStringLiteral("[[[%1]]] %2").arg(i).arg(t));
        } else {
            out.push_back(t);
        }
    }
    return out.join(QLatin1Char('\n'));
}

QStringList unpackTranslatedLines(const QString& translatedText, int expectedCount) {
    if (expectedCount <= 0) return {};

    QStringList result;
    result.reserve(expectedCount);
    for (int i = 0; i < expectedCount; ++i) {
        result.push_back(QString());
    }

    static const QRegularExpression kMarkerRe(QStringLiteral(R"(\[\[\[(\d+)\]\]\])"));
    QRegularExpressionMatchIterator it = kMarkerRe.globalMatch(translatedText);
    struct Hit {
        int index = -1;
        int matchStart = 0;
        int matchEnd = 0;
    };
    QVector<Hit> hits;
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        bool ok = false;
        const int idx = m.captured(1).toInt(&ok);
        if (ok && idx >= 0 && idx < expectedCount) {
            hits.push_back({idx, static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedEnd())});
        }
    }

    if (!hits.isEmpty()) {
        for (int h = 0; h < hits.size(); ++h) {
            const int start = hits[h].matchEnd;
            const int end = (h + 1 < hits.size()) ? hits[h + 1].matchStart : static_cast<int>(translatedText.size());
            const QString seg = translatedText.mid(start, end - start).trimmed();
            result[hits[h].index] = seg;
        }
        return result;
    }

    const QStringList rawLines = translatedText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (rawLines.isEmpty()) {
        return result;
    }

    if (rawLines.size() <= expectedCount) {
        for (int i = 0; i < rawLines.size(); ++i) {
            result[i] = rawLines[i].trimmed();
        }
        return result;
    }

    for (int i = 0; i < expectedCount - 1; ++i) {
        result[i] = rawLines[i].trimmed();
    }
    QStringList tail;
    for (int i = expectedCount - 1; i < rawLines.size(); ++i) {
        tail.push_back(rawLines[i].trimmed());
    }
    result[expectedCount - 1] = tail.join(QLatin1Char(' '));
    return result;
}

QImage renderTranslatedBlocksImage(
    const QImage& baseImage,
    const QVector<TranslationBlock>& blocks,
    const QStringList& translatedBlocks,
    const QVector<OcrQtLine>& allContextLines) {
    if (baseImage.isNull() || blocks.isEmpty() || translatedBlocks.isEmpty()) {
        return baseImage;
    }

    const qreal origDpr = (baseImage.devicePixelRatio() > 0.0) ? baseImage.devicePixelRatio() : 1.0;
    QImage rawBase = baseImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (rawBase.isNull()) return baseImage;
    rawBase.setDevicePixelRatio(1.0);
    QImage out = rawBase.copy();
    out.setDevicePixelRatio(1.0);

    const QRectF imgRect(0.0, 0.0, out.width(), out.height());
    const int n = std::min(blocks.size(), translatedBlocks.size());

    // Build full context line list if caller omitted it
    QVector<OcrQtLine> context = allContextLines;
    if (context.isEmpty()) {
        for (const TranslationBlock& b : blocks) {
            context.append(b.sourceLines);
        }
    }

    struct BlockMeta {
        QColor bgRgb;
        QColor fgRgb;
        int rawFontPx = 12;
        int tierFontPx = 12;
        qreal origLineH = 16.0;
        qreal origPitch = 20.0;
        bool valid = false;
    };
    QVector<BlockMeta> metas(n);

    // Pass 1: estimate robust median font size, real foreground ink color, and background per block.
    for (int i = 0; i < n; ++i) {
        const TranslationBlock& blk = blocks[i];
        const QString txt = translatedBlocks[i].trimmed();
        if (blk.sourceLines.isEmpty() || blk.boundingRect.width() < 6.0 || blk.boundingRect.height() < 6.0 ||
            !isMeaningfullyTranslated(blk.mergedText, txt)) {
            continue;
        }
        BlockMeta& m = metas[i];
        m.bgRgb = samplePerimeterBackground(rawBase, blk.sourceLines.first().rect.toAlignedRect());
        m.fgRgb = sampleForegroundInkColor(rawBase, blk.boundingRect.toAlignedRect(), m.bgRgb);

        std::vector<int> memberSizes;
        memberSizes.reserve(static_cast<size_t>(blk.sourceLines.size()));
        qreal sumH = 0.0;
        for (const OcrQtLine& sl : blk.sourceLines) {
            sumH += sl.rect.height();
            const QColor lBg = samplePerimeterBackground(rawBase, sl.rect.toAlignedRect());
            const int inkH = measureForegroundInkHeight(rawBase, sl.rect.toAlignedRect(), lBg);
            const int est = (inkH >= 6) ? qRound(inkH / 0.88) : qRound(sl.rect.height() * 0.78);
            const int minS = std::max(std::max(11, qRound(9.0 * origDpr)), qRound(sl.rect.height() * 0.66));
            const int maxS = std::min(96, std::max(minS, qRound(sl.rect.height() * 0.92)));
            memberSizes.push_back(std::clamp(est, minS, maxS));
        }
        std::nth_element(memberSizes.begin(), memberSizes.begin() + memberSizes.size() / 2, memberSizes.end());
        m.rawFontPx = memberSizes[memberSizes.size() / 2];
        m.tierFontPx = m.rawFontPx;
        m.origLineH = sumH / blk.sourceLines.size();
        if (blk.sourceLines.size() >= 2) {
            std::vector<qreal> pitches;
            for (int li = 1; li < blk.sourceLines.size(); ++li) {
                const qreal dp = blk.sourceLines[li].rect.center().y() - blk.sourceLines[li - 1].rect.center().y();
                if (dp > m.origLineH * 0.7) pitches.push_back(dp);
            }
            if (!pitches.empty()) {
                std::nth_element(pitches.begin(), pitches.begin() + pitches.size() / 2, pitches.end());
                m.origPitch = pitches[pitches.size() / 2];
            } else {
                m.origPitch = m.origLineH * 1.28;
            }
        } else {
            m.origPitch = m.origLineH * 1.22;
        }
        m.valid = true;
    }

    // Pass 2: cluster similar font sizes globally into unified tiers so same-level text matches 1:1.
    QVector<QPair<int, int>> ranked;
    for (int i = 0; i < n; ++i) {
        if (metas[i].valid) ranked.push_back({metas[i].rawFontPx, i});
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    int medianGlobalPx = 14;
    if (!ranked.isEmpty()) {
        medianGlobalPx = ranked[ranked.size() / 2].first;
        int start = 0;
        while (start < ranked.size()) {
            const int anchor = ranked[start].first;
            const qreal tol = std::max<qreal>(2.5, 0.14 * anchor);
            int end = start + 1;
            while (end < ranked.size() && (ranked[end].first - anchor) <= tol) {
                ++end;
            }
            const int clusterMedian = ranked[(start + end) / 2].first;
            for (int k = start; k < end; ++k) {
                metas[ranked[k].second].tierFontPx = clusterMedian;
            }
            start = end;
        }
    }

    // Pass 3: render in reading order with borderless seamless backdrop erasure and collision protection.
    QVector<int> order;
    order.reserve(n);
    for (int i = 0; i < n; ++i) {
        if (metas[i].valid) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const QRectF& ra = blocks[a].boundingRect;
        const QRectF& rb = blocks[b].boundingRect;
        const qreal minH = std::max<qreal>(1.0, std::min(ra.height(), rb.height()));
        if (std::abs(ra.center().y() - rb.center().y()) <= minH * 0.45) {
            return ra.left() < rb.left();
        }
        return ra.top() < rb.top();
    });

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    QVector<QRectF> placedBoxes;
    placedBoxes.reserve(order.size());

    auto isLineInBlock = [](const TranslationBlock& blk, const QRectF& r) -> bool {
        for (const OcrQtLine& ml : blk.sourceLines) {
            if (sameOcrRect(ml.rect, r)) return true;
        }
        return false;
    };

    for (int idx : order) {
        const TranslationBlock& blk = blocks[idx];
        const BlockMeta& meta = metas[idx];
        const QString txt = translatedBlocks[idx].trimmed();
        const QRectF rawR = blk.boundingRect;
        const bool isMultiLine = (blk.sourceLines.size() >= 2);
        const bool isHeading = (meta.tierFontPx >= qRound(medianGlobalPx * 1.25)) && (meta.tierFontPx >= qRound(16 * origDpr));

        // Compute collision-safe bounds against all OTHER context lines (including untranslated text) & placed boxes.
        qreal minAllowedLeft = 1.0;
        qreal maxAllowedRight = imgRect.right() - 2.0;
        qreal minAllowedTop = 1.0;
        qreal maxAllowedBottom = imgRect.bottom() - 1.0;
        for (const OcrQtLine& other : context) {
            if (isLineInBlock(blk, other.rect)) continue;
            const QRectF& orRect = other.rect;
            const qreal vOverlap = std::min(rawR.bottom(), orRect.bottom()) - std::max(rawR.top(), orRect.top());
            if (vOverlap > std::min(rawR.height(), orRect.height()) * 0.25 &&
                orRect.left() > rawR.left() + 4.0) {
                maxAllowedRight = std::min(maxAllowedRight, orRect.left() - 6.0);
            }
            const qreal hOverlap = std::min(rawR.right(), orRect.right()) - std::max(rawR.left(), orRect.left());
            if (hOverlap > std::min(rawR.width(), orRect.width()) * 0.25) {
                if (orRect.bottom() <= rawR.top() + 2.0) {
                    minAllowedTop = std::max(minAllowedTop, orRect.bottom() + 2.0);
                } else if (orRect.top() >= rawR.bottom() - 2.0) {
                    maxAllowedBottom = std::min(maxAllowedBottom, orRect.top() - 2.0);
                }
            }
        }
        for (const QRectF& placed : placedBoxes) {
            const qreal vOverlap = std::min(rawR.bottom(), placed.bottom()) - std::max(rawR.top(), placed.top());
            if (vOverlap > std::min(rawR.height(), placed.height()) * 0.20) {
                if (placed.center().x() < rawR.center().x() && placed.right() + 3.0 > minAllowedLeft) {
                    minAllowedLeft = std::min(rawR.left(), placed.right() + 3.0);
                } else if (placed.left() > rawR.left() + 4.0) {
                    maxAllowedRight = std::min(maxAllowedRight, placed.left() - 3.0);
                }
            }
            const qreal hOverlap = std::min(rawR.right(), placed.right()) - std::max(rawR.left(), placed.left());
            if (hOverlap > std::min(rawR.width(), placed.width()) * 0.20 &&
                placed.bottom() <= rawR.top() + 6.0) {
                minAllowedTop = std::max(minAllowedTop, placed.bottom() + 2.0);
            }
        }

        const qreal padX = std::clamp(std::ceil(meta.origLineH * 0.14), 3.0, 8.0);
        const qreal padY = std::clamp(std::ceil(meta.origLineH * 0.08), 2.0, 5.0);
        const int targetPx = meta.tierFontPx;
        const int minPx = std::max(std::max(10, qRound(8.5 * origDpr)), qRound(targetPx * 0.72));

        const qreal leftX = std::max(minAllowedLeft, rawR.left() - padX);
        QRectF box(
            leftX,
            std::max(minAllowedTop, rawR.top() - padY),
            std::max<qreal>(0.0, (rawR.right() + padX) - leftX),
            rawR.height() + padY * 2.0);
        if (box.bottom() > maxAllowedBottom) box.setBottom(maxAllowedBottom);
        if (box.right() > maxAllowedRight) box.setRight(maxAllowedRight);

        QFont font(theme::uiFontFamily());
        font.setWeight(isHeading ? QFont::DemiBold : QFont::Normal);
        font.setPixelSize(targetPx);

        if (!isMultiLine) {
            const int textAdv = QFontMetrics(font).horizontalAdvance(txt);
            const qreal softMaxRight = std::min(
                maxAllowedRight,
                rawR.left() + std::max(rawR.width() * 1.85, rawR.width() + targetPx * 6.0));
            if (textAdv + padX * 2.0 > box.width() && softMaxRight > box.right()) {
                box.setRight(std::min(softMaxRight, box.left() + textAdv + padX * 2.0));
            }
        }
        box = box.intersected(imgRect);
        if (box.width() < 8.0 || box.height() < 8.0) continue;

        // Seamless borderless background erasure (no sticker borders!).
        if (isMultiLine) {
            for (int li = 0; li < blk.sourceLines.size(); ++li) {
                const QRectF linePad = blk.sourceLines[li].rect.adjusted(-padX, -padY, padX, padY)
                                           .intersected(imgRect)
                                           .intersected(QRectF(minAllowedLeft, minAllowedTop,
                                                               std::max<qreal>(0.0, maxAllowedRight - minAllowedLeft),
                                                               std::max<qreal>(0.0, maxAllowedBottom - minAllowedTop)));
                if (!linePad.isEmpty()) {
                    paintSeamlessBackdrop(p, rawBase, linePad, meta.bgRgb);
                }
            }
            paintSeamlessBackdrop(p, rawBase, box, meta.bgRgb);
        } else {
            paintSeamlessBackdrop(p, rawBase, box, meta.bgRgb);
        }

        QRectF textBox = box.adjusted(padX, 1.0, -padX, -1.0);
        if (textBox.width() < 4.0 || textBox.height() < 4.0) continue;

        if (isMultiLine) {
            int chosenPx = targetPx;
            font.setPixelSize(chosenPx);
            int neededH = layoutParagraphHeight(txt, font, textBox.width(), blk.alignment, meta.origPitch);
            if (neededH > textBox.height() && maxAllowedBottom > box.bottom() + 2.0) {
                const qreal newBottom = std::min(maxAllowedBottom, box.top() + neededH + padY * 2.0);
                const QRectF expandStrip(box.left(), box.bottom(), box.width(), newBottom - box.bottom());
                paintSeamlessBackdrop(p, rawBase, expandStrip.intersected(imgRect), meta.bgRgb);
                box.setBottom(newBottom);
                box = box.intersected(imgRect);
                textBox = box.adjusted(padX, 1.0, -padX, -1.0);
            }
            while (chosenPx > minPx) {
                font.setPixelSize(chosenPx);
                neededH = layoutParagraphHeight(txt, font, textBox.width(), blk.alignment, meta.origPitch);
                if (neededH <= textBox.height() + 2) break;
                --chosenPx;
            }
            font.setPixelSize(chosenPx);
            drawParagraphLayout(p, txt, font, textBox, blk.alignment, meta.origPitch, meta.fgRgb);
        } else {
            bool needWrap = false;
            int reqH = 0;
            int px = fitOverlayFont(txt, qRound(textBox.width()), qRound(textBox.height()), targetPx, minPx, &needWrap, &reqH);
            if (needWrap && reqH > textBox.height() && maxAllowedBottom > box.bottom() + 2.0) {
                const qreal newBottom = std::min(maxAllowedBottom, box.top() + reqH + padY * 2.0);
                const QRectF expandStrip(box.left(), box.bottom(), box.width(), newBottom - box.bottom());
                paintSeamlessBackdrop(p, rawBase, expandStrip.intersected(imgRect), meta.bgRgb);
                box.setBottom(newBottom);
                box = box.intersected(imgRect);
                textBox = box.adjusted(padX, 1.0, -padX, -1.0);
                px = fitOverlayFont(txt, qRound(textBox.width()), qRound(textBox.height()), targetPx, minPx, &needWrap, &reqH);
            }
            font.setPixelSize(px);
            p.setFont(font);
            p.setPen(meta.fgRgb);
            if (needWrap) {
                const int flags = Qt::AlignLeft | Qt::TextWordWrap | Qt::TextWrapAnywhere |
                                  ((reqH <= textBox.height()) ? Qt::AlignVCenter : Qt::AlignTop);
                p.drawText(textBox.toAlignedRect(), flags, txt);
            } else {
                p.drawText(textBox.toAlignedRect(), Qt::AlignLeft | Qt::AlignVCenter, txt);
            }
        }
        placedBoxes.push_back(box);
    }

    p.end();
    out.setDevicePixelRatio(origDpr);
    return out;
}

QImage renderTranslatedOverlayImage(
    const QImage& baseImage,
    const QVector<OcrQtLine>& lines,
    const QStringList& translatedLines,
    const QVector<OcrQtLine>& allContextLines) {
    if (baseImage.isNull() || lines.isEmpty() || translatedLines.isEmpty()) {
        return baseImage;
    }
    const int n = std::min(lines.size(), translatedLines.size());
    QVector<TranslationBlock> blocks;
    blocks.reserve(n);
    for (int i = 0; i < n; ++i) {
        TranslationBlock blk;
        blk.sourceLines.push_back(lines[i]);
        blk.mergedText = lines[i].text.trimmed();
        blk.boundingRect = lines[i].rect;
        blk.alignment = Qt::AlignLeft;
        blocks.push_back(std::move(blk));
    }
    return renderTranslatedBlocksImage(baseImage, blocks, translatedLines, allContextLines);
}

}  // namespace overlay_translator

// ============================================================================
// SelectionTranslateBar
// ============================================================================

SelectionTranslateBar::SelectionTranslateBar(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TranslucentBackground, true);

    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(14, 8, 14, 8);
    lay->setSpacing(8);

    m_statusLabel = new QLabel(QStringLiteral("正在准备翻译..."), this);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #DCE4F0; font-size: 13px;"));
    lay->addWidget(m_statusLabel);

    m_langCombo = new QComboBox(this);
    for (const auto& pair : translator_util::supportedTargetLanguages()) {
        m_langCombo->addItem(pair.second, pair.first);
    }
    m_langCombo->setCursor(Qt::PointingHandCursor);
    m_langCombo->setStyleSheet(QStringLiteral(
        "QComboBox { background: rgba(255,255,255,14); color: #F5F7FC; border: 1px solid rgba(255,255,255,24); "
        "border-radius: 6px; padding: 5px 24px 5px 10px; font-size: 13px; outline: none; }"
        "QComboBox::drop-down { border: none; width: 20px; background: transparent; }"
        "QComboBox::down-arrow { image: url(:/chevron_down.png); width: 10px; height: 10px; }"
        "QComboBoxPrivateContainer { background: transparent; border: none; }"
        "QComboBox QAbstractItemView { background: #1E2028; color: #F5F7FC; border: 1px solid #323644; "
        "border-radius: 6px; outline: none; selection-background-color: #0A84FF; }"));
    theme::polishDarkCombo(m_langCombo);
    connect(m_langCombo, &QComboBox::currentIndexChanged, this, [this]() {
        emit targetLangChanged(m_langCombo->currentData().toString());
    });
    lay->addWidget(m_langCombo);

    auto makeBtn = [this](const QString& text, bool primary) {
        auto* btn = new GlassActionButton(
            text,
            primary ? GlassActionButton::Variant::Primary : GlassActionButton::Variant::Neutral,
            this);
        btn->setCornerRadius(6.0);
        btn->setFontPixelSize(13);
        btn->setPadding(13, 6);
        return btn;
    };

    m_toggleBtn = makeBtn(QStringLiteral("原/译 (Tab)"), false);
    m_toggleBtn->setEnabled(false);
    connect(m_toggleBtn, &QPushButton::clicked, this, &SelectionTranslateBar::toggleOriginalClicked);
    lay->addWidget(m_toggleBtn);

    m_copyTextBtn = makeBtn(QStringLiteral("复制译文"), false);
    m_copyTextBtn->setEnabled(false);
    connect(m_copyTextBtn, &QPushButton::clicked, this, &SelectionTranslateBar::copyTextClicked);
    lay->addWidget(m_copyTextBtn);

    m_copyImgBtn = makeBtn(QStringLiteral("复制译图"), true);
    connect(m_copyImgBtn, &QPushButton::clicked, this, &SelectionTranslateBar::copyImageClicked);
    lay->addWidget(m_copyImgBtn);

    m_pinBtn = makeBtn(QStringLiteral("贴图"), false);
    connect(m_pinBtn, &QPushButton::clicked, this, &SelectionTranslateBar::pinImageClicked);
    lay->addWidget(m_pinBtn);

    m_switchVisualModeBtn = makeBtn(QStringLiteral("对照翻译"), false);
    connect(m_switchVisualModeBtn, &QPushButton::clicked, this, [this]() {
        const QString next = (m_activeDisplayMode == QLatin1String("compare"))
            ? QStringLiteral("overlay")
            : QStringLiteral("compare");
        emit switchDisplayModeRequested(next);
    });
    lay->addWidget(m_switchVisualModeBtn);

    m_popupBtn = makeBtn(QStringLiteral("弹窗对照"), false);
    connect(m_popupBtn, &QPushButton::clicked, this, [this]() {
        emit switchDisplayModeRequested(QStringLiteral("popup"));
        emit openPopupClicked();
    });
    lay->addWidget(m_popupBtn);

    auto* closeBtn = makeBtn(QStringLiteral("退出"), false);
    connect(closeBtn, &QPushButton::clicked, this, &SelectionTranslateBar::closeClicked);
    lay->addWidget(closeBtn);

    adjustSize();
}

void SelectionTranslateBar::setTargetLanguage(const QString& langCode) {
    const QSignalBlocker b(m_langCombo);
    const int idx = m_langCombo->findData(langCode);
    if (idx >= 0) {
        m_langCombo->setCurrentIndex(idx);
    }
}

QString SelectionTranslateBar::targetLanguage() const {
    return m_langCombo->currentData().toString();
}

void SelectionTranslateBar::setActiveDisplayMode(const QString& mode) {
    m_activeDisplayMode = (mode == QLatin1String("compare"))
        ? QStringLiteral("compare")
        : QStringLiteral("overlay");
    const bool isCompare = (m_activeDisplayMode == QLatin1String("compare"));
    if (m_toggleBtn) {
        m_toggleBtn->setVisible(!isCompare);
    }
    if (m_switchVisualModeBtn) {
        m_switchVisualModeBtn->setText(isCompare ? QStringLiteral("覆盖翻译") : QStringLiteral("对照翻译"));
        m_switchVisualModeBtn->setToolTip(isCompare
                                              ? QStringLiteral("切换为原位覆盖翻译")
                                              : QStringLiteral("切换为上方同排版对照翻译"));
    }
    if (m_copyImgBtn) {
        m_copyImgBtn->setText(QStringLiteral("复制译图"));
    }
    adjustSize();
}

void SelectionTranslateBar::setStatusText(const QString& text) {
    m_statusLabel->setText(text);
    adjustSize();
}

void SelectionTranslateBar::setTranslating(bool busy) {
    m_langCombo->setEnabled(!busy);
}

void SelectionTranslateBar::setHasTranslation(bool ready, bool showingTranslated) {
    m_toggleBtn->setEnabled(ready);
    m_copyTextBtn->setEnabled(ready);
    m_toggleBtn->setText(showingTranslated ? QStringLiteral("看原文 (Tab)") : QStringLiteral("看译文 (Tab)"));
    adjustSize();
}

void SelectionTranslateBar::setBackdropSource(
    const QImage* blurredBackdrop,
    const QSize& logicalCanvasSize,
    const QWidget* owner) {
    m_backdropBlurred = blurredBackdrop;
    m_backdropLogicalSize = logicalCanvasSize;
    m_backdropOwner = owner;
    update();
}

void SelectionTranslateBar::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    update();
}

void SelectionTranslateBar::positionNear(const QRect& targetRect, const QRect& boundsRect, const QRect& avoidRect) {
    adjustSize();
    const QSize sz = sizeHint();
    const QRect combined = (!avoidRect.isEmpty()) ? targetRect.united(avoidRect) : targetRect;
    int x = targetRect.center().x() - sz.width() / 2;
    x = std::clamp(x, boundsRect.left() + 8, std::max(boundsRect.left() + 8, boundsRect.right() - sz.width() - 8));

    auto fitsClear = [&](int cx, int cy) {
        const QRect cand(cx, cy, sz.width(), sz.height());
        if (cand.left() < boundsRect.left() + 4 || cand.right() > boundsRect.right() - 4 ||
            cand.top() < boundsRect.top() + 4 || cand.bottom() > boundsRect.bottom() - 4) {
            return false;
        }
        return !cand.intersects(targetRect) && (avoidRect.isEmpty() || !cand.intersects(avoidRect));
    };

    int y = targetRect.bottom() + 10;
    if (!fitsClear(x, y)) {
        const int belowCombined = combined.bottom() + 10;
        const int aboveCombined = combined.top() - sz.height() - 10;
        const int aboveTarget = targetRect.top() - sz.height() - 10;
        if (fitsClear(x, belowCombined)) {
            y = belowCombined;
        } else if (fitsClear(x, aboveCombined)) {
            y = aboveCombined;
        } else if (fitsClear(x, aboveTarget)) {
            y = aboveTarget;
        } else {
            const int rightX = combined.right() + 10;
            const int leftX = combined.left() - sz.width() - 10;
            const int midY = std::clamp(
                targetRect.center().y() - sz.height() / 2,
                boundsRect.top() + 8,
                std::max(boundsRect.top() + 8, boundsRect.bottom() - sz.height() - 8));
            if (fitsClear(rightX, midY)) {
                x = rightX;
                y = midY;
            } else if (fitsClear(leftX, midY)) {
                x = leftX;
                y = midY;
            } else {
                y = std::max(boundsRect.top() + 8, boundsRect.bottom() - sz.height() - 10);
            }
        }
    }
    setGeometry(x, y, sz.width(), sz.height());
    update();
}

void SelectionTranslateBar::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    const QRectF srcRect = mapBackdropSourceRect(
        this, GlassBackdropSource{m_backdropBlurred, m_backdropLogicalSize, m_backdropOwner});
    theme::paintMacGlassPanel(p, rect(), 7.0, m_backdropBlurred, srcRect);
}
