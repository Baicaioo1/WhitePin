#pragma once

#include "record/record_types.h"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QRect>
#include <QString>
#include <QTimer>
#include <memory>

class MacSwitch;
class PlatformFrameCapturer;
class QComboBox;
class QLabel;
class QPushButton;
class QWidget;

class RecordSession : public QObject {
    Q_OBJECT

public:
    explicit RecordSession(
        const RecordTarget& target,
        const QString& saveDir,
        const QString& defaultFormat,
        int defaultFps,
        bool defaultCursor,
        QObject* parent = nullptr);

    RecordSession(
        const QRect& physicalRect,
        const QRect& logicalRect,
        const QString& saveDir,
        const QString& defaultFormat,
        int defaultFps,
        bool defaultCursor,
        QObject* parent = nullptr);
    ~RecordSession() override;

    void showSetup();
    void stopAndDiscard();
    RecordMode mode() const { return m_target.mode; }
    QString selectedFormat() const { return m_format; }
    int selectedFps() const { return m_fps; }

signals:
    void recordingFinished(const QString& filePath);
    void recordingFailed(const QString& error);
    void canceled();

private:
    void startRecording();
    void togglePause();
    void stopAndSave();
    void updateStatusLabel();
    void onWindowBoundsUpdated(const QRect& physRect, const QRect& logRect);
    void onWorkerFinished(bool ok, const QString& path, const QString& err);

    RecordTarget m_target;
    QString m_saveDir;
    QString m_format;
    int m_fps = 30;
    bool m_recordCursor = true;

    bool m_recording = false;
    bool m_paused = false;
    bool m_stopping = false;
    qint64 m_pausedAccumMs = 0;
    qint64 m_pauseStartMs = 0;
    int m_capturedFrames = 0;
    QElapsedTimer m_elapsed;
    QTimer m_statusTimer;

    QWidget* m_frameWin = nullptr;
    QWidget* m_barWin = nullptr;
    QLabel* m_modeBadge = nullptr;
    QComboBox* m_fmtCombo = nullptr;
    QComboBox* m_fpsCombo = nullptr;
    MacSwitch* m_cursorSwitch = nullptr;
    QWidget* m_cursorWrap = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_startBtn = nullptr;
    QPushButton* m_pauseBtn = nullptr;
    QPushButton* m_stopBtn = nullptr;
    QPushButton* m_cancelBtn = nullptr;

    std::unique_ptr<PlatformFrameCapturer> m_capturer;
    struct EncoderWorker;
    std::unique_ptr<EncoderWorker> m_worker;
};
