#include "ui/icon_factory.h"
#include "ui/theme.h"

#include <QFont>
#include <QGuiApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <algorithm>
#include <cmath>

namespace {

void paintVectorIcon(QPainter& p, IconId id, const QColor& color, const QRectF& targetRect) {
    if (targetRect.width() <= 0.0 || targetRect.height() <= 0.0) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const qreal side = std::min(targetRect.width(), targetRect.height());
    const qreal ox = targetRect.left() + (targetRect.width() - side) * 0.5;
    const qreal oy = targetRect.top() + (targetRect.height() - side) * 0.5;
    p.translate(ox, oy);
    p.scale(side / 24.0, side / 24.0);

    QPen pen(color, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (id) {
        case IconId::Select: {
            QPainterPath path;
            path.moveTo(6, 4);
            path.lineTo(6, 18);
            path.lineTo(10, 14.5);
            path.lineTo(13, 20);
            path.lineTo(15.2, 19);
            path.lineTo(12.2, 13.5);
            path.lineTo(17.5, 13.5);
            path.closeSubpath();
            p.setBrush(color);
            p.drawPath(path);
            break;
        }
        case IconId::Rect:
            p.drawRoundedRect(QRectF(4.5, 5.5, 15, 13), 2.0, 2.0);
            break;
        case IconId::Ellipse:
            p.drawEllipse(QRectF(4.0, 5.5, 16, 13));
            break;
        case IconId::Arrow: {
            p.drawLine(QPointF(5, 19), QPointF(18.5, 5.5));
            QPainterPath head;
            head.moveTo(11.5, 5.5);
            head.lineTo(18.5, 5.5);
            head.lineTo(18.5, 12.5);
            p.drawPath(head);
            break;
        }
        case IconId::Brush: {
            // Sleek 45-degree 1Capture-style pen with collar & sharpened nib
            QPainterPath penBody;
            penBody.moveTo(16.8, 3.8);
            penBody.lineTo(20.2, 7.2);
            penBody.lineTo(9.2, 18.2);
            penBody.lineTo(4.4, 19.6);
            penBody.lineTo(5.8, 14.8);
            penBody.closeSubpath();
            p.drawPath(penBody);
            p.drawLine(QPointF(14.0, 6.6), QPointF(17.4, 10.0));
            p.drawLine(QPointF(5.9, 14.9), QPointF(9.1, 18.1));
            break;
        }
        case IconId::Highlighter: {
            QPainterPath tip;
            tip.moveTo(14.5, 4.5);
            tip.lineTo(19.5, 9.5);
            tip.lineTo(10.5, 18.5);
            tip.lineTo(5.5, 13.5);
            tip.closeSubpath();
            p.drawPath(tip);
            p.drawLine(QPointF(4, 20), QPointF(15, 20));
            break;
        }
        case IconId::Mosaic: {
            p.setPen(Qt::NoPen);
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    QColor cell = color;
                    cell.setAlpha(((r + c) % 2 == 0) ? 235 : 95);
                    p.setBrush(cell);
                    p.drawRoundedRect(QRectF(4.5 + c * 5.2, 4.5 + r * 5.2, 4.4, 4.4), 0.9, 0.9);
                }
            }
            break;
        }
        case IconId::Blur: {
            QColor soft = color;
            soft.setAlpha(90);
            p.setPen(Qt::NoPen);
            p.setBrush(soft);
            p.drawEllipse(QRectF(4, 4, 16, 16));
            soft.setAlpha(155);
            p.setBrush(soft);
            p.drawEllipse(QRectF(6.5, 6.5, 11, 11));
            p.setBrush(color);
            p.drawEllipse(QRectF(9, 9, 6, 6));
            break;
        }
        case IconId::Number: {
            QColor fill = color;
            fill.setAlpha(52);
            p.setBrush(fill);
            p.drawEllipse(QRectF(4.2, 4.2, 15.6, 15.6));
            p.setBrush(Qt::NoBrush);
            QFont f(theme::uiFontFamily(), 10, QFont::Bold);
            p.setFont(f);
            p.drawText(QRectF(4.0, 3.8, 16.0, 16.0), Qt::AlignCenter, QStringLiteral("1"));
            break;
        }
        case IconId::Text: {
            p.drawLine(QPointF(5, 6), QPointF(19, 6));
            p.drawLine(QPointF(12, 6), QPointF(12, 19));
            p.drawLine(QPointF(9, 19), QPointF(15, 19));
            break;
        }
        case IconId::Undo: {
            QPainterPath path;
            path.moveTo(8, 8);
            path.lineTo(4.5, 11.5);
            path.lineTo(8, 15);
            p.drawPath(path);
            QPainterPath arc;
            arc.moveTo(5, 11.5);
            arc.lineTo(14.5, 11.5);
            arc.cubicTo(18, 11.5, 19.5, 13.5, 19.5, 16);
            arc.cubicTo(19.5, 18, 18, 19, 15.5, 19);
            p.drawPath(arc);
            break;
        }
        case IconId::Redo: {
            QPainterPath path;
            path.moveTo(16, 8);
            path.lineTo(19.5, 11.5);
            path.lineTo(16, 15);
            p.drawPath(path);
            QPainterPath arc;
            arc.moveTo(19, 11.5);
            arc.lineTo(9.5, 11.5);
            arc.cubicTo(6, 11.5, 4.5, 13.5, 4.5, 16);
            arc.cubicTo(4.5, 18, 6, 19, 8.5, 19);
            p.drawPath(arc);
            break;
        }
        case IconId::Ocr: {
            // Viewfinder brackets + "A"
            p.drawLine(QPointF(4, 8), QPointF(4, 4));
            p.drawLine(QPointF(4, 4), QPointF(8, 4));
            p.drawLine(QPointF(16, 4), QPointF(20, 4));
            p.drawLine(QPointF(20, 4), QPointF(20, 8));
            p.drawLine(QPointF(4, 16), QPointF(4, 20));
            p.drawLine(QPointF(4, 20), QPointF(8, 20));
            p.drawLine(QPointF(16, 20), QPointF(20, 20));
            p.drawLine(QPointF(20, 20), QPointF(20, 16));
            p.drawLine(QPointF(8.5, 16.5), QPointF(12, 7.5));
            p.drawLine(QPointF(12, 7.5), QPointF(15.5, 16.5));
            p.drawLine(QPointF(9.6, 13.8), QPointF(14.4, 13.8));
            break;
        }
        case IconId::Pin: {
            QPainterPath pin;
            pin.moveTo(9, 4.5);
            pin.lineTo(15, 4.5);
            pin.lineTo(14.2, 10.5);
            pin.lineTo(17.5, 13.5);
            pin.lineTo(6.5, 13.5);
            pin.lineTo(9.8, 10.5);
            pin.closeSubpath();
            p.drawPath(pin);
            p.drawLine(QPointF(12, 13.5), QPointF(12, 20.5));
            break;
        }
        case IconId::Save: {
            QPainterPath box;
            box.moveTo(5, 4.5);
            box.lineTo(16.5, 4.5);
            box.lineTo(19.5, 7.5);
            box.lineTo(19.5, 19.5);
            box.lineTo(5, 19.5);
            box.closeSubpath();
            p.drawPath(box);
            p.drawRect(QRectF(8.5, 4.5, 6.5, 4.5));
            p.drawRect(QRectF(8, 13, 8, 6.5));
            break;
        }
        case IconId::Copy: {
            p.drawRoundedRect(QRectF(8.5, 8.5, 11, 11), 2.0, 2.0);
            QPainterPath back;
            back.moveTo(6, 15.5);
            back.lineTo(5, 15.5);
            back.lineTo(5, 5);
            back.lineTo(15.5, 5);
            back.lineTo(15.5, 6);
            p.drawPath(back);
            break;
        }
        case IconId::Close: {
            p.drawLine(QPointF(6, 6), QPointF(18, 18));
            p.drawLine(QPointF(18, 6), QPointF(6, 18));
            break;
        }
        case IconId::Check: {
            QPainterPath chk;
            chk.moveTo(5, 12.5);
            chk.lineTo(10, 17.5);
            chk.lineTo(19, 7);
            p.drawPath(chk);
            break;
        }
        case IconId::RotateLeft: {
            p.drawArc(QRectF(5, 5.5, 14, 14), 30 * 16, 260 * 16);
            p.drawLine(QPointF(5.5, 5.5), QPointF(5.5, 10));
            p.drawLine(QPointF(5.5, 10), QPointF(10, 10));
            break;
        }
        case IconId::RotateRight: {
            p.drawArc(QRectF(5, 5.5, 14, 14), 150 * 16, -260 * 16);
            p.drawLine(QPointF(18.5, 5.5), QPointF(18.5, 10));
            p.drawLine(QPointF(18.5, 10), QPointF(14, 10));
            break;
        }
        case IconId::FlipH: {
            p.drawLine(QPointF(12, 4), QPointF(12, 20));
            QPainterPath l;
            l.moveTo(9, 7);
            l.lineTo(4, 12);
            l.lineTo(9, 17);
            l.closeSubpath();
            p.drawPath(l);
            QPainterPath r;
            r.moveTo(15, 7);
            r.lineTo(20, 12);
            r.lineTo(15, 17);
            r.closeSubpath();
            p.drawPath(r);
            break;
        }
        case IconId::FlipV: {
            p.drawLine(QPointF(4, 12), QPointF(20, 12));
            QPainterPath t;
            t.moveTo(7, 9);
            t.lineTo(12, 4);
            t.lineTo(17, 9);
            t.closeSubpath();
            p.drawPath(t);
            QPainterPath b;
            b.moveTo(7, 15);
            b.lineTo(12, 20);
            b.lineTo(17, 15);
            b.closeSubpath();
            p.drawPath(b);
            break;
        }
        case IconId::Opacity: {
            QPainterPath eye;
            eye.moveTo(3.5, 12);
            eye.cubicTo(7, 6.5, 17, 6.5, 20.5, 12);
            eye.cubicTo(17, 17.5, 7, 17.5, 3.5, 12);
            p.drawPath(eye);
            p.drawEllipse(QRectF(9.5, 9.5, 5, 5));
            break;
        }
        case IconId::MouseThrough: {
            p.drawEllipse(QRectF(4.5, 4.5, 15, 15));
            p.drawLine(QPointF(9, 9), QPointF(17, 17));
            p.drawLine(QPointF(14, 17), QPointF(17, 17));
            p.drawLine(QPointF(17, 14), QPointF(17, 17));
            break;
        }
        case IconId::Settings: {
            p.drawEllipse(QRectF(9, 9, 6, 6));
            p.drawEllipse(QRectF(4.5, 4.5, 15, 15));
            break;
        }
        case IconId::Trash: {
            p.drawLine(QPointF(4.5, 6.5), QPointF(19.5, 6.5));
            p.drawLine(QPointF(9.5, 4.5), QPointF(14.5, 4.5));
            p.drawRoundedRect(QRectF(6.5, 6.5, 11, 13), 1.5, 1.5);
            p.drawLine(QPointF(10, 10), QPointF(10, 16));
            p.drawLine(QPointF(14, 10), QPointF(14, 16));
            break;
        }
        case IconId::Thumbnail: {
            p.drawRoundedRect(QRectF(4.5, 4.5, 15, 15), 2.5, 2.5);
            p.drawRoundedRect(QRectF(7, 7, 6.5, 6.5), 1.2, 1.2);
            break;
        }
        case IconId::ScrollCapture: {
            // Left: tall vertical scrolling document strip; Right: downward scroll arrow
            p.drawRoundedRect(QRectF(4.0, 3.5, 10.0, 17.0), 2.0, 2.0);
            p.drawLine(QPointF(6.5, 8.0), QPointF(11.5, 8.0));
            p.drawLine(QPointF(6.5, 12.0), QPointF(11.5, 12.0));
            p.drawLine(QPointF(6.5, 16.0), QPointF(10.0, 16.0));

            p.drawLine(QPointF(18.5, 5.0), QPointF(18.5, 19.0));
            QPainterPath downHead;
            downHead.moveTo(15.8, 16.0);
            downHead.lineTo(18.5, 19.3);
            downHead.lineTo(21.2, 16.0);
            p.drawPath(downHead);
            break;
        }
        case IconId::Record: {
            p.drawEllipse(QRectF(4.5, 4.5, 15, 15));
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawEllipse(QRectF(8.5, 8.5, 7, 7));
            break;
        }
        case IconId::Stop: {
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawRoundedRect(QRectF(6, 6, 12, 12), 2.0, 2.0);
            break;
        }
        case IconId::Pause: {
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawRoundedRect(QRectF(6.5, 5.5, 3.8, 13), 1.0, 1.0);
            p.drawRoundedRect(QRectF(13.7, 5.5, 3.8, 13), 1.0, 1.0);
            break;
        }
        case IconId::Play: {
            QPainterPath tri;
            tri.moveTo(7.5, 5.5);
            tri.lineTo(18.5, 12);
            tri.lineTo(7.5, 18.5);
            tri.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawPath(tri);
            break;
        }
        case IconId::Translate: {
            // Compact "A / 文" bilingual translation glyph
            p.drawLine(QPointF(4.5, 11.5), QPointF(8, 4.5));
            p.drawLine(QPointF(8, 4.5), QPointF(11.5, 11.5));
            p.drawLine(QPointF(5.5, 9.5), QPointF(10.5, 9.5));
            p.drawLine(QPointF(13.5, 11.5), QPointF(19.5, 11.5));
            p.drawLine(QPointF(16.5, 9.5), QPointF(16.5, 11.5));
            p.drawLine(QPointF(14.5, 11.5), QPointF(19, 18.5));
            p.drawLine(QPointF(18.5, 11.5), QPointF(14, 18.5));
            break;
        }
        case IconId::OverlayTranslate: {
            // Stacked card + bilingual glyph representing in-place overlay translation
            p.drawRoundedRect(QRectF(4.0, 4.5, 16.0, 15.0), 2.2, 2.2);
            p.drawLine(QPointF(7.5, 10.0), QPointF(16.5, 10.0));
            p.drawLine(QPointF(12.0, 7.5), QPointF(12.0, 10.0));
            p.drawLine(QPointF(8.5, 10.0), QPointF(15.5, 16.5));
            p.drawLine(QPointF(15.5, 10.0), QPointF(8.5, 16.5));
            break;
        }
        case IconId::Folder: {
            QPainterPath fld;
            fld.moveTo(4, 7);
            fld.lineTo(9.5, 7);
            fld.lineTo(11.5, 9.5);
            fld.lineTo(20, 9.5);
            fld.lineTo(20, 18.5);
            fld.lineTo(4, 18.5);
            fld.closeSubpath();
            p.drawPath(fld);
            break;
        }
        case IconId::Update: {
            p.drawArc(QRectF(4.5, 4.5, 15.0, 15.0), 40 * 16, 260 * 16);
            QPainterPath arrow;
            arrow.moveTo(15.2, 4.2);
            arrow.lineTo(18.6, 7.2);
            arrow.lineTo(14.5, 8.8);
            p.drawPath(arrow);
            p.drawLine(QPointF(12.0, 8.5), QPointF(12.0, 14.5));
            p.drawLine(QPointF(9.6, 12.2), QPointF(12.0, 14.7));
            p.drawLine(QPointF(14.4, 12.2), QPointF(12.0, 14.7));
            break;
        }
        case IconId::Shield: {
            QPainterPath shield;
            shield.moveTo(12.0, 3.8);
            shield.lineTo(18.8, 6.4);
            shield.lineTo(18.8, 12.0);
            shield.cubicTo(18.8, 16.4, 15.5, 19.2, 12.0, 20.6);
            shield.cubicTo(8.5, 19.2, 5.2, 16.4, 5.2, 12.0);
            shield.lineTo(5.2, 6.4);
            shield.closeSubpath();
            p.drawPath(shield);
            p.drawLine(QPointF(9.2, 12.2), QPointF(11.2, 14.2));
            p.drawLine(QPointF(11.2, 14.2), QPointF(15.2, 10.0));
            break;
        }
        case IconId::Crop: {
            // Interlocking crop brackets with subtle overhangs
            p.drawLine(QPointF(7.2, 3.8), QPointF(7.2, 16.8));
            p.drawLine(QPointF(7.2, 16.8), QPointF(20.2, 16.8));
            p.drawLine(QPointF(3.8, 7.2), QPointF(16.8, 7.2));
            p.drawLine(QPointF(16.8, 7.2), QPointF(16.8, 20.2));
            break;
        }
        case IconId::VideoCam: {
            // Rounded camera body + right lens trapezoid
            p.drawRoundedRect(QRectF(3.2, 6.8, 11.8, 10.4), 2.3, 2.3);
            QPainterPath lens;
            lens.moveTo(15.0, 10.2);
            lens.lineTo(20.6, 7.6);
            lens.lineTo(20.6, 16.4);
            lens.lineTo(15.0, 13.8);
            lens.closeSubpath();
            p.drawPath(lens);
            break;
        }
        case IconId::Gif: {
            // Clean monochrome geometric "GIF" glyph strokes
            QPainterPath gPath;
            gPath.moveTo(8.5, 9.0);
            gPath.cubicTo(8.0, 7.7, 6.8, 7.2, 5.6, 7.2);
            gPath.cubicTo(3.6, 7.2, 2.5, 9.0, 2.5, 12.0);
            gPath.cubicTo(2.5, 15.0, 3.6, 16.8, 5.6, 16.8);
            gPath.cubicTo(7.4, 16.8, 8.6, 15.6, 8.6, 13.6);
            gPath.lineTo(8.6, 12.2);
            gPath.lineTo(6.0, 12.2);
            p.drawPath(gPath);

            p.drawLine(QPointF(12.0, 7.4), QPointF(12.0, 16.6));

            p.drawLine(QPointF(15.8, 7.4), QPointF(15.8, 16.6));
            p.drawLine(QPointF(15.8, 7.4), QPointF(21.2, 7.4));
            p.drawLine(QPointF(15.8, 11.9), QPointF(20.0, 11.9));
            break;
        }
    }

    p.restore();
}

class VectorIconEngine final : public QIconEngine {
public:
    VectorIconEngine(IconId id, const QColor& color) : m_id(id), m_color(color) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
        if (!painter || rect.isEmpty()) return;
        QColor c = m_color;
        if (mode == QIcon::Disabled) {
            c.setAlpha(std::max(55, qRound(c.alpha() * 0.42)));
        } else if (mode == QIcon::Selected) {
            c = QColor(255, 255, 255, c.alpha());
        }
        paintVectorIcon(*painter, m_id, c, QRectF(rect));
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        const qreal dpr = std::max<qreal>(1.0, scale);
        const int w = std::max(1, qRound(size.width() * dpr));
        const int h = std::max(1, qRound(size.height() * dpr));
        QPixmap pm(w, h);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(dpr);
        QPainter p(&pm);
        paint(&p, QRect(0, 0, size.width(), size.height()), mode, state);
        return pm;
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = qGuiApp ? std::max<qreal>(1.0, qGuiApp->devicePixelRatio()) : 2.0;
        return scaledPixmap(size, mode, state, dpr);
    }

    QIconEngine* clone() const override {
        return new VectorIconEngine(m_id, m_color);
    }

private:
    IconId m_id;
    QColor m_color;
};

}  // namespace

QPixmap makeIconPixmap(IconId id, const QColor& color, int logicalSize) {
    const qreal dpr = qGuiApp ? std::max<qreal>(1.0, qGuiApp->devicePixelRatio()) : 2.0;
    const int px = std::max(1, qRound(logicalSize * dpr));
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(dpr);

    QPainter p(&pm);
    paintVectorIcon(p, id, color, QRectF(0, 0, logicalSize, logicalSize));
    return pm;
}

QIcon makeIcon(IconId id, const QColor& color, int logicalSize) {
    Q_UNUSED(logicalSize);
    return QIcon(new VectorIconEngine(id, color));
}

QIcon makeMenuTemplateIcon(IconId id, int logicalSize) {
#ifdef Q_OS_MACOS
    QIcon icon;
    for (int scale : {1, 2, 3}) {
        const int px = std::max(1, logicalSize * scale);
        QPixmap pm(px, px);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(static_cast<qreal>(scale));
        QPainter p(&pm);
        paintVectorIcon(p, id, Qt::black, QRectF(0, 0, logicalSize, logicalSize));
        icon.addPixmap(pm);
    }
    icon.setIsMask(true);
    return icon;
#else
    return makeIcon(id, QColor(220, 224, 232), logicalSize);
#endif
}
