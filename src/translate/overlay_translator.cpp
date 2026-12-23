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
#include <QMoveEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>
#include <vector>

namespace overlay_translator {
namespace {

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
    bool* needWrapOut) {
    QFont f(QStringLiteral("Microsoft YaHei UI"));
    for (int px = maxPx; px >= minPx; --px) {
        f.setPixelSize(px);
        const QFontMetrics fm(f);
        if (fm.horizontalAdvance(text) <= availW && fm.height() <= availH + 6) {
            if (needWrapOut) *needWrapOut = false;
            return px;
        }
    }
    for (int px = maxPx; px >= minPx; --px) {
        f.setPixelSize(px);
        const QFontMetrics fm(f);
        const QRect br = fm.boundingRect(
            QRect(0, 0, std::max(12, availW), 2000),
            Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
            text);
        if (br.height() <= availH + 8) {
            if (needWrapOut) *needWrapOut = true;
            return px;
        }
    }
    if (needWrapOut) *needWrapOut = true;
    return minPx;
}

}  // namespace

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
            if (!kMultiLatinPhrase.match(t).hasMatch() &&
                (latinCount == 0 || (cjkCount >= 2 && cjkCount * 2 >= latinCount))) {
                return false;
            }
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

QImage renderTranslatedOverlayImage(
    const QImage& baseImage,
    const QVector<OcrQtLine>& lines,
    const QStringList& translatedLines,
    const QVector<OcrQtLine>& allContextLines) {
    if (baseImage.isNull() || lines.isEmpty() || translatedLines.isEmpty()) {
        return baseImage;
    }

    const qreal origDpr = (baseImage.devicePixelRatio() > 0.0) ? baseImage.devicePixelRatio() : 1.0;
    QImage rawBase = baseImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (rawBase.isNull()) return baseImage;
    rawBase.setDevicePixelRatio(1.0);
    QImage out = rawBase.copy();
    out.setDevicePixelRatio(1.0);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QRectF imgRect(0.0, 0.0, out.width(), out.height());
    const QVector<OcrQtLine>& context = allContextLines.isEmpty() ? lines : allContextLines;
    const int n = std::min(lines.size(), translatedLines.size());

    for (int i = 0; i < n; ++i) {
        const QString txt = translatedLines[i].trimmed();
        const QRectF rawR = lines[i].rect;
        if (rawR.width() < 6.0 || rawR.height() < 6.0 ||
            !isMeaningfullyTranslated(lines[i].text, txt)) {
            continue;
        }

        // Compute collision-safe bounds against neighboring OCR lines
        qreal maxAllowedRight = imgRect.right() - 2.0;
        qreal minAllowedTop = 1.0;
        qreal maxAllowedBottom = imgRect.bottom() - 1.0;
        for (const OcrQtLine& other : context) {
            const QRectF& orRect = other.rect;
            if (std::abs(orRect.left() - rawR.left()) <= 2.0 &&
                std::abs(orRect.top() - rawR.top()) <= 2.0 &&
                std::abs(orRect.right() - rawR.right()) <= 2.0) {
                continue;
            }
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

        const QColor bgRgb = samplePerimeterBackground(rawBase, rawR.toAlignedRect());
        const int inkH = measureForegroundInkHeight(rawBase, rawR.toAlignedRect(), bgRgb);
        const int estInkPx = (inkH >= 6) ? qRound(inkH / 0.88) : qRound(rawR.height() * 0.80);
        const int minSensible = std::max(
            std::max(11, qRound(9.0 * origDpr)),
            qRound(rawR.height() * 0.66));
        const int maxSensible = std::min(96, std::max(minSensible, qRound(rawR.height() * 0.92)));
        const int targetPx = std::clamp(estInkPx, minSensible, maxSensible);
        const int minPx = std::max(
            std::max(10, qRound(8.5 * origDpr)),
            qRound(targetPx * 0.80));

        const qreal padX = std::clamp(std::ceil(rawR.height() * 0.14), 3.0, 8.0);
        const qreal padY = std::clamp(std::ceil(rawR.height() * 0.08), 2.0, 5.0);
        QRectF box(
            std::max(1.0, rawR.left() - padX),
            std::max(minAllowedTop, rawR.top() - padY),
            rawR.width() + padX * 2.0,
            rawR.height() + padY * 2.0);
        if (box.bottom() > maxAllowedBottom) {
            box.setBottom(maxAllowedBottom);
        }
        if (box.right() > maxAllowedRight) {
            box.setRight(maxAllowedRight);
        }

        QFont probeFont(QStringLiteral("Microsoft YaHei UI"));
        probeFont.setPixelSize(targetPx);
        const int textAdv = QFontMetrics(probeFont).horizontalAdvance(txt);
        const qreal softMaxRight = std::min(
            maxAllowedRight,
            rawR.left() + std::max(rawR.width() * 1.85, rawR.width() + targetPx * 6.0));
        if (textAdv + padX * 2.0 > box.width() && softMaxRight > box.right()) {
            box.setRight(std::min(softMaxRight, box.left() + textAdv + padX * 2.0));
        }
        box = box.intersected(imgRect);
        if (box.width() < 8.0 || box.height() < 8.0) continue;

        const int lum = qRound(0.299 * bgRgb.red() + 0.587 * bgRgb.green() + 0.114 * bgRgb.blue());
        QColor fillCol = bgRgb;
        fillCol.setAlpha(255);
        const QColor borderCol = (lum > 142) ? QColor(0, 0, 0, 18) : QColor(255, 255, 255, 24);
        const QColor fgCol = (lum > 142) ? QColor(20, 22, 29) : QColor(246, 248, 252);

        const QRect textBox = box.adjusted(padX, 1.0, -padX, -1.0).toAlignedRect();
        if (textBox.width() < 4 || textBox.height() < 4) continue;

        bool needWrap = false;
        const int px = fitOverlayFont(txt, textBox.width(), textBox.height(), targetPx, minPx, &needWrap);

        const qreal rad = std::clamp(box.height() * 0.16, 2.0, 5.0);
        p.setPen(QPen(borderCol, 1.0));
        p.setBrush(fillCol);
        p.drawRoundedRect(box, rad, rad);

        QFont f(QStringLiteral("Microsoft YaHei UI"));
        f.setPixelSize(px);
        p.setFont(f);
        p.setPen(fgCol);
        int flags = Qt::AlignLeft | Qt::AlignVCenter;
        if (needWrap) {
            flags |= Qt::TextWordWrap;
        }
        p.drawText(textBox, flags, txt);
    }

    p.end();
    out.setDevicePixelRatio(origDpr);
    return out;
}

}  // namespace overlay_translator

// ============================================================================
// SelectionTranslateBar
// ============================================================================

SelectionTranslateBar::SelectionTranslateBar(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TranslucentBackground, true);

    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(12, 7, 12, 7);
    lay->setSpacing(6);

    m_statusLabel = new QLabel(QStringLiteral("正在准备翻译..."), this);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #DCE4F0; font-size: 12.5px;"));
    lay->addWidget(m_statusLabel);

    m_langCombo = new QComboBox(this);
    for (const auto& pair : translator_util::supportedTargetLanguages()) {
        m_langCombo->addItem(pair.second, pair.first);
    }
    m_langCombo->setCursor(Qt::PointingHandCursor);
    m_langCombo->setStyleSheet(QStringLiteral(
        "QComboBox { background: rgba(255,255,255,14); color: #F5F7FC; border: 1px solid rgba(255,255,255,24); "
        "border-radius: 5px; padding: 4px 22px 4px 9px; font-size: 12.5px; outline: none; }"
        "QComboBox::drop-down { border: none; width: 20px; background: transparent; }"
        "QComboBox::down-arrow { image: url(:/chevron_down.png); width: 10px; height: 10px; }"
        "QComboBoxPrivateContainer { background: transparent; border: none; }"
        "QComboBox QAbstractItemView { background: #1E2028; color: #F5F7FC; border: 1px solid #323644; "
        "border-radius: 5px; outline: none; selection-background-color: #0A84FF; }"));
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
        btn->setCornerRadius(5.0);
        btn->setFontPixelSize(12);
        btn->setPadding(11, 5);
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

    m_popupBtn = makeBtn(QStringLiteral("弹窗对照"), false);
    connect(m_popupBtn, &QPushButton::clicked, this, &SelectionTranslateBar::openPopupClicked);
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

void SelectionTranslateBar::positionNear(const QRect& targetRect, const QRect& boundsRect) {
    adjustSize();
    const QSize sz = sizeHint();
    int x = targetRect.center().x() - sz.width() / 2;
    x = std::clamp(x, boundsRect.left() + 8, std::max(boundsRect.left() + 8, boundsRect.right() - sz.width() - 8));

    // Strictly outside the selection rect: prefer directly below, then above; only anchor bottom margin if fullscreen.
    int y = targetRect.bottom() + 10;
    if (y + sz.height() > boundsRect.bottom() - 8) {
        const int aboveY = targetRect.top() - sz.height() - 10;
        if (aboveY >= boundsRect.top() + 8) {
            y = aboveY;
        } else {
            y = std::max(boundsRect.top() + 8, boundsRect.bottom() - sz.height() - 10);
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
