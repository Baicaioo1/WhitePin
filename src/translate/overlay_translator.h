#pragma once

#include "ocr/ocr_worker.h"

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;

namespace overlay_translator {

struct TranslationBlock {
    QVector<OcrQtLine> sourceLines;
    QString mergedText;
    QRectF boundingRect;
    Qt::Alignment alignment = Qt::AlignLeft;
};

QString normalizeTranslateDisplayMode(const QString& mode);
bool canPlaceComparePanelOneToOne(
    const QRectF& selectionRect,
    const QRectF& canvasBounds,
    qreal gap = 12.0,
    qreal margin = 8.0);
QRectF computeComparePanelRect(
    const QRectF& selectionRect,
    const QRectF& canvasBounds,
    qreal gap = 12.0,
    qreal margin = 8.0);
QImage renderCompareStackedImage(const QImage& originalImg, const QImage& translatedImg);

bool shouldTranslateLine(const QString& text, const QString& targetLang);
bool isMeaningfullyTranslated(const QString& source, const QString& translated);
QVector<OcrQtLine> filterTranslatableLines(const QVector<OcrQtLine>& lines, const QString& targetLang);
QString suggestFallbackTargetLang(const QVector<OcrQtLine>& lines, const QString& currentTargetLang);

QVector<TranslationBlock> buildTranslationBlocks(
    const QImage& baseImage,
    const QVector<OcrQtLine>& translatableLines,
    const QVector<OcrQtLine>& allContextLines = {});
QString packBlocksForTranslation(const QVector<TranslationBlock>& blocks, bool useLineMarkers);
QImage renderTranslatedBlocksImage(
    const QImage& baseImage,
    const QVector<TranslationBlock>& blocks,
    const QStringList& translatedBlocks,
    const QVector<OcrQtLine>& allContextLines = {});

QString packOcrLinesForTranslation(const QVector<OcrQtLine>& lines, bool useLineMarkers);
QStringList unpackTranslatedLines(const QString& translatedText, int expectedCount);
QImage renderTranslatedOverlayImage(
    const QImage& baseImage,
    const QVector<OcrQtLine>& lines,
    const QStringList& translatedLines,
    const QVector<OcrQtLine>& allContextLines = {});

}  // namespace overlay_translator

class SelectionTranslateBar : public QWidget {
    Q_OBJECT

public:
    explicit SelectionTranslateBar(QWidget* parent = nullptr);

    void setTargetLanguage(const QString& langCode);
    QString targetLanguage() const;
    void setActiveDisplayMode(const QString& mode);
    QString activeDisplayMode() const { return m_activeDisplayMode; }
    void setStatusText(const QString& text);
    void setTranslating(bool busy);
    void setHasTranslation(bool ready, bool showingTranslated = true);
    void setBackdropSource(
        const QImage* blurredBackdrop,
        const QSize& logicalCanvasSize,
        const QWidget* owner);
    void positionNear(const QRect& targetRect, const QRect& boundsRect, const QRect& avoidRect = QRect());

signals:
    void targetLangChanged(const QString& langCode);
    void toggleOriginalClicked();
    void switchDisplayModeRequested(const QString& mode);
    void copyTextClicked();
    void copyImageClicked();
    void pinImageClicked();
    void openPopupClicked();
    void closeClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void moveEvent(QMoveEvent* event) override;

private:
    QString m_activeDisplayMode = QStringLiteral("overlay");
    QLabel* m_statusLabel = nullptr;
    QComboBox* m_langCombo = nullptr;
    QPushButton* m_toggleBtn = nullptr;
    QPushButton* m_switchVisualModeBtn = nullptr;
    QPushButton* m_copyTextBtn = nullptr;
    QPushButton* m_copyImgBtn = nullptr;
    QPushButton* m_pinBtn = nullptr;
    QPushButton* m_popupBtn = nullptr;
    const QImage* m_backdropBlurred = nullptr;
    QSize m_backdropLogicalSize;
    const QWidget* m_backdropOwner = nullptr;
};
