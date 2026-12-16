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
#include <QRectF>
#include <QString>
#include <algorithm>

namespace theme {

inline const QColor kBgCanvas(20, 21, 26);
inline const QColor kBgSidebar(24, 26, 32);
inline const QColor kBgCard(30, 32, 40);
inline const QColor kBgPanel(24, 26, 33, 198);
inline const QColor kBgElevated(36, 38, 48, 214);
inline const QColor kBgHover(255, 255, 255, 22);
inline const QColor kBorderSubtle(255, 255, 255, 28);
inline const QColor kBorderSpecular(255, 255, 255, 44);
inline const QColor kAccent(10, 132, 255);      // Apple Blue
inline const QColor kAccentSoft(76, 194, 255);  // Subtle highlight cyan
inline const QColor kSuccess(48, 209, 88);      // Apple Green
inline const QColor kDanger(255, 69, 58);       // Apple Red
inline const QColor kTextPrimary(245, 247, 252);
inline const QColor kTextMuted(154, 162, 178);

inline void paintMacGlassPanel(QPainter& p, const QRectF& rect, qreal radius = 8.0) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF outer = rect.adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal rOuter = std::max<qreal>(2.0, radius);

    // Crisp outer dark rim for contrast against white backgrounds
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 95), 1.0));
    p.drawRoundedRect(outer, rOuter, rOuter);

    const QRectF body = rect.adjusted(1.5, 1.5, -1.5, -1.5);
    const qreal rInner = std::max<qreal>(2.0, rOuter - 1.0);

    // Lighter frosted glass translucency
    QLinearGradient grad(body.topLeft(), body.bottomLeft());
    grad.setColorAt(0.0, QColor(28, 31, 40, 186));
    grad.setColorAt(1.0, QColor(18, 20, 27, 202));
    p.setBrush(grad);
    p.setPen(QPen(kBorderSubtle, 1.0));
    p.drawRoundedRect(body, rInner, rInner);

    // Subtle top specular highlight edge
    p.setPen(QPen(QColor(255, 255, 255, 42), 1.0));
    p.drawLine(
        QPointF(body.left() + rInner, body.top() + 0.8),
        QPointF(body.right() - rInner, body.top() + 0.8));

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
            background-color: #14151A;
            color: #F5F7FC;
            font-family: "-apple-system", "PingFang SC", "Helvetica Neue", "Microsoft YaHei UI", "Segoe UI", sans-serif;
            font-size: 13px;
        }
        QPushButton, QComboBox, QSpinBox, QDoubleSpinBox, QSlider, QAbstractButton,
        QKeySequenceEdit, QLineEdit, QPlainTextEdit, QListWidget, QTreeView, QListView {
            outline: none;
        }
        QWidget#SidebarHost {
            background-color: #181A20;
            border-right: 1px solid rgba(255, 255, 255, 16);
        }
        QScrollArea {
            background: transparent;
            border: none;
        }
        QScrollArea > QWidget > QWidget {
            background: transparent;
        }
        QFrame#MacCard {
            background-color: #1E2028;
            border: 1px solid rgba(255, 255, 255, 18);
            border-radius: 7px;
        }
        QListWidget#MacSidebar {
            background-color: transparent;
            border: none;
            padding: 6px 8px;
            outline: none;
        }
        QListWidget#MacSidebar::item {
            color: #AEB6C8;
            padding: 6px 10px;
            border-radius: 5px;
            margin: 1px 0;
            font-weight: 500;
        }
        QListWidget#MacSidebar::item:hover {
            background-color: rgba(255, 255, 255, 14);
            color: #F5F7FC;
        }
        QListWidget#MacSidebar::item:selected {
            background-color: #0A84FF;
            color: #FFFFFF;
            font-weight: 600;
        }
        QLabel {
            color: #E9EDF7;
            background: transparent;
        }
        QLabel#SectionHeader {
            color: #8F98AD;
            font-size: 11px;
            font-weight: 600;
            padding-left: 2px;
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
            background-color: #121318;
            color: #F5F7FC;
            border: 1px solid rgba(255, 255, 255, 24);
            border-radius: 5px;
            padding: 4px 10px;
            min-height: 22px;
            selection-background-color: #0A84FF;
        }
        QComboBox {
            background-color: #121318;
            color: #F5F7FC;
            border: 1px solid rgba(255, 255, 255, 24);
            border-radius: 5px;
            padding: 4px 26px 4px 10px;
            min-height: 22px;
            selection-background-color: #0A84FF;
        }
        QSpinBox, QDoubleSpinBox {
            background-color: #121318;
            color: #F5F7FC;
            border: 1px solid rgba(255, 255, 255, 24);
            border-radius: 5px;
            padding: 3px 24px 3px 8px;
            min-height: 22px;
            selection-background-color: #0A84FF;
        }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
            border-color: #0A84FF;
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
            border-left: 1px solid rgba(255, 255, 255, 16);
            border-bottom: 1px solid rgba(255, 255, 255, 10);
            border-top-right-radius: 5px;
            background: rgba(255, 255, 255, 6);
        }
        QSpinBox::down-button, QDoubleSpinBox::down-button {
            subcontrol-origin: border;
            subcontrol-position: bottom right;
            width: 20px;
            border-left: 1px solid rgba(255, 255, 255, 16);
            border-bottom-right-radius: 5px;
            background: rgba(255, 255, 255, 6);
        }
        QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
        QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover {
            background: rgba(255, 255, 255, 18);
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
            background-color: #1E2028;
            border: 1px solid #323644;
        }
        QComboBox QAbstractItemView {
            background-color: #1E2028;
            color: #F5F7FC;
            border: none;
            padding: 2px;
            outline: none;
            selection-background-color: #0A84FF;
        }
        QComboBox QAbstractItemView::item {
            min-height: 26px;
            padding: 3px 10px;
            border-radius: 4px;
        }
        QTreeView, QListView {
            background-color: #121318;
            color: #F5F7FC;
            border: 1px solid #2B2E3A;
            border-radius: 5px;
            outline: none;
            selection-background-color: #0A84FF;
            selection-color: #FFFFFF;
        }
        QTreeView::item, QListView::item {
            min-height: 24px;
            padding: 2px 6px;
        }
        QHeaderView::section {
            background-color: #1B1D26;
            color: #AEB6C8;
            border: none;
            border-right: 1px solid #2B2E3A;
            border-bottom: 1px solid #2B2E3A;
            padding: 4px 8px;
        }
        QToolTip {
            background-color: #1E2028;
            color: #F5F7FC;
            border: 1px solid #323644;
            border-radius: 5px;
            padding: 4px 8px;
        }
        QSlider::groove:horizontal {
            height: 4px;
            background: rgba(255, 255, 255, 26);
            border-radius: 2px;
        }
        QSlider::sub-page:horizontal {
            background: #0A84FF;
            border-radius: 2px;
        }
        QSlider::handle:horizontal {
            width: 14px;
            height: 14px;
            margin: -5px 0;
            border-radius: 7px;
            background: #F5F7FC;
            border: 1px solid rgba(0, 0, 0, 60);
        }
        QPushButton {
            background-color: rgba(255, 255, 255, 14);
            color: #F5F7FC;
            border: 1px solid rgba(255, 255, 255, 22);
            border-radius: 5px;
            padding: 5px 13px;
            min-height: 20px;
        }
        QPushButton:hover {
            background-color: rgba(255, 255, 255, 24);
            border-color: rgba(255, 255, 255, 34);
        }
        QPushButton:checked {
            background-color: rgba(10, 132, 255, 58);
            border-color: #0A84FF;
            color: #FFFFFF;
            font-weight: 600;
        }
        QPushButton#PrimaryBtn {
            background-color: #0A84FF;
            border: 1px solid rgba(255, 255, 255, 32);
            color: #FFFFFF;
            font-weight: 600;
        }
        QPushButton#PrimaryBtn:hover {
            background-color: #2492FF;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 6px;
            margin: 2px;
        }
        QScrollBar::handle:vertical {
            background: rgba(255, 255, 255, 42);
            border-radius: 3px;
            min-height: 24px;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
        }
    )");
}

inline QString darkMenuQss() {
    return QStringLiteral(R"(
        QMenu {
            background-color: rgba(24, 26, 34, 232);
            color: #F2F5FA;
            border: 1px solid #323644;
            border-radius: 6px;
            padding: 4px;
            outline: none;
            font-family: "-apple-system", "PingFang SC", "Helvetica Neue", "Microsoft YaHei UI", "Segoe UI", sans-serif;
            font-size: 13px;
        }
        QMenu::item {
            padding: 5px 22px 5px 10px;
            border-radius: 4px;
            margin: 1px 0;
        }
        QMenu::item:selected {
            background-color: #0A84FF;
            color: #FFFFFF;
        }
        QMenu::item:disabled {
            color: #6B7285;
        }
        QMenu::separator {
            height: 1px;
            background: rgba(255, 255, 255, 18);
            margin: 4px 8px;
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
