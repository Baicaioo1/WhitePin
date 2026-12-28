#pragma once

#include "scroll/scroll_stitcher.h"

#include <QImage>
#include <QObject>
#include <QRect>
#include <QTimer>

class MacSwitch;
class QLabel;
class QPushButton;
class QWidget;

struct ScrollCaptureOptions {
    bool autoMode = true;
    QString speed = QStringLiteral("medium");  // "slow" | "medium" | "fast"
    int maxHeight = 24000;
    bool cropSidebars = true;
    bool autoToTop = false;
    bool autoStop = true;
};

class ScrollCaptureSession : public QObject {
    Q_OBJECT

public:
    ScrollCaptureSession(
        const QRect& physicalRect,
        const QRect& logicalRect,
        double dpr,
        int cornerRadius = 0,
        const ScrollCaptureOptions& options = ScrollCaptureOptions(),
        QObject* parent = nullptr);
    ~ScrollCaptureSession() override;

    void start();
    void stopAndCancel();

signals:
    void finishedCopy(const QImage& stitched);
    void finishedPin(const QImage& stitched, const QPoint& logicalPos, double dpr);
    void finishedSave(const QImage& stitched);
    void canceled();

private:
    enum class AutoPhase {
        DetectingTop,
        ScrollingDown,
        Done
    };

    void captureTick();
    void handleDetectTopTick(const QImage& frame);
    void dispatchScrollStep(const QPoint& wheelTarget, bool moveCursor, bool scrollUp = false);
    int tickIntervalMs() const;
    int pixelScrollStep() const;
    void updateHud();
    void toggleAutoMode();
    void pauseAutoMode(const QString& reason);
    void finishWithAction(int actionKind);  // 0=copy, 1=pin, 2=save

    QRect m_physicalRect;
    QRect m_logicalRect;
    double m_dpr = 1.0;
    int m_cornerRadius = 0;
    ScrollCaptureOptions m_options;

    ScrollStitcher m_stitcher;
    bool m_autoMode = true;
    AutoPhase m_phase = AutoPhase::ScrollingDown;
    QImage m_rewindPrevFrame;
    int m_rewindTicks = 0;
    int m_rewindDupStreak = 0;
    int m_scrollNotches = 3;
    int m_scrollPixelStep = 180;
    bool m_useLineWheelFallback = false;
    int m_cursorGraceTicks = 0;
    int m_dupStreak = 0;
    int m_missStreak = 0;
    int m_noProgressStreak = 0;
    int m_captureFailStreak = 0;
    bool m_scrollEnded = false;
    bool m_autoCursorPlaced = false;
    bool m_paneCursorAdjusted = false;
    QPoint m_lastAutoCursorPhys;

    QWidget* m_frameWin = nullptr;
    QWidget* m_hudWin = nullptr;
    QLabel* m_previewLabel = nullptr;
    QLabel* m_statsLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_modeBtn = nullptr;
    MacSwitch* m_cropSideSwitch = nullptr;
    QWidget* m_cropSideRow = nullptr;

    QTimer m_timer;
};
