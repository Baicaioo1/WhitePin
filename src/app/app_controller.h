#pragma once

#include "app/settings.h"
#include "ocr/ocr_worker.h"
#include "record/record_types.h"
#include "translate/overlay_translator.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QVector>

class AppWindowPickerDialog;
class CaptureController;
class MacPermissionDialog;
class OcrService;
class PinManager;
class PinWindow;
class RecordSession;
class ScrollCaptureSession;
class SettingsDialog;
class TranslatePopup;
class TranslateService;
class TrayManager;
class UpdateDialog;
struct UpdateInfo;
class UpdateService;
class WinHotkeyManager;

class AppController : public QObject {
    Q_OBJECT

public:
    explicit AppController(QObject* parent = nullptr);
    ~AppController() override;

    void start(bool launchedFromAutostart = false, bool launchedPostUpdate = false);

private:
    struct PendingOverlayTransJob {
        QPointer<PinWindow> pin;
        QImage baseImage;
        QVector<OcrQtLine> allLines;
        QVector<OcrQtLine> lines;
        QVector<overlay_translator::TranslationBlock> blocks;
        bool compareStacked = false;
    };

    void applySettings(const AppSettings& s, bool showConflicts, bool persist = true);
    void cancelActiveCaptureOrSession();
    void handleCapture();
    void handleTranslateCapture();
    void handleScrollStart();
    void handleRecordStart(RecordMode mode = RecordMode::Region);
    void handlePin();
    void handleTranslateClipboard();
    void handleTranslateText(const QString& text, const QPoint& anchorGlobal);
    void handleTranslateImage(const QImage& image, const QPoint& anchorGlobal);
    void handleTranslateOverlay(
        const QImage& image,
        const QPoint& globalLogicalPos,
        double dpr,
        PinWindow* existingPin = nullptr,
        bool compareStacked = false);
    void startScrollSession(const QRect& physRect, const QRect& logRect, double dpr);
    void startRecordTarget(const RecordTarget& target);
    void openAppWindowPicker();
    void saveImageWithDialog(const QImage& img, const QString& prefix);
    TranslatePopup* ensureTranslatePopup();
    UpdateDialog* ensureUpdateDialog();
    void openSettings();
    void openUpdateDialogManual();
    void showWhatsNewDialog();
    void quitAppForInstaller();
    void showMacPermissionsDialog();
    bool ensureScreenRecordingPermissionOrGuide();
    void runStartupUpdateFlow();
    void onUpdateCheckFinished(quint64 reqId, const UpdateInfo& info);
    void persistAndSyncUpdatePrefs();

    AppSettings m_settings;
    OcrService* m_ocrService = nullptr;
    TranslateService* m_translateService = nullptr;
    UpdateService* m_updateService = nullptr;
    WinHotkeyManager* m_hotkeyMgr = nullptr;
    CaptureController* m_captureMgr = nullptr;
    PinManager* m_pinMgr = nullptr;
    TrayManager* m_trayMgr = nullptr;

    QPointer<SettingsDialog> m_settingsDlg;
    QPointer<UpdateDialog> m_updateDlg;
    QPointer<MacPermissionDialog> m_permDlg;
    QPointer<TranslatePopup> m_translatePopup;
    QPointer<ScrollCaptureSession> m_scrollSession;
    QPointer<RecordSession> m_recordSession;
    QPointer<AppWindowPickerDialog> m_windowPickerDlg;

    quint64 m_pendingUpdateCheckReq = 0;
    bool m_pendingUpdateCheckSilent = false;
    bool m_showWhatsNewIfUpToDate = false;
    bool m_launchedFromAutostart = false;
    bool m_launchedPostUpdate = false;
    quint64 m_pendingDownloadReq = 0;
    quint64 m_pendingTransOcrReq = 0;
    QPoint m_pendingTransAnchor;
    QHash<quint64, PendingOverlayTransJob> m_pendingOverlayOcr;
    QHash<quint64, PendingOverlayTransJob> m_pendingOverlayTrans;
    QString m_pendingRecordFormatOverride;
    QImage m_lastCapturedImage;
};
