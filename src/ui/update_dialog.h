#pragma once

#include "app/updater.h"

#include <QDialog>
#include <QString>

class MacSwitch;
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
    void setDownloadProgress(qint64 receivedBytes, qint64 totalBytes);
    void setDownloadReady(const QString& filePath);
    void setDownloadFailed(const QString& error);
    void syncUpdatePreferences(bool autoCheckUpdates, bool suppressUpdatePrompts);

    Mode mode() const { return m_mode; }
    QString titleText() const;
    QString notesText() const;
    bool autoCheckChecked() const;
    bool suppressPromptsChecked() const;
    QString primaryButtonText() const;

signals:
    void autoCheckChanged(bool enabled);
    void suppressPromptsChanged(bool suppressed);
    void ignoreVersionRequested(const QString& version);
    void recheckRequested();
    void downloadRequested(const UpdateInfo& info);
    void cancelDownloadRequested();

protected:
    void showEvent(QShowEvent* event) override;

private:
    void refreshModeUi();

    Mode m_mode = Mode::Checking;
    UpdateInfo m_info;
    QString m_downloadedFilePath;
    bool m_styled = false;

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
