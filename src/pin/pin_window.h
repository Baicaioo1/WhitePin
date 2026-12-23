#pragma once

#include "annotation/annotation_model.h"
#include "ocr/ocr_overlay_dialog.h"

#include <QImage>
#include <QPoint>
#include <QPointer>
#include <QSize>
#include <QTimer>
#include <QTransform>
#include <QWidget>

class CaptureToolbar;
class OcrService;
class QToolButton;
class TextEditorOverlay;

class PinWindow : public QWidget {
    Q_OBJECT

public:
    PinWindow(
        const QImage& image,
        OcrService* ocrService,
        const QString& ocrLang,
        const QString& doubleClickAction,
        const QString& sourceText = QString(),
        QWidget* parent = nullptr);
    ~PinWindow() override;

    void setOcrLanguage(const QString& lang) { m_ocrLang = lang; }
    void setDoubleClickAction(const QString& action) { m_doubleClickAction = action; }
    void setClickThrough(bool enabled);
    bool isClickThrough() const { return m_clickThrough; }

    void setOverlayTranslating(bool loading, const QString& status = QString());
    void setOverlayTranslationResult(const QImage& translatedImage, const QString& translatedText = QString());
    void toggleOverlayTranslationView();

    QImage bakedOrientedImage() const;
    QWidget* hoverBar() const { return m_hoverBar.data(); }

signals:
    void saveRequested(const QImage& bakedImage);
    void translateTextRequested(const QString& text, const QPoint& anchorGlobal);
    void translateImageRequested(const QImage& bakedImage, const QPoint& anchorGlobal);
    void translateOverlayRequested(PinWindow* self, const QImage& bakedImage);
    void closeRequested(PinWindow* self);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void rebuildOrientedCache();
    void updateWindowGeometryFromZoom(const QPoint* anchorGlobal = nullptr, double oldZoom = 1.0);
    QSize logicalBaseSize() const;
    QTransform originalToOrientedTransform() const;
    QPointF widgetToOriginalImage(const QPointF& widgetPt) const;

    void toggleAnnotateMode();
    void exitAnnotateMode();
    void triggerOcr();
    void triggerOverlayTranslate();
    void triggerTranslate();
    void exitOcrMode();
    void toggleThumbnailMode();
    void rotateBy(int deltaDeg);
    void flipHorizontal();
    void flipVertical();
    void resetView();
    void copyImageToClipboard();
    void copyTextToClipboard();
    void positionFloatingBars();
    void showToast(const QString& text);
    void commitDraftAnnotation();
    const QImage& activeBaseImage() const;

    QImage m_originalImage;
    QImage m_overlayTranslatedImage;
    QImage m_orientedCache;
    QString m_sourceText;
    bool m_showingOverlayTranslation = false;
    bool m_overlayTranslating = false;

    OcrService* m_ocrService = nullptr;
    QString m_ocrLang;
    QString m_doubleClickAction = QStringLiteral("close");

    int m_rotationDeg = 0;
    bool m_flipH = false;
    bool m_flipV = false;
    double m_zoom = 1.0;
    double m_opacity = 1.0;
    bool m_clickThrough = false;
    bool m_thumbnailMode = false;
    QSize m_savedNormalSize;
    bool m_hovered = false;
    bool m_cornerStyled = false;
    bool m_hasTransparentCorners = false;

    // Window dragging
    bool m_dragPressed = false;
    bool m_draggingWindow = false;
    QPointF m_dragPressGlobal;
    QPoint m_dragInitialWinPos;

    // Secondary annotation
    AnnotationModel m_annotations;
    bool m_annotateMode = false;
    bool m_drawingAnnotation = false;
    bool m_movingAnnotation = false;
    int m_selectedAnnotationIdx = -1;
    ToolType m_activeTool = ToolType::Select;
    AnnotationStyle m_style;
    bool m_strokeMosaic = false;
    AnnotationItem m_draftItem;
    QPointF m_annDragLastOrig;

    QPointer<CaptureToolbar> m_toolbar;
    TextEditorOverlay* m_textEditor = nullptr;

    // Hover mini action pill (external floating bar strictly outside pin frame)
    QPointer<QWidget> m_hoverBar;
    QToolButton* m_toggleTransBtn = nullptr;
    bool m_hoverBarHovered = false;
    QTimer m_hoverHideTimer;

    // Inline OCR
    OcrSelectionLayer m_ocrLayer;
    QPointer<OcrActionBar> m_ocrBar;
    quint64 m_activeOcrReq = 0;

    // Transient HUD toast
    QString m_toastText;
    QTimer m_toastTimer;
};
