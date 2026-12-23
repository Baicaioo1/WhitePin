#pragma once

#include <QAbstractButton>
#include <QFrame>
#include <QIcon>
#include <QVariant>
#include <QVector>

class QVariantAnimation;

class MacSwitch : public QAbstractButton {
    Q_OBJECT

public:
    explicit MacSwitch(QWidget* parent = nullptr);
    QSize sizeHint() const override { return QSize(38, 21); }

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    void animateTo(bool checked);

    qreal m_pos = 0.0;
    bool m_hovered = false;
    bool m_pressed = false;
    QVariantAnimation* m_anim = nullptr;
};

class LiquidSegmentedBar : public QWidget {
    Q_OBJECT

public:
    explicit LiquidSegmentedBar(QWidget* parent = nullptr);

    void addTab(const QIcon& icon, const QString& text, const QVariant& userData = {});
    int count() const { return static_cast<int>(m_tabs.size()); }
    int currentIndex() const { return m_currentIndex; }
    QVariant currentData() const;
    void setCurrentIndex(int index, bool animate = true);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void currentChanged(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct TabItem {
        QIcon icon;
        QString text;
        QVariant userData;
    };

    QRectF segmentRect(int index) const;
    int hitTest(const QPointF& pt) const;

    QVector<TabItem> m_tabs;
    int m_currentIndex = 0;
    int m_hoverIndex = -1;
    int m_pressIndex = -1;
    qreal m_thumbPos = 0.0;
    QVariantAnimation* m_anim = nullptr;
};

QFrame* makeMacCard(QWidget* parent = nullptr);
QFrame* makeHairline(QWidget* parent = nullptr);
