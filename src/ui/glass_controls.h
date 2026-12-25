#pragma once

#include <QColor>
#include <QImage>
#include <QProxyStyle>
#include <QPushButton>
#include <QRectF>
#include <QSize>
#include <QToolButton>
#include <QWidget>

struct GlassBackdropSource {
    const QImage* blurred = nullptr;
    QSize logicalCanvasSize;
    const QWidget* owner = nullptr;
};

QImage blurBackdropImage(const QImage& source, int downscale = 6, int radius = 4);
QRectF mapBackdropSourceRect(
    const QRectF& logicalRectInOwner,
    const QImage* blurred,
    const QSize& logicalCanvasSize);
QRectF mapBackdropSourceRect(const QWidget* target, const GlassBackdropSource& src);

class GlassPanelWidget : public QWidget {
public:
    explicit GlassPanelWidget(qreal radius = 7.0, QWidget* parent = nullptr);

    void setCornerRadius(qreal radius);
    qreal cornerRadius() const { return m_radius; }
    void setBackdropSource(
        const QImage* blurred,
        const QSize& logicalCanvasSize,
        const QWidget* owner);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    qreal m_radius = 7.0;
    GlassBackdropSource m_backdrop;
};

class GlassToolButton : public QToolButton {
public:
    explicit GlassToolButton(QWidget* parent = nullptr);

    void setPillTextMode(bool enabled);
    void setDangerHover(bool enabled);
    void setCornerRadius(qreal radius);
    void setTextColorOverride(const QColor& color);
    void setActiveTint(const QColor& top, const QColor& bottom);
    void setCustomPaddingX(int px);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    bool m_pillTextMode = false;
    bool m_dangerHover = false;
    bool m_hovered = false;
    bool m_pressed = false;
    qreal m_radius = 5.0;
    int m_padX = 8;
    QColor m_textColorOverride;
    QColor m_activeTop = QColor(36, 148, 255, 232);
    QColor m_activeBottom = QColor(10, 120, 236, 238);
};

class GlassActionButton : public QPushButton {
public:
    enum class Variant {
        Neutral,
        Primary,
        Danger
    };

    explicit GlassActionButton(
        const QString& text = QString(),
        Variant variant = Variant::Neutral,
        QWidget* parent = nullptr);

    void setVariant(Variant variant);
    void setFontPixelSize(int px);
    void setCornerRadius(qreal radius);
    void setPadding(int padX, int padY);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    Variant m_variant = Variant::Neutral;
    bool m_hovered = false;
    bool m_pressed = false;
    int m_fontPx = 12;
    qreal m_radius = 5.5;
    int m_padX = 11;
    int m_padY = 5;
};

class DotSizeButton : public QPushButton {
public:
    explicit DotSizeButton(int dotPx, QWidget* parent = nullptr);

    void setDotPx(int dotPx);
    int dotPx() const { return m_dotPx; }
    void setSelected(bool selected);
    bool isSelected() const { return m_selected; }

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    int m_dotPx = 8;
    bool m_selected = false;
    bool m_hovered = false;
    bool m_pressed = false;
};

class ColorSwatchButton : public QPushButton {
public:
    explicit ColorSwatchButton(const QColor& color, QWidget* parent = nullptr);

    void setSwatchColor(const QColor& color);
    QColor swatchColor() const { return m_color; }
    void setSelected(bool selected);
    bool isSelected() const { return m_selected; }

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    QColor m_color;
    bool m_selected = false;
    bool m_hovered = false;
    bool m_pressed = false;
};

class SmoothControlStyle : public QProxyStyle {
public:
    explicit SmoothControlStyle(QStyle* baseStyle = nullptr);

    void drawControl(
        ControlElement element,
        const QStyleOption* option,
        QPainter* painter,
        const QWidget* widget = nullptr) const override;
    QSize sizeFromContents(
        ContentsType type,
        const QStyleOption* option,
        const QSize& size,
        const QWidget* widget = nullptr) const override;
};
