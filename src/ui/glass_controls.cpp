#include "ui/glass_controls.h"

#include "ui/theme.h"

#include <QEnterEvent>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <algorithm>
#include <cstring>
#include <vector>

namespace {

void boxBlurPassHorizontal(const QImage& src, QImage& dst, int r) {
    const int w = src.width();
    const int h = src.height();
    const int win = r * 2 + 1;
    for (int y = 0; y < h; ++y) {
        const QRgb* s = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        QRgb* d = reinterpret_cast<QRgb*>(dst.scanLine(y));
        int sumA = 0, sumR = 0, sumG = 0, sumB = 0;
        for (int dx = -r; dx <= r; ++dx) {
            const QRgb px = s[std::clamp(dx, 0, w - 1)];
            sumA += qAlpha(px);
            sumR += qRed(px);
            sumG += qGreen(px);
            sumB += qBlue(px);
        }
        for (int x = 0; x < w; ++x) {
            d[x] = qRgba(sumR / win, sumG / win, sumB / win, sumA / win);
            const QRgb pOut = s[std::clamp(x - r, 0, w - 1)];
            const QRgb pIn = s[std::clamp(x + r + 1, 0, w - 1)];
            sumA += qAlpha(pIn) - qAlpha(pOut);
            sumR += qRed(pIn) - qRed(pOut);
            sumG += qGreen(pIn) - qGreen(pOut);
            sumB += qBlue(pIn) - qBlue(pOut);
        }
    }
}

void boxBlurPassVertical(const QImage& src, QImage& dst, int r) {
    const int w = src.width();
    const int h = src.height();
    const int win = r * 2 + 1;
    std::vector<int> sumA(static_cast<size_t>(w), 0);
    std::vector<int> sumR(static_cast<size_t>(w), 0);
    std::vector<int> sumG(static_cast<size_t>(w), 0);
    std::vector<int> sumB(static_cast<size_t>(w), 0);

    for (int dy = -r; dy <= r; ++dy) {
        const QRgb* s = reinterpret_cast<const QRgb*>(src.constScanLine(std::clamp(dy, 0, h - 1)));
        for (int x = 0; x < w; ++x) {
            const QRgb px = s[x];
            sumA[x] += qAlpha(px);
            sumR[x] += qRed(px);
            sumG[x] += qGreen(px);
            sumB[x] += qBlue(px);
        }
    }

    for (int y = 0; y < h; ++y) {
        QRgb* d = reinterpret_cast<QRgb*>(dst.scanLine(y));
        const QRgb* sOut = reinterpret_cast<const QRgb*>(src.constScanLine(std::clamp(y - r, 0, h - 1)));
        const QRgb* sIn = reinterpret_cast<const QRgb*>(src.constScanLine(std::clamp(y + r + 1, 0, h - 1)));
        for (int x = 0; x < w; ++x) {
            d[x] = qRgba(sumR[x] / win, sumG[x] / win, sumB[x] / win, sumA[x] / win);
            const QRgb pOut = sOut[x];
            const QRgb pIn = sIn[x];
            sumA[x] += qAlpha(pIn) - qAlpha(pOut);
            sumR[x] += qRed(pIn) - qRed(pOut);
            sumG[x] += qGreen(pIn) - qGreen(pOut);
            sumB[x] += qBlue(pIn) - qBlue(pOut);
        }
    }
}

}  // namespace

QImage blurBackdropImage(const QImage& source, int downscale, int radius) {
    if (source.isNull()) return {};
    const int ds = std::max(1, downscale);
    const int sw = std::max(1, source.width() / ds);
    const int sh = std::max(1, source.height() / ds);
    QImage small = source.scaled(sw, sh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                       .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    small.setDevicePixelRatio(1.0);
    const int r = std::max(0, radius);
    if (r == 0 || (sw <= 1 && sh <= 1)) {
        return small;
    }

    QImage tmp(sw, sh, QImage::Format_ARGB32_Premultiplied);
    tmp.setDevicePixelRatio(1.0);
    // Two separable box-blur passes approximate a smooth Gaussian frosted-glass blur.
    for (int pass = 0; pass < 2; ++pass) {
        boxBlurPassHorizontal(small, tmp, r);
        boxBlurPassVertical(tmp, small, r);
    }
    return small;
}

QRectF mapBackdropSourceRect(
    const QRectF& logicalRectInOwner,
    const QImage* blurred,
    const QSize& logicalCanvasSize) {
    if (!blurred || blurred->isNull() || logicalCanvasSize.isEmpty() || !logicalRectInOwner.isValid()) {
        return {};
    }
    const qreal sx = static_cast<qreal>(blurred->width()) / logicalCanvasSize.width();
    const qreal sy = static_cast<qreal>(blurred->height()) / logicalCanvasSize.height();
    QRectF src(
        logicalRectInOwner.left() * sx,
        logicalRectInOwner.top() * sy,
        logicalRectInOwner.width() * sx,
        logicalRectInOwner.height() * sy);
    return src.intersected(QRectF(0, 0, blurred->width(), blurred->height()));
}

QRectF mapBackdropSourceRect(const QWidget* target, const GlassBackdropSource& src) {
    if (!target || !src.blurred || src.blurred->isNull() || !src.owner || src.logicalCanvasSize.isEmpty()) {
        return {};
    }
    if (!src.owner->isAncestorOf(target)) {
        return {};
    }
    const QPoint topLeft = target->mapTo(src.owner, QPoint(0, 0));
    return mapBackdropSourceRect(QRectF(topLeft, target->size()), src.blurred, src.logicalCanvasSize);
}

// ============================================================================
// GlassPanelWidget
// ============================================================================

GlassPanelWidget::GlassPanelWidget(qreal radius, QWidget* parent)
    : QWidget(parent), m_radius(radius) {
    setAttribute(Qt::WA_TranslucentBackground, true);
}

void GlassPanelWidget::setCornerRadius(qreal radius) {
    m_radius = std::max<qreal>(2.0, radius);
    update();
}

void GlassPanelWidget::setBackdropSource(
    const QImage* blurred,
    const QSize& logicalCanvasSize,
    const QWidget* owner) {
    m_backdrop.blurred = blurred;
    m_backdrop.logicalCanvasSize = logicalCanvasSize;
    m_backdrop.owner = owner;
    update();
}

void GlassPanelWidget::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    const QRectF srcRect = mapBackdropSourceRect(this, m_backdrop);
    theme::paintMacGlassPanel(p, rect(), m_radius, m_backdrop.blurred, srcRect);
}

// ============================================================================
// GlassToolButton
// ============================================================================

GlassToolButton::GlassToolButton(QWidget* parent) : QToolButton(parent) {
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setAutoRaise(false);
}

void GlassToolButton::setPillTextMode(bool enabled) {
    m_pillTextMode = enabled;
    updateGeometry();
    update();
}

void GlassToolButton::setDangerHover(bool enabled) {
    m_dangerHover = enabled;
    update();
}

void GlassToolButton::setCornerRadius(qreal radius) {
    m_radius = std::max<qreal>(2.0, radius);
    update();
}

void GlassToolButton::setTextColorOverride(const QColor& color) {
    m_textColorOverride = color;
    update();
}

void GlassToolButton::setActiveTint(const QColor& top, const QColor& bottom) {
    m_activeTop = top;
    m_activeBottom = bottom;
    update();
}

void GlassToolButton::setCustomPaddingX(int px) {
    m_padX = std::max(4, px);
    updateGeometry();
    update();
}

QSize GlassToolButton::sizeHint() const {
    if (m_pillTextMode) {
        QFont f = font();
        f.setFamily(theme::uiFontFamily());
        f.setPixelSize(11);
        f.setWeight(isChecked() ? QFont::DemiBold : QFont::Medium);
        const QFontMetrics fm(f);
        const int w = std::max(minimumWidth(), fm.horizontalAdvance(text()) + m_padX * 2);
        const int h = std::max(22, minimumHeight());
        return QSize(w, h);
    }
    return QToolButton::sizeHint();
}

void GlassToolButton::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QToolButton::enterEvent(event);
}

void GlassToolButton::leaveEvent(QEvent* event) {
    m_hovered = false;
    m_pressed = false;
    update();
    QToolButton::leaveEvent(event);
}

void GlassToolButton::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && isEnabled()) {
        m_pressed = true;
        update();
    }
    QToolButton::mousePressEvent(event);
}

void GlassToolButton::mouseReleaseEvent(QMouseEvent* event) {
    m_pressed = false;
    update();
    QToolButton::mouseReleaseEvent(event);
}

void GlassToolButton::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const bool enabled = isEnabled();
    if (!enabled) {
        p.setOpacity(0.34);
    }

    const QRectF r = QRectF(rect()).adjusted(0.6, 0.6, -0.6, -0.6);
    const bool checked = isChecked();

    if (checked) {
        QLinearGradient bg(r.topLeft(), r.bottomLeft());
        bg.setColorAt(0.0, m_pressed ? m_activeBottom : m_activeTop);
        bg.setColorAt(1.0, m_activeBottom);
        p.setBrush(bg);
        p.setPen(QPen(QColor(255, 255, 255, 62), 0.75));
        p.drawRoundedRect(r, m_radius, m_radius);

        p.setPen(QPen(QColor(255, 255, 255, 58), 0.75));
        p.drawLine(
            QPointF(r.left() + m_radius * 0.7, r.top() + 0.8),
            QPointF(r.right() - m_radius * 0.7, r.top() + 0.8));
    } else if (enabled && m_hovered && m_dangerHover) {
        p.setBrush(QColor(255, 69, 58, m_pressed ? 215 : 186));
        p.setPen(QPen(QColor(255, 160, 154, 72), 0.75));
        p.drawRoundedRect(r, m_radius, m_radius);
    } else if (enabled && m_hovered) {
        p.setBrush(QColor(255, 255, 255, m_pressed ? 14 : 25));
        p.setPen(QPen(QColor(255, 255, 255, m_pressed ? 18 : 30), 0.75));
        p.drawRoundedRect(r, m_radius, m_radius);
    } else if (m_pillTextMode) {
        p.setBrush(QColor(255, 255, 255, 12));
        p.setPen(QPen(QColor(255, 255, 255, 24), 0.75));
        p.drawRoundedRect(r, m_radius, m_radius);
    }

    if (m_pillTextMode && !text().isEmpty()) {
        QFont f = font();
        f.setFamily(theme::uiFontFamily());
        f.setPixelSize(11);
        f.setWeight(checked ? QFont::DemiBold : QFont::Medium);
        p.setFont(f);
        const QColor fg = checked
            ? QColor(255, 255, 255)
            : (m_textColorOverride.isValid() ? m_textColorOverride : QColor(232, 232, 238));
        p.setPen(fg);
        p.drawText(rect(), Qt::AlignCenter, text());
        return;
    }

    if (!icon().isNull()) {
        const QSize icSz = iconSize().isValid() ? iconSize() : QSize(18, 18);
        const QIcon::Mode mode = enabled ? QIcon::Normal : QIcon::Disabled;
        const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
        QPixmap pm = icon().pixmap(icSz * dpr, mode, checked ? QIcon::On : QIcon::Off);
        if (!pm.isNull()) {
            const qreal x = (width() - icSz.width()) * 0.5;
            const qreal y = (height() - icSz.height()) * 0.5;
            p.drawPixmap(QRectF(x, y, icSz.width(), icSz.height()), pm, QRectF(0, 0, pm.width(), pm.height()));
        }
    }
}

// ============================================================================
// GlassActionButton
// ============================================================================

GlassActionButton::GlassActionButton(const QString& text, Variant variant, QWidget* parent)
    : QPushButton(text, parent), m_variant(variant) {
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
}

void GlassActionButton::setVariant(Variant variant) {
    m_variant = variant;
    update();
}

void GlassActionButton::setFontPixelSize(int px) {
    m_fontPx = std::max(10, px);
    updateGeometry();
    update();
}

void GlassActionButton::setCornerRadius(qreal radius) {
    m_radius = std::max<qreal>(2.0, radius);
    update();
}

void GlassActionButton::setPadding(int padX, int padY) {
    m_padX = std::max(4, padX);
    m_padY = std::max(2, padY);
    updateGeometry();
    update();
}

QSize GlassActionButton::sizeHint() const {
    QFont f = font();
    f.setFamily(theme::uiFontFamily());
    f.setPixelSize(m_fontPx);
    f.setWeight(m_variant == Variant::Neutral ? QFont::Medium : QFont::DemiBold);
    const QFontMetrics fm(f);
    return QSize(fm.horizontalAdvance(text()) + m_padX * 2, std::max(24, fm.height() + m_padY * 2));
}

void GlassActionButton::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QPushButton::enterEvent(event);
}

void GlassActionButton::leaveEvent(QEvent* event) {
    m_hovered = false;
    m_pressed = false;
    update();
    QPushButton::leaveEvent(event);
}

void GlassActionButton::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && isEnabled()) {
        m_pressed = true;
        update();
    }
    QPushButton::mousePressEvent(event);
}

void GlassActionButton::mouseReleaseEvent(QMouseEvent* event) {
    m_pressed = false;
    update();
    QPushButton::mouseReleaseEvent(event);
}

void GlassActionButton::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const bool enabled = isEnabled();
    if (!enabled) {
        p.setOpacity(0.42);
    }

    const QRectF r = QRectF(rect()).adjusted(0.6, 0.6, -0.6, -0.6);
    QLinearGradient bg(r.topLeft(), r.bottomLeft());
    QColor rim(255, 255, 255, 26);

    if (m_variant == Variant::Primary) {
        if (m_pressed) {
            bg.setColorAt(0.0, QColor(12, 118, 232));
            bg.setColorAt(1.0, QColor(8, 102, 212));
        } else if (m_hovered && enabled) {
            bg.setColorAt(0.0, QColor(52, 160, 255));
            bg.setColorAt(1.0, QColor(20, 134, 248));
        } else {
            bg.setColorAt(0.0, QColor(34, 148, 255));
            bg.setColorAt(1.0, QColor(10, 122, 238));
        }
        rim = QColor(255, 255, 255, 62);
    } else if (m_variant == Variant::Danger) {
        if (m_pressed) {
            bg.setColorAt(0.0, QColor(224, 52, 44));
            bg.setColorAt(1.0, QColor(198, 42, 34));
        } else if (m_hovered && enabled) {
            bg.setColorAt(0.0, QColor(255, 92, 82));
            bg.setColorAt(1.0, QColor(240, 62, 52));
        } else {
            bg.setColorAt(0.0, QColor(255, 76, 66));
            bg.setColorAt(1.0, QColor(226, 52, 42));
        }
        rim = QColor(255, 200, 196, 58);
    } else {
        const int a = (m_pressed && enabled) ? 14 : ((m_hovered && enabled) ? 28 : 15);
        bg.setColorAt(0.0, QColor(255, 255, 255, a));
        bg.setColorAt(1.0, QColor(255, 255, 255, std::max(8, a - 4)));
        rim = QColor(255, 255, 255, (m_hovered && enabled) ? 40 : 24);
    }

    p.setBrush(bg);
    p.setPen(QPen(rim, 0.75));
    p.drawRoundedRect(r, m_radius, m_radius);

    if (m_variant != Variant::Neutral) {
        p.setPen(QPen(QColor(255, 255, 255, 58), 0.75));
        p.drawLine(
            QPointF(r.left() + m_radius * 0.7, r.top() + 0.8),
            QPointF(r.right() - m_radius * 0.7, r.top() + 0.8));
    }

    QFont f = font();
    f.setFamily(theme::uiFontFamily());
    f.setPixelSize(m_fontPx);
    f.setWeight(m_variant == Variant::Neutral ? QFont::Medium : QFont::DemiBold);
    p.setFont(f);
    p.setPen(m_variant == Variant::Neutral ? QColor(240, 240, 245) : QColor(255, 255, 255));
    p.drawText(rect(), Qt::AlignCenter, text());
}

// ============================================================================
// DotSizeButton
// ============================================================================

DotSizeButton::DotSizeButton(int dotPx, QWidget* parent)
    : QPushButton(parent), m_dotPx(dotPx) {
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setFixedSize(22, 22);
}

void DotSizeButton::setDotPx(int dotPx) {
    m_dotPx = std::clamp(dotPx, 3, 16);
    update();
}

void DotSizeButton::setSelected(bool selected) {
    m_selected = selected;
    update();
}

void DotSizeButton::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QPushButton::enterEvent(event);
}

void DotSizeButton::leaveEvent(QEvent* event) {
    m_hovered = false;
    m_pressed = false;
    update();
    QPushButton::leaveEvent(event);
}

void DotSizeButton::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        update();
    }
    QPushButton::mousePressEvent(event);
}

void DotSizeButton::mouseReleaseEvent(QMouseEvent* event) {
    m_pressed = false;
    update();
    QPushButton::mouseReleaseEvent(event);
}

void DotSizeButton::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF r = QRectF(rect()).adjusted(0.6, 0.6, -0.6, -0.6);
    if (m_selected) {
        p.setBrush(QColor(10, 132, 255, 58));
        p.setPen(QPen(QColor(46, 156, 255, 220), 0.9));
        p.drawRoundedRect(r, 5.0, 5.0);
    } else if (m_hovered) {
        p.setBrush(QColor(255, 255, 255, m_pressed ? 12 : 20));
        p.setPen(QPen(QColor(255, 255, 255, 26), 0.75));
        p.drawRoundedRect(r, 5.0, 5.0);
    }

    const qreal d = std::min<qreal>(m_dotPx, std::min(width(), height()) - 8.0);
    const QPointF center(width() * 0.5, height() * 0.5);
    p.setPen(Qt::NoPen);
    p.setBrush(m_selected ? QColor(255, 255, 255) : QColor(216, 218, 226, 232));
    p.drawEllipse(center, d * 0.5, d * 0.5);
}

// ============================================================================
// ColorSwatchButton
// ============================================================================

ColorSwatchButton::ColorSwatchButton(const QColor& color, QWidget* parent)
    : QPushButton(parent), m_color(color) {
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setFixedSize(20, 20);
}

void ColorSwatchButton::setSwatchColor(const QColor& color) {
    m_color = color;
    update();
}

void ColorSwatchButton::setSelected(bool selected) {
    m_selected = selected;
    update();
}

void ColorSwatchButton::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QPushButton::enterEvent(event);
}

void ColorSwatchButton::leaveEvent(QEvent* event) {
    m_hovered = false;
    m_pressed = false;
    update();
    QPushButton::leaveEvent(event);
}

void ColorSwatchButton::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        update();
    }
    QPushButton::mousePressEvent(event);
}

void ColorSwatchButton::mouseReleaseEvent(QMouseEvent* event) {
    m_pressed = false;
    update();
    QPushButton::mouseReleaseEvent(event);
}

void ColorSwatchButton::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QPointF center(width() * 0.5, height() * 0.5);
    const qreal dotRadius = m_pressed ? 5.6 : (m_selected ? 6.0 : (m_hovered ? 6.6 : 6.2));

    if (m_selected) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 240), 1.4));
        p.drawEllipse(center, 8.2, 8.2);
    } else if (m_hovered) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 118), 1.0));
        p.drawEllipse(center, 8.0, 8.0);
    }

    const bool isVeryDark = m_color.lightnessF() < 0.22;
    p.setBrush(m_color);
    p.setPen(QPen(
        isVeryDark ? QColor(255, 255, 255, 92) : QColor(0, 0, 0, 56),
        0.75));
    p.drawEllipse(center, dotRadius, dotRadius);
}
