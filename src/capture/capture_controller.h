#pragma once

#include "platform/win_window_detector.h"
#include "record/record_types.h"
#include "translate/translator.h"

#include <QImage>
#include <QObject>
#include <QPoint>
#include <QString>
#include <vector>

class CaptureOverlay;
class OcrService;
class TranslateService;

class CaptureController : public QObject {
    Q_OBJECT

public:
    enum class CaptureIntent {
        Normal,
        Scroll,
        Record,
        Translate
    };

    explicit CaptureController(
        OcrService* ocrService,
        TranslateService* translateService = nullptr,
        QObject* parent = nullptr);
    ~CaptureController() override;

    bool isCapturing() const { return !m_overlays.empty(); }
    void startCapture(
        const QString& saveDir,
        const QString& saveFormat,
        int jpegQuality,
        const QString& ocrLang,
        CaptureIntent intent = CaptureIntent::Normal,
        int cornerRadius = 0,
        const QString& translateDisplayMode = QStringLiteral("overlay"),
        const TranslateConfig& translateConfig = TranslateConfig(),
        RecordMode initialRecordMode = RecordMode::Region);
    bool pinActiveSelection();
    void cancelCapture();

signals:
    void cornerRadiusChanged(int radiusPx);
    void captureCopied(const QImage& image);
    void capturePinned(const QImage& image, const QPoint& globalLogicalPos, double sourceDpr);
    void captureSaved(const QString& filePath, const QImage& image);
    void scrollCaptureRequested(const QRect& globalPhysicalRect, const QRect& globalLogicalRect, double sourceDpr);
    void recordRequested(const QRect& globalPhysicalRect, const QRect& globalLogicalRect, double sourceDpr);
    void recordTargetRequested(const RecordTarget& target);
    void windowPickerRequested();
    void translateImageRequested(const QImage& bakedImage, const QPoint& anchorGlobal);
    void translateTextRequested(const QString& text, const QPoint& anchorGlobal);

private:
    void cleanupOverlays();
    void handleSaveRequested(CaptureOverlay* caller, const QImage& bakedImage);

    OcrService* m_ocrService = nullptr;
    TranslateService* m_translateService = nullptr;
    UiaElementCache m_uiaCache;
    std::vector<DetectedRect> m_windows;
    std::vector<CaptureOverlay*> m_overlays;
    bool m_saveDialogOpen = false;

    QString m_saveDir;
    QString m_saveFormat = QStringLiteral("png");
    int m_jpegQuality = 92;
};
