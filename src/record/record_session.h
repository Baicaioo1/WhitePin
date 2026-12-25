#pragma once

#include "record/record_types.h"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPointF>
#include <QPolygonF>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QVector>
#include <memory>
#include <mutex>

class MacSwitch;
class PlatformFrameCapturer;
class QComboBox;
class QLabel;
class QPushButton;
class QToolButton;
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
    int selectedCountdownSeconds() const { return m_countdownSec; }
    int selectedScalePreset() const { return m_scalePreset; }

signals:
    void recordingFinished(const QString& filePath);
    void recordingFailed(const QString& error);
    void canceled();

private:
    struct ClickRipple {
        QPointF pos;
        qint64 startMs = 0;
    };

    void beginStartFlow();
    void startRecordingNow();
    void togglePause();
    void toggleAnnotateMode();
    void clearAnnotations();
    void captureSnapshotFrame();
    void chooseSaveDirectory();
    void stopAndSave();
    void updateStatusLabel();
    void updateClickHighlightState();
    void onWindowBoundsUpdated(const QRect& physRect, const QRect& logRect);
    void onWorkerFinished(bool ok, const QString& path, const QString& err);
    void enterFinishedState(const QString& path);
    QSize computeOutputSize() const;

    RecordTarget m_target;
    QString m_saveDir;
    QString m_format;
    int m_fps = 30;
    bool m_recordCursor = true;
    int m_countdownSec = 0;
    int m_countdownRemaining = 0;
    int m_scalePreset = 0;  // 0=native, 1080=1080p, 720=720p, 50=50%
    bool m_clickHighlight = false;
    bool m_annotateMode = false;

    bool m_recording = false;
    bool m_paused = false;
    bool m_stopping = false;
    bool m_finished = false;
    bool m_prevMouseDown = false;
    QString m_savedFilePath;
    qint64 m_pausedAccumMs = 0;
    qint64 m_pauseStartMs = 0;
    int m_capturedFrames = 0;
    QElapsedTimer m_elapsed;
    QTimer m_statusTimer;
    QTimer m_countdownTimer;
    QTimer m_clickPollTimer;

    mutable std::mutex m_overlayMu;
    QVector<QPolygonF> m_strokes;
    QVector<ClickRipple> m_ripples;
    QImage m_latestFrame;

    QWidget* m_frameWin = nullptr;
    QWidget* m_barWin = nullptr;
    QLabel* m_modeBadge = nullptr;
    QComboBox* m_fmtCombo = nullptr;
    QComboBox* m_fpsCombo = nullptr;
    QComboBox* m_scaleCombo = nullptr;
    QComboBox* m_countdownCombo = nullptr;
    MacSwitch* m_cursorSwitch = nullptr;
    QWidget* m_cursorWrap = nullptr;
    MacSwitch* m_clickHlSwitch = nullptr;
    QWidget* m_clickHlWrap = nullptr;
    QToolButton* m_dirBtn = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_startBtn = nullptr;
    QPushButton* m_annotateBtn = nullptr;
    QPushButton* m_clearDrawBtn = nullptr;
    QPushButton* m_snapFrameBtn = nullptr;
    QPushButton* m_pauseBtn = nullptr;
    QPushButton* m_stopBtn = nullptr;
    QPushButton* m_openVideoBtn = nullptr;
    QPushButton* m_revealDirBtn = nullptr;
    QPushButton* m_copyPathBtn = nullptr;
    QPushButton* m_doneBtn = nullptr;
    QPushButton* m_cancelBtn = nullptr;

    std::unique_ptr<PlatformFrameCapturer> m_capturer;
    struct EncoderWorker;
    std::unique_ptr<EncoderWorker> m_worker;
};
