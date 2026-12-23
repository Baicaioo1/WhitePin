#pragma once

#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QFrame>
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

inline const QColor kBgCanvas(14, 17, 25);
inline const QColor kBgSidebar(18, 22, 33);
inline const QColor kBgCard(26, 31, 46);
inline const QColor kBgPanel(20, 24, 36, 204);
inline const QColor kBgElevated(32, 38, 56, 218);
inline const QColor kBgHover(255, 255, 255, 26);
inline const QColor kBorderSubtle(255, 255, 255, 32);
inline const QColor kBorderSpecular(255, 255, 255, 76);
inline const QColor kAccent(10, 132, 255);      // Apple Blue
inline const QColor kAccentSoft(76, 194, 255);  // Subtle highlight cyan
inline const QColor kSuccess(48, 209, 88);      // Apple Green
inline const QColor kDanger(255, 69, 58);       // Apple Red
inline const QColor kTextPrimary(245, 248, 255);
inline const QColor kTextMuted(154, 165, 188);

inline void paintMacGlassPanel(QPainter& p, const QRectF& rect, qreal radius = 12.0) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF outer = rect.adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal rOuter = std::max<qreal>(4.0, radius);

    // Subtle dark outer halo for separation over bright wallpapers
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 96), 1.0));
    p.drawRoundedRect(outer, rOuter, rOuter);

    const QRectF body = rect.adjusted(1.5, 1.5, -1.5, -1.5);
    const qreal rInner = std::max<qreal>(3.0, rOuter - 1.0);

    // Apple Liquid Glass multi-stop translucent body gradient
    QLinearGradient grad(body.topLeft(), body.bottomLeft());
    grad.setColorAt(0.0, QColor(36, 42, 60, 204));
    grad.setColorAt(0.45, QColor(21, 25, 37, 214));
    grad.setColorAt(1.0, QColor(14, 17, 26, 224));
    p.setBrush(grad);
    p.setPen(QPen(QColor(255, 255, 255, 40), 1.0));
    p.drawRoundedRect(body, rInner, rInner);

    // Clip inner liquid sheen & refractive edge arc
    QPainterPath clip;
    clip.addRoundedRect(body, rInner, rInner);
    p.setClipPath(clip);

    QRadialGradient sheen(QPointF(body.left() + body.width() * 0.24, body.top() + body.height() * 0.08),
                          std::max(body.width() * 0.65, 80.0));
    sheen.setColorAt(0.0, QColor(210, 234, 255, 34));
    sheen.setColorAt(0.55, QColor(140, 196, 255, 10));
    sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(sheen);
    p.drawRect(body);

    // Luminous top refraction rim
    QLinearGradient rimGrad(body.topLeft(), body.topRight());
    rimGrad.setColorAt(0.0, QColor(255, 255, 255, 18));
    rimGrad.setColorAt(0.22, QColor(255, 255, 255, 106));
    rimGrad.setColorAt(0.78, QColor(196, 228, 255, 84));
    rimGrad.setColorAt(1.0, QColor(255, 255, 255, 18));
    p.setPen(QPen(QBrush(rimGrad), 1.1));
    p.drawLine(
        QPointF(body.left() + rInner * 0.65, body.top() + 0.8),
        QPointF(body.right() - rInner * 0.65, body.top() + 0.8));

    // Faint bottom bounce rim
    p.setPen(QPen(QColor(132, 188, 255, 24), 0.9));
    p.drawLine(
        QPointF(body.left() + rInner, body.bottom() - 0.7),
        QPointF(body.right() - rInner, body.bottom() - 0.7));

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
    const QColor canvas(20, 21, 26);
    const QColor base(18, 19, 24);
    const QColor card(30, 32, 40);
    const QColor text(245, 247, 252);
    const QColor muted(143, 152, 173);
    const QColor disabledText(108, 116, 136);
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
    const QColor bg(30, 32, 40);
    const QColor fg(245, 247, 252);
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
            "#WhitePinComboPopup { background-color: #1E2028; border: 1px solid #323644; border-radius: 0px; padding: 2px; }"
            "#WhitePinComboPopup QAbstractItemView { background-color: #1E2028; color: #F5F7FC; "
            "border: none; border-radius: 0px; padding: 2px; outline: none; "
            "selection-background-color: #0A84FF; selection-color: #FFFFFF; }"
            "#WhitePinComboPopup QAbstractItemView::item { min-height: 26px; padding: 3px 10px; border-radius: 4px; }"
            "#WhitePinComboPopup QAbstractItemView::item:selected { background-color: #0A84FF; color: #FFFFFF; }"
            "#WhitePinComboPopup QScrollBar:vertical { background: #1E2028; width: 6px; margin: 2px; }"
            "#WhitePinComboPopup QScrollBar::handle:vertical { background: rgba(255, 255, 255, 42); border-radius: 3px; min-height: 24px; }"
            "#WhitePinComboPopup QScrollBar::add-line:vertical, #WhitePinComboPopup QScrollBar::sub-line:vertical { height: 0px; }"));
    }
}

inline QString darkDialogQss() {
    return QStringLiteral(R"(
        QDialog, QWidget#SettingsRoot, QFileDialog {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                stop:0 #0F131E, stop:0.55 #121724, stop:1 #0E131E);
            color: #F5F8FF;
            font-family: "-apple-system", "PingFang SC", "Helvetica Neue", "Microsoft YaHei UI", "Segoe UI", sans-serif;
            font-size: 13px;
        }
        QPushButton, QComboBox, QSpinBox, QDoubleSpinBox, QSlider, QAbstractButton,
        QKeySequenceEdit, QLineEdit, QPlainTextEdit, QListWidget, QTreeView, QListView {
            outline: none;
        }
        QFrame#SettingsTopBar {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 rgba(255, 255, 255, 18), stop:1 rgba(255, 255, 255, 8));
            border-bottom: 1px solid rgba(255, 255, 255, 26);
        }
        QWidget#SidebarHost {
            background: rgba(255, 255, 255, 6);
            border-right: 1px solid rgba(255, 255, 255, 20);
        }
        QScrollArea {
            background: transparent;
            border: none;
        }
        QScrollArea > QWidget > QWidget {
            background: transparent;
        }
        QFrame#MacCard {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 rgba(255, 255, 255, 15), stop:1 rgba(255, 255, 255, 9));
            border: 1px solid rgba(255, 255, 255, 26);
            border-radius: 12px;
        }
        QListWidget#MacSidebar, QListWidget#MacSubSidebar {
            background-color: transparent;
            border: none;
            padding: 6px 8px;
            outline: none;
        }
        QListWidget#MacSidebar::item, QListWidget#MacSubSidebar::item {
            color: #B4C0D6;
            padding: 7px 11px;
            border-radius: 9px;
            margin: 2px 0;
            font-weight: 500;
            border: 1px solid transparent;
        }
        QListWidget#MacSidebar::item:hover, QListWidget#MacSubSidebar::item:hover {
            background-color: rgba(255, 255, 255, 16);
            border-color: rgba(255, 255, 255, 18);
            color: #F5F8FF;
        }
        QListWidget#MacSidebar::item:selected, QListWidget#MacSubSidebar::item:selected {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                stop:0 rgba(10, 132, 255, 215), stop:1 rgba(56, 172, 255, 195));
            border-color: rgba(186, 228, 255, 120);
            color: #FFFFFF;
            font-weight: 600;
        }
        QLabel {
            color: #ECF2FC;
            background: transparent;
        }
        QLabel#SectionHeader {
            color: #96A5C0;
            font-size: 11px;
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
            background-color: rgba(10, 13, 22, 168);
            color: #F5F8FF;
            border: 1px solid rgba(255, 255, 255, 26);
            border-radius: 8px;
            padding: 4px 10px;
            min-height: 22px;
            selection-background-color: #0A84FF;
        }
        QComboBox {
            background-color: rgba(14, 18, 28, 178);
            color: #F5F8FF;
            border: 1px solid rgba(255, 255, 255, 28);
            border-radius: 8px;
            padding: 4px 26px 4px 10px;
            min-height: 22px;
            selection-background-color: #0A84FF;
        }
        QComboBox:hover {
            background-color: rgba(24, 30, 46, 192);
            border-color: rgba(255, 255, 255, 42);
        }
        QSpinBox, QDoubleSpinBox {
            background-color: rgba(14, 18, 28, 178);
            color: #F5F8FF;
            border: 1px solid rgba(255, 255, 255, 28);
            border-radius: 8px;
            padding: 3px 24px 3px 8px;
            min-height: 22px;
            selection-background-color: #0A84FF;
        }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
            border-color: #38A3FF;
            background-color: rgba(12, 17, 29, 210);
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
            background-color: #161B28;
            border: 1px solid rgba(255, 255, 255, 34);
        }
        QComboBox QAbstractItemView {
            background-color: #161B28;
            color: #F5F8FF;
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
            background-color: rgba(12, 15, 23, 210);
            color: #F5F8FF;
            border: 1px solid rgba(255, 255, 255, 26);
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
            background-color: #191E2D;
            color: #AEB9CF;
            border: none;
            border-right: 1px solid rgba(255, 255, 255, 16);
            border-bottom: 1px solid rgba(255, 255, 255, 16);
            padding: 4px 8px;
        }
        QToolTip {
            background-color: rgba(20, 25, 38, 240);
            color: #F5F8FF;
            border: 1px solid rgba(255, 255, 255, 40);
            border-radius: 7px;
            padding: 5px 9px;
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
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 rgba(255, 255, 255, 24), stop:1 rgba(255, 255, 255, 14));
            color: #F5F8FF;
            border: 1px solid rgba(255, 255, 255, 32);
            border-radius: 9px;
            padding: 5px 14px;
            min-height: 20px;
        }
        QPushButton:hover {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 rgba(255, 255, 255, 36), stop:1 rgba(255, 255, 255, 22));
            border-color: rgba(255, 255, 255, 48);
        }
        QPushButton:pressed {
            background: rgba(255, 255, 255, 12);
        }
        QPushButton:checked {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 rgba(30, 144, 255, 110), stop:1 rgba(10, 112, 232, 92));
            border-color: rgba(110, 204, 255, 190);
            color: #FFFFFF;
            font-weight: 600;
        }
        QPushButton#PrimaryBtn {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 #2B9EFF, stop:1 #0A78F0);
            border: 1px solid rgba(186, 228, 255, 120);
            color: #FFFFFF;
            font-weight: 600;
        }
        QPushButton#PrimaryBtn:hover {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 #44ACFF, stop:1 #1A88FF);
        }
        QPushButton#PrimaryBtn:pressed {
            background: #0868D8;
        }
        QPushButton:disabled {
            background: rgba(255, 255, 255, 8);
            color: #6B768E;
            border-color: rgba(255, 255, 255, 14);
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
            background-color: rgba(20, 24, 36, 232);
            color: #F5F8FF;
            border: 1px solid rgba(255, 255, 255, 38);
            border-radius: 10px;
            padding: 5px;
            outline: none;
            font-family: "-apple-system", "PingFang SC", "Helvetica Neue", "Microsoft YaHei UI", "Segoe UI", sans-serif;
            font-size: 13px;
        }
        QMenu::item {
            padding: 6px 24px 6px 11px;
            border-radius: 7px;
            margin: 1px 0;
        }
        QMenu::item:selected {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #0A84FF, stop:1 #36A6FF);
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
