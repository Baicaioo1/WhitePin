#pragma once

#include <QColor>
#include <QPlainTextEdit>
#include <QPointF>

class TextEditorOverlay : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit TextEditorOverlay(QWidget* parent = nullptr);

    void startAt(const QPoint& widgetPos, const QPointF& imagePos, const QColor& color, int fontPixelSize, const QRect& clampRect);
    void finishAndCommit();

signals:
    void committed(const QString& text, const QPointF& imagePos, const QRectF& imageBoundsHint);
    void canceled();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    void adjustSizeToContent();

    QPointF m_imagePos;
    QRect m_clampRect;
    bool m_active = false;
    bool m_finishing = false;
};
