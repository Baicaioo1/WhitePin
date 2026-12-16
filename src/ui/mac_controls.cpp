#include "ui/mac_controls.h"

#include "ui/theme.h"

#include <QPainter>
#include <QRectF>

MacSwitch::MacSwitch(QWidget* parent) : QAbstractButton(parent) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(34, 19);
}

void MacSwitch::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF track(0.5, 0.5, width() - 1.0, height() - 1.0);
    const qreal rad = track.height() * 0.5;
    const bool on = isChecked();

    p.setPen(QPen(on ? QColor(255, 255, 255, 28) : QColor(255, 255, 255, 20), 1.0));
    p.setBrush(on ? theme::kAccent : QColor(54, 58, 70));
    p.drawRoundedRect(track, rad, rad);

    const qreal knobD = 15.0;
    const qreal knobX = on ? (width() - knobD - 2.0) : 2.0;
    const qreal knobY = (height() - knobD) * 0.5;

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 50));
    p.drawEllipse(QRectF(knobX, knobY + 0.6, knobD, knobD));

    p.setBrush(Qt::white);
    p.drawEllipse(QRectF(knobX, knobY, knobD, knobD));
}

QFrame* makeMacCard(QWidget* parent) {
    auto* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("MacCard"));
    return card;
}

QFrame* makeHairline(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFixedHeight(1);
    line->setStyleSheet(QStringLiteral("background-color: rgba(255, 255, 255, 16); border: none;"));
    return line;
}
