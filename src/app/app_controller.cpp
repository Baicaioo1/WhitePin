#include "app/app_controller.h"

#include "app/tray_manager.h"
#include "app/updater.h"
#include "capture/capture_controller.h"
#include "ocr/ocr_worker.h"
#include "pin/card_renderer.h"
#include "pin/pin_manager.h"
#include "pin/pin_window.h"
#include "platform/platform_permissions.h"
#include "platform/win_capture.h"
#include "platform/win_hotkey.h"
#include "platform/win_window_style.h"
#include "record/app_window_picker.h"
#include "record/record_session.h"
#include "scroll/scroll_capture_session.h"
#include "translate/overlay_translator.h"
#include "translate/translate_popup.h"
#include "translate/translator.h"
#include "ui/mac_permission_dialog.h"
#include "ui/settings_dialog.h"
#include "ui/update_dialog.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QMimeData>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include "ui/icon_factory.h"
#include "ui/theme.h"

AppController::AppController(QObject* parent) : QObject(parent) {
    m_ocrService = new OcrService(this);
    m_translateService = new TranslateService(this);
    m_updateService = new UpdateService(this);
    m_hotkeyMgr = new WinHotkeyManager(this);
    m_captureMgr = new CaptureController(m_ocrService, m_translateService, this);
    m_pinMgr = new PinManager(m_ocrService, this);
    m_trayMgr = new TrayManager(this);

    connect(m_captureMgr, &CaptureController::captureCopied, this, [this](const QImage& img) {
        m_lastCapturedImage = img;
    });
    connect(m_captureMgr, &CaptureController::capturePinned, this,
            [this](const QImage& img, const QPoint& pos, double dpr) {
                m_lastCapturedImage = img;
                m_pinMgr->pinImage(img, pos, dpr, QString(), true);
            });
    connect(m_captureMgr, &CaptureController::captureSaved, this, [this](const QString&, const QImage& img) {
        m_lastCapturedImage = img;
    });
    connect(m_captureMgr, &CaptureController::scrollCaptureRequested, this, &AppController::startScrollSession);
    connect(m_captureMgr, &CaptureController::recordTargetRequested, this, &AppController::startRecordTarget);
    connect(m_captureMgr, &CaptureController::windowPickerRequested, this, &AppController::openAppWindowPicker);
    connect(m_captureMgr, &CaptureController::recordRequested, this,
            [this](const QRect& phys, const QRect& log, double dpr) {
                startRecordTarget(RecordTarget{RecordMode::Region, phys, log, 0, QString(), dpr});
            });
    connect(m_captureMgr, &CaptureController::cornerRadiusChanged, this, [this](int r) {
        m_settings.captureCornerRadius = std::clamp(r, 0, 48);
        saveAppSettings(m_settings);
        if (m_settingsDlg) {
            m_settingsDlg->setSettings(m_settings);
        }
    });
    connect(m_captureMgr, &CaptureController::translateImageRequested, this, &AppController::handleTranslateImage);
    connect(m_captureMgr, &CaptureController::translateTextRequested, this, &AppController::handleTranslateText);

    connect(m_pinMgr, &PinManager::translateTextRequested, this, &AppController::handleTranslateText);
    connect(m_pinMgr, &PinManager::translateImageRequested, this, &AppController::handleTranslateImage);
    connect(m_pinMgr, &PinManager::translateOverlayRequested, this,
            [this](PinWindow* pin, const QImage& img) {
                handleTranslateOverlay(img, QPoint(), img.devicePixelRatio(), pin);
            });

    connect(m_ocrService, &OcrService::ocrFinished, this, [this](quint64 reqId, const OcrQtResult& res) {
        if (m_pendingOverlayOcr.contains(reqId)) {
            PendingOverlayTransJob job = m_pendingOverlayOcr.take(reqId);
            if (!job.pin) return;
            if (!res.error.isEmpty()) {
                job.pin->setOverlayTranslating(false, res.error);
                return;
            }
            if (res.lines.isEmpty()) {
                job.pin->setOverlayTranslating(false, QStringLiteral("未检测到可翻译的文字"));
                return;
            }
            job.allLines = res.lines;
            TranslateConfig effectiveCfg = TranslateConfig::fromSettings(m_settings);
            job.lines = overlay_translator::filterTranslatableLines(res.lines, effectiveCfg.targetLang);
            if (job.lines.isEmpty()) {
                const QString altLang = overlay_translator::suggestFallbackTargetLang(
                    res.lines, effectiveCfg.targetLang);
                if (!altLang.isEmpty()) {
                    effectiveCfg.targetLang = altLang;
                    job.lines = overlay_translator::filterTranslatableLines(res.lines, altLang);
                }
            }
            if (job.lines.isEmpty()) {
                job.pin->setOverlayTranslating(false, QStringLiteral("未检测到需要翻译的文字"));
                return;
            }
            job.blocks = overlay_translator::buildTranslationBlocks(job.baseImage, job.lines, job.allLines);
            const bool useMarkers = translator_util::isLlmProvider(effectiveCfg.provider);
            const QString packed = overlay_translator::packBlocksForTranslation(job.blocks, useMarkers);
            job.pin->setOverlayTranslating(true, QStringLiteral("正在覆盖翻译 (%1 块/%2 行)...")
                                                     .arg(job.blocks.size())
                                                     .arg(job.lines.size()));
            const quint64 transId = m_translateService->translateAsync(effectiveCfg, packed);
            m_pendingOverlayTrans.insert(transId, std::move(job));
            return;
        }

        if (reqId != m_pendingTransOcrReq || m_pendingTransOcrReq == 0) return;
        m_pendingTransOcrReq = 0;

        TranslatePopup* popup = ensureTranslatePopup();
        if (!res.error.isEmpty()) {
            popup->setOcrError(res.error);
            return;
        }
        if (res.fullText.trimmed().isEmpty()) {
            popup->setOcrError(QStringLiteral("未在图中识别到可翻译的文字"));
            return;
        }
        popup->showAndTranslate(res.fullText, TranslateConfig::fromSettings(m_settings), m_pendingTransAnchor);
    });

    connect(m_translateService, &TranslateService::translateFinished, this,
            [this](quint64 reqId, const TranslateResult& res) {
                if (!m_pendingOverlayTrans.contains(reqId)) return;
                PendingOverlayTransJob job = m_pendingOverlayTrans.take(reqId);
                if (!job.pin) return;
                if (!res.error.isEmpty()) {
                    job.pin->setOverlayTranslating(false, QStringLiteral("翻译失败：%1").arg(res.error));
                    return;
                }
                const QStringList transBlocks = overlay_translator::unpackTranslatedLines(res.translatedText, job.blocks.size());
                const QImage rendered = overlay_translator::renderTranslatedBlocksImage(
                    job.baseImage, job.blocks, transBlocks, job.allLines);
                if (job.compareStacked) {
                    const QImage stacked = overlay_translator::renderCompareStackedImage(job.baseImage, rendered);
                    job.pin->setOverlayTranslationResult(stacked, res.translatedText);
                } else {
                    job.pin->setOverlayTranslationResult(rendered, res.translatedText);
                }
            });

    connect(m_hotkeyMgr, &WinHotkeyManager::hotkeyTriggered, this, [this](const QString& actionId) {
        if (actionId == QLatin1String("capture")) {
            handleCapture();
        } else if (actionId == QLatin1String("translateCapture")) {
            handleTranslateCapture();
        } else if (actionId == QLatin1String("pin")) {
            handlePin();
        } else if (actionId == QLatin1String("togglePins")) {
            m_pinMgr->toggleAllVisible();
        } else if (actionId == QLatin1String("disableClickThrough")) {
            m_pinMgr->disableAllClickThrough();
        }
    });

    connect(m_trayMgr, &TrayManager::captureRequested, this, &AppController::handleCapture);
    connect(m_trayMgr, &TrayManager::translateCaptureRequested, this, &AppController::handleTranslateCapture);
    connect(m_trayMgr, &TrayManager::scrollCaptureRequested, this, &AppController::handleScrollStart);
    connect(m_trayMgr, &TrayManager::recordRequested, this, [this](RecordMode mode) {
        m_pendingRecordFormatOverride.clear();
        handleRecordStart(mode);
    });
    connect(m_trayMgr, &TrayManager::gifRecordRequested, this, [this]() {
        m_pendingRecordFormatOverride = QStringLiteral("gif");
        handleRecordStart(RecordMode::Region);
    });
    connect(m_trayMgr, &TrayManager::translateClipboardRequested, this, &AppController::handleTranslateClipboard);
    connect(m_trayMgr, &TrayManager::pinClipboardRequested, this, &AppController::handlePin);
    connect(m_trayMgr, &TrayManager::toggleAllPinsRequested, m_pinMgr, &PinManager::toggleAllVisible);
    connect(m_trayMgr, &TrayManager::disableClickThroughRequested, m_pinMgr, &PinManager::disableAllClickThrough);
    connect(m_trayMgr, &TrayManager::closeAllPinsRequested, m_pinMgr, &PinManager::closeAll);
    connect(m_trayMgr, &TrayManager::macPermissionsRequested, this, &AppController::showMacPermissionsDialog);
    connect(m_trayMgr, &TrayManager::elevateRestartRequested, this, [this]() {
        if (relaunchElevated()) {
            if (m_updateDlg) m_updateDlg->prepareForAppExit();
            QApplication::exit(0);
        }
    });
    connect(m_trayMgr, &TrayManager::checkUpdatesRequested, this, &AppController::openUpdateDialogManual);
    connect(m_trayMgr, &TrayManager::settingsRequested, this, &AppController::openSettings);
    connect(m_trayMgr, &TrayManager::quitRequested, this, [this]() {
        if (m_updateDlg) m_updateDlg->prepareForAppExit();
        QApplication::exit(0);
    });

    connect(m_updateService, &UpdateService::checkFinished, this, &AppController::onUpdateCheckFinished);
    connect(m_updateService, &UpdateService::routeStatusChanged, this,
            [this](quint64 reqId, const QString& text) {
                if (reqId == m_pendingDownloadReq && m_updateDlg) {
                    m_updateDlg->setRouteStatus(text);
                }
            });
    connect(m_updateService, &UpdateService::downloadProgress, this,
            [this](quint64 reqId, qint64 received, qint64 total) {
                if (reqId == m_pendingDownloadReq && m_updateDlg) {
                    m_updateDlg->setDownloadProgress(received, total);
                }
            });
    connect(m_updateService, &UpdateService::installStatusChanged, this,
            [this](quint64 reqId, const QString& statusText) {
                if (reqId == m_pendingDownloadReq && m_updateDlg) {
                    m_updateDlg->setInstallingState(statusText);
                }
            });
    connect(m_updateService, &UpdateService::updateApplied, this,
            [this](quint64 reqId, const update_installer::InstallResult& res) {
                if (reqId != m_pendingDownloadReq) return;
                m_pendingDownloadReq = 0;
                if (res.outcome == update_installer::InstallOutcome::ScheduledRelaunch) {
                    if (m_updateDlg) {
                        m_updateDlg->setInstallingState(res.message);
                    }
                    cancelActiveCaptureOrSession();
                    QTimer::singleShot(80, this, [this]() {
                        if (m_updateDlg) {
                            m_updateDlg->prepareForAppExit();
                        }
                        if (m_settingsDlg) m_settingsDlg->close();
                        if (m_permDlg) m_permDlg->close();
                        if (m_pinMgr) m_pinMgr->closeAll();
                        QApplication::exit(0);
                    });
                } else if (res.outcome == update_installer::InstallOutcome::PkgReady) {
                    if (m_updateDlg) {
                        m_updateDlg->setPkgInstallReady(res.manualFilePath, res.message);
                        m_updateDlg->show();
                        m_updateDlg->raise();
                        m_updateDlg->activateWindow();
                    }
                    update_installer::openWithInstallerApp(res.manualFilePath);
                } else if (res.outcome == update_installer::InstallOutcome::ManualFallback) {
                    if (m_updateDlg) {
                        m_updateDlg->setManualInstallReady(res.manualFilePath, res.message);
                    }
                    update_installer::openManualTarget(res.manualFilePath);
                } else {
                    if (!m_updateDlg) return;
                    if (res.message == QStringLiteral("已取消下载")) {
                        m_updateDlg->restoreUpdateAvailable();
                    } else {
                        m_updateDlg->setDownloadFailed(res.message);
                    }
                }
            });
}

AppController::~AppController() {
    if (m_ocrService) {
        m_ocrService->disconnect(this);
    }
    if (m_translateService) {
        m_translateService->disconnect(this);
    }
    if (m_updateService) {
        m_updateService->disconnect(this);
    }
    if (m_captureMgr) {
        m_captureMgr->cancelCapture();
    }
    if (m_scrollSession) {
        m_scrollSession->disconnect(this);
        m_scrollSession->stopAndCancel();
        delete m_scrollSession;
        m_scrollSession = nullptr;
    }
    if (m_recordSession) {
        m_recordSession->disconnect(this);
        m_recordSession->stopAndDiscard();
        delete m_recordSession;
        m_recordSession = nullptr;
    }
    if (m_settingsDlg) {
        m_settingsDlg->disconnect(this);
        delete m_settingsDlg;
        m_settingsDlg = nullptr;
    }
    if (m_updateDlg) {
        m_updateDlg->disconnect(this);
        delete m_updateDlg;
        m_updateDlg = nullptr;
    }
    if (m_permDlg) {
        m_permDlg->disconnect(this);
        delete m_permDlg;
        m_permDlg = nullptr;
    }
    if (m_translatePopup) {
        m_translatePopup->hide();
        delete m_translatePopup;
        m_translatePopup = nullptr;
    }
}

void AppController::start(bool launchedFromAutostart, bool launchedPostUpdate) {
    m_launchedFromAutostart = launchedFromAutostart;
    m_launchedPostUpdate = launchedPostUpdate;
    m_settings = loadAppSettings();
    m_trayMgr->show();
    applySettings(m_settings, true, false);

    // Reconcile persisted autostart preference on startup / post-update so updating or moving
    // the app always remembers and refreshes macOS SMAppService / Windows Run / Scheduled Task
    // without popping redundant UAC prompts when the existing path is already current.
    const bool osEnabled = isAutostartEnabled();
    const bool needAutostartSync =
        (m_settings.autostart != osEnabled) ||
        (m_settings.autostart && !isAutostartPathCurrent());
    if (needAutostartSync) {
        QString note;
        syncPlatformAutostart(m_settings.autostart, m_settings.autostartElevated, &note);
        saveAppSettings(m_settings);
    }

    if (isMacPermissionFlowSupported()) {
        const PlatformPermissionStatus st = queryPlatformPermissions();
        if (st.screenRecording) {
            QTimer::singleShot(120, this, []() {
                prewarmScreenCapture();
                const QFont uiFont(theme::uiFontFamily());
                QFontMetrics uiFm(uiFont);
                (void)uiFm.height();
                const QFont monoFont(theme::monoFontFamily());
                QFontMetrics monoFm(monoFont);
                (void)monoFm.height();
                (void)makeIconPixmap(IconId::Rect, Qt::white, 19);
                (void)makeIconPixmap(IconId::Translate, theme::kAccent, 19);
            });
        }
        if (!st.screenRecording || !st.accessibility) {
            QTimer::singleShot(450, this, &AppController::showMacPermissionsDialog);
        }
    }
    QTimer::singleShot(m_launchedFromAutostart ? 1800 : 800, this, &AppController::runStartupUpdateFlow);
}

void AppController::applySettings(const AppSettings& s, bool showConflicts, bool persist) {
    const bool autostartChanged =
        (s.autostart != m_settings.autostart) || (s.autostartElevated != m_settings.autostartElevated);
    m_settings = s;
    if (persist) {
        saveAppSettings(m_settings);
        const bool osOutOfSync =
            (s.autostart != isAutostartEnabled()) || (s.autostart && !isAutostartPathCurrent());
        if (autostartChanged || osOutOfSync) {
            QString note;
            syncPlatformAutostart(s.autostart, s.autostartElevated, &note);
            if (!note.isEmpty()) {
                m_trayMgr->showMessage(QStringLiteral("WhitePin 开机自启"), note, true);
            }
        }
    }
    m_pinMgr->updateSettings(s.saveDir, s.saveFormat, s.jpegQuality, s.pinDoubleClickAction, s.ocrLanguage);
    m_trayMgr->updateLabels(s);
    if (m_translatePopup) {
        m_translatePopup->updateConfig(TranslateConfig::fromSettings(s));
    }

    m_hotkeyMgr->unregisterAll();
    QStringList errors;
    auto reg = [&](const QString& id, const QString& seq) {
        QString err;
        if (!m_hotkeyMgr->registerHotkey(id, seq, &err) && !err.isEmpty()) {
            errors.push_back(err);
        }
    };
    reg(QStringLiteral("capture"), s.hotkeyCapture);
    reg(QStringLiteral("translateCapture"), s.hotkeyTranslateCapture);
    reg(QStringLiteral("pin"), s.hotkeyPin);
    reg(QStringLiteral("togglePins"), s.hotkeyTogglePins);
    reg(QStringLiteral("disableClickThrough"), s.hotkeyDisableClickThrough);

    if (showConflicts && !errors.isEmpty()) {
        m_trayMgr->showMessage(QStringLiteral("WhitePin 快捷键冲突提醒"), errors.join(QLatin1Char('\n')), true);
    }
}

void AppController::cancelActiveCaptureOrSession() {
    if (m_captureMgr->isCapturing()) {
        m_captureMgr->cancelCapture();
    }
    if (m_scrollSession) {
        m_scrollSession->disconnect(this);
        m_scrollSession->stopAndCancel();
        m_scrollSession->deleteLater();
        m_scrollSession = nullptr;
    }
    if (m_recordSession) {
        m_recordSession->disconnect(this);
        m_recordSession->stopAndDiscard();
        m_recordSession->deleteLater();
        m_recordSession = nullptr;
    }
}

void AppController::handleCapture() {
    if (m_scrollSession || m_recordSession) {
        cancelActiveCaptureOrSession();
        return;
    }
    if (!ensureScreenRecordingPermissionOrGuide()) return;
    m_captureMgr->startCapture(
        m_settings.saveDir, m_settings.saveFormat, m_settings.jpegQuality, m_settings.ocrLanguage,
        CaptureController::CaptureIntent::Normal, m_settings.captureCornerRadius,
        m_settings.translateDisplayMode, TranslateConfig::fromSettings(m_settings));
}

void AppController::handleTranslateCapture() {
    if (m_scrollSession || m_recordSession) {
        cancelActiveCaptureOrSession();
        return;
    }
    if (!ensureScreenRecordingPermissionOrGuide()) return;
    m_captureMgr->startCapture(
        m_settings.saveDir, m_settings.saveFormat, m_settings.jpegQuality, m_settings.ocrLanguage,
        CaptureController::CaptureIntent::Translate, m_settings.captureCornerRadius,
        m_settings.translateDisplayMode, TranslateConfig::fromSettings(m_settings));
}

void AppController::handleScrollStart() {
    if (!ensureScreenRecordingPermissionOrGuide()) return;
    cancelActiveCaptureOrSession();
    m_captureMgr->startCapture(
        m_settings.saveDir, m_settings.saveFormat, m_settings.jpegQuality, m_settings.ocrLanguage,
        CaptureController::CaptureIntent::Scroll, m_settings.captureCornerRadius,
        m_settings.translateDisplayMode, TranslateConfig::fromSettings(m_settings));
}

void AppController::handleRecordStart(RecordMode mode) {
    if (!ensureScreenRecordingPermissionOrGuide()) return;
    cancelActiveCaptureOrSession();
    if (mode == RecordMode::Window) {
        openAppWindowPicker();
        return;
    }
    m_captureMgr->startCapture(
        m_settings.saveDir, m_settings.saveFormat, m_settings.jpegQuality, m_settings.ocrLanguage,
        CaptureController::CaptureIntent::Record, m_settings.captureCornerRadius,
        m_settings.translateDisplayMode, TranslateConfig::fromSettings(m_settings), mode);
}

void AppController::openAppWindowPicker() {
    if (!ensureScreenRecordingPermissionOrGuide()) return;
    cancelActiveCaptureOrSession();
    if (m_windowPickerDlg) {
        m_windowPickerDlg->refreshWindows();
        m_windowPickerDlg->raise();
        m_windowPickerDlg->activateWindow();
        activateAppForDialog(m_windowPickerDlg);
        return;
    }
    auto* dlg = new AppWindowPickerDialog();
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(dlg, &AppWindowPickerDialog::windowSelected, this, [this, dlg](const AppWindowInfo& chosen) {
        dlg->hide();
        activateAppWindow(chosen.windowId, chosen.pid);
        const AppWindowInfo picked = chosen;
        QTimer::singleShot(240, this, [this, picked]() {
            QRect phys = picked.physicalRect;
            QRect log = picked.logicalRect;
            QRect livePhys;
            QRect liveLog;
            bool minimized = false;
            if (queryWindowBounds(picked.windowId, &livePhys, &liveLog, &minimized) &&
                !livePhys.isEmpty() && !liveLog.isEmpty()) {
                phys = livePhys;
                log = liveLog;
            }
            const double dpr = (!log.isEmpty() && log.width() > 0)
                ? static_cast<double>(phys.width()) / log.width()
                : (picked.dpr > 0.0 ? picked.dpr : 1.0);
            const QString label = (!picked.appName.isEmpty() && !picked.windowTitle.isEmpty())
                ? QStringLiteral("%1 · %2").arg(picked.appName, picked.windowTitle)
                : (!picked.windowTitle.isEmpty() ? picked.windowTitle : picked.appName);
            startRecordTarget(RecordTarget{RecordMode::Window, phys, log, picked.windowId, label, dpr});
        });
    });
    m_windowPickerDlg = dlg;
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
    activateAppForDialog(dlg);
}

void AppController::handlePin() {
    if (m_captureMgr->isCapturing()) {
        m_captureMgr->pinActiveSelection();
        return;
    }
    m_pinMgr->pinFromClipboard(m_lastCapturedImage);
}

TranslatePopup* AppController::ensureTranslatePopup() {
    if (!m_translatePopup) {
        m_translatePopup = new TranslatePopup(m_translateService);
        m_translatePopup->updateConfig(TranslateConfig::fromSettings(m_settings));
        connect(m_translatePopup, &TranslatePopup::pinTextRequested, this, [this](const QString& txt) {
            const QImage card = card_renderer::renderTextCard(txt);
            m_pinMgr->pinImage(card, QPoint(), card.devicePixelRatio(), txt);
        });
        connect(m_translatePopup, &TranslatePopup::switchToOverlayRequested, this,
                [this](const QImage& img, double dpr) {
                    handleTranslateOverlay(img, QPoint(), dpr, nullptr, false);
                });
        connect(m_translatePopup, &TranslatePopup::switchToCompareRequested, this,
                [this](const QImage& img, double dpr) {
                    handleTranslateOverlay(img, QPoint(), dpr, nullptr, true);
                });
        connect(m_translatePopup, &TranslatePopup::openSettingsRequested, this, &AppController::openSettings);
    }
    return m_translatePopup;
}

void AppController::handleTranslateText(const QString& text, const QPoint& anchorGlobal) {
    TranslatePopup* popup = ensureTranslatePopup();
    popup->setSwitchableSourceImage(QImage(), 1.0);
    popup->showAndTranslate(text, TranslateConfig::fromSettings(m_settings), anchorGlobal);
}

void AppController::handleTranslateImage(const QImage& image, const QPoint& anchorGlobal) {
    if (image.isNull()) return;
    m_pendingTransAnchor = anchorGlobal;
    TranslatePopup* popup = ensureTranslatePopup();
    popup->updateConfig(TranslateConfig::fromSettings(m_settings));
    popup->setSwitchableSourceImage(image, image.devicePixelRatio());
    popup->showPendingOcr(anchorGlobal);
    m_pendingTransOcrReq = m_ocrService->recognizeAsync(image, m_settings.ocrLanguage);
}

void AppController::handleTranslateOverlay(
    const QImage& image,
    const QPoint& globalLogicalPos,
    double dpr,
    PinWindow* existingPin,
    bool compareStacked) {
    if (image.isNull()) return;
    PinWindow* pin = existingPin ? existingPin : m_pinMgr->pinImage(image, globalLogicalPos, dpr);
    if (!pin) return;
    pin->setOverlayTranslating(true, compareStacked
                                         ? QStringLiteral("正在生成对照译文...")
                                         : QStringLiteral("正在识别图中文字..."));
    const quint64 ocrId = m_ocrService->recognizeAsync(image, m_settings.ocrLanguage);
    PendingOverlayTransJob job;
    job.pin = pin;
    job.baseImage = image;
    job.compareStacked = compareStacked;
    m_pendingOverlayOcr.insert(ocrId, std::move(job));
}

void AppController::handleTranslateClipboard() {
    const QClipboard* cb = QApplication::clipboard();
    const QMimeData* mime = cb ? cb->mimeData() : nullptr;
    const QPoint pos = QCursor::pos();

    if (mime && mime->hasText() && !mime->text().trimmed().isEmpty()) {
        handleTranslateText(mime->text().trimmed(), pos);
        return;
    }
    if (mime && mime->hasImage()) {
        const QImage img = cb->image();
        if (!img.isNull()) {
            handleTranslateImage(img, pos);
            return;
        }
    }
    if (!m_lastCapturedImage.isNull()) {
        handleTranslateImage(m_lastCapturedImage, pos);
        return;
    }
    ensureTranslatePopup()->showAndTranslate(QString(), TranslateConfig::fromSettings(m_settings), pos);
}

void AppController::startScrollSession(const QRect& physRect, const QRect& logRect, double dpr) {
    cancelActiveCaptureOrSession();
    ScrollCaptureOptions opts;
    opts.autoMode = (m_settings.scrollMode != QLatin1String("manual"));
    opts.speed = m_settings.scrollSpeed;
    opts.maxHeight = m_settings.scrollMaxHeight;
    opts.cropSidebars = m_settings.scrollCropSidebars;
    opts.autoToTop = m_settings.scrollAutoToTop;
    opts.autoStop = m_settings.scrollAutoStop;
    auto* session = new ScrollCaptureSession(physRect, logRect, dpr, m_settings.captureCornerRadius, opts, this);
    m_scrollSession = session;

    connect(session, &ScrollCaptureSession::finishedCopy, this, [this, session](const QImage& img) {
        m_lastCapturedImage = img;
        session->deleteLater();
        m_scrollSession = nullptr;
        m_trayMgr->showMessage(QStringLiteral("WhitePin 长截图"),
                               QStringLiteral("长截图已复制到剪贴板 (%1 × %2)").arg(img.width()).arg(img.height()));
    });
    connect(session, &ScrollCaptureSession::finishedPin, this,
            [this, session](const QImage& img, const QPoint& pos, double d) {
                m_lastCapturedImage = img;
                session->deleteLater();
                m_scrollSession = nullptr;
                m_pinMgr->pinImage(img, pos, d, QString(), true);
            });
    connect(session, &ScrollCaptureSession::finishedSave, this, [this, session](const QImage& img) {
        m_lastCapturedImage = img;
        session->deleteLater();
        m_scrollSession = nullptr;
        saveImageWithDialog(img, QStringLiteral("WhitePin_Scroll"));
    });
    connect(session, &ScrollCaptureSession::canceled, this, [this, session]() {
        session->deleteLater();
        m_scrollSession = nullptr;
    });

    session->start();
}

void AppController::startRecordTarget(const RecordTarget& target) {
    cancelActiveCaptureOrSession();
    const QString fmt = m_pendingRecordFormatOverride.isEmpty() ? m_settings.recordFormat : m_pendingRecordFormatOverride;
    m_pendingRecordFormatOverride.clear();
    auto* session = new RecordSession(
        target,
        m_settings.saveDir,
        fmt,
        m_settings.recordFps,
        m_settings.recordCursor,
        this);
    m_recordSession = session;

    connect(session, &RecordSession::recordingFinished, this, [this, session](const QString& path) {
        session->deleteLater();
        m_recordSession = nullptr;
        m_trayMgr->showMessage(QStringLiteral("WhitePin 录屏已保存"), QDir::toNativeSeparators(path));
    });
    connect(session, &RecordSession::recordingFailed, this, [this, session](const QString& err) {
        session->deleteLater();
        m_recordSession = nullptr;
        m_trayMgr->showMessage(QStringLiteral("WhitePin 录屏失败"), err, true);
    });
    connect(session, &RecordSession::canceled, this, [this, session]() {
        session->deleteLater();
        m_recordSession = nullptr;
    });

    session->showSetup();
}

void AppController::saveImageWithDialog(const QImage& img, const QString& prefix) {
    if (img.isNull()) return;
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString dir = m_settings.saveDir.isEmpty() ? QDir::homePath() : m_settings.saveDir;
    QDir().mkpath(dir);
    const QString defaultPath = QDir(dir).filePath(QStringLiteral("%1_%2.%3").arg(prefix, ts, m_settings.saveFormat));

    const QString chosen = QFileDialog::getSaveFileName(
        nullptr,
        QStringLiteral("保存图片"),
        defaultPath,
        QStringLiteral("PNG 图片 (*.png);;JPEG 图片 (*.jpg *.jpeg);;BMP 位图 (*.bmp)"));
    if (chosen.isEmpty()) return;
    card_renderer::saveImageFile(img, chosen, m_settings.jpegQuality);
}

void AppController::openSettings() {
    if (m_settingsDlg) {
        m_settingsDlg->raise();
        m_settingsDlg->activateWindow();
        return;
    }
    auto* dlg = new SettingsDialog(m_settings, m_translateService);
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(dlg, &SettingsDialog::settingsApplied, this, [this](const AppSettings& updated) {
        applySettings(updated, true);
        if (m_updateDlg) {
            m_updateDlg->syncUpdatePreferences(m_settings.autoCheckUpdates, m_settings.suppressUpdatePrompts);
        }
    });
    connect(dlg, &SettingsDialog::autostartToggled, this, [this](bool on, bool elevated) {
        m_settings.autostart = on;
        m_settings.autostartElevated = elevated;
        saveAppSettings(m_settings);
        QString note;
        syncPlatformAutostart(on, elevated, &note);
        if (!note.isEmpty()) {
            m_trayMgr->showMessage(QStringLiteral("WhitePin 开机自启"), note, true);
        }
    });
    connect(dlg, &SettingsDialog::checkUpdatesRequested, this, &AppController::openUpdateDialogManual);
    connect(dlg, &SettingsDialog::showWhatsNewRequested, this, &AppController::showWhatsNewDialog);
    connect(dlg, &SettingsDialog::autoCheckToggled, this, [this](bool on) {
        m_settings.autoCheckUpdates = on;
        persistAndSyncUpdatePrefs();
    });
    connect(dlg, &SettingsDialog::suppressPromptsToggled, this, [this](bool on) {
        m_settings.suppressUpdatePrompts = on;
        persistAndSyncUpdatePrefs();
    });
    connect(dlg, &SettingsDialog::ignoredVersionCleared, this, [this]() {
        m_settings.ignoredUpdateVersion.clear();
        persistAndSyncUpdatePrefs();
    });
    connect(dlg, &SettingsDialog::macPermissionsRequested, this, &AppController::showMacPermissionsDialog);
    connect(dlg, &SettingsDialog::elevateRestartRequested, this, [this]() {
        if (relaunchElevated()) {
            if (m_updateDlg) m_updateDlg->prepareForAppExit();
            QApplication::exit(0);
        }
    });
    m_settingsDlg = dlg;
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

UpdateDialog* AppController::ensureUpdateDialog() {
    if (!m_updateDlg) {
        auto* dlg = new UpdateDialog(m_settings.autoCheckUpdates, m_settings.suppressUpdatePrompts);
        dlg->setAttribute(Qt::WA_DeleteOnClose, true);
        connect(dlg, &UpdateDialog::autoCheckChanged, this, [this](bool on) {
            m_settings.autoCheckUpdates = on;
            persistAndSyncUpdatePrefs();
        });
        connect(dlg, &UpdateDialog::suppressPromptsChanged, this, [this](bool on) {
            m_settings.suppressUpdatePrompts = on;
            persistAndSyncUpdatePrefs();
        });
        connect(dlg, &UpdateDialog::ignoreVersionRequested, this, [this](const QString& ver) {
            m_settings.ignoredUpdateVersion = ver.trimmed();
            persistAndSyncUpdatePrefs();
        });
        connect(dlg, &UpdateDialog::recheckRequested, this, &AppController::openUpdateDialogManual);
        connect(dlg, &UpdateDialog::downloadRequested, this, [this](const UpdateInfo& info) {
            if (!info.downloadUrl.isEmpty()) {
                m_pendingDownloadReq = m_updateService->downloadAndInstallAsync(
                    info.downloadUrl, info.assetName, m_settings.updateMirrorMode,
                    info.expectedSha256, info.sha256Url, info.latestVersion, info.assetSize);
            }
        });
        connect(dlg, &UpdateDialog::cancelDownloadRequested, m_updateService, &UpdateService::cancelDownload);
        connect(dlg, &UpdateDialog::deleteDownloadedPackageRequested, this, [this](const QString& filePath) {
            const qint64 freed = update_installer::deletePackageFiles({filePath});
            update_installer::clearPendingUpdatedVersion();
            if (m_updateDlg) {
                m_updateDlg->setPackageDeletedState(QFileInfo(filePath).fileName(), freed);
            }
        });
        connect(dlg, &UpdateDialog::quitForInstallerRequested, this, &AppController::quitAppForInstaller);
        connect(dlg, &UpdateDialog::deleteSpentPackagesRequested, this, [this](const QStringList& filePaths) {
            const qint64 freed = update_installer::deletePackageFiles(filePaths);
            update_installer::clearDismissedCleanupPackageNames();
            if (m_updateDlg) {
                m_updateDlg->setSpentPackagesCleaned(freed);
            }
        });
        connect(dlg, &UpdateDialog::dismissSpentPackagesRequested, this, [this](const QStringList& fileNames) {
            update_installer::setDismissedCleanupPackageNames(fileNames);
            if (m_updateDlg) {
                m_updateDlg->clearSpentPackages();
            }
        });
        m_updateDlg = dlg;
    }
    return m_updateDlg;
}

void AppController::quitAppForInstaller() {
    cancelActiveCaptureOrSession();
    // Close all modal dialogs and standalone settings/utility windows before terminating
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (!w || w == m_updateDlg) continue;
        if (auto* d = qobject_cast<QDialog*>(w)) {
            d->reject();
            d->close();
        }
    }
    if (m_settingsDlg) {
        m_settingsDlg->close();
    }
    if (m_permDlg) {
        m_permDlg->close();
    }
    if (m_translatePopup) {
        m_translatePopup->hide();
        m_translatePopup->close();
    }
    if (m_pinMgr) {
        m_pinMgr->closeAll();
    }
    if (m_updateDlg) {
        m_updateDlg->prepareForAppExit();
    }
    update_installer::dismissBlockingModalsForTermination();
    QApplication::exit(0);
}

void AppController::openUpdateDialogManual() {
    UpdateDialog* dlg = ensureUpdateDialog();
    dlg->syncUpdatePreferences(m_settings.autoCheckUpdates, m_settings.suppressUpdatePrompts);
    if (m_pendingDownloadReq != 0) {
        dlg->show();
        dlg->raise();
        dlg->activateWindow();
        return;
    }
    dlg->setCheckingState();
    dlg->show();
    dlg->raise();
    dlg->activateWindow();

    m_pendingUpdateCheckSilent = false;
    m_pendingUpdateCheckReq = m_updateService->checkLatestAsync(m_settings.updateMirrorMode);
}

void AppController::showWhatsNewDialog() {
    const QString currVer = updater_util::currentVersion();
    update_installer::cleanupObsoleteCache({}, currVer, true);
    const auto spent = update_installer::findSpentPackages(currVer);

    UpdateDialog* dlg = ensureUpdateDialog();
    dlg->syncUpdatePreferences(m_settings.autoCheckUpdates, m_settings.suppressUpdatePrompts);
    dlg->setWhatsNewState(
        currVer,
        updater_util::currentReleaseNotes(),
        QString::fromUtf8(updater_util::kReleasesListUrl));
    dlg->setSpentPackages(spent);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void AppController::showMacPermissionsDialog() {
    if (!isMacPermissionFlowSupported()) return;
    if (!m_permDlg) {
        auto* dlg = new MacPermissionDialog();
        dlg->setAttribute(Qt::WA_DeleteOnClose, true);
        m_permDlg = dlg;
    }
    m_permDlg->refreshStatus();
    m_permDlg->show();
    m_permDlg->raise();
    m_permDlg->activateWindow();
}

bool AppController::ensureScreenRecordingPermissionOrGuide() {
    if (!isMacPermissionFlowSupported()) return true;
    const PlatformPermissionStatus st = queryPlatformPermissions();
    if (st.screenRecording) return true;
    requestScreenRecordingPermission();
    showMacPermissionsDialog();
    return false;
}

void AppController::runStartupUpdateFlow() {
    const QString currVer = updater_util::currentVersion();
    const QString pendingVer = update_installer::pendingUpdatedVersion();
    const bool pendingMatched =
        !pendingVer.isEmpty() && !updater_util::isNewerVersion(pendingVer, currVer);
    const bool justUpdated = m_launchedPostUpdate || pendingMatched;
    if (justUpdated) {
        update_installer::clearPendingUpdatedVersion();
    }

    const bool isFirstLaunch = m_settings.lastSeenVersion.isEmpty();
    const bool upgradedSinceLastRun =
        !isFirstLaunch && updater_util::isNewerVersion(currVer, m_settings.lastSeenVersion);
    if (isFirstLaunch || m_settings.lastSeenVersion != currVer) {
        m_settings.lastSeenVersion = currVer;
        saveAppSettings(m_settings);
        if (m_settingsDlg) {
            m_settingsDlg->setSettings(m_settings);
        }
    }

    if (justUpdated || upgradedSinceLastRun) {
        update_installer::clearDismissedCleanupPackageNames();
    }

    update_installer::cleanupObsoleteCache({}, currVer, true);
    const auto allSpent = update_installer::findSpentPackages(currVer);
    const QStringList dismissedList = update_installer::dismissedCleanupPackageNames();
    const QSet<QString> dismissedSet(dismissedList.cbegin(), dismissedList.cend());
    QVector<update_installer::CachedPackageItem> visibleSpent;
    for (const auto& item : allSpent) {
        if (justUpdated || upgradedSinceLastRun || !dismissedSet.contains(item.fileName)) {
            visibleSpent.push_back(item);
        }
    }

    if (justUpdated || (upgradedSinceLastRun && !m_settings.suppressUpdatePrompts)) {
        UpdateDialog* dlg = ensureUpdateDialog();
        dlg->syncUpdatePreferences(m_settings.autoCheckUpdates, m_settings.suppressUpdatePrompts);
        dlg->setWhatsNewState(
            currVer,
            updater_util::currentReleaseNotes(),
            QString::fromUtf8(updater_util::kReleasesListUrl));
        dlg->setSpentPackages(visibleSpent);
        dlg->show();
        dlg->raise();
        dlg->activateWindow();
    } else if (!visibleSpent.isEmpty() && !m_settings.suppressUpdatePrompts) {
        UpdateInfo upToDate;
        upToDate.currentVersion = currVer;
        upToDate.latestVersion = currVer;
        upToDate.hasUpdate = false;
        upToDate.releaseNotes = updater_util::currentReleaseNotes();
        upToDate.releaseUrl = QString::fromUtf8(updater_util::kReleasesListUrl);
        UpdateDialog* dlg = ensureUpdateDialog();
        dlg->syncUpdatePreferences(m_settings.autoCheckUpdates, m_settings.suppressUpdatePrompts);
        dlg->setCheckResult(upToDate);
        dlg->setSpentPackages(visibleSpent);
        dlg->show();
        dlg->raise();
        dlg->activateWindow();
    }

    if (m_settings.autoCheckUpdates && !m_settings.suppressUpdatePrompts) {
        m_showWhatsNewIfUpToDate = false;
        m_pendingUpdateCheckSilent = true;
        m_pendingUpdateCheckReq = m_updateService->checkLatestAsync(m_settings.updateMirrorMode);
    }
}

void AppController::onUpdateCheckFinished(quint64 reqId, const UpdateInfo& info) {
    if (reqId != m_pendingUpdateCheckReq) return;
    m_pendingUpdateCheckReq = 0;

    if (m_pendingUpdateCheckSilent) {
        const bool showWhatsNewFallback = m_showWhatsNewIfUpToDate;
        m_showWhatsNewIfUpToDate = false;
        if (!info.error.isEmpty() || !info.hasUpdate) {
            if (showWhatsNewFallback && !m_settings.suppressUpdatePrompts) {
                showWhatsNewDialog();
            }
            return;
        }
        if (m_settings.suppressUpdatePrompts) {
            return;
        }
        if (!m_settings.ignoredUpdateVersion.isEmpty() &&
            info.latestVersion == m_settings.ignoredUpdateVersion) {
            if (showWhatsNewFallback) {
                showWhatsNewDialog();
            }
            return;
        }
    }

    UpdateDialog* dlg = ensureUpdateDialog();
    dlg->syncUpdatePreferences(m_settings.autoCheckUpdates, m_settings.suppressUpdatePrompts);
    dlg->setCheckResult(info);
    if (info.error.isEmpty() && !info.hasUpdate) {
        const QString currVer = updater_util::currentVersion();
        update_installer::cleanupObsoleteCache({}, currVer, true);
        dlg->setSpentPackages(update_installer::findSpentPackages(currVer));
    }
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void AppController::persistAndSyncUpdatePrefs() {
    saveAppSettings(m_settings);
    if (m_settingsDlg) {
        m_settingsDlg->syncUpdatePreferences(
            m_settings.autoCheckUpdates,
            m_settings.suppressUpdatePrompts,
            m_settings.ignoredUpdateVersion);
    }
    if (m_updateDlg) {
        m_updateDlg->syncUpdatePreferences(
            m_settings.autoCheckUpdates,
            m_settings.suppressUpdatePrompts);
    }
}
