#include "ui/update_dialog.h"

#include "app/update_installer.h"
#include "platform/win_window_style.h"
#include "ui/mac_controls.h"
#include "ui/theme.h"

#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace {

QWidget* makeToggleRow(const QString& title, MacSwitch* sw, QWidget* parent) {
    auto* row = new QWidget(parent);
    row->setMinimumHeight(44);
    auto* lay = new QHBoxLayout(row);
    lay->setContentsMargins(16, 7, 16, 7);
    lay->setSpacing(12);
    auto* lbl = new QLabel(title, row);
    lbl->setStyleSheet(QStringLiteral("color: #ECECF2; font-size: 14px;"));
    lay->addWidget(lbl, 1);
    lay->addWidget(sw);
    return row;
}

}  // namespace

UpdateDialog::UpdateDialog(
    bool autoCheckUpdates,
    bool suppressUpdatePrompts,
    QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("WhitePin 软件更新"));
    setWindowIcon(QIcon(QStringLiteral(":/app_icon.png")));
    resize(540, 560);
    setMinimumSize(500, 510);
    setStyleSheet(theme::darkDialogQss() + QStringLiteral(
        "QProgressBar { background-color: rgba(10,13,22,180); border: 1px solid rgba(255,255,255,28); "
        "border-radius: 5px; height: 9px; text-align: center; }"
        "QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #0A84FF, stop:1 #5CE1FF); border-radius: 4px; }"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 16);
    root->setSpacing(12);

    // Header: 44x44 WhitePin icon + title/version badge
    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(12);
    auto* iconLbl = new QLabel(this);
    iconLbl->setFixedSize(44, 44);
    const QPixmap rawIcon(QStringLiteral(":/app_icon.png"));
    if (!rawIcon.isNull()) {
        iconLbl->setPixmap(rawIcon.scaled(44, 44, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }

    auto* titleCol = new QVBoxLayout();
    titleCol->setContentsMargins(0, 0, 0, 0);
    titleCol->setSpacing(3);

    auto* titleTopRow = new QHBoxLayout();
    titleTopRow->setContentsMargins(0, 0, 0, 0);
    titleTopRow->setSpacing(8);
    m_titleLabel = new QLabel(QStringLiteral("正在检查更新..."), this);
    m_titleLabel->setStyleSheet(QStringLiteral("color: #F5F7FC; font-size: 18px; font-weight: 700;"));
    m_badgeLabel = new QLabel(this);
    m_badgeLabel->setStyleSheet(QStringLiteral(
        "background-color: rgba(10,132,255,44); color: #63E7FB; "
        "border: 1px solid rgba(99,231,251,90); border-radius: 4px; "
        "padding: 2px 8px; font-size: 11px; font-weight: 600;"));
    titleTopRow->addWidget(m_titleLabel);
    titleTopRow->addWidget(m_badgeLabel);
    titleTopRow->addStretch(1);

    m_subtitleLabel = new QLabel(
        QStringLiteral("当前版本 v%1").arg(updater_util::currentVersion()),
        this);
    m_subtitleLabel->setStyleSheet(QStringLiteral("color: #A4A6B4; font-size: 13px;"));

    titleCol->addLayout(titleTopRow);
    titleCol->addWidget(m_subtitleLabel);
    headerRow->addWidget(iconLbl, 0, Qt::AlignTop);
    headerRow->addLayout(titleCol, 1);
    root->addLayout(headerRow);

    // Release notes card
    QFrame* notesCard = makeMacCard(this);
    auto* notesLay = new QVBoxLayout(notesCard);
    notesLay->setContentsMargins(14, 12, 14, 12);
    notesLay->setSpacing(8);
    auto* notesHdr = new QLabel(QStringLiteral("本次更新内容"), notesCard);
    notesHdr->setObjectName(QStringLiteral("SectionHeader"));
    m_notesEdit = new QPlainTextEdit(notesCard);
    m_notesEdit->setReadOnly(true);
    m_notesEdit->setMinimumHeight(175);
    m_notesEdit->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background-color: #14151B; color: #E7ECF6; "
        "border: 1px solid rgba(255,255,255,16); border-radius: 6px; "
        "padding: 9px 11px; font-size: 13.5px; }"));
    notesLay->addWidget(notesHdr);
    notesLay->addWidget(m_notesEdit, 1);
    root->addWidget(notesCard, 1);

    // Download progress strip
    m_progressWrap = new QWidget(this);
    auto* progLay = new QVBoxLayout(m_progressWrap);
    progLay->setContentsMargins(2, 0, 2, 0);
    progLay->setSpacing(5);
    m_progressBar = new QProgressBar(m_progressWrap);
    m_progressBar->setRange(0, 100);
    m_progressBar->setTextVisible(false);
    m_progressLabel = new QLabel(QStringLiteral("准备下载..."), m_progressWrap);
    m_progressLabel->setStyleSheet(QStringLiteral("color: #9AA2B2; font-size: 12px;"));
    progLay->addWidget(m_progressBar);
    progLay->addWidget(m_progressLabel);
    m_progressWrap->hide();
    root->addWidget(m_progressWrap);

    // Auto-check & Mute switches synced with Settings
    QFrame* prefCard = makeMacCard(this);
    auto* prefLay = new QVBoxLayout(prefCard);
    prefLay->setContentsMargins(0, 2, 0, 2);
    prefLay->setSpacing(0);

    m_autoCheckSwitch = new MacSwitch(prefCard);
    m_autoCheckSwitch->setChecked(autoCheckUpdates);
    connect(m_autoCheckSwitch, &QAbstractButton::toggled, this, &UpdateDialog::autoCheckChanged);

    m_suppressSwitch = new MacSwitch(prefCard);
    m_suppressSwitch->setChecked(suppressUpdatePrompts);
    connect(m_suppressSwitch, &QAbstractButton::toggled, this, &UpdateDialog::suppressPromptsChanged);

    prefLay->addWidget(makeToggleRow(QStringLiteral("自动检查更新"), m_autoCheckSwitch, prefCard));
    prefLay->addWidget(makeHairline(prefCard));
    prefLay->addWidget(makeToggleRow(QStringLiteral("不提示更新"), m_suppressSwitch, prefCard));
    root->addWidget(prefCard);

    auto* prefHint = new QLabel(
        QStringLiteral("开启“不提示更新”后，启动时不会自动弹出新版本或更新内容提示，仍可在“偏好设置 -> 软件更新”手动检查。"),
        this);
    prefHint->setWordWrap(true);
    prefHint->setStyleSheet(QStringLiteral("color: #9A9CA8; font-size: 12.5px; padding: 0 2px;"));
    root->addWidget(prefHint);

    // Action bar
    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);

    m_ignoreBtn = new QPushButton(QStringLiteral("忽略此版本"), this);
    connect(m_ignoreBtn, &QPushButton::clicked, this, [this]() {
        if (!m_info.latestVersion.isEmpty()) {
            emit ignoreVersionRequested(m_info.latestVersion);
        }
        accept();
    });

    m_openReleaseBtn = new QPushButton(QStringLiteral("打开发布页"), this);
    connect(m_openReleaseBtn, &QPushButton::clicked, this, [this]() {
        const QString u = m_info.releaseUrl.isEmpty()
            ? QString::fromUtf8(updater_util::kReleasesListUrl)
            : m_info.releaseUrl;
        QDesktopServices::openUrl(QUrl(u));
    });

    m_recheckBtn = new QPushButton(QStringLiteral("重新检查"), this);
    connect(m_recheckBtn, &QPushButton::clicked, this, &UpdateDialog::recheckRequested);

    m_closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    connect(m_closeBtn, &QPushButton::clicked, this, [this]() {
        if (m_mode == Mode::Installing) {
            return;
        }
        if (m_mode == Mode::Downloading) {
            m_closeBtn->setEnabled(false);
            m_progressLabel->setText(QStringLiteral("正在取消下载..."));
            emit cancelDownloadRequested();
        } else {
            reject();
        }
    });

    m_primaryBtn = new QPushButton(QStringLiteral("立即更新并重启"), this);
    m_primaryBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    connect(m_primaryBtn, &QPushButton::clicked, this, [this]() {
        if (m_mode == Mode::UpdateAvailable) {
            if (!m_info.downloadUrl.isEmpty()) {
                m_mode = Mode::Downloading;
                m_progressBar->setRange(0, 100);
                m_progressBar->setValue(0);
                m_progressLabel->setText(QStringLiteral("正在连接下载服务器..."));
                refreshModeUi();
                emit downloadRequested(m_info);
            } else {
                const QString u = m_info.releaseUrl.isEmpty()
                    ? QString::fromUtf8(updater_util::kReleasesListUrl)
                    : m_info.releaseUrl;
                QDesktopServices::openUrl(QUrl(u));
            }
        } else if (m_mode == Mode::ReadyToInstall) {
            update_installer::openManualTarget(m_downloadedFilePath);
            accept();
        }
    });

    footer->addWidget(m_ignoreBtn);
    footer->addWidget(m_openReleaseBtn);
    footer->addWidget(m_recheckBtn);
    footer->addStretch(1);
    footer->addWidget(m_closeBtn);
    footer->addWidget(m_primaryBtn);
    root->addLayout(footer);

    setCheckingState();
}

void UpdateDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (!m_styled) {
        m_styled = true;
        applyLiquidGlassBackdrop(this, true);
    }
    activateAppForDialog(this);
}

void UpdateDialog::prepareForAppExit() {
    m_allowExit = true;
    hide();
    close();
}

void UpdateDialog::closeEvent(QCloseEvent* event) {
    if (m_mode == Mode::Installing && !m_allowExit) {
        event->ignore();
        return;
    }
    if (m_mode == Mode::Downloading) {
        emit cancelDownloadRequested();
    }
    QDialog::closeEvent(event);
}

void UpdateDialog::reject() {
    if (m_mode == Mode::Installing && !m_allowExit) {
        return;
    }
    if (m_mode == Mode::Downloading) {
        emit cancelDownloadRequested();
    }
    QDialog::reject();
}

void UpdateDialog::setCheckingState() {
    m_mode = Mode::Checking;
    m_info = UpdateInfo{};
    m_downloadedFilePath.clear();
    m_installStatus.clear();
    m_manualReason.clear();
    m_info.currentVersion = updater_util::currentVersion();
    m_info.releaseUrl = QString::fromUtf8(updater_util::kReleasesListUrl);
    m_info.releaseNotes = updater_util::currentReleaseNotes();
    refreshModeUi();
}

void UpdateDialog::setWhatsNewState(const QString& version, const QString& notes, const QString& releaseUrl) {
    m_mode = Mode::WhatsNew;
    m_info = UpdateInfo{};
    m_downloadedFilePath.clear();
    m_installStatus.clear();
    m_manualReason.clear();
    m_info.currentVersion = version.isEmpty() ? updater_util::currentVersion() : version;
    m_info.latestVersion = m_info.currentVersion;
    m_info.releaseNotes = notes.trimmed().isEmpty() ? updater_util::currentReleaseNotes() : notes.trimmed();
    m_info.releaseUrl = releaseUrl.isEmpty()
        ? QString::fromUtf8(updater_util::kReleasesListUrl)
        : releaseUrl;
    refreshModeUi();
}

void UpdateDialog::setCheckResult(const UpdateInfo& info) {
    m_info = info;
    m_downloadedFilePath.clear();
    m_installStatus.clear();
    m_manualReason.clear();
    if (!info.error.isEmpty()) {
        m_mode = Mode::Failed;
    } else if (info.hasUpdate) {
        m_mode = Mode::UpdateAvailable;
    } else {
        m_mode = Mode::UpToDate;
    }
    refreshModeUi();
}

void UpdateDialog::setRouteStatus(const QString& routeText) {
    m_routeStatus = routeText.trimmed();
    if (m_mode == Mode::Downloading && !m_routeStatus.isEmpty()) {
        m_progressLabel->setText(m_routeStatus);
    }
}

void UpdateDialog::setDownloadProgress(qint64 receivedBytes, qint64 totalBytes) {
    if (m_mode != Mode::Downloading) {
        m_mode = Mode::Downloading;
        refreshModeUi();
    }
    const QString prefix = m_routeStatus.isEmpty() ? QString() : (m_routeStatus + QStringLiteral(" · "));
    if (totalBytes > 0) {
        m_progressBar->setRange(0, 100);
        const int pct = static_cast<int>(std::clamp<qint64>((receivedBytes * 100) / totalBytes, 0, 100));
        m_progressBar->setValue(pct);
        const double recMb = static_cast<double>(receivedBytes) / (1024.0 * 1024.0);
        const double totMb = static_cast<double>(totalBytes) / (1024.0 * 1024.0);
        m_progressLabel->setText(
            QStringLiteral("%1%2 MB / %3 MB (%4%)")
                .arg(prefix)
                .arg(recMb, 0, 'f', 1)
                .arg(totMb, 0, 'f', 1)
                .arg(pct));
    } else {
        m_progressBar->setRange(0, 0);
        const double recMb = static_cast<double>(receivedBytes) / (1024.0 * 1024.0);
        m_progressLabel->setText(QStringLiteral("%1已下载 %2 MB...").arg(prefix).arg(recMb, 0, 'f', 1));
    }
}

void UpdateDialog::setInstallingState(const QString& statusText) {
    m_installStatus = statusText;
    m_mode = Mode::Installing;
    refreshModeUi();
}

void UpdateDialog::setManualInstallReady(const QString& filePath, const QString& reason) {
    m_downloadedFilePath = filePath;
    m_manualReason = reason;
    m_mode = Mode::ReadyToInstall;
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(100);
    m_progressLabel->setText(QStringLiteral("安装包位置：%1").arg(QDir::toNativeSeparators(filePath)));
    refreshModeUi();
}

void UpdateDialog::setDownloadFailed(const QString& error) {
    m_mode = Mode::Failed;
    m_info.error = error.isEmpty() ? QStringLiteral("下载或应用更新失败") : error;
    refreshModeUi();
}

void UpdateDialog::restoreUpdateAvailable() {
    m_installStatus.clear();
    m_manualReason.clear();
    if (!m_info.latestVersion.isEmpty() && m_info.hasUpdate) {
        m_mode = Mode::UpdateAvailable;
    } else {
        m_mode = Mode::UpToDate;
    }
    refreshModeUi();
}

void UpdateDialog::syncUpdatePreferences(bool autoCheckUpdates, bool suppressUpdatePrompts) {
    const QSignalBlocker b1(m_autoCheckSwitch);
    const QSignalBlocker b2(m_suppressSwitch);
    m_autoCheckSwitch->setChecked(autoCheckUpdates);
    m_suppressSwitch->setChecked(suppressUpdatePrompts);
}

QString UpdateDialog::titleText() const {
    return m_titleLabel ? m_titleLabel->text() : QString();
}

QString UpdateDialog::subtitleText() const {
    return m_subtitleLabel ? m_subtitleLabel->text() : QString();
}

QString UpdateDialog::notesText() const {
    return m_notesEdit ? m_notesEdit->toPlainText() : QString();
}

bool UpdateDialog::autoCheckChecked() const {
    return m_autoCheckSwitch ? m_autoCheckSwitch->isChecked() : false;
}

bool UpdateDialog::suppressPromptsChecked() const {
    return m_suppressSwitch ? m_suppressSwitch->isChecked() : false;
}

QString UpdateDialog::primaryButtonText() const {
    return m_primaryBtn ? m_primaryBtn->text() : QString();
}

void UpdateDialog::refreshModeUi() {
    const QString curr = m_info.currentVersion.isEmpty()
        ? updater_util::currentVersion()
        : m_info.currentVersion;

    m_ignoreBtn->setVisible(m_mode == Mode::UpdateAvailable);
    m_openReleaseBtn->setVisible(m_mode != Mode::Checking && m_mode != Mode::Installing);
    m_recheckBtn->setVisible(
        m_mode == Mode::UpToDate || m_mode == Mode::WhatsNew || m_mode == Mode::Failed);
    m_progressWrap->setVisible(
        m_mode == Mode::Downloading || m_mode == Mode::Installing || m_mode == Mode::ReadyToInstall);
    m_primaryBtn->setVisible(m_mode == Mode::UpdateAvailable || m_mode == Mode::ReadyToInstall);
    m_closeBtn->setVisible(m_mode != Mode::Installing);
    m_closeBtn->setEnabled(true);

    switch (m_mode) {
        case Mode::Checking:
            m_titleLabel->setText(QStringLiteral("正在检查更新..."));
            m_badgeLabel->setText(QStringLiteral("v%1").arg(curr));
            m_subtitleLabel->setText(QStringLiteral("正在连接 GitHub Releases 获取最新版本信息"));
            m_notesEdit->setPlainText(updater_util::currentReleaseNotes());
            m_closeBtn->setText(QStringLiteral("关闭"));
            break;
        case Mode::UpToDate:
            m_titleLabel->setText(QStringLiteral("当前已是最新版本"));
            m_badgeLabel->setText(QStringLiteral("v%1").arg(curr));
            m_subtitleLabel->setText(QStringLiteral("已安装最新版本 WhitePin v%1").arg(curr));
            m_notesEdit->setPlainText(
                m_info.releaseNotes.trimmed().isEmpty()
                    ? updater_util::currentReleaseNotes()
                    : m_info.releaseNotes.trimmed());
            m_closeBtn->setText(QStringLiteral("完成"));
            break;
        case Mode::WhatsNew:
            m_titleLabel->setText(QStringLiteral("WhitePin 已更新至 v%1").arg(curr));
            m_badgeLabel->setText(QStringLiteral("本次更新"));
            m_subtitleLabel->setText(QStringLiteral("以下是当前版本的主要改进内容"));
            m_notesEdit->setPlainText(
                m_info.releaseNotes.trimmed().isEmpty()
                    ? updater_util::currentReleaseNotes()
                    : m_info.releaseNotes.trimmed());
            m_closeBtn->setText(QStringLiteral("我知道了"));
            break;
        case Mode::UpdateAvailable:
            m_titleLabel->setText(QStringLiteral("发现新版本 v%1").arg(m_info.latestVersion));
            m_badgeLabel->setText(QStringLiteral("v%1 → v%2").arg(curr, m_info.latestVersion));
            m_subtitleLabel->setText(
                m_info.downloadUrl.isEmpty()
                    ? QStringLiteral("请查看本次更新内容并前往发布页下载安装包")
                    : update_installer::describeAutoUpdateMode(m_info.assetName));
            m_notesEdit->setPlainText(
                m_info.releaseNotes.trimmed().isEmpty()
                    ? QStringLiteral("暂无详细更新日志，请点击“打开发布页”查看。")
                    : m_info.releaseNotes.trimmed());
            m_primaryBtn->setText(
                m_info.downloadUrl.isEmpty()
                    ? QStringLiteral("前往下载")
                    : QStringLiteral("立即更新并重启"));
            m_closeBtn->setText(QStringLiteral("稍后再说"));
            break;
        case Mode::Downloading:
            m_titleLabel->setText(QStringLiteral("正在下载更新 v%1").arg(m_info.latestVersion));
            m_badgeLabel->setText(QStringLiteral("下载中"));
            m_subtitleLabel->setText(QStringLiteral("正在应用内下载更新包，完成后将自动替换并重启"));
            m_closeBtn->setText(QStringLiteral("取消下载"));
            break;
        case Mode::Installing: {
            const QString status = m_installStatus.isEmpty()
                ? QStringLiteral("正在准备自动替换并重启 WhitePin...")
                : m_installStatus;
            m_titleLabel->setText(QStringLiteral("正在应用更新 v%1").arg(m_info.latestVersion));
            m_badgeLabel->setText(QStringLiteral("安装中"));
            m_subtitleLabel->setText(status);
            m_progressBar->setRange(0, 0);
            m_progressLabel->setText(status);
            break;
        }
        case Mode::ReadyToInstall:
            m_titleLabel->setText(QStringLiteral("需要手动完成安装"));
            m_badgeLabel->setText(QStringLiteral("手动安装"));
            m_subtitleLabel->setText(
                m_manualReason.isEmpty()
                    ? QStringLiteral("当前环境无法自动替换，请通过下方安装包手动升级")
                    : m_manualReason);
            if (m_downloadedFilePath.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) ||
                m_downloadedFilePath.endsWith(QLatin1String(".pkg"), Qt::CaseInsensitive)) {
                m_primaryBtn->setText(QStringLiteral("运行安装向导"));
            } else if (m_downloadedFilePath.endsWith(QLatin1String(".dmg"), Qt::CaseInsensitive)) {
                m_primaryBtn->setText(QStringLiteral("打开磁盘映像"));
            } else {
                m_primaryBtn->setText(QStringLiteral("打开安装包目录"));
            }
            m_closeBtn->setText(QStringLiteral("关闭"));
            break;
        case Mode::Failed:
            m_titleLabel->setText(QStringLiteral("检查或应用更新失败"));
            m_badgeLabel->setText(QStringLiteral("异常"));
            m_subtitleLabel->setText(m_info.error);
            m_notesEdit->setPlainText(
                QStringLiteral("错误信息：%1\n\n%2")
                    .arg(m_info.error, updater_util::currentReleaseNotes()));
            m_closeBtn->setText(QStringLiteral("关闭"));
            break;
    }
}
