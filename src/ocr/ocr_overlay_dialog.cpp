#include "ocr/ocr_overlay_dialog.h"

#include "platform/win_ocr.h"
#include "ui/glass_controls.h"
#include "ui/icon_factory.h"
#include "ui/theme.h"

#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMoveEvent>
#include <QPainter>
#include <QPushButton>
#include <algorithm>
#include <cmath>

namespace {

quint64 packWordKey(int lineIdx, int wordIdx) {
    return (static_cast<quint64>(static_cast<uint32_t>(lineIdx)) << 32) |
           static_cast<uint32_t>(wordIdx);
}

}  // namespace

void OcrSelectionLayer::clear() {
    m_active = false;
    m_loading = false;
    m_pendingReqId = 0;
    m_imagePixelSize = {};
    m_result = {};
    m_hoverLine = -1;
    m_dragging = false;
    m_selectedWords.clear();
}

void OcrSelectionLayer::beginLoading(quint64 reqId, const QSize& imagePixelSize) {
    m_active = true;
    m_loading = true;
    m_pendingReqId = reqId;
    m_imagePixelSize = imagePixelSize;
    m_result = {};
    m_hoverLine = -1;
    m_dragging = false;
    m_selectedWords.clear();
}

bool OcrSelectionLayer::acceptResult(quint64 reqId, const OcrQtResult& result) {
    if (!m_active || reqId != m_pendingReqId) {
        return false;
    }
    m_loading = false;
    m_result = result;
    return true;
}

QPointF OcrSelectionLayer::toImagePoint(const QPointF& widgetPt, const QRectF& displayRect) const {
    if (displayRect.width() <= 0.0 || displayRect.height() <= 0.0 || m_imagePixelSize.isEmpty()) {
        return {};
    }
    const qreal ix = (widgetPt.x() - displayRect.x()) * m_imagePixelSize.width() / displayRect.width();
    const qreal iy = (widgetPt.y() - displayRect.y()) * m_imagePixelSize.height() / displayRect.height();
    return QPointF(ix, iy);
}

QRectF OcrSelectionLayer::toWidgetRect(const QRectF& imgRect, const QRectF& displayRect) const {
    if (displayRect.width() <= 0.0 || displayRect.height() <= 0.0 || m_imagePixelSize.isEmpty()) {
        return {};
    }
    const qreal sx = displayRect.width() / m_imagePixelSize.width();
    const qreal sy = displayRect.height() / m_imagePixelSize.height();
    return QRectF(
        displayRect.x() + imgRect.x() * sx,
        displayRect.y() + imgRect.y() * sy,
        imgRect.width() * sx,
        imgRect.height() * sy);
}

bool OcrSelectionLayer::containsPoint(const QPointF& widgetPt, const QRectF& displayRect) const {
    if (!m_active || m_loading || !displayRect.contains(widgetPt)) return false;
    const QPointF imgPt = toImagePoint(widgetPt, displayRect);
    for (const auto& ln : m_result.lines) {
        if (ln.rect.adjusted(-4, -4, 4, 4).contains(imgPt)) return true;
    }
    return false;
}

void OcrSelectionLayer::paint(QPainter& p, const QRectF& displayRect) const {
    if (!m_active || displayRect.isEmpty()) return;

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    if (m_loading) {
        p.fillRect(displayRect, QColor(12, 16, 24, 95));
        const qreal bw = std::min<qreal>(180.0, std::max<qreal>(110.0, displayRect.width() - 8.0));
        const qreal bh = std::min<qreal>(36.0, std::max<qreal>(26.0, displayRect.height() - 4.0));
        const QRectF badge(displayRect.center().x() - bw * 0.5, displayRect.center().y() - bh * 0.5, bw, bh);
        p.setPen(QPen(theme::kBorderSubtle, 1.0));
        p.setBrush(theme::kBgPanel);
        p.drawRoundedRect(badge, 8, 8);
        QFont f(theme::uiFontFamily());
        f.setPixelSize(bh < 32.0 ? 11 : 13);
        p.setFont(f);
        p.setPen(theme::kTextPrimary);
        p.drawText(badge, Qt::AlignCenter, QStringLiteral("正在离线识别文字..."));
        p.restore();
        return;
    }

    p.fillRect(displayRect, QColor(10, 14, 22, 55));

    for (int li = 0; li < m_result.lines.size(); ++li) {
        const auto& ln = m_result.lines[li];
        const QRectF wr = toWidgetRect(ln.rect, displayRect).adjusted(-2, -1, 2, 1);
        const bool hovered = (li == m_hoverLine);
        p.setPen(QPen(hovered ? QColor(120, 215, 255, 220) : QColor(76, 194, 255, 130), hovered ? 1.4 : 1.0));
        p.setBrush(hovered ? QColor(76, 194, 255, 58) : QColor(76, 194, 255, 28));
        p.drawRoundedRect(wr, 3, 3);

        for (int wi = 0; wi < ln.words.size(); ++wi) {
            if (m_selectedWords.contains(packWordKey(li, wi))) {
                const QRectF wwr = toWidgetRect(ln.words[wi].rect, displayRect).adjusted(-1, -1, 1, 1);
                p.setPen(QPen(QColor(135, 225, 255, 240), 1.2));
                p.setBrush(QColor(56, 168, 245, 120));
                p.drawRoundedRect(wwr, 2, 2);
            }
        }
    }

    if (m_dragging) {
        const QRectF dragImg = QRectF(m_dragStartImg, m_dragEndImg).normalized();
        const QRectF dragW = toWidgetRect(dragImg, displayRect);
        p.setPen(QPen(theme::kAccent, 1.2, Qt::DashLine));
        p.setBrush(QColor(76, 194, 255, 32));
        p.drawRect(dragW);
    }

    p.restore();
}

void OcrSelectionLayer::updateDragSelection() {
    m_selectedWords.clear();
    const QRectF selBox = QRectF(m_dragStartImg, m_dragEndImg).normalized();
    if (selBox.width() < 3.0 && selBox.height() < 3.0) return;

    for (int li = 0; li < m_result.lines.size(); ++li) {
        const auto& ln = m_result.lines[li];
        for (int wi = 0; wi < ln.words.size(); ++wi) {
            if (ln.words[wi].rect.intersects(selBox)) {
                m_selectedWords.insert(packWordKey(li, wi));
            }
        }
    }
}

bool OcrSelectionLayer::handleMousePress(const QPointF& widgetPt, const QRectF& displayRect) {
    if (!m_active || m_loading || !displayRect.contains(widgetPt)) return false;
    m_dragging = true;
    m_dragStartImg = toImagePoint(widgetPt, displayRect);
    m_dragEndImg = m_dragStartImg;
    return true;
}

bool OcrSelectionLayer::handleMouseMove(const QPointF& widgetPt, const QRectF& displayRect) {
    if (!m_active || m_loading) return false;

    const QPointF imgPt = toImagePoint(widgetPt, displayRect);
    if (m_dragging) {
        m_dragEndImg = imgPt;
        updateDragSelection();
        return true;
    }

    int newHover = -1;
    if (displayRect.contains(widgetPt)) {
        for (int li = 0; li < m_result.lines.size(); ++li) {
            if (m_result.lines[li].rect.adjusted(-3, -3, 3, 3).contains(imgPt)) {
                newHover = li;
                break;
            }
        }
    }
    if (newHover != m_hoverLine) {
        m_hoverLine = newHover;
        return true;
    }
    return false;
}

bool OcrSelectionLayer::handleMouseRelease(const QPointF& widgetPt, const QRectF& displayRect, QString* copiedTextOut) {
    if (!m_active || m_loading || !m_dragging) return false;
    m_dragging = false;
    m_dragEndImg = toImagePoint(widgetPt, displayRect);

    const qreal dist = std::hypot(m_dragEndImg.x() - m_dragStartImg.x(),
                                  m_dragEndImg.y() - m_dragStartImg.y());
    if (dist < 4.0) {
        // Click on a single line -> select & copy that line.
        m_selectedWords.clear();
        for (int li = 0; li < m_result.lines.size(); ++li) {
            if (m_result.lines[li].rect.adjusted(-3, -3, 3, 3).contains(m_dragEndImg)) {
                for (int wi = 0; wi < m_result.lines[li].words.size(); ++wi) {
                    m_selectedWords.insert(packWordKey(li, wi));
                }
                if (copiedTextOut) *copiedTextOut = m_result.lines[li].text;
                return true;
            }
        }
        return true;
    }

    updateDragSelection();
    if (copiedTextOut) {
        *copiedTextOut = selectedText();
    }
    return true;
}

QString OcrSelectionLayer::selectedText() const {
    if (m_selectedWords.isEmpty()) return {};
    QStringList linesOut;
    for (int li = 0; li < m_result.lines.size(); ++li) {
        const auto& ln = m_result.lines[li];
        QStringList wordsInLine;
        for (int wi = 0; wi < ln.words.size(); ++wi) {
            if (m_selectedWords.contains(packWordKey(li, wi))) {
                wordsInLine.push_back(ln.words[wi].text);
            }
        }
        if (!wordsInLine.isEmpty()) {
            const std::wstring raw = wordsInLine.join(QLatin1Char(' ')).toStdWString();
            linesOut.push_back(QString::fromStdWString(win_ocr::cleanCjkSpaces(raw)));
        }
    }
    return linesOut.join(QLatin1Char('\n'));
}

// ============================================================================
// OcrActionBar
// ============================================================================

OcrActionBar::OcrActionBar(QWidget* parent, bool floatingWindow) : QWidget(parent) {
    if (floatingWindow) {
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
    }
    setAttribute(Qt::WA_TranslucentBackground, true);

    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(12, 8, 12, 8);
    lay->setSpacing(8);

    m_statusLabel = new QLabel(QStringLiteral("OCR 识别中..."), this);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #DCE4F0; font-size: 13px;"));
    lay->addWidget(m_statusLabel);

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

    auto* copySel = makeBtn(QStringLiteral("复制选中"), false);
    copySel->setVisible(false);
    connect(copySel, &QPushButton::clicked, this, &OcrActionBar::copySelectedClicked);
    m_copySelBtn = copySel;
    lay->addWidget(copySel);

    auto* copyAll = makeBtn(QStringLiteral("复制全部"), true);
    connect(copyAll, &QPushButton::clicked, this, &OcrActionBar::copyAllClicked);
    lay->addWidget(copyAll);

    auto* transOverlayBtn = makeBtn(QStringLiteral("覆盖翻译"), false);
    connect(transOverlayBtn, &QPushButton::clicked, this, &OcrActionBar::translateOverlayClicked);
    lay->addWidget(transOverlayBtn);

    auto* transCompareBtn = makeBtn(QStringLiteral("对照翻译"), false);
    connect(transCompareBtn, &QPushButton::clicked, this, &OcrActionBar::translateCompareClicked);
    lay->addWidget(transCompareBtn);

    auto* transBtn = makeBtn(QStringLiteral("弹窗对照"), false);
    connect(transBtn, &QPushButton::clicked, this, &OcrActionBar::translateClicked);
    lay->addWidget(transBtn);

    auto* closeBtn = makeBtn(QStringLiteral("退出 OCR"), false);
    connect(closeBtn, &QPushButton::clicked, this, &OcrActionBar::closeClicked);
    lay->addWidget(closeBtn);

    adjustSize();
}

void OcrActionBar::setStatusText(const QString& text) {
    m_statusLabel->setText(text);
    adjustSize();
}

void OcrActionBar::setHasSelection(bool hasSel) {
    m_copySelBtn->setVisible(hasSel);
    adjustSize();
}

void OcrActionBar::setBackdropSource(
    const QImage* blurredBackdrop,
    const QSize& logicalCanvasSize,
    const QWidget* owner) {
    m_backdropBlurred = blurredBackdrop;
    m_backdropLogicalSize = logicalCanvasSize;
    m_backdropOwner = owner;
    update();
}

void OcrActionBar::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    update();
}

void OcrActionBar::positionNear(const QRect& targetRect, const QRect& boundsRect) {
    adjustSize();
    const QSize sz = sizeHint();
    int x = targetRect.center().x() - sz.width() / 2;
    x = std::clamp(x, boundsRect.left() + 8, std::max(boundsRect.left() + 8, boundsRect.right() - sz.width() - 8));
    int y = targetRect.top() - sz.height() - 10;
    if (y < boundsRect.top() + 8) {
        y = targetRect.bottom() + 10;
    }
    if (y + sz.height() > boundsRect.bottom() - 8) {
        y = std::max(boundsRect.top() + 8, targetRect.top() + 10);
    }
    move(x, y);
    update();
}

void OcrActionBar::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    const QRectF srcRect = mapBackdropSourceRect(
        this, GlassBackdropSource{m_backdropBlurred, m_backdropLogicalSize, m_backdropOwner});
    theme::paintMacGlassPanel(p, rect(), 7.0, m_backdropBlurred, srcRect);
}
