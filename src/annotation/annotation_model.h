#pragma once

#include "annotation/annotation_types.h"

#include <QImage>
#include <QPainter>
#include <QVector>

class AnnotationModel {
public:
    void push(const AnnotationItem& item);
    void recordUndoState();
    bool undo();
    bool redo();

    bool canUndo() const { return !m_undoStack.isEmpty(); }
    bool canRedo() const { return !m_redoStack.isEmpty(); }
    void clear();
    bool isEmpty() const { return m_items.isEmpty(); }
    int count() const { return m_items.size(); }

    const QVector<AnnotationItem>& items() const { return m_items; }
    AnnotationItem* itemAt(int index);

    int nextBadgeNumber() const;
    int hitTest(const QPointF& imgPt, qreal tolerance = 8.0) const;
    void moveItem(int index, const QPointF& delta);
    void removeItem(int index);

    void render(QPainter& painter, const QImage& baseImage, int selectedIndex = -1) const;
    static void renderItem(QPainter& painter, const QImage& baseImage, const AnnotationItem& item);
    QImage bake(const QImage& baseImage) const;

private:
    QVector<AnnotationItem> m_items;
    QVector<QVector<AnnotationItem>> m_undoStack;
    QVector<QVector<AnnotationItem>> m_redoStack;
};
