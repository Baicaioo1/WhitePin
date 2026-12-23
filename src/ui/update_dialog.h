#pragma once

#include "app/updater.h"

#include <QDialog>
#include <QString>

class MacSwitch;
class QCloseEvent;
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
    void setManualInstallReady(const QString& filePath, const QString& reason);
    void setDownloadFailed(const QString& error);
    void restoreUpdateAvailable();
    void syncUpdatePreferences(bool autoCheckUpdates, bool suppressUpdatePrompts);
    void prepareForAppExit();

    Mode mode() const { return m_mode; }
    QString titleText() const;
    QString subtitleText() const;
    QString notesText() const;
    bool autoCheckChecked() const;
    bool suppressPromptsChecked() const;
    QString primaryButtonText() const;
    void reject() override;

signals:
    void autoCheckChanged(bool enabled);
    void suppressPromptsChanged(bool suppressed);
    void ignoreVersionRequested(const QString& version);
    void recheckRequested();
    void downloadRequested(const UpdateInfo& info);
    void cancelDownloadRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void refreshModeUi();

    Mode m_mode = Mode::Checking;
    UpdateInfo m_info;
    QString m_downloadedFilePath;
    QString m_installStatus;
    QString m_routeStatus;
    QString m_manualReason;
    bool m_styled = false;
    bool m_allowExit = false;

    QLabel* m_titleLabel = nullptr;
    QLabel* m_subtitleLabel = nullptr;
    QLabel* m_badgeLabel = nullptr;
    QPlainTextEdit* m_notesEdit = nullptr;

    QWidget* m_progressWrap = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_progressLabel = nullptr;

    MacSwitch* m_autoCheckSwitch = nullptr;
    MacSwitch* m_suppressSwitch = nullptr;

    QPushButton* m_ignoreBtn = nullptr;
    QPushButton* m_openReleaseBtn = nullptr;
    QPushButton* m_recheckBtn = nullptr;
    QPushButton* m_closeBtn = nullptr;
    QPushButton* m_primaryBtn = nullptr;
};
