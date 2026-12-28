#include "annotation/text_editor_overlay.h"
#include "ui/theme.h"

#include <QAbstractTextDocumentLayout>
#include <QFont>
#include <QKeyEvent>
#include <QTextDocument>
#include <algorithm>

TextEditorOverlay::TextEditorOverlay(QWidget* parent) : QPlainTextEdit(parent) {
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    hide();

    connect(this, &QPlainTextEdit::textChanged, this, &TextEditorOverlay::adjustSizeToContent);
}

void TextEditorOverlay::startAt(
    const QPoint& widgetPos,
    const QPointF& imagePos,
    const QColor& color,
    int fontPixelSize,
    const QRect& clampRect) {
    m_imagePos = imagePos;
    m_clampRect = clampRect;
    m_finishing = false;
    m_active = true;

    clear();
    QFont f(theme::uiFontFamily());
    f.setPixelSize(std::max(12, fontPixelSize));
    f.setWeight(QFont::DemiBold);
    setFont(f);

    setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background-color: rgba(18, 20, 28, 170); color: %1; "
        "border: 1px dashed #4CC2FF; border-radius: 4px; padding: 3px 5px; }")
        .arg(color.name()));

    move(widgetPos);
    adjustSizeToContent();
    show();
    raise();
    setFocus(Qt::MouseFocusReason);
}

void TextEditorOverlay::adjustSizeToContent() {
    const QFontMetrics fm(font());
    const QString txt = toPlainText();
    const QStringList lines = txt.split(QLatin1Char('\n'));
    int maxW = 90;
    for (const QString& ln : lines) {
        maxW = std::max(maxW, fm.horizontalAdvance(ln) + 28);
    }
    const int h = std::max(fm.height() + 14, static_cast<int>(lines.size()) * fm.lineSpacing() + 14);

    if (!m_clampRect.isEmpty()) {
        maxW = std::min(maxW, std::max(80, m_clampRect.right() - x()));
    }
    resize(maxW, h);
}

void TextEditorOverlay::finishAndCommit() {
    if (!m_active || m_finishing) return;
    m_finishing = true;
    m_active = false;
    hide();

    const QString text = toPlainText().trimmed();
    if (!text.isEmpty()) {
        const QFontMetrics fm(font());
        const QStringList lines = text.split(QLatin1Char('\n'));
        qreal maxW = 40.0;
        for (const QString& ln : lines) {
            maxW = std::max<qreal>(maxW, fm.horizontalAdvance(ln) + 12.0);
        }
        const qreal totalH = lines.size() * fm.lineSpacing() + 8.0;
        emit committed(text, m_imagePos, QRectF(m_imagePos.x(), m_imagePos.y(), maxW, totalH));
    } else {
        emit canceled();
    }
    m_finishing = false;
}

void TextEditorOverlay::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        m_active = false;
        m_finishing = true;
        hide();
        clear();
        m_finishing = false;
        emit canceled();
        event->accept();
        return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        (event->modifiers() & Qt::ControlModifier)) {
        finishAndCommit();
        event->accept();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

void TextEditorOverlay::focusOutEvent(QFocusEvent* event) {
    QPlainTextEdit::focusOutEvent(event);
    if (m_active && !m_finishing) {
        finishAndCommit();
    }
}
