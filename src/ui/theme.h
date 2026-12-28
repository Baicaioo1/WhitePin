#pragma once

#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QFrame>
#include <QImage>
#include <QLinearGradient>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QRadialGradient>
#include <QRectF>
#include <QString>
#include <algorithm>

namespace theme {

inline const QColor kBgCanvas(22, 22, 26);
inline const QColor kBgSidebar(26, 26, 31);
inline const QColor kBgCard(32, 32, 38);
inline const QColor kBgPanel(26, 26, 30, 214);
inline const QColor kBgElevated(36, 36, 42, 228);
inline const QColor kBgHover(255, 255, 255, 22);
inline const QColor kBorderSubtle(255, 255, 255, 24);
inline const QColor kBorderSpecular(255, 255, 255, 54);
inline const QColor kAccent(10, 132, 255);      // Apple Blue
inline const QColor kAccentSoft(76, 194, 255);  // Subtle highlight cyan
inline const QColor kSuccess(48, 209, 88);      // Apple Green
inline const QColor kDanger(255, 69, 58);       // Apple Red
inline const QColor kTextPrimary(244, 244, 248);
inline const QColor kTextMuted(154, 156, 168);

inline QString uiFontFamily() {
#ifdef Q_OS_MACOS
    return QStringLiteral("PingFang SC");
#else
    return QStringLiteral("Microsoft YaHei UI");
#endif
}

inline QString monoFontFamily() {
#ifdef Q_OS_MACOS
    return QStringLiteral("Menlo");
#else
    return QStringLiteral("Consolas");
#endif
}

inline void paintSmoothRoundedRect(
    QPainter& p,
    const QRectF& rect,
    qreal radius,
    const QBrush& fill,
    const QColor& borderColor = QColor(),
    qreal borderWidth = 1.0) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    // Inset fill by 1.0px from widget edge so AA fringe never clips at boundaries.
    const QRectF fillRect = rect.adjusted(1.0, 1.0, -1.0, -1.0);
    if (fillRect.width() > 0.0 && fillRect.height() > 0.0) {
        const qreal r = std::clamp<qreal>(radius, 1.0, std::min(fillRect.width(), fillRect.height()) * 0.5);
        if (fill.style() != Qt::NoBrush) {
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(fillRect, r, r);
        }
        if (borderColor.isValid() && borderColor.alpha() > 0 && borderWidth > 0.0) {
            const qreal bw = std::max<qreal>(1.0, borderWidth);
            const QRectF strokeRect = fillRect.adjusted(bw * 0.5, bw * 0.5, -bw * 0.5, -bw * 0.5);
            const qreal rStroke = std::max<qreal>(1.0, r - bw * 0.5);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(borderColor, bw));
            p.drawRoundedRect(strokeRect, rStroke, rStroke);
        }
    }
    p.restore();
}

inline void paintMacGlassPanel(
    QPainter& p,
    const QRectF& rect,
    qreal radius = 7.0,
    const QImage* blurredBackdrop = nullptr,
    const QRectF& backdropSrcRect = QRectF()) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF outer = rect.adjusted(1.0, 1.0, -1.0, -1.0);
    const qreal rOuter = std::max<qreal>(3.0, radius);

    // Separate outer dark hairline inset 1.0px so translucent window edges never clip AA fringe
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 62), 1.0));
    p.drawRoundedRect(outer, rOuter, rOuter);

    const QRectF body = rect.adjusted(1.5, 1.5, -1.5, -1.5);
    const qreal rInner = std::max<qreal>(2.5, rOuter - 0.5);

    QPainterPath clip;
    clip.addRoundedRect(body, rInner, rInner);
    p.save();
    p.setClipPath(clip);
    p.setPen(Qt::NoPen);

    const bool hasBlur = blurredBackdrop && !blurredBackdrop->isNull() &&
                         backdropSrcRect.isValid() && !backdropSrcRect.isEmpty();
    if (hasBlur) {
        p.drawImage(body, *blurredBackdrop, backdropSrcRect);
    }

    // Airy neutral smoked-graphite Liquid Glass glaze (lower opacity for crisp translucency)
    QLinearGradient glaze(body.topLeft(), body.bottomLeft());
    if (hasBlur) {
        glaze.setColorAt(0.0, QColor(28, 28, 34, 124));
        glaze.setColorAt(1.0, QColor(18, 18, 24, 148));
    } else {
        glaze.setColorAt(0.0, QColor(28, 28, 34, 174));
        glaze.setColorAt(1.0, QColor(18, 18, 24, 194));
    }
    p.fillRect(body, glaze);
    p.restore();

    // Clean interior 1.0px luminous rim
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 42), 1.0));
    p.drawRoundedRect(body.adjusted(0.5, 0.5, -0.5, -0.5), std::max<qreal>(2.0, rInner - 0.5), std::max<qreal>(2.0, rInner - 0.5));

    p.restore();
}

inline void paintLiquidGlassPill(QPainter& p, const QRectF& rect, bool active, qreal hoverFactor = 0.0) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal rad = rect.height() * 0.5;
    if (active) {
        QLinearGradient bg(rect.topLeft(), rect.bottomLeft());
        bg.setColorAt(0.0, QColor(42, 152, 255, 224));
        bg.setColorAt(1.0, QColor(10, 114, 238, 232));
        p.setBrush(bg);
        p.setPen(QPen(QColor(180, 225, 255, 128), 1.0));
        p.drawRoundedRect(rect, rad, rad);

        p.setPen(QPen(QColor(255, 255, 255, 110), 1.0));
        p.drawLine(
            QPointF(rect.left() + rad * 0.7, rect.top() + 1.0),
            QPointF(rect.right() - rad * 0.7, rect.top() + 1.0));
    } else if (hoverFactor > 0.01) {
        p.setBrush(QColor(255, 255, 255, qRound(18.0 * hoverFactor)));
        p.setPen(QPen(QColor(255, 255, 255, qRound(26.0 * hoverFactor)), 0.9));
        p.drawRoundedRect(rect, rad, rad);
    }
    p.restore();
}

inline void applyDarkFusionPalette(QApplication& app) {
    QPalette pal;
    const QColor canvas(23, 23, 27);
    const QColor base(20, 20, 24);
    const QColor card(32, 32, 37);
    const QColor text(244, 244, 248);
    const QColor muted(154, 156, 168);
    const QColor disabledText(114, 116, 128);
    const QColor accent(10, 132, 255);

    pal.setColor(QPalette::Window, canvas);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, base);
    pal.setColor(QPalette::AlternateBase, card);
    pal.setColor(QPalette::ToolTipBase, card);
    pal.setColor(QPalette::ToolTipText, text);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Button, card);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::BrightText, Qt::white);
    pal.setColor(QPalette::Link, accent);
    pal.setColor(QPalette::Highlight, accent);
    pal.setColor(QPalette::HighlightedText, Qt::white);
    pal.setColor(QPalette::Light, QColor(44, 48, 61));
    pal.setColor(QPalette::Midlight, QColor(35, 38, 50));
    pal.setColor(QPalette::Dark, QColor(14, 16, 21));
    pal.setColor(QPalette::Mid, QColor(25, 27, 35));
    pal.setColor(QPalette::Shadow, QColor(8, 9, 12));
    pal.setColor(QPalette::PlaceholderText, QColor(125, 134, 155));

    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::HighlightedText, muted);
    app.setPalette(pal);
}

inline void polishDarkCombo(QComboBox* combo) {
    if (!combo) return;
    QAbstractItemView* view = combo->view();
    if (!view) return;

    QPalette pal = view->palette();
    const QColor bg(30, 30, 35);
    const QColor fg(244, 244, 248);
    const QColor accent(10, 132, 255);
    pal.setColor(QPalette::Window, bg);
    pal.setColor(QPalette::Base, bg);
    pal.setColor(QPalette::AlternateBase, bg);
    pal.setColor(QPalette::Text, fg);
    pal.setColor(QPalette::WindowText, fg);
    pal.setColor(QPalette::Highlight, accent);
    pal.setColor(QPalette::HighlightedText, Qt::white);

    if (auto* vf = qobject_cast<QFrame*>(view)) {
        vf->setFrameShape(QFrame::NoFrame);
        vf->setLineWidth(0);
    }
    view->setPalette(pal);
    view->setAutoFillBackground(true);
    if (QWidget* vp = view->viewport()) {
        vp->setPalette(pal);
        vp->setAutoFillBackground(true);
    }

    QWidget* popup = view->window();
    if (popup && popup != combo->window()) {
        popup->setWindowFlags(
            (popup->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) &
            ~Qt::WindowContextHelpButtonHint);
        popup->setAttribute(Qt::WA_TranslucentBackground, false);
        popup->setPalette(pal);
        popup->setAutoFillBackground(true);
        if (auto* pf = qobject_cast<QFrame*>(popup)) {
            pf->setFrameShape(QFrame::NoFrame);
            pf->setLineWidth(0);
        }
        popup->setObjectName(QStringLiteral("WhitePinComboPopup"));
        popup->setStyleSheet(QStringLiteral(
            "#WhitePinComboPopup { background-color: #1E1E23; border: 1px solid #34343B; border-radius: 0px; padding: 2px; }"
            "#WhitePinComboPopup QAbstractItemView { background-color: #1E1E23; color: #F4F4F8; "
            "border: none; border-radius: 0px; padding: 2px; outline: none; "
            "selection-background-color: #0A84FF; selection-color: #FFFFFF; }"
            "#WhitePinComboPopup QAbstractItemView::item { min-height: 26px; padding: 3px 10px; border-radius: 4px; }"
            "#WhitePinComboPopup QAbstractItemView::item:selected { background-color: #0A84FF; color: #FFFFFF; }"
            "#WhitePinComboPopup QScrollBar:vertical { background: #1E1E23; width: 6px; margin: 2px; }"
            "#WhitePinComboPopup QScrollBar::handle:vertical { background: rgba(255, 255, 255, 42); border-radius: 3px; min-height: 24px; }"
            "#WhitePinComboPopup QScrollBar::add-line:vertical, #WhitePinComboPopup QScrollBar::sub-line:vertical { height: 0px; }"));
    }
}

inline QString darkDialogQss() {
    return QStringLiteral(R"(
        QDialog, QWidget#SettingsRoot, QFileDialog {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 #17171B, stop:1 #141418);
            color: #F4F4F8;
            font-family: "-apple-system", "PingFang SC", "Helvetica Neue", "Microsoft YaHei UI", "Segoe UI", sans-serif;
            font-size: 14px;
        }
        QDialog[liquidGlass="true"] {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 rgba(20, 20, 26, 86), stop:1 rgba(14, 14, 20, 108));
        }
        QPushButton, QComboBox, QSpinBox, QDoubleSpinBox, QSlider, QAbstractButton,
        QKeySequenceEdit, QLineEdit, QPlainTextEdit, QListWidget, QTreeView, QListView {
            outline: none;
        }
        QFrame#SettingsTopBar {
            background: rgba(255, 255, 255, 8);
            border-bottom: 1px solid rgba(255, 255, 255, 22);
        }
        QWidget#SidebarHost {
            background: rgba(255, 255, 255, 5);
            border-right: 1px solid rgba(255, 255, 255, 18);
        }
        QScrollArea {
            background: transparent;
            border: none;
        }
        QScrollArea > QWidget > QWidget {
            background: transparent;
        }
        QFrame#MacCard {
            background: transparent;
            border: none;
        }
        QListWidget#MacSidebar, QListWidget#MacSubSidebar {
            background-color: transparent;
            border: none;
            padding: 6px 8px;
            outline: none;
        }
        QListWidget#MacSidebar::item, QListWidget#MacSubSidebar::item {
            color: #B4B6C2;
            padding: 8px 12px;
            border-radius: 7px;
            margin: 2px 0;
            font-size: 13.5px;
            font-weight: 500;
            border: 1px solid transparent;
        }
        QListWidget#MacSidebar::item:hover, QListWidget#MacSubSidebar::item:hover {
            background-color: rgba(255, 255, 255, 14);
            border-color: rgba(255, 255, 255, 14);
            color: #F4F4F8;
        }
        QListWidget#MacSidebar::item:selected, QListWidget#MacSubSidebar::item:selected {
            background: #0A84FF;
            border-color: rgba(255, 255, 255, 44);
            color: #FFFFFF;
            font-weight: 600;
        }
        QLabel {
            color: #ECF2FC;
            background: transparent;
        }
        QLabel#SectionHeader {
            color: #9A9CA8;
            font-size: 12.5px;
            font-weight: 600;
            padding-left: 4px;
        }
        QSpinBox QLineEdit, QDoubleSpinBox QLineEdit, QComboBox QLineEdit {
            background: transparent;
            border: none;
            padding: 0px;
            margin: 0px;
            min-height: 0px;
        }
        QKeySequenceEdit {
            background: transparent;
            border: none;
            padding: 0px;
        }
        QLineEdit, QPlainTextEdit {
            background-color: rgba(18, 18, 24, 96);
            color: #F4F4F8;
            border: 1px solid rgba(255, 255, 255, 28);
            border-radius: 7px;
            padding: 5px 10px;
            font-size: 13.5px;
            min-height: 24px;
            selection-background-color: #0A84FF;
        }
        QComboBox {
            background-color: rgba(24, 24, 30, 106);
            color: #F4F4F8;
            border: 1px solid rgba(255, 255, 255, 30);
            border-radius: 7px;
            padding: 5px 28px 5px 10px;
            font-size: 13.5px;
            min-height: 24px;
            selection-background-color: #0A84FF;
        }
        QComboBox:hover {
            background-color: rgba(34, 34, 40, 144);
            border-color: rgba(255, 255, 255, 46);
        }
        QSpinBox, QDoubleSpinBox {
            background-color: rgba(24, 24, 30, 106);
            color: #F4F4F8;
            border: 1px solid rgba(255, 255, 255, 30);
            border-radius: 7px;
            padding: 4px 24px 4px 9px;
            font-size: 13.5px;
            min-height: 24px;
            selection-background-color: #0A84FF;
        }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
            border-color: #38A3FF;
            background-color: rgba(22, 22, 27, 152);
        }
        QComboBox::drop-down {
            subcontrol-origin: padding;
            subcontrol-position: top right;
            width: 24px;
            border: none;
            background: transparent;
        }
        QComboBox::down-arrow {
            image: url(:/chevron_down.png);
            width: 11px;
            height: 11px;
        }
        QSpinBox::up-button, QDoubleSpinBox::up-button {
            subcontrol-origin: border;
            subcontrol-position: top right;
            width: 20px;
            border-left: 1px solid rgba(255, 255, 255, 18);
            border-bottom: 1px solid rgba(255, 255, 255, 10);
            border-top-right-radius: 8px;
            background: rgba(255, 255, 255, 8);
        }
        QSpinBox::down-button, QDoubleSpinBox::down-button {
            subcontrol-origin: border;
            subcontrol-position: bottom right;
            width: 20px;
            border-left: 1px solid rgba(255, 255, 255, 18);
            border-bottom-right-radius: 8px;
            background: rgba(255, 255, 255, 8);
        }
        QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
        QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover {
            background: rgba(255, 255, 255, 22);
        }
        QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {
            image: url(:/chevron_up.png);
            width: 9px;
            height: 9px;
        }
        QSpinBox::down-arrow, QDoubleSpinBox::down-arrow {
            image: url(:/chevron_down.png);
            width: 9px;
            height: 9px;
        }
        QComboBoxPrivateContainer {
            background-color: #1E1E23;
            border: 1px solid rgba(255, 255, 255, 30);
        }
        QComboBox QAbstractItemView {
            background-color: #1E1E23;
            color: #F4F4F8;
            border: none;
            padding: 3px;
            outline: none;
            selection-background-color: #0A84FF;
        }
        QComboBox QAbstractItemView::item {
            min-height: 26px;
            padding: 3px 10px;
            border-radius: 6px;
        }
        QTreeView, QListView {
            background-color: rgba(20, 20, 24, 220);
            color: #F4F4F8;
            border: 1px solid rgba(255, 255, 255, 24);
            border-radius: 8px;
            outline: none;
            selection-background-color: #0A84FF;
            selection-color: #FFFFFF;
        }
        QTreeView::item, QListView::item {
            min-height: 24px;
            padding: 2px 6px;
        }
        QHeaderView::section {
            background-color: #202026;
            color: #B4B6C2;
            border: none;
            border-right: 1px solid rgba(255, 255, 255, 16);
            border-bottom: 1px solid rgba(255, 255, 255, 16);
            padding: 4px 8px;
        }
        QToolTip {
            background-color: rgba(24, 24, 30, 196);
            color: #F5F8FF;
            border: 1px solid rgba(255, 255, 255, 40);
            border-radius: 7px;
            padding: 5px 10px;
            font-size: 12.5px;
        }
        QSlider::groove:horizontal {
            height: 5px;
            background: rgba(255, 255, 255, 30);
            border-radius: 2.5px;
        }
        QSlider::sub-page:horizontal {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #0A84FF, stop:1 #5AC8FA);
            border-radius: 2.5px;
        }
        QSlider::handle:horizontal {
            width: 16px;
            height: 16px;
            margin: -5.5px 0;
            border-radius: 8px;
            background: #FFFFFF;
            border: 1px solid rgba(0, 0, 0, 52);
        }
        QPushButton {
            outline: none;
            font-size: 13.5px;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 7px;
            margin: 2px;
        }
        QScrollBar::handle:vertical {
            background: rgba(255, 255, 255, 48);
            border-radius: 3.5px;
            min-height: 28px;
        }
        QScrollBar::handle:vertical:hover {
            background: rgba(255, 255, 255, 72);
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
        }
    )");
}

inline QString darkMenuQss() {
    return QStringLiteral(R"(
        QMenu {
            background-color: rgba(26, 26, 32, 194);
            color: #F4F4F8;
            border: 1px solid rgba(255, 255, 255, 38);
            border-radius: 8px;
            padding: 4px;
            outline: none;
            font-family: "-apple-system", "PingFang SC", "Helvetica Neue", "Microsoft YaHei UI", "Segoe UI", sans-serif;
            font-size: 13.5px;
        }
        QMenu::item {
            padding: 6px 24px 6px 11px;
            border-radius: 5px;
            margin: 1px 0;
        }
        QMenu::item:selected {
            background: #0A84FF;
            color: #FFFFFF;
        }
        QMenu::item:disabled {
            color: #6E7A94;
        }
        QMenu::separator {
            height: 1px;
            background: rgba(255, 255, 255, 22);
            margin: 4px 10px;
        }
    )");
}

inline void polishDarkMenu(QMenu* menu) {
    if (!menu) return;
    menu->setWindowFlag(Qt::NoDropShadowWindowHint, true);
    menu->setAttribute(Qt::WA_TranslucentBackground, true);
    menu->setStyleSheet(darkMenuQss());
}

}  // namespace theme
