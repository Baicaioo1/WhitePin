#include "ui/mac_controls.h"

#include "ui/theme.h"

#include <QEasingCurve>
#include <QEnterEvent>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QRectF>
#include <QVariantAnimation>
#include <algorithm>

MacSwitch::MacSwitch(QWidget* parent) : QAbstractButton(parent) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(38, 21);

    m_anim = new QVariantAnimation(this);
    m_anim->setDuration(165);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& val) {
        m_pos = val.toReal();
        update();
    });
    connect(this, &QAbstractButton::toggled, this, &MacSwitch::animateTo);
}

void MacSwitch::animateTo(bool checked) {
    const qreal target = checked ? 1.0 : 0.0;
    if (!isVisible() || !m_anim) {
        if (m_anim) m_anim->stop();
        m_pos = target;
        update();
        return;
    }
    m_anim->stop();
    m_anim->setStartValue(m_pos);
    m_anim->setEndValue(target);
    m_anim->start();
}

void MacSwitch::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QAbstractButton::enterEvent(event);
}

void MacSwitch::leaveEvent(QEvent* event) {
    m_hovered = false;
    m_pressed = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void MacSwitch::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        update();
    }
    QAbstractButton::mousePressEvent(event);
}

void MacSwitch::mouseReleaseEvent(QMouseEvent* event) {
    m_pressed = false;
    update();
    QAbstractButton::mouseReleaseEvent(event);
}

void MacSwitch::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF track(0.5, 0.5, width() - 1.0, height() - 1.0);
    const qreal rad = track.height() * 0.5;
    const qreal t = std::clamp<qreal>(m_pos, 0.0, 1.0);

    // Smooth Liquid Glass track tint interpolation (slate glass -> luminous Apple blue)
    const int bgR = qRound(48.0 * (1.0 - t) + 14.0 * t + (m_hovered ? 12.0 : 0.0));
    const int bgG = qRound(54.0 * (1.0 - t) + 132.0 * t + (m_hovered ? 12.0 : 0.0));
    const int bgB = qRound(70.0 * (1.0 - t) + 255.0 * t + (m_hovered ? 10.0 : 0.0));
    const int bgA = qRound(190.0 * (1.0 - t) + 232.0 * t);

    p.setPen(QPen(QColor(255, 255, 255, qRound(30.0 + 48.0 * t + (m_hovered ? 16.0 : 0.0))), 1.0));
    p.setBrush(QColor(std::clamp(bgR, 0, 255), std::clamp(bgG, 0, 255), std::clamp(bgB, 0, 255), std::clamp(bgA, 0, 255)));
    p.drawRoundedRect(track, rad, rad);

    // Subtle elastic thumb stretch while pressed (iOS/macOS Liquid Glass feel)
    const qreal knobH = 16.5;
    const qreal knobW = m_pressed ? 20.5 : 16.5;
    const qreal travel = width() - knobW - 4.0;
    const qreal knobX = 2.0 + travel * t;
    const qreal knobY = (height() - knobH) * 0.5;

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 56));
    p.drawRoundedRect(QRectF(knobX, knobY + 0.8, knobW, knobH), knobH * 0.5, knobH * 0.5);

    QLinearGradient kg(QPointF(knobX, knobY), QPointF(knobX, knobY + knobH));
    kg.setColorAt(0.0, QColor(255, 255, 255));
    kg.setColorAt(1.0, QColor(232, 239, 252));
    p.setBrush(kg);
    p.drawRoundedRect(QRectF(knobX, knobY, knobW, knobH), knobH * 0.5, knobH * 0.5);
}

LiquidSegmentedBar::LiquidSegmentedBar(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setFixedHeight(36);

    m_anim = new QVariantAnimation(this);
    m_anim->setDuration(190);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_thumbPos = v.toReal();
        update();
    });
}

void LiquidSegmentedBar::addTab(const QIcon& icon, const QString& text, const QVariant& userData) {
    m_tabs.push_back({icon, text, userData});
    if (m_tabs.size() == 1) {
        m_currentIndex = 0;
        m_thumbPos = 0.0;
    }
    updateGeometry();
    update();
}

QVariant LiquidSegmentedBar::currentData() const {
    if (m_currentIndex >= 0 && m_currentIndex < m_tabs.size()) {
        return m_tabs[m_currentIndex].userData;
    }
    return {};
}

void LiquidSegmentedBar::setCurrentIndex(int index, bool animate) {
    if (m_tabs.isEmpty()) return;
    const int clamped = std::clamp(index, 0, static_cast<int>(m_tabs.size()) - 1);
    const bool changed = (clamped != m_currentIndex);
    m_currentIndex = clamped;

    const qreal target = static_cast<qreal>(clamped);
    if (!animate || !isVisible() || !m_anim) {
        if (m_anim) m_anim->stop();
        m_thumbPos = target;
        update();
    } else {
        m_anim->stop();
        m_anim->setStartValue(m_thumbPos);
        m_anim->setEndValue(target);
        m_anim->start();
    }

    if (changed) {
        emit currentChanged(clamped);
    }
}

QSize LiquidSegmentedBar::sizeHint() const {
    QFont f = font();
    f.setPixelSize(13);
    f.setWeight(QFont::DemiBold);
    const QFontMetrics fm(f);
    int maxSegW = 84;
    for (const auto& t : m_tabs) {
        const int iconW = t.icon.isNull() ? 0 : 20;
        maxSegW = std::max(maxSegW, fm.horizontalAdvance(t.text) + iconW + 28);
    }
    const int totalW = std::max(120, maxSegW * std::max(1, static_cast<int>(m_tabs.size())) + 8);
    return QSize(totalW, 36);
}

QRectF LiquidSegmentedBar::segmentRect(int index) const {
    const int n = static_cast<int>(m_tabs.size());
    if (n <= 0) return {};
    constexpr qreal kPad = 3.5;
    const qreal innerW = std::max<qreal>(1.0, width() - kPad * 2.0);
    const qreal segW = innerW / n;
    return QRectF(kPad + segW * index, kPad, segW, height() - kPad * 2.0);
}

int LiquidSegmentedBar::hitTest(const QPointF& pt) const {
    const int n = static_cast<int>(m_tabs.size());
    for (int i = 0; i < n; ++i) {
        if (segmentRect(i).contains(pt)) return i;
    }
    return -1;
}

void LiquidSegmentedBar::mouseMoveEvent(QMouseEvent* event) {
    const int idx = hitTest(event->position());
    if (idx != m_hoverIndex) {
        m_hoverIndex = idx;
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void LiquidSegmentedBar::leaveEvent(QEvent* event) {
    m_hoverIndex = -1;
    m_pressIndex = -1;
    update();
    QWidget::leaveEvent(event);
}

void LiquidSegmentedBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_pressIndex = hitTest(event->position());
        update();
    }
    QWidget::mousePressEvent(event);
}

void LiquidSegmentedBar::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const int idx = hitTest(event->position());
        if (idx >= 0 && idx == m_pressIndex) {
            setCurrentIndex(idx, true);
        }
        m_pressIndex = -1;
        update();
    }
    QWidget::mouseReleaseEvent(event);
}

void LiquidSegmentedBar::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    update();
}

void LiquidSegmentedBar::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    if (m_tabs.isEmpty()) return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Recessed translucent Liquid Glass capsule track
    const QRectF track(0.5, 0.5, width() - 1.0, height() - 1.0);
    const qreal trackRad = track.height() * 0.5;
    p.setBrush(QColor(8, 11, 20, 148));
    p.setPen(QPen(QColor(255, 255, 255, 30), 1.0));
    p.drawRoundedRect(track, trackRad, trackRad);

    // Subtle hover pill for inactive hovered segment
    if (m_hoverIndex >= 0 && m_hoverIndex != m_currentIndex) {
        const QRectF hr = segmentRect(m_hoverIndex).adjusted(1.5, 1.0, -1.5, -1.0);
        theme::paintLiquidGlassPill(p, hr, false, 1.0);
    }

    // Animated sliding active Liquid Glass pill thumb
    const qreal segW = (width() - 7.0) / static_cast<qreal>(m_tabs.size());
    const QRectF thumb(3.5 + segW * m_thumbPos, 3.5, segW, height() - 7.0);
    const qreal pressInset = (m_pressIndex == m_currentIndex) ? 1.2 : 0.0;
    theme::paintLiquidGlassPill(p, thumb.adjusted(pressInset, pressInset, -pressInset, -pressInset), true, 0.0);

    QFont f = font();
    f.setPixelSize(12.5);
    const QFontMetrics fm(f);
    for (int i = 0; i < m_tabs.size(); ++i) {
        const QRectF sr = segmentRect(i);
        const bool isActive = (i == m_currentIndex);
        f.setWeight(isActive ? QFont::DemiBold : QFont::Medium);
        p.setFont(f);

        const TabItem& item = m_tabs[i];
        const int iconSz = item.icon.isNull() ? 0 : 14;
        const int gap = item.icon.isNull() ? 0 : 5;
        const int textW = fm.horizontalAdvance(item.text);
        const int totalContentW = iconSz + gap + textW;
        const qreal startX = sr.left() + (sr.width() - totalContentW) * 0.5;

        if (!item.icon.isNull()) {
            const QPixmap pm = item.icon.pixmap(iconSz, iconSz);
            p.setOpacity(isActive ? 1.0 : (i == m_hoverIndex ? 0.92 : 0.72));
            p.drawPixmap(QPointF(startX, sr.center().y() - iconSz * 0.5), pm);
            p.setOpacity(1.0);
        }

        p.setPen(isActive ? QColor(255, 255, 255) : (i == m_hoverIndex ? QColor(235, 242, 255) : QColor(178, 192, 214)));
        const QRectF textRect(startX + iconSz + gap, sr.top(), textW + 4.0, sr.height());
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, item.text);
    }
}

QFrame* makeMacCard(QWidget* parent) {
    auto* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("MacCard"));
    return card;
}

QFrame* makeHairline(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFixedHeight(1);
    line->setStyleSheet(QStringLiteral("background-color: rgba(255, 255, 255, 20); border: none;"));
    return line;
}