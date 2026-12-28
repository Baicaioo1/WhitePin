#include "app/tray_manager.h"

#include "app/updater.h"
#include "platform/platform_permissions.h"
#include "platform/win_window_style.h"
#include "ui/icon_factory.h"
#include "ui/theme.h"

#include <QAction>
#include <QIcon>
#include <QImage>
#include <QKeySequence>
#include <QMenu>
#include <QPixmap>
#include <QStringList>
#include <algorithm>

namespace {

QKeySequence hotkeyToMenuSequence(const QString& hk) {
    const QString trimmed = hk.trimmed();
    if (trimmed.isEmpty()) return {};
#ifdef Q_OS_MACOS
    // Translate WhitePin hotkey tokens to Qt macOS QKeySequence tokens so native NSMenu renders
    // accurate right-aligned macOS glyphs (Cmd -> ⌘, Ctrl -> ⌃, Alt/Opt -> ⌥, Shift -> ⇧).
    const QStringList parts = trimmed.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    QStringList mapped;
    mapped.reserve(parts.size());
    for (const QString& raw : parts) {
        const QString tok = raw.trimmed();
        const QString up = tok.toUpper();
        if (up == QLatin1String("CMD") || up == QLatin1String("COMMAND") || up == QLatin1String("META")) {
            mapped.push_back(QStringLiteral("Ctrl"));
        } else if (up == QLatin1String("CTRL") || up == QLatin1String("CONTROL")) {
            mapped.push_back(QStringLiteral("Meta"));
        } else if (up == QLatin1String("ALT") || up == QLatin1String("OPTION") || up == QLatin1String("OPT")) {
            mapped.push_back(QStringLiteral("Alt"));
        } else if (up == QLatin1String("SHIFT")) {
            mapped.push_back(QStringLiteral("Shift"));
        } else {
            mapped.push_back(tok);
        }
    }
    return QKeySequence::fromString(mapped.join(QLatin1Char('+')), QKeySequence::PortableText);
#else
    return QKeySequence::fromString(trimmed, QKeySequence::PortableText);
#endif
}

void applyMenuShortcut(QAction* act, const QKeySequence& seq) {
    if (!act) return;
    act->setShortcut(seq);
    act->setShortcutContext(Qt::WidgetShortcut);
    act->setShortcutVisibleInContextMenu(true);
}

QColor trayMenuIconTint() {
#ifdef Q_OS_MACOS
    // Neutral adaptive tint for macOS menu bar items (high contrast on light/dark vibrancy menus)
    return QColor(118, 122, 132);
#else
    return QColor(220, 224, 232);
#endif
}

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
    m_tray->setToolTip(QStringLiteral("WhitePin"));

    m_menu = new QMenu();
#ifndef Q_OS_MACOS
    theme::polishDarkMenu(m_menu);
#endif

    const QColor iconTint = trayMenuIconTint();

    // Group 1: Core capture & recording actions (with crisp icons + right-aligned shortcuts)
    m_actCapture = m_menu->addAction(makeIcon(IconId::Select, iconTint, 16), QStringLiteral("截图"), this, &TrayManager::captureRequested);
    m_actTranslateCapture = m_menu->addAction(makeIcon(IconId::Translate, iconTint, 16), QStringLiteral("翻译截图"), this, &TrayManager::translateCaptureRequested);
    m_menu->addAction(makeIcon(IconId::ScrollCapture, iconTint, 16), QStringLiteral("滚动长截图"), this, &TrayManager::scrollCaptureRequested);

    QMenu* recMenu = m_menu->addMenu(makeIcon(IconId::Record, iconTint, 16), QStringLiteral("录屏"));
#ifndef Q_OS_MACOS
    theme::polishDarkMenu(recMenu);
#endif
    recMenu->addAction(makeIcon(IconId::Select, iconTint, 15), QStringLiteral("框选区域录屏"), this, [this]() {
        emit recordRequested(RecordMode::Region);
    });
    recMenu->addAction(makeIcon(IconId::Rect, iconTint, 15), QStringLiteral("App 窗口录屏"), this, [this]() {
        emit recordRequested(RecordMode::Window);
    });
    recMenu->addAction(makeIcon(IconId::Record, theme::kDanger, 15), QStringLiteral("全局全屏录屏"), this, [this]() {
        emit recordRequested(RecordMode::FullScreen);
    });
    m_menu->addAction(makeIcon(IconId::Record, theme::kDanger, 16), QStringLiteral("GIF 录制"), this, &TrayManager::gifRecordRequested);

    m_menu->addSeparator();

    // Group 2: Pin, clipboard & translation tools (clean text alignment + right-aligned shortcuts)
    m_actPin = m_menu->addAction(QStringLiteral("剪贴板贴图"), this, &TrayManager::pinClipboardRequested);
    m_menu->addAction(QStringLiteral("翻译剪贴板内容"), this, &TrayManager::translateClipboardRequested);
    m_actToggle = m_menu->addAction(QStringLiteral("显示 / 隐藏全部贴图"), this, &TrayManager::toggleAllPinsRequested);
    m_actDisableCt = m_menu->addAction(QStringLiteral("解除所有鼠标穿透"), this, &TrayManager::disableClickThroughRequested);
    m_menu->addAction(QStringLiteral("关闭全部贴图"), this, &TrayManager::closeAllPinsRequested);

    m_menu->addSeparator();

    // Group 3: Preferences & system permissions
    m_actSettings = m_menu->addAction(QStringLiteral("设置..."), this, &TrayManager::settingsRequested);
    applyMenuShortcut(m_actSettings, QKeySequence(QKeySequence::Preferences));
#ifdef Q_OS_MACOS
    if (isMacPermissionFlowSupported()) {
        m_menu->addAction(QStringLiteral("系统权限检查..."), this, &TrayManager::macPermissionsRequested);
    }
#endif
#ifdef Q_OS_WIN
    if (!isProcessElevated()) {
        m_menu->addAction(QStringLiteral("以管理员身份重启"), this, &TrayManager::elevateRestartRequested);
    }
#endif

    m_menu->addSeparator();

    // Group 4: Version & updates
    const QString verLabel = QStringLiteral("WhitePin v%1").arg(updater_util::currentVersion());
    m_menu->addAction(verLabel, this, &TrayManager::checkUpdatesRequested);
    m_menu->addAction(QStringLiteral("检查更新..."), this, &TrayManager::checkUpdatesRequested);

    m_menu->addSeparator();

    // Group 5: Quit
    m_menu->addAction(QStringLiteral("退出 WhitePin"), this, &TrayManager::quitRequested);

    m_tray->setContextMenu(m_menu);

#ifndef Q_OS_MACOS
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger) {
            emit captureRequested();
        }
    });
#endif
}

TrayManager::~TrayManager() {
    if (m_tray) m_tray->hide();
    delete m_menu;
}

void TrayManager::show() {
    if (m_tray) m_tray->show();
}

void TrayManager::updateLabels(const AppSettings& s) {
    m_actCapture->setText(QStringLiteral("截图"));
    applyMenuShortcut(m_actCapture, hotkeyToMenuSequence(s.hotkeyCapture));

    m_actTranslateCapture->setText(QStringLiteral("翻译截图"));
    applyMenuShortcut(m_actTranslateCapture, hotkeyToMenuSequence(s.hotkeyTranslateCapture));

    m_actPin->setText(QStringLiteral("剪贴板贴图"));
    applyMenuShortcut(m_actPin, hotkeyToMenuSequence(s.hotkeyPin));

    m_actToggle->setText(QStringLiteral("显示 / 隐藏全部贴图"));
    applyMenuShortcut(m_actToggle, hotkeyToMenuSequence(s.hotkeyTogglePins));

    m_actDisableCt->setText(QStringLiteral("解除所有鼠标穿透"));
    applyMenuShortcut(m_actDisableCt, hotkeyToMenuSequence(s.hotkeyDisableClickThrough));
}

void TrayManager::showMessage(const QString& title, const QString& text, bool warning) {
    if (m_tray && QSystemTrayIcon::supportsMessages()) {
        m_tray->showMessage(title, text, warning ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information, 3500);
    }
}
