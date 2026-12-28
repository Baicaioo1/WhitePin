#include "capture/capture_controller.h"

#include "capture/capture_overlay.h"
#include "pin/card_renderer.h"
#include "platform/win_capture.h"
#include "platform/win_window_style.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QGuiApplication>
#include <QPointer>
#include <QScreen>
#include <QWindow>

CaptureController::CaptureController(
    OcrService* ocrService,
    TranslateService* translateService,
    QObject* parent)
    : QObject(parent), m_ocrService(ocrService), m_translateService(translateService) {}

CaptureController::~CaptureController() {
    cleanupOverlays();
}

void CaptureController::cleanupOverlays() {
    for (CaptureOverlay* ov : m_overlays) {
        if (ov) {
            ov->detachExternalState();
            ov->hide();
            ov->deleteLater();
        }
    }
    m_overlays.clear();
    m_uiaCache.reset();
    m_windows.clear();
}

void CaptureController::cancelCapture() {
    if (m_saveDialogOpen) return;
    cleanupOverlays();
}

bool CaptureController::pinActiveSelection() {
    for (CaptureOverlay* ov : m_overlays) {
        if (ov && ov->hasSelection()) {
            ov->pinCurrentSelection();
            return true;
        }
    }
    return false;
}

void CaptureController::startCapture(
    const QString& saveDir,
    const QString& saveFormat,
    int jpegQuality,
    const QString& ocrLang,
    CaptureIntent intent,
    int cornerRadius,
    const QString& translateDisplayMode,
    const TranslateConfig& translateConfig,
    RecordMode initialRecordMode) {
    if (m_saveDialogOpen) {
        return;
    }
    if (isCapturing()) {
        cancelCapture();
        return;
    }

    m_saveDir = saveDir;
    m_saveFormat = saveFormat.isEmpty() ? QStringLiteral("png") : saveFormat.toLower();
    m_jpegQuality = jpegQuality;

    m_windows = snapshotVisibleWindows(static_cast<uint32_t>(QCoreApplication::applicationPid()));
    const DesktopSnapshot desktop = captureAllMonitors();
    if (desktop.monitors.empty()) {
        return;
    }

    m_uiaCache.reset();
    const QPoint cursorGlobal = QCursor::pos();
    CaptureOverlay* focusOverlay = nullptr;

    CaptureOverlay::Intent ovIntent = CaptureOverlay::Intent::Normal;
    if (intent == CaptureIntent::Scroll) ovIntent = CaptureOverlay::Intent::Scroll;
    else if (intent == CaptureIntent::Record) ovIntent = CaptureOverlay::Intent::Record;
    else if (intent == CaptureIntent::Translate) ovIntent = CaptureOverlay::Intent::Translate;

    for (const MonitorSnapshot& mon : desktop.monitors) {
        auto* ov = new CaptureOverlay(
            mon, &m_windows, &m_uiaCache, m_ocrService, ocrLang, ovIntent,
            cornerRadius, translateDisplayMode, m_translateService, translateConfig, initialRecordMode);

        connect(ov, &CaptureOverlay::cornerRadiusChanged, this, &CaptureController::cornerRadiusChanged);
        connect(ov, &CaptureOverlay::activated, this, [this](CaptureOverlay* active) {
            for (CaptureOverlay* other : m_overlays) {
                if (other && other != active) {
                    other->clearHoverState();
                }
            }
        });
        connect(ov, &CaptureOverlay::selectionStarted, this, [this](CaptureOverlay* active) {
            for (CaptureOverlay* other : m_overlays) {
                if (other && other != active) {
                    other->clearSelection();
                }
            }
        });
        connect(ov, &CaptureOverlay::recordModeChanged, this, [this](RecordMode mode) {
            for (CaptureOverlay* other : m_overlays) {
                if (other) other->setRecordMode(mode);
            }
        });
        connect(ov, &CaptureOverlay::copyAndCloseRequested, this, [this](const QImage& img) {
            QApplication::clipboard()->setImage(img);
            cleanupOverlays();
            emit captureCopied(img);
        });
        connect(ov, &CaptureOverlay::pinAndCloseRequested, this,
                [this](const QImage& img, const QPoint& pos, double dpr) {
                    cleanupOverlays();
                    emit capturePinned(img, pos, dpr);
                });
        connect(ov, &CaptureOverlay::scrollCaptureRequested, this,
                [this](const QRect& phys, const QRect& log, double dpr) {
                    cleanupOverlays();
                    emit scrollCaptureRequested(phys, log, dpr);
                });
        connect(ov, &CaptureOverlay::recordTargetRequested, this,
                [this](const RecordTarget& target) {
                    cleanupOverlays();
                    emit recordTargetRequested(target);
                });
        connect(ov, &CaptureOverlay::windowPickerRequested, this, [this]() {
            cleanupOverlays();
            emit windowPickerRequested();
        });
        connect(ov, &CaptureOverlay::translateImageRequested, this,
                [this](const QImage& baked, const QPoint& anchor) {
                    cleanupOverlays();
                    emit translateImageRequested(baked, anchor);
                });
        connect(ov, &CaptureOverlay::translateTextRequested, this,
                [this](const QString& txt, const QPoint& anchor) {
                    cleanupOverlays();
                    emit translateTextRequested(txt, anchor);
                });
        connect(ov, &CaptureOverlay::saveRequested, this, &CaptureController::handleSaveRequested);
        connect(ov, &CaptureOverlay::cancelRequested, this, &CaptureController::cancelCapture);

        if (mon.logicalRect.contains(cursorGlobal)) {
            focusOverlay = ov;
        }
        m_overlays.push_back(ov);
    }

    if (!focusOverlay && !m_overlays.empty()) {
        focusOverlay = m_overlays.front();
    }

    const QList<QScreen*> screens = QGuiApplication::screens();
    for (size_t i = 0; i < m_overlays.size(); ++i) {
        CaptureOverlay* ov = m_overlays[i];
        const MonitorSnapshot& mon = desktop.monitors[i];
        ov->winId();
        if (QWindow* wh = ov->windowHandle()) {
            for (QScreen* scr : screens) {
                if (scr && scr->geometry() == mon.logicalRect) {
                    wh->setScreen(scr);
                    break;
                }
            }
        }
        prepareCaptureOverlayWindow(ov, mon.logicalRect);
        ov->setGeometry(mon.logicalRect);
        ov->show();
    }

    for (size_t i = 0; i < m_overlays.size(); ++i) {
        CaptureOverlay* ov = m_overlays[i];
        revealCaptureOverlayWindow(ov, desktop.monitors[i].logicalRect, ov == focusOverlay);
        ov->syncOriginOffset();
    }
}

void CaptureController::handleSaveRequested(CaptureOverlay* caller, const QImage& bakedImage) {
    if (m_saveDialogOpen) return;
    m_saveDialogOpen = true;
    QPointer<CaptureOverlay> callerGuard(caller);
    for (CaptureOverlay* ov : m_overlays) {
        if (ov) ov->hide();
    }

    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString dir = m_saveDir.isEmpty() ? QDir::homePath() : m_saveDir;
    QDir().mkpath(dir);
    const QString defaultPath = QDir(dir).filePath(QStringLiteral("WhitePin_%1.%2").arg(ts, m_saveFormat));

    const QString filter = QStringLiteral("PNG 图片 (*.png);;JPEG 图片 (*.jpg *.jpeg);;BMP 位图 (*.bmp)");
    const QString chosen = QFileDialog::getSaveFileName(nullptr, QStringLiteral("保存截图"), defaultPath, filter);
    m_saveDialogOpen = false;

    if (chosen.isEmpty()) {
        // User canceled save: restore capture overlay intact without jitter.
        for (CaptureOverlay* ov : m_overlays) {
            if (!ov) continue;
            prepareCaptureOverlayWindow(ov, ov->monitorLogicalRect());
            ov->show();
        }
        for (CaptureOverlay* ov : m_overlays) {
            if (!ov) continue;
            revealCaptureOverlayWindow(ov, ov->monitorLogicalRect(), ov == callerGuard);
            ov->syncOriginOffset();
        }
        return;
    }

    card_renderer::saveImageFile(bakedImage, chosen, m_jpegQuality);
    cleanupOverlays();
    emit captureSaved(chosen, bakedImage);
}
