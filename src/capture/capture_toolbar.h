#pragma once

#include "annotation/annotation_types.h"
#include "ui/icon_factory.h"

#include <QButtonGroup>
#include <QHash>
#include <QWidget>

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
    void positionNear(const QRect& selectionRect, const QRect& boundsRect);

    QWidget* mainPanel() const { return m_mainPanel; }
    QWidget* stylePanel() const { return m_stylePanel; }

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
    void scrollCaptureClicked();
    void recordClicked();
    void pinClicked();
    void saveClicked();
    void copyClicked();
    void closeClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QToolButton* addToolButton(IconId icon, const QString& tooltip, ToolType tool);
    QToolButton* addActionButton(IconId icon, const QString& tooltip, const QColor& tint = QColor(235, 240, 248));
    void updateToolIcons();
    void updateStyleBarVisibility();
    void updateStyleButtonHighlights();
    void updateCornerButton();
    void alignSubPanel();

    Mode m_mode;
    bool m_floatingWindow = false;
    ToolType m_activeTool = ToolType::Select;
    AnnotationStyle m_style;
    bool m_strokeMosaic = false;
    int m_cornerRadius = 0;

    QWidget* m_mainPanel = nullptr;
    QWidget* m_stylePanel = nullptr;
    QSpacerItem* m_styleIndentSpacer = nullptr;

    QHash<int, QToolButton*> m_toolButtons;
    QHash<int, IconId> m_toolIcons;

    QToolButton* m_undoBtn = nullptr;
    QToolButton* m_redoBtn = nullptr;
    QToolButton* m_transBtn = nullptr;
    QToolButton* m_cornerBtn = nullptr;
    QToolButton* m_fillToggleBtn = nullptr;
    QToolButton* m_mosaicModeBtn = nullptr;

    QVector<QPushButton*> m_sizeButtons;
    QVector<QPushButton*> m_colorButtons;
    QVector<QColor> m_paletteColors;
    int m_sizeIndex = 1;  // 0=small, 1=med, 2=large
};
