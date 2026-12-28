#pragma once

#include "annotation/annotation_types.h"
#include "ui/icon_factory.h"

#include <QButtonGroup>
#include <QHash>
#include <QWidget>

class ColorSwatchButton;
class DotSizeButton;
class GlassPanelWidget;
class GlassToolButton;
class QPushButton;
class QSpacerItem;
class QToolButton;

class CaptureToolbar : public QWidget {
    Q_OBJECT

public:
    enum class Mode {
        Capture,
        Pin
    };

    explicit CaptureToolbar(Mode mode = Mode::Capture, QWidget* parent = nullptr, bool floatingWindow = false);

    ToolType activeTool() const { return m_activeTool; }
    void setActiveTool(ToolType tool);

    AnnotationStyle currentStyle() const { return m_style; }
    bool isStrokeMosaic() const { return m_strokeMosaic; }

    void setUndoRedoEnabled(bool canUndo, bool canRedo);
    void setCornerRadius(int radiusPx);
    int cornerRadius() const { return m_cornerRadius; }
    void setDefaultTranslateDisplayMode(const QString& mode);
    QString defaultTranslateDisplayMode() const { return m_defaultTranslateMode; }
    QStringList alternateTranslateDisplayModes() const;
    void setBackdropSource(
        const QImage* blurredBackdrop,
        const QSize& logicalCanvasSize,
        const QWidget* owner);
    void positionNear(const QRect& selectionRect, const QRect& boundsRect);

    QWidget* mainPanel() const;
    QWidget* stylePanel() const;
    bool containsPanelPoint(const QPoint& toolbarLocalPos) const;

signals:
    void toolChanged(ToolType tool);
    void styleChanged(const AnnotationStyle& style);
    void strokeMosaicChanged(bool strokeMode);
    void cornerRadiusChanged(int radiusPx);
    void undoClicked();
    void redoClicked();
    void ocrClicked();
    void translateClicked();
    void translateAlternateClicked();
    void translateModeRequested(const QString& mode);
    void scrollCaptureClicked();
    void recordClicked();
    void pinClicked();
    void saveClicked();
    void copyClicked();
    void closeClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    GlassToolButton* addToolButton(IconId icon, const QString& tooltip, ToolType tool);
    GlassToolButton* addActionButton(IconId icon, const QString& tooltip, const QColor& tint = QColor(236, 236, 242));
    void updateToolIcons();
    void updateStyleBarVisibility();
    void updateStyleButtonHighlights();
    void updateCornerButton();
    void updateTranslateButtonTooltip();
    void showTranslateModeMenu();
    void alignSubPanel();

    Mode m_mode;
    bool m_floatingWindow = false;
    ToolType m_activeTool = ToolType::Select;
    AnnotationStyle m_style;
    bool m_strokeMosaic = false;
    int m_cornerRadius = 0;
    QString m_defaultTranslateMode = QStringLiteral("overlay");

    GlassPanelWidget* m_mainPanel = nullptr;
    GlassPanelWidget* m_stylePanel = nullptr;
    QSpacerItem* m_styleIndentSpacer = nullptr;

    QHash<int, GlassToolButton*> m_toolButtons;
    QHash<int, IconId> m_toolIcons;

    GlassToolButton* m_undoBtn = nullptr;
    GlassToolButton* m_redoBtn = nullptr;
    GlassToolButton* m_transBtn = nullptr;
    GlassToolButton* m_transMenuBtn = nullptr;
    GlassToolButton* m_cornerBtn = nullptr;
    GlassToolButton* m_fillToggleBtn = nullptr;
    GlassToolButton* m_mosaicModeBtn = nullptr;

    QVector<DotSizeButton*> m_sizeButtons;
    QVector<ColorSwatchButton*> m_colorButtons;
    QVector<QColor> m_paletteColors;
    int m_sizeIndex = 1;  // 0=small, 1=med, 2=large
};
