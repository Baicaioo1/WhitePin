#include "ui/mac_permission_dialog.h"

#include "platform/platform_permissions.h"
#include "platform/win_window_style.h"
#include "ui/mac_controls.h"
#include "ui/theme.h"

#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QCloseEvent>
#include <QHideEvent>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace {

void applyStatusPillStyle(QLabel* lbl, bool granted) {
    if (!lbl) return;
    if (granted) {
        lbl->setText(QStringLiteral("已授权"));
        lbl->setStyleSheet(QStringLiteral(
            "background-color: rgba(48, 209, 88, 42); color: #30D158; "
            "border: 1px solid rgba(48, 209, 88, 95); border-radius: 4px; "
            "padding: 2px 8px; font-size: 11px; font-weight: 600;"));
    } else {
        lbl->setText(QStringLiteral("未授权"));
        lbl->setStyleSheet(QStringLiteral(
            "background-color: rgba(255, 159, 10, 40); color: #FFB340; "
            "border: 1px solid rgba(255, 159, 10, 95); border-radius: 4px; "
            "padding: 2px 8px; font-size: 11px; font-weight: 600;"));
    }
}

}  // namespace

MacPermissionDialog::MacPermissionDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("WhitePin 系统权限授权"));
    setWindowIcon(QIcon(QStringLiteral(":/app_icon.png")));
    resize(500, 390);
    setMinimumSize(460, 360);
    setStyleSheet(theme::darkDialogQss());

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 16);
    root->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("macOS 系统权限引导"), this);
    title->setStyleSheet(QStringLiteral("color: #F5F7FC; font-size: 16px; font-weight: 700;"));
    auto* sub = new QLabel(
        QStringLiteral("为保证截图采集、4×4px 窗口元素吸附与滚动长截图正常工作，请在系统设置中授权以下权限："),
        this);
    sub->setWordWrap(true);
    sub->setStyleSheet(QStringLiteral("color: #9AA2B2; font-size: 12px;"));
    root->addWidget(title);
    root->addWidget(sub);

    QFrame* card = makeMacCard(this);
    auto* cardLay = new QVBoxLayout(card);
    cardLay->setContentsMargins(0, 4, 0, 4);
    cardLay->setSpacing(0);

    auto makePermRow = [&](
                           const QString& permName,
                           const QString& desc,
                           QLabel** statusOut,
                           QPushButton** reqBtnOut,
                           auto onRequest,
                           auto onOpenSettings) {
        auto* row = new QWidget(card);
        auto* lay = new QHBoxLayout(row);
        lay->setContentsMargins(14, 12, 14, 12);
        lay->setSpacing(10);

        auto* textCol = new QVBoxLayout();
        textCol->setContentsMargins(0, 0, 0, 0);
        textCol->setSpacing(4);
        auto* top = new QHBoxLayout();
        top->setContentsMargins(0, 0, 0, 0);
        top->setSpacing(8);
        auto* nameLbl = new QLabel(permName, row);
        nameLbl->setStyleSheet(QStringLiteral("color: #F5F7FC; font-size: 13px; font-weight: 600;"));
        auto* statusLbl = new QLabel(row);
        *statusOut = statusLbl;
        top->addWidget(nameLbl);
        top->addWidget(statusLbl);
        top->addStretch(1);

        auto* descLbl = new QLabel(desc, row);
        descLbl->setWordWrap(true);
        descLbl->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px;"));
        textCol->addLayout(top);
        textCol->addWidget(descLbl);

        auto* btnCol = new QHBoxLayout();
        btnCol->setContentsMargins(0, 0, 0, 0);
        btnCol->setSpacing(6);
        auto* reqBtn = new QPushButton(QStringLiteral("请求权限"), row);
        *reqBtnOut = reqBtn;
        connect(reqBtn, &QPushButton::clicked, this, onRequest);
        auto* sysBtn = new QPushButton(QStringLiteral("系统设置"), row);
        connect(sysBtn, &QPushButton::clicked, this, onOpenSettings);
        btnCol->addWidget(reqBtn);
        btnCol->addWidget(sysBtn);

        lay->addLayout(textCol, 1);
        lay->addLayout(btnCol);
        return row;
    };

    cardLay->addWidget(makePermRow(
        QStringLiteral("屏幕录制权限（必需）"),
        QStringLiteral("用于全屏截图、区域录屏、滚屏拼接与截图 OCR 识别。"),
        &m_srStatusLabel,
        &m_srReqBtn,
        [this]() {
            requestScreenRecordingPermission();
            openScreenRecordingPrivacySettings();
            refreshStatus();
        },
        []() { openScreenRecordingPrivacySettings(); }));
    cardLay->addWidget(makeHairline(card));
    cardLay->addWidget(makePermRow(
        QStringLiteral("辅助功能权限（推荐）"),
        QStringLiteral("用于智能吸附应用内部控件元素（按钮/输入框）与自动滚轮长截图。"),
        &m_axStatusLabel,
        &m_axReqBtn,
        [this]() {
            requestAccessibilityPermission();
            openAccessibilityPrivacySettings();
            refreshStatus();
        },
        []() { openAccessibilityPrivacySettings(); }));
    root->addWidget(card);

    auto* restartTip = new QLabel(
        QStringLiteral("提示：macOS 在“隐私与安全性 -> 屏幕录制”中勾选 WhitePin 后，通常需要关闭并重新打开 WhitePin 才会立即生效。"),
        this);
    restartTip->setWordWrap(true);
    restartTip->setStyleSheet(QStringLiteral("color: #8F98AD; font-size: 11px; padding: 0 2px;"));
    root->addWidget(restartTip);
    root->addStretch(1);

    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);
    auto* refreshBtn = new QPushButton(QStringLiteral("刷新状态"), this);
    connect(refreshBtn, &QPushButton::clicked, this, &MacPermissionDialog::refreshStatus);
    auto* relaunchBtn = new QPushButton(QStringLiteral("重启应用使权限生效"), this);
    connect(relaunchBtn, &QPushButton::clicked, this, []() {
        if (relaunchElevated()) {
            QApplication::quit();
        }
    });
    auto* doneBtn = new QPushButton(QStringLiteral("完成 / 稍后设置"), this);
    doneBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    connect(doneBtn, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(refreshBtn);
    footer->addWidget(relaunchBtn);
    footer->addStretch(1);
    footer->addWidget(doneBtn);
    root->addLayout(footer);

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(1500);
    connect(m_pollTimer, &QTimer::timeout, this, &MacPermissionDialog::refreshStatus);
    refreshStatus();
}

void MacPermissionDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (!m_styled) {
        m_styled = true;
        applyLiquidGlassBackdrop(this, true);
    }
    activateAppForDialog(this);
    refreshStatus();
    if (m_pollTimer && !m_pollTimer->isActive()) {
        m_pollTimer->start();
    }
}

void MacPermissionDialog::hideEvent(QHideEvent* event) {
    if (m_pollTimer && m_pollTimer->isActive()) {
        m_pollTimer->stop();
    }
    QDialog::hideEvent(event);
}

void MacPermissionDialog::closeEvent(QCloseEvent* event) {
    if (m_pollTimer && m_pollTimer->isActive()) {
        m_pollTimer->stop();
    }
    QDialog::closeEvent(event);
}

void MacPermissionDialog::refreshStatus() {
    const PlatformPermissionStatus st = queryPlatformPermissions();
    applyStatusPillStyle(m_srStatusLabel, st.screenRecording);
    applyStatusPillStyle(m_axStatusLabel, st.accessibility);
    if (m_srReqBtn) m_srReqBtn->setEnabled(!st.screenRecording);
    if (m_axReqBtn) m_axReqBtn->setEnabled(!st.accessibility);
}
