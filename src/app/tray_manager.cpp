#include "app/tray_manager.h"

#include "platform/win_window_style.h"
#include "ui/icon_factory.h"
#include "ui/theme.h"

#include <QAction>
#include <QIcon>
#include <QImage>
#include <QMenu>
#include <QPixmap>
#include <algorithm>

namespace {

QIcon makeCrispTrayIcon() {
    QImage src(QStringLiteral(":/app_icon.png"));
    if (src.isNull()) {
        return QIcon(QStringLiteral(":/app_icon.png"));
    }
    src = src.convertToFormat(QImage::Format_ARGB32);

#ifdef Q_OS_MACOS
    // Trim outer transparent shadow margin so the white-tile logo fills the 18pt menu bar crisply.
    int minX = src.width(), minY = src.height(), maxX = -1, maxY = -1;
    for (int y = 0; y < src.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            if (qAlpha(line[x]) > 18) {
                minX = std::min(minX, x);
                minY = std::min(minY, y);
                maxX = std::max(maxX, x);
                maxY = std::max(maxY, y);
            }
        }
    }
    if (maxX > minX && maxY > minY) {
        const int pad = std::max(2, qRound(std::max(maxX - minX, maxY - minY) * 0.04));
        const QRect crop = QRect(minX - pad, minY - pad, maxX - minX + 1 + pad * 2, maxY - minY + 1 + pad * 2)
                               .intersected(src.rect());
        if (crop.isValid() && crop.width() >= 32 && crop.height() >= 32) {
            src = src.copy(crop);
        }
    }
    QIcon icon;
    for (const auto& spec : {std::pair<int, qreal>{18, 1.0}, {22, 1.0}, {36, 2.0}, {44, 2.0}, {54, 3.0}, {66, 3.0}}) {
        QPixmap pm = QPixmap::fromImage(
            src.scaled(spec.first, spec.first, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        pm.setDevicePixelRatio(spec.second);
        icon.addPixmap(pm);
    }
    return icon;
#else
    QIcon icon;
    for (int px : {16, 20, 24, 32, 48, 64}) {
        icon.addPixmap(QPixmap::fromImage(
            src.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    }
    return icon;
#endif
}

}  // namespace

TrayManager::TrayManager(QObject* parent) : QObject(parent) {
    m_tray = new QSystemTrayIcon(makeCrispTrayIcon(), this);
    m_tray->setToolTip(QStringLiteral("WhitePin · 轻量截图与贴图"));

    m_menu = new QMenu();
    theme::polishDarkMenu(m_menu);

    m_actCapture = m_menu->addAction(makeIcon(IconId::Select), QStringLiteral("截图"), this, &TrayManager::captureRequested);
    m_menu->addAction(makeIcon(IconId::ScrollCapture), QStringLiteral("滚动长截图"), this, &TrayManager::scrollCaptureRequested);

    QMenu* recMenu = m_menu->addMenu(makeIcon(IconId::Record, theme::kDanger), QStringLiteral("录屏 / GIF"));
    theme::polishDarkMenu(recMenu);
    recMenu->addAction(makeIcon(IconId::Select), QStringLiteral("框选区域录屏"), this, [this]() {
        emit recordRequested(RecordMode::Region);
    });
    recMenu->addAction(makeIcon(IconId::Rect), QStringLiteral("App 窗口录屏"), this, [this]() {
        emit recordRequested(RecordMode::Window);
    });
    recMenu->addAction(makeIcon(IconId::Record, theme::kDanger), QStringLiteral("全局全屏录屏"), this, [this]() {
        emit recordRequested(RecordMode::FullScreen);
    });

    m_menu->addAction(makeIcon(IconId::Translate, theme::kAccent), QStringLiteral("翻译剪贴板内容"), this, &TrayManager::translateClipboardRequested);
    m_actPin = m_menu->addAction(makeIcon(IconId::Pin), QStringLiteral("剪贴板贴图"), this, &TrayManager::pinClipboardRequested);
    m_menu->addSeparator();
    m_actToggle = m_menu->addAction(QStringLiteral("显示 / 隐藏全部贴图"), this, &TrayManager::toggleAllPinsRequested);
    m_actDisableCt = m_menu->addAction(makeIcon(IconId::MouseThrough), QStringLiteral("解除所有鼠标穿透"), this, &TrayManager::disableClickThroughRequested);
    m_menu->addAction(makeIcon(IconId::Trash), QStringLiteral("关闭全部贴图"), this, &TrayManager::closeAllPinsRequested);
    m_menu->addSeparator();
#ifdef Q_OS_WIN
    if (!isProcessElevated()) {
        m_menu->addAction(makeIcon(IconId::Shield, QColor(255, 179, 64)), QStringLiteral("以管理员身份重启"), this, &TrayManager::elevateRestartRequested);
    }
#endif
    m_menu->addAction(makeIcon(IconId::Update, theme::kAccent), QStringLiteral("检查更新..."), this, &TrayManager::checkUpdatesRequested);
    m_menu->addAction(makeIcon(IconId::Settings), QStringLiteral("偏好设置..."), this, &TrayManager::settingsRequested);
    m_menu->addAction(makeIcon(IconId::Close, theme::kDanger), QStringLiteral("退出 WhitePin"), this, &TrayManager::quitRequested);

    m_tray->setContextMenu(m_menu);

    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger) {
            emit captureRequested();
        }
    });
}

TrayManager::~TrayManager() {
    if (m_tray) m_tray->hide();
    delete m_menu;
}

void TrayManager::show() {
    if (m_tray) m_tray->show();
}

void TrayManager::updateLabels(const AppSettings& s) {
    auto fmt = [](const QString& label, const QString& hk) {
        return hk.isEmpty() ? label : QStringLiteral("%1 (%2)").arg(label, hk);
    };
    m_actCapture->setText(fmt(QStringLiteral("截图"), s.hotkeyCapture));
    m_actPin->setText(fmt(QStringLiteral("剪贴板贴图"), s.hotkeyPin));
    m_actToggle->setText(fmt(QStringLiteral("显示 / 隐藏全部贴图"), s.hotkeyTogglePins));
    m_actDisableCt->setText(fmt(QStringLiteral("解除所有鼠标穿透"), s.hotkeyDisableClickThrough));
}

void TrayManager::showMessage(const QString& title, const QString& text, bool warning) {
    if (m_tray && QSystemTrayIcon::supportsMessages()) {
        m_tray->showMessage(title, text, warning ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information, 3500);
    }
}
