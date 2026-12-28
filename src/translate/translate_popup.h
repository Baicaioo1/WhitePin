#pragma once

#include "translate/translator.h"

#include <QImage>
#include <QPoint>
#include <QRect>
#include <QWidget>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

class TranslatePopup : public QWidget {
    Q_OBJECT

public:
    TranslatePopup(TranslateService* service, QWidget* parent = nullptr);

    void updateConfig(const TranslateConfig& cfg);
    void setSwitchableSourceImage(const QImage& image, double dpr = 1.0);
    void showPendingOcr(const QPoint& anchorGlobal);
    void showAndTranslate(const QString& sourceText, const TranslateConfig& cfg, const QPoint& anchorGlobal);
    void setOcrError(const QString& errorText);

signals:
    void pinTextRequested(const QString& text);
    void switchToOverlayRequested(const QImage& sourceImage, double dpr);
    void switchToCompareRequested(const QImage& sourceImage, double dpr);
    void openSettingsRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void triggerTranslate();
    void positionNear(const QPoint& anchorGlobal);
    Qt::Edges hitTestResizeEdges(const QPoint& pt) const;

    TranslateService* m_service = nullptr;
    TranslateConfig m_config;
    quint64 m_activeReqId = 0;
    bool m_styled = false;
    bool m_dragPressed = false;
    bool m_dragging = false;
    QPointF m_dragPressGlobal;
    QPoint m_dragInitialPos;
    Qt::Edges m_resizeEdges;
    QPoint m_resizePressGlobal;
    QRect m_resizeInitialGeom;

    QWidget* m_headerBar = nullptr;
    QComboBox* m_langCombo = nullptr;
    QPlainTextEdit* m_sourceEdit = nullptr;
    QPlainTextEdit* m_resultEdit = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_overlayBtn = nullptr;
    QPushButton* m_compareBtn = nullptr;
    QPushButton* m_copyBtn = nullptr;
    QPushButton* m_pinBtn = nullptr;
    QImage m_switchSourceImage;
    double m_switchSourceDpr = 1.0;
};
