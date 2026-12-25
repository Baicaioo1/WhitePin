#pragma once

#include "app/update_installer.h"
#include "app/updater.h"

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

class MacSwitch;
class QCloseEvent;
class QFrame;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QWidget;

class UpdateDialog : public QDialog {
    Q_OBJECT

public:
    enum class Mode {
        Checking,
        UpToDate,
        WhatsNew,
        UpdateAvailable,
        Downloading,
        Installing,
        ReadyToInstall,
        PackageDeleted,
        Failed
    };

    explicit UpdateDialog(
        bool autoCheckUpdates,
        bool suppressUpdatePrompts,
        QWidget* parent = nullptr);

    void setCheckingState();
    void setWhatsNewState(const QString& version, const QString& notes, const QString& releaseUrl = {});
    void setCheckResult(const UpdateInfo& info);
    void setRouteStatus(const QString& routeText);
    void setDownloadProgress(qint64 receivedBytes, qint64 totalBytes);
    void setInstallingState(const QString& statusText);
    void setPkgInstallReady(const QString& filePath, const QString& reason);
    void setManualInstallReady(const QString& filePath, const QString& reason);
    void setPackageDeletedState(const QString& fileName, qint64 freedBytes);
    void setDownloadFailed(const QString& error);
    void restoreUpdateAvailable();
    void syncUpdatePreferences(bool autoCheckUpdates, bool suppressUpdatePrompts);
    void setSpentPackages(const QVector<update_installer::CachedPackageItem>& items);
    void setSpentPackagesCleaned(qint64 freedBytes);
    void clearSpentPackages();
    void prepareForAppExit();

    Mode mode() const { return m_mode; }
    QString titleText() const;
    QString subtitleText() const;
    QString notesText() const;
    bool autoCheckChecked() const;
    bool suppressPromptsChecked() const;
    QString primaryButtonText() const;
    bool isSpentBannerVisible() const;
    bool isCleanupNoticeVisible() const;
    QString cleanupNoticeText() const;
    bool isPkgReadyActionsVisible() const;
    void reject() override;

signals:
    void autoCheckChanged(bool enabled);
    void suppressPromptsChanged(bool suppressed);
    void ignoreVersionRequested(const QString& version);
    void recheckRequested();
    void downloadRequested(const UpdateInfo& info);
    void cancelDownloadRequested();
    void deleteDownloadedPackageRequested(const QString& filePath);
    void quitForInstallerRequested();
    void deleteSpentPackagesRequested(const QStringList& filePaths);
    void dismissSpentPackagesRequested(const QStringList& fileNames);

protected:
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void refreshModeUi();
    void refreshSpentBannerUi();

    Mode m_mode = Mode::Checking;
    UpdateInfo m_info;
    QString m_downloadedFilePath;
    QString m_installStatus;
    QString m_routeStatus;
    QString m_manualReason;
    QString m_deletedSummary;
    QString m_cleanupNotice;
    QVector<update_installer::CachedPackageItem> m_spentPackages;
    bool m_isPkgReady = false;
    bool m_styled = false;
    bool m_allowExit = false;

    QLabel* m_titleLabel = nullptr;
    QLabel* m_subtitleLabel = nullptr;
    QLabel* m_badgeLabel = nullptr;

    QFrame* m_spentCard = nullptr;
    QLabel* m_spentTitleLabel = nullptr;
    QLabel* m_spentDetailLabel = nullptr;
    QPushButton* m_spentDeleteBtn = nullptr;
    QPushButton* m_spentRevealBtn = nullptr;
    QPushButton* m_spentDismissBtn = nullptr;

    QFrame* m_cleanupNoticeCard = nullptr;
    QLabel* m_cleanupNoticeLabel = nullptr;

    QFrame* m_notesCard = nullptr;
    QPlainTextEdit* m_notesEdit = nullptr;

    QFrame* m_pkgReadyCard = nullptr;
    QLabel* m_pkgReadyDescLabel = nullptr;
    QLabel* m_pkgPathLabel = nullptr;
    QPushButton* m_revealPkgBtn = nullptr;
    QPushButton* m_deletePkgBtn = nullptr;

    QWidget* m_progressWrap = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_progressLabel = nullptr;

    MacSwitch* m_autoCheckSwitch = nullptr;
    MacSwitch* m_suppressSwitch = nullptr;

    QPushButton* m_quitAppBtn = nullptr;
    QPushButton* m_ignoreBtn = nullptr;
    QPushButton* m_openReleaseBtn = nullptr;
    QPushButton* m_recheckBtn = nullptr;
    QPushButton* m_closeBtn = nullptr;
    QPushButton* m_primaryBtn = nullptr;
};
