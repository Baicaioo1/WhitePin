#pragma once

#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QPoint>
#include <QString>

class OcrService;
class PinWindow;

class PinManager : public QObject {
    Q_OBJECT

public:
    explicit PinManager(OcrService* ocrService, QObject* parent = nullptr);
    ~PinManager() override;

    void updateSettings(
        const QString& saveDir,
        const QString& saveFormat,
        int jpegQuality,
        const QString& doubleClickAction,
        const QString& ocrLang);

    PinWindow* pinImage(
        const QImage& image,
        const QPoint& globalLogicalPos = QPoint(),
        double sourceDpr = 1.0,
        const QString& sourceText = QString(),
        bool hasExplicitPos = false);

    PinWindow* pinFromClipboard(const QImage& fallbackLastCapture);

    void toggleAllVisible();
    void disableAllClickThrough();
    void closeAll();
    int activePinCount() const;

signals:
    void translateTextRequested(const QString& text, const QPoint& anchorGlobal);
    void translateImageRequested(const QImage& bakedImage, const QPoint& anchorGlobal);
    void translateOverlayRequested(PinWindow* pin, const QImage& bakedImage);

private:
    void pruneDead();
    void handleSavePinImage(const QImage& img);
    QPoint nextCascadePosition(const QSize& winSize);

    OcrService* m_ocrService = nullptr;
    QList<QPointer<PinWindow>> m_pins;
    QString m_saveDir;
    QString m_saveFormat = QStringLiteral("png");
    int m_jpegQuality = 92;
    QString m_doubleClickAction = QStringLiteral("close");
    QString m_ocrLang = QStringLiteral("auto");
    int m_cascadeStep = 0;
    bool m_allHidden = false;
};
