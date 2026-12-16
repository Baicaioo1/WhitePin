#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QRect>
#include <QString>
#include <QTimer>
#include <memory>

class MacSwitch;
class QComboBox;
class QLabel;
class QPushButton;
class QWidget;

class RecordSession : public QObject {
    Q_OBJECT

public:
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

signals:
    void recordingFinished(const QString& filePath);
    void recordingFailed(const QString& error);
    void canceled();

private:
    void startRecording();
    void togglePause();
    void stopAndSave();
    void captureFrameTick();
    void updateStatusLabel();
    void onWorkerFinished(bool ok, const QString& path, const QString& err);

    QRect m_physicalRect;
    QRect m_logicalRect;
    QString m_saveDir;
    QString m_format;
    int m_fps = 15;
    bool m_recordCursor = true;

    bool m_recording = false;
    bool m_paused = false;
    bool m_stopping = false;
    qint64 m_pausedAccumMs = 0;
    qint64 m_pauseStartMs = 0;
    int m_capturedFrames = 0;
    QElapsedTimer m_elapsed;
    QTimer m_timer;

    QWidget* m_frameWin = nullptr;
    QWidget* m_barWin = nullptr;
    QComboBox* m_fmtCombo = nullptr;
    QComboBox* m_fpsCombo = nullptr;
    MacSwitch* m_cursorSwitch = nullptr;
    QWidget* m_cursorWrap = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_startBtn = nullptr;
    QPushButton* m_pauseBtn = nullptr;
    QPushButton* m_stopBtn = nullptr;
    QPushButton* m_cancelBtn = nullptr;

    struct EncoderWorker;
    std::unique_ptr<EncoderWorker> m_worker;
};
