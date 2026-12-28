#pragma once

#include "annotation/annotation_model.h"
#include "platform/win_capture.h"
#include "platform/win_window_detector.h"
#include "ocr/ocr_overlay_dialog.h"
#include "record/record_types.h"
#include "translate/overlay_translator.h"
#include "translate/translator.h"

#include <QColor>
#include <QImage>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QTimer>
#include <QWidget>
#include <vector>

class CaptureToolbar;
class GlassPanelWidget;
class LiquidSegmentedBar;
class OcrService;
class SelectionTranslateBar;
class TextEditorOverlay;
class TranslateService;

class CaptureOverlay : public QWidget {
    Q_OBJECT

public:
    enum class State {
        Hovering,
        DraggingNewSelection,
        Selected,
        MovingSelection,
        ResizingSelection,
        DrawingAnnotation,
        MovingAnnotation
    };

    enum class Intent {
        Normal,
        Scroll,
        Record,
        Translate
    };

    enum class Handle {
        None,
        TopLeft,
        Top,
        TopRight,
        Right,
        BottomRight,
        Bottom,
        BottomLeft,
        Left,
        Move
    };

    CaptureOverlay(
        const MonitorSnapshot& snapshot,
        const std::vector<DetectedRect>* windows,
        UiaElementCache* uiaCache,
        OcrService* ocrService,
        const QString& ocrLang,
        Intent intent = Intent::Normal,
        int initialCornerRadius = 0,
        const QString& translateDisplayMode = QStringLiteral("overlay"),
        TranslateService* translateService = nullptr,
        const TranslateConfig& translateConfig = TranslateConfig(),
        RecordMode initialRecordMode = RecordMode::Region,
        QWidget* parent = nullptr);

    void clearHoverState();
    void clearSelection();
    void detachExternalState();
    void refreshDetectedHighlight();
    bool hasSelection() const { return !m_selectionPhys.isEmpty(); }
    bool isExternalHoverActive() const { return m_externalHoverActive; }
    QRect externalHoverPhysicalRect() const { return m_externalHoverActive ? m_hoverPhys : QRect(); }
    QRect selectionPhysicalRect() const { return m_selectionPhys; }
    RecordMode recordMode() const { return m_recordMode; }
    void setRecordMode(RecordMode mode);
    bool isSelectionTranslateActive() const { return m_inSelectionTransMode; }
    bool isShowingTranslatedOverlay() const { return m_inSelectionTransMode && m_showingTranslation; }
    QString activeTranslateDisplayMode() const { return m_activeTransDisplayMode; }
    QRectF comparePanelLogicalRect() const { return m_comparePanelLog; }
    bool isCompareOverflowPromptVisible() const;
    void confirmCompareOverflowKeep();
    void confirmCompareOverflowSwitchToOverlay();
    SelectionTranslateBar* translateBar() const { return m_transBar; }
    CaptureToolbar* toolbar() const { return m_toolbar; }
    void pinCurrentSelection();
    QImage bakeSelection(bool applyCorners = true) const;
    const QRect& monitorLogicalRect() const { return m_snap.logicalRect; }
    void syncOriginOffset();
    QPoint monitorOriginOffset() const;

signals:
    void activated(CaptureOverlay* self);
    void selectionStarted(CaptureOverlay* self);
    void cornerRadiusChanged(int radiusPx);
    void copyAndCloseRequested(const QImage& bakedImage);
    void pinAndCloseRequested(const QImage& bakedImage, const QPoint& globalLogicalPos, double sourceDpr);
    void saveRequested(CaptureOverlay* self, const QImage& bakedImage);
    void scrollCaptureRequested(const QRect& globalPhysicalRect, const QRect& globalLogicalRect, double sourceDpr);
    void recordRequested(const QRect& globalPhysicalRect, const QRect& globalLogicalRect, double sourceDpr);
    void recordTargetRequested(const RecordTarget& target);
    void recordModeChanged(RecordMode mode);
    void windowPickerRequested();
    void translateImageRequested(const QImage& bakedImage, const QPoint& anchorGlobal);
    void translateTextRequested(const QString& text, const QPoint& anchorGlobal);
    void cancelRequested();

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;

private:
    double scaleX() const;
    double scaleY() const;
    QPointF toLocalPhysical(const QPointF& logicalPt) const;
    QPoint toLocalPhysicalInt(const QPoint& logicalPt) const;
    QRectF toLocalLogical(const QRectF& physRect) const;
    QRect toLocalLogicalInt(const QRect& physRect) const;

    bool isPointOverFloatingBar(const QPoint& logicalPos) const;
    bool isExternalSmartReselectActive(const QPoint& logicalPos) const;
    void handleHoverMoveAt(const QPoint& logicalPos);
    void updateHoverHighlight(const QPoint& logicalPos);
    void updateRecordModeBarPos();
    void emitRecordTargetForCurrentHover();
    Handle hitTestHandle(const QPoint& logicalPos) const;
    Qt::CursorShape cursorForHandle(Handle h) const;

    CaptureToolbar* ensureToolbar();
    TextEditorOverlay* ensureTextEditor();
    OcrActionBar* ensureOcrBar();
    SelectionTranslateBar* ensureTransBar();
    void positionTransBar();
    void syncToolbar();
    void triggerCopy();
    void triggerPin();
    void triggerSave();
    void triggerOcr();
    void triggerTranslate(bool alternateMode = false);
    void triggerTranslateWithMode(const QString& mode);
    void startInSelectionOverlayTranslate(const OcrQtResult* precomputedOcr = nullptr, const QString& mode = QString());
    void showCompareOverflowPrompt(const OcrQtResult* precomputedOcr, bool fromActiveTrans);
    void hideCompareOverflowPrompt();
    void runSelectionTranslationForLines();
    void toggleSelectionTranslationView();
    void exitSelectionTranslateMode();
    void triggerScrollCapture();
    void triggerRecord();
    void exitOcrMode();
    void showToast(const QString& msg);
    void commitDragAnnotation();

    MonitorSnapshot m_snap;
    QPixmap m_snapPixmap;
    QPixmap m_dimmedPixmap;
    QImage m_blurredBackdrop;
    QPoint m_cachedOriginOffset;
    QPoint m_lastHoverHandledPos{-99999, -99999};
    State m_lastHoverHandledState = State::Hovering;
    const std::vector<DetectedRect>* m_windows = nullptr;
    UiaElementCache* m_uiaCache = nullptr;
    OcrService* m_ocrService = nullptr;
    TranslateService* m_translateService = nullptr;
    TranslateConfig m_translateConfig;
    QString m_ocrLang;
    Intent m_intent = Intent::Normal;
    RecordMode m_recordMode = RecordMode::Region;
    int m_cornerRadius = 0;
    QString m_translateDisplayMode = QStringLiteral("overlay");

    State m_state = State::Hovering;
    bool m_suppressHover = false;
    bool m_externalHoverActive = false;
    bool m_showRgb = false;

    QPoint m_cursorLogical;
    QPoint m_lastHoverProbePhys;
    std::vector<QRect> m_hoverStackPhys;
    int m_hoverDepthIndex = 0;
    QRect m_hoverPhys;
    uintptr_t m_hoverWindowId = 0;
    QString m_hoverWindowTitle;
    QRect m_selectionPhys;

    // Selection dragging / resizing
    QPoint m_dragOriginPhys;
    QRect m_dragInitialSelectionPhys;
    Handle m_activeHandle = Handle::None;
    bool m_dragMoved = false;

    // Annotation state
    AnnotationModel m_annotations;
    ToolType m_activeTool = ToolType::Select;
    AnnotationStyle m_style;
    bool m_strokeMosaic = false;
    AnnotationItem m_draftItem;
    int m_selectedAnnotationIdx = -1;
    QPointF m_annDragLastPhys;

    CaptureToolbar* m_toolbar = nullptr;
    LiquidSegmentedBar* m_recordModeBar = nullptr;
    TextEditorOverlay* m_textEditor = nullptr;

    // Inline OCR state
    OcrSelectionLayer m_ocrLayer;
    OcrActionBar* m_ocrBar = nullptr;
    quint64 m_activeOcrReq = 0;

    // In-selection direct overlay / compare translation state
    SelectionTranslateBar* m_transBar = nullptr;
    GlassPanelWidget* m_compareOverflowPrompt = nullptr;
    bool m_compareOverflowConfirmed = false;
    bool m_pendingCompareFromActive = false;
    bool m_hasPendingCompareOcr = false;
    OcrQtResult m_pendingCompareOcr;
    bool m_inSelectionTransMode = false;
    bool m_showingTranslation = false;
    QString m_activeTransDisplayMode = QStringLiteral("overlay");
    QRectF m_comparePanelLog;
    quint64 m_activeTransOcrReq = 0;
    quint64 m_activeTransReq = 0;
    QImage m_transBaseNoCorners;
    QImage m_translatedOverlayImg;
    QVector<OcrQtLine> m_transOcrLines;
    QVector<OcrQtLine> m_transFilteredLines;
    QVector<overlay_translator::TranslationBlock> m_transBlocks;
    QString m_transSourceText;
    QString m_translatedText;

    // Transient toast
    QString m_toastText;
    QTimer m_toastTimer;
};
