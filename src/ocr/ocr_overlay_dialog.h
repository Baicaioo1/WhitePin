#pragma once

#include "ocr/ocr_worker.h"

#include <QPainter>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QSize>
#include <QWidget>
#include <functional>

class QLabel;

class OcrSelectionLayer {
public:
    void clear();
    void beginLoading(quint64 reqId, const QSize& imagePixelSize);
    bool acceptResult(quint64 reqId, const OcrQtResult& result);

    bool isActive() const { return m_active; }
    bool isLoading() const { return m_loading; }
    bool hasError() const { return !m_result.error.isEmpty(); }
    QString errorText() const { return m_result.error; }
    QString fullText() const { return m_result.fullText; }
    QString selectedText() const;
    int lineCount() const { return m_result.lines.size(); }
    const OcrQtResult& result() const { return m_result; }

    void paint(QPainter& p, const QRectF& displayRect) const;

    bool handleMousePress(const QPointF& widgetPt, const QRectF& displayRect);
    bool handleMouseMove(const QPointF& widgetPt, const QRectF& displayRect);
    bool handleMouseRelease(const QPointF& widgetPt, const QRectF& displayRect, QString* copiedTextOut = nullptr);
    bool containsPoint(const QPointF& widgetPt, const QRectF& displayRect) const;

private:
    QPointF toImagePoint(const QPointF& widgetPt, const QRectF& displayRect) const;
    QRectF toWidgetRect(const QRectF& imgRect, const QRectF& displayRect) const;
    void updateDragSelection();

    bool m_active = false;
    bool m_loading = false;
    quint64 m_pendingReqId = 0;
    QSize m_imagePixelSize;
    OcrQtResult m_result;

    int m_hoverLine = -1;
    bool m_dragging = false;
    QPointF m_dragStartImg;
    QPointF m_dragEndImg;
    QSet<quint64> m_selectedWords;  // packed (lineIdx << 32) | wordIdx
};

class OcrActionBar : public QWidget {
    Q_OBJECT

public:
    explicit OcrActionBar(QWidget* parent = nullptr, bool floatingWindow = false);

    void setStatusText(const QString& text);
    void setHasSelection(bool hasSel);
    void setBackdropSource(
        const QImage* blurredBackdrop,
        const QSize& logicalCanvasSize,
        const QWidget* owner);
    void positionNear(const QRect& targetRect, const QRect& boundsRect);

signals:
    void copySelectedClicked();
    void copyAllClicked();
    void translateClicked();
    void translateOverlayClicked();
    void translateCompareClicked();
    void closeClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void moveEvent(QMoveEvent* event) override;

private:
    QLabel* m_statusLabel = nullptr;
    QWidget* m_copySelBtn = nullptr;
    const QImage* m_backdropBlurred = nullptr;
    QSize m_backdropLogicalSize;
    const QWidget* m_backdropOwner = nullptr;
};
