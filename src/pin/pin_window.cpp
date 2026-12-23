#include "pin/pin_window.h"

#include "annotation/text_editor_overlay.h"
#include "capture/capture_toolbar.h"
#include "ocr/ocr_worker.h"
#include "platform/win_window_style.h"
#include "ui/icon_factory.h"
#include "ui/theme.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QShowEvent>
#include <QToolButton>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

PinWindow::PinWindow(
    const QImage& image,
    OcrService* ocrService,
    const QString& ocrLang,
    const QString& doubleClickAction,
    const QString& sourceText,
    QWidget* parent)
    : QWidget(parent),
      m_originalImage(image),
      m_sourceText(sourceText),
      m_ocrService(ocrService),
      m_ocrLang(ocrLang),
      m_doubleClickAction(doubleClickAction) {
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
    setAttribute(Qt::WA_DeleteOnClose, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);

    if (m_originalImage.devicePixelRatio() <= 0.0) {
        m_originalImage.setDevicePixelRatio(1.0);
    }
    m_hasTransparentCorners =
        !m_originalImage.isNull() &&
        m_originalImage.hasAlphaChannel() &&
        qAlpha(m_originalImage.pixel(0, 0)) < 250;
    if (m_hasTransparentCorners) {
        setAttribute(Qt::WA_TranslucentBackground, true);
    }

    // Hover mini action pill (floating external bar strictly outside pin bounds)
    m_hoverBar = new QWidget(nullptr);
    m_hoverBar->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    m_hoverBar->setAttribute(Qt::WA_ShowWithoutActivating, true);
    m_hoverBar->setAttribute(Qt::WA_TranslucentBackground, true);
    m_hoverBar->setAttribute(Qt::WA_StyledBackground, true);
    m_hoverBar->setStyleSheet(QStringLiteral(
        "QWidget { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 rgba(36, 42, 60, 224), stop:1 rgba(18, 22, 34, 232)); "
        "border: 1px solid rgba(255, 255, 255, 44); border-radius: 12px; }"
        "QToolButton { background: transparent; border: 1px solid transparent; border-radius: 7px; padding: 3px; color: #F0F5FF; font-size: 11px; }"
        "QToolButton:hover { background: rgba(255, 255, 255, 32); border-color: rgba(255, 255, 255, 34); }"
        "QToolButton:pressed { background: rgba(255, 255, 255, 16); }"));
    m_hoverBar->installEventFilter(this);
    auto* hlay = new QHBoxLayout(m_hoverBar);
    hlay->setContentsMargins(6, 4, 6, 4);
    hlay->setSpacing(3);

    auto addHoverBtn = [&](IconId icon, const QString& tip, const QColor& tint, auto slot) {
        auto* btn = new QToolButton(m_hoverBar);
        btn->setFixedSize(24, 24);
        btn->setIconSize(QSize(15, 15));
        btn->setIcon(makeIcon(icon, tint, 15));
        btn->setToolTip(tip);
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QToolButton::clicked, this, slot);
        hlay->addWidget(btn);
        return btn;
    };

    addHoverBtn(IconId::Ocr, QStringLiteral("识别文字 OCR (O)"), theme::kAccent, &PinWindow::triggerOcr);
    addHoverBtn(IconId::OverlayTranslate, QStringLiteral("贴图覆盖翻译 (T)"), theme::kAccent, &PinWindow::triggerOverlayTranslate);
    addHoverBtn(IconId::Translate, QStringLiteral("对照翻译弹窗 (Shift+T)"), QColor(200, 214, 236), &PinWindow::triggerTranslate);

    m_toggleTransBtn = new QToolButton(m_hoverBar);
    m_toggleTransBtn->setFixedHeight(24);
    m_toggleTransBtn->setCursor(Qt::PointingHandCursor);
    m_toggleTransBtn->setToolTip(QStringLiteral("切换原文 / 覆盖译文 (Tab)"));
    m_toggleTransBtn->setStyleSheet(QStringLiteral(
        "QToolButton { background: rgba(10, 132, 255, 190); color: #FFFFFF; border-radius: 4px; padding: 0 6px; font-size: 11px; font-weight: 600; }"
        "QToolButton:hover { background: #2492FF; }"));
    connect(m_toggleTransBtn, &QToolButton::clicked, this, &PinWindow::toggleOverlayTranslationView);
    m_toggleTransBtn->setVisible(false);
    hlay->addWidget(m_toggleTransBtn);

    addHoverBtn(IconId::Brush, QStringLiteral("二次标注 (Space)"), QColor(235, 240, 248), &PinWindow::toggleAnnotateMode);
    addHoverBtn(IconId::Copy, QStringLiteral("复制图像 (Ctrl+C)"), QColor(235, 240, 248), &PinWindow::copyImageToClipboard);
    addHoverBtn(IconId::Save, QStringLiteral("另存为 (Ctrl+S)"), QColor(235, 240, 248), [this]() {
        emit saveRequested(bakedOrientedImage());
    });
    addHoverBtn(IconId::Close, QStringLiteral("关闭贴图 (Esc)"), theme::kDanger, [this]() {
        emit closeRequested(this);
        close();
    });
    m_hoverBar->adjustSize();
    m_hoverBar->hide();

    m_hoverHideTimer.setSingleShot(true);
    connect(&m_hoverHideTimer, &QTimer::timeout, this, [this]() {
        if (!m_hovered && !m_hoverBarHovered) {
            if (m_hoverBar && m_hoverBar->isVisible() &&
                m_hoverBar->geometry().contains(QCursor::pos())) {
                return;
            }
            if (m_hoverBar) m_hoverBar->hide();
        }
    });

    // Floating secondary annotation toolbar
    m_toolbar = new CaptureToolbar(CaptureToolbar::Mode::Pin, nullptr, true);
    m_toolbar->hide();
    m_style = m_toolbar->currentStyle();

    connect(m_toolbar, &CaptureToolbar::toolChanged, this, [this](ToolType t) {
        if (m_textEditor->isVisible()) m_textEditor->finishAndCommit();
        m_activeTool = t;
        m_selectedAnnotationIdx = -1;
        setCursor(t == ToolType::Select ? Qt::ArrowCursor : (t == ToolType::Text ? Qt::IBeamCursor : Qt::CrossCursor));
        update();
    });
    connect(m_toolbar, &CaptureToolbar::styleChanged, this, [this](const AnnotationStyle& s) {
        m_style = s;
    });
    connect(m_toolbar, &CaptureToolbar::strokeMosaicChanged, this, [this](bool on) {
        m_strokeMosaic = on;
    });
    connect(m_toolbar, &CaptureToolbar::undoClicked, this, [this]() {
        if (m_annotations.undo()) {
            m_selectedAnnotationIdx = -1;
            m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
            rebuildOrientedCache();
            update();
        }
    });
    connect(m_toolbar, &CaptureToolbar::redoClicked, this, [this]() {
        if (m_annotations.redo()) {
            m_selectedAnnotationIdx = -1;
            m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
            rebuildOrientedCache();
            update();
        }
    });
    connect(m_toolbar, &CaptureToolbar::closeClicked, this, &PinWindow::exitAnnotateMode);

    m_textEditor = new TextEditorOverlay(this);
    connect(m_textEditor, &TextEditorOverlay::committed, this,
            [this](const QString& text, const QPointF& origImgPos, const QRectF& hint) {
                const qreal dpr = std::max(0.5, m_originalImage.devicePixelRatio());
                const qreal scale = dpr / std::max(0.15, m_zoom);
                AnnotationItem item;
                item.type = ToolType::Text;
                item.style = m_style;
                item.style.fontSize = std::max(12, qRound(m_style.fontSize * scale));
                item.start = origImgPos;
                item.rect = QRectF(origImgPos.x(), origImgPos.y(), hint.width() * scale, hint.height() * scale);
                item.text = text;
                m_annotations.push(item);
                m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
                rebuildOrientedCache();
                setFocus();
                update();
            });
    connect(m_textEditor, &TextEditorOverlay::canceled, this, [this]() {
        setFocus();
        update();
    });

    // Floating OCR bar
    m_ocrBar = new OcrActionBar(nullptr, true);
    m_ocrBar->hide();
    connect(m_ocrBar, &OcrActionBar::copySelectedClicked, this, [this]() {
        const QString s = m_ocrLayer.selectedText();
        if (!s.isEmpty()) {
            QApplication::clipboard()->setText(s);
            showToast(QStringLiteral("已复制选中文字"));
        }
    });
    connect(m_ocrBar, &OcrActionBar::copyAllClicked, this, [this]() {
        const QString all = m_ocrLayer.fullText();
        if (!all.isEmpty()) {
            QApplication::clipboard()->setText(all);
            showToast(QStringLiteral("已复制全部文字"));
        }
    });
    connect(m_ocrBar, &OcrActionBar::translateOverlayClicked, this, &PinWindow::triggerOverlayTranslate);
    connect(m_ocrBar, &OcrActionBar::translateClicked, this, [this]() {
        const QString txt = m_ocrLayer.selectedText().isEmpty() ? m_ocrLayer.fullText() : m_ocrLayer.selectedText();
        if (!txt.isEmpty()) {
            emit translateTextRequested(txt, mapToGlobal(QPoint(width(), 0)));
        }
    });
    connect(m_ocrBar, &OcrActionBar::closeClicked, this, &PinWindow::exitOcrMode);

    if (m_ocrService) {
        connect(m_ocrService, &OcrService::ocrFinished, this, [this](quint64 reqId, const OcrQtResult& res) {
            if (reqId != m_activeOcrReq) return;
            if (!m_ocrLayer.acceptResult(reqId, res)) return;
            if (!res.error.isEmpty()) {
                m_ocrBar->setStatusText(res.error);
            } else if (res.lines.isEmpty()) {
                m_ocrBar->setStatusText(QStringLiteral("未检测到可识别的文字"));
            } else {
                m_ocrBar->setStatusText(QStringLiteral("已识别 %1 行 · 点击或拖选复制").arg(res.lines.size()));
            }
            m_ocrBar->setHasSelection(false);
            positionFloatingBars();
            update();
        });
    }

    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, this, [this]() {
        m_toastText.clear();
        update();
    });

    rebuildOrientedCache();
    resize(logicalBaseSize());
}

PinWindow::~PinWindow() {
    m_hoverHideTimer.stop();
    if (m_hoverBar) {
        m_hoverBar->hide();
        m_hoverBar->deleteLater();
        m_hoverBar.clear();
    }
    if (m_toolbar) {
        m_toolbar->hide();
        m_toolbar->deleteLater();
        m_toolbar.clear();
    }
    if (m_ocrBar) {
        m_ocrBar->hide();
        m_ocrBar->deleteLater();
        m_ocrBar.clear();
    }
}

void PinWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    prepareFloatingToolWindow(this);
    if (m_hoverBar) {
        prepareFloatingToolWindow(m_hoverBar);
    }
    if (!m_cornerStyled && !m_hasTransparentCorners) {
        m_cornerStyled = true;
        applyWin11RoundedCorners(this, true, QColor(74, 82, 100));
    }
}

QTransform PinWindow::originalToOrientedTransform() const {
    const qreal w = m_originalImage.width();
    const qreal h = m_originalImage.height();
    QTransform t;
    t.translate(w * 0.5, h * 0.5);
    t.rotate(m_rotationDeg);
    t.scale(m_flipH ? -1.0 : 1.0, m_flipV ? -1.0 : 1.0);
    t.translate(-w * 0.5, -h * 0.5);
    const QRectF mapped = t.mapRect(QRectF(0, 0, w, h));
    QTransform finalT;
    finalT.translate(-mapped.x(), -mapped.y());
    return t * finalT;
}

const QImage& PinWindow::activeBaseImage() const {
    if (m_showingOverlayTranslation && !m_overlayTranslatedImage.isNull()) {
        return m_overlayTranslatedImage;
    }
    return m_originalImage;
}

void PinWindow::rebuildOrientedCache() {
    QImage baked = m_annotations.bake(activeBaseImage());
    baked.setDevicePixelRatio(1.0);
    if (m_rotationDeg != 0 || m_flipH || m_flipV) {
        baked = baked.transformed(originalToOrientedTransform(), Qt::SmoothTransformation);
    }
    baked.setDevicePixelRatio(m_originalImage.devicePixelRatio());
    m_orientedCache = std::move(baked);
}

QImage PinWindow::bakedOrientedImage() const {
    QImage img = m_orientedCache;
    img.setDevicePixelRatio(1.0);
    return img;
}

QSize PinWindow::logicalBaseSize() const {
    if (m_orientedCache.isNull()) return QSize(100, 100);
    const qreal dpr = std::max(0.5, m_orientedCache.devicePixelRatio());
    const int lw = std::max(24, qRound(m_orientedCache.width() / dpr));
    const int lh = std::max(24, qRound(m_orientedCache.height() / dpr));
    return QSize(lw, lh);
}

QPointF PinWindow::widgetToOriginalImage(const QPointF& widgetPt) const {
    if (width() <= 0 || height() <= 0 || m_orientedCache.isNull()) return {};
    const qreal ox = widgetPt.x() * m_orientedCache.width() / width();
    const qreal oy = widgetPt.y() * m_orientedCache.height() / height();
    bool ok = false;
    const QTransform inv = originalToOrientedTransform().inverted(&ok);
    return ok ? inv.map(QPointF(ox, oy)) : QPointF(ox, oy);
}

void PinWindow::updateWindowGeometryFromZoom(const QPoint* anchorGlobal, double oldZoom) {
    if (m_thumbnailMode) return;
    const QSize base = logicalBaseSize();
    const int newW = std::max(24, qRound(base.width() * m_zoom));
    const int newH = std::max(24, qRound(base.height() * m_zoom));

    QPoint newPos = pos();
    if (anchorGlobal && oldZoom > 0.0) {
        const QPointF rel = QPointF(*anchorGlobal - pos()) * (m_zoom / oldZoom);
        newPos = QPoint(qRound(anchorGlobal->x() - rel.x()), qRound(anchorGlobal->y() - rel.y()));
    }
    setGeometry(QRect(newPos, QSize(newW, newH)));
    positionFloatingBars();
}

void PinWindow::positionFloatingBars() {
    const QRect globalWinRect(mapToGlobal(QPoint(0, 0)), size());
    const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);

    if (m_hoverBar) {
        const bool showHover = (m_hovered || m_hoverBarHovered) && !m_thumbnailMode && !m_clickThrough &&
                               !m_annotateMode && !m_ocrLayer.isActive() && isVisible();
        if (showHover) {
            m_hoverBar->adjustSize();
            const QSize barSz = m_hoverBar->sizeHint();
            int bx = globalWinRect.right() - barSz.width() + 1;
            bx = std::clamp(bx, avail.left() + 6, std::max(avail.left() + 6, avail.right() - barSz.width() - 6));
            int by = globalWinRect.top() - barSz.height() - 6;
            if (by < avail.top() + 6) {
                by = std::min(avail.bottom() - barSz.height() - 6, globalWinRect.bottom() + 6);
            }
            m_hoverBar->setGeometry(bx, by, barSz.width(), barSz.height());
            m_hoverBar->show();
            m_hoverBar->raise();
        } else {
            m_hoverBar->hide();
        }
    }

    if (m_annotateMode && m_toolbar) {
        m_toolbar->positionNear(globalWinRect, avail);
        m_toolbar->show();
        prepareFloatingToolWindow(m_toolbar);
        m_toolbar->raise();
    }
    if (m_ocrLayer.isActive() && m_ocrBar) {
        m_ocrBar->positionNear(globalWinRect, avail);
        m_ocrBar->show();
        prepareFloatingToolWindow(m_ocrBar);
        m_ocrBar->raise();
    }
}

void PinWindow::setClickThrough(bool enabled) {
    m_clickThrough = enabled;
    if (enabled) {
        if (m_annotateMode) exitAnnotateMode();
        if (m_ocrLayer.isActive()) exitOcrMode();
        if (m_hoverBar) m_hoverBar->hide();
    }
    ::setClickThrough(this, enabled);
    showToast(enabled ? QStringLiteral("已开启鼠标穿透") : QStringLiteral("已关闭鼠标穿透"));
}

void PinWindow::toggleAnnotateMode() {
    if (m_thumbnailMode) toggleThumbnailMode();
    if (m_ocrLayer.isActive()) exitOcrMode();

    m_annotateMode = !m_annotateMode;
    if (!m_annotateMode) {
        exitAnnotateMode();
        return;
    }

    if (m_activeTool == ToolType::Select) {
        m_activeTool = ToolType::Brush;
        if (m_toolbar) {
            m_toolbar->setActiveTool(ToolType::Brush);
        }
        setCursor(Qt::CrossCursor);
    }
    if (m_toolbar) {
        m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
    }
    positionFloatingBars();
    update();
}

void PinWindow::exitAnnotateMode() {
    if (m_textEditor && m_textEditor->isVisible()) {
        m_textEditor->finishAndCommit();
    }
    m_annotateMode = false;
    m_drawingAnnotation = false;
    m_movingAnnotation = false;
    m_selectedAnnotationIdx = -1;
    m_activeTool = ToolType::Select;
    m_toolbar->setActiveTool(ToolType::Select);
    m_toolbar->hide();
    setCursor(Qt::ArrowCursor);
    positionFloatingBars();
    update();
}

void PinWindow::triggerOcr() {
    if (!m_ocrService) return;
    if (m_thumbnailMode) toggleThumbnailMode();
    if (m_annotateMode) exitAnnotateMode();

    const QImage img = bakedOrientedImage();
    if (img.isNull()) return;

    m_activeOcrReq = m_ocrService->recognizeAsync(img, m_ocrLang);
    m_ocrLayer.beginLoading(m_activeOcrReq, img.size());
    m_ocrBar->setStatusText(QStringLiteral("正在离线识别文字..."));
    m_ocrBar->setHasSelection(false);
    positionFloatingBars();
    update();
}

void PinWindow::setOverlayTranslating(bool loading, const QString& status) {
    m_overlayTranslating = loading;
    if (!status.isEmpty()) {
        showToast(status);
    } else {
        update();
    }
}

void PinWindow::setOverlayTranslationResult(const QImage& translatedImage, const QString& translatedText) {
    m_overlayTranslating = false;
    m_overlayTranslatedImage = translatedImage;
    if (!translatedText.trimmed().isEmpty()) {
        m_sourceText = translatedText;
    }
    m_showingOverlayTranslation = !m_overlayTranslatedImage.isNull();
    if (m_toggleTransBtn) {
        m_toggleTransBtn->setVisible(m_showingOverlayTranslation);
        m_toggleTransBtn->setText(m_showingOverlayTranslation ? QStringLiteral("译/原") : QStringLiteral("原文"));
        if (m_hoverBar) m_hoverBar->adjustSize();
    }
    rebuildOrientedCache();
    positionFloatingBars();
    update();
    if (m_showingOverlayTranslation) {
        showToast(QStringLiteral("已生成覆盖译文 (Tab 切换原文)"));
    }
}

void PinWindow::toggleOverlayTranslationView() {
    if (m_overlayTranslatedImage.isNull()) return;
    m_showingOverlayTranslation = !m_showingOverlayTranslation;
    if (m_toggleTransBtn) {
        m_toggleTransBtn->setText(m_showingOverlayTranslation ? QStringLiteral("译/原") : QStringLiteral("原/译"));
    }
    rebuildOrientedCache();
    update();
    showToast(m_showingOverlayTranslation ? QStringLiteral("已切换：覆盖译文") : QStringLiteral("已切换：原始截图"));
}

void PinWindow::triggerOverlayTranslate() {
    if (m_thumbnailMode) toggleThumbnailMode();
    if (m_annotateMode) exitAnnotateMode();
    if (m_ocrLayer.isActive()) exitOcrMode();

    const QImage base = m_annotations.bake(m_originalImage);
    if (!base.isNull()) {
        emit translateOverlayRequested(this, base);
    }
}

void PinWindow::triggerTranslate() {
    const QPoint anchor = mapToGlobal(QPoint(width(), 0));
    if (m_ocrLayer.isActive()) {
        const QString txt = m_ocrLayer.selectedText().isEmpty() ? m_ocrLayer.fullText() : m_ocrLayer.selectedText();
        if (!txt.isEmpty()) {
            emit translateTextRequested(txt, anchor);
            return;
        }
    }
    if (!m_sourceText.trimmed().isEmpty()) {
        emit translateTextRequested(m_sourceText, anchor);
        return;
    }
    const QImage img = bakedOrientedImage();
    if (!img.isNull()) {
        emit translateImageRequested(img, anchor);
    }
}

void PinWindow::exitOcrMode() {
    m_activeOcrReq = 0;
    m_ocrLayer.clear();
    if (m_ocrBar) m_ocrBar->hide();
    setCursor(Qt::ArrowCursor);
    positionFloatingBars();
    update();
}

void PinWindow::toggleThumbnailMode() {
    if (m_annotateMode) exitAnnotateMode();
    if (m_ocrLayer.isActive()) exitOcrMode();

    m_thumbnailMode = !m_thumbnailMode;
    const QPoint center = geometry().center();
    if (m_thumbnailMode) {
        m_savedNormalSize = size();
        const int sz = 64;
        setGeometry(center.x() - sz / 2, center.y() - sz / 2, sz, sz);
    } else {
        const QSize restore = m_savedNormalSize.isEmpty() ? logicalBaseSize() : m_savedNormalSize;
        setGeometry(center.x() - restore.width() / 2, center.y() - restore.height() / 2, restore.width(), restore.height());
    }
    positionFloatingBars();
    update();
}

void PinWindow::rotateBy(int deltaDeg) {
    m_rotationDeg = (m_rotationDeg + deltaDeg + 360) % 360;
    rebuildOrientedCache();
    const QPoint c = geometry().center();
    updateWindowGeometryFromZoom(&c, m_zoom);
    update();
}

void PinWindow::flipHorizontal() {
    m_flipH = !m_flipH;
    rebuildOrientedCache();
    update();
}

void PinWindow::flipVertical() {
    m_flipV = !m_flipV;
    rebuildOrientedCache();
    update();
}

void PinWindow::resetView() {
    m_rotationDeg = 0;
    m_flipH = false;
    m_flipV = false;
    m_zoom = 1.0;
    m_opacity = 1.0;
    setWindowOpacity(1.0);
    if (m_thumbnailMode) m_thumbnailMode = false;
    rebuildOrientedCache();
    resize(logicalBaseSize());
    positionFloatingBars();
    showToast(QStringLiteral("已重置视图 (100%)"));
}

void PinWindow::copyImageToClipboard() {
    QApplication::clipboard()->setImage(bakedOrientedImage());
    showToast(QStringLiteral("已复制图像"));
}

void PinWindow::copyTextToClipboard() {
    const QString txt = m_ocrLayer.isActive() && !m_ocrLayer.fullText().isEmpty()
        ? m_ocrLayer.fullText()
        : m_sourceText;
    if (!txt.isEmpty()) {
        QApplication::clipboard()->setText(txt);
        showToast(QStringLiteral("已复制文本"));
    }
}

void PinWindow::showToast(const QString& text) {
    m_toastText = text;
    m_toastTimer.start(1300);
    update();
}

void PinWindow::commitDraftAnnotation() {
    const ToolType t = m_draftItem.type;
    bool valid = false;
    if (t == ToolType::Rect || t == ToolType::Ellipse) {
        m_draftItem.rect = m_draftItem.rect.normalized();
        valid = (m_draftItem.rect.width() >= 3.0 || m_draftItem.rect.height() >= 3.0);
    } else if (t == ToolType::Arrow) {
        valid = std::hypot(m_draftItem.end.x() - m_draftItem.start.x(),
                           m_draftItem.end.y() - m_draftItem.start.y()) >= 5.0;
    } else if (t == ToolType::Brush || t == ToolType::Highlighter) {
        valid = !m_draftItem.points.isEmpty();
    } else if (t == ToolType::Mosaic || t == ToolType::Blur) {
        if (m_draftItem.strokeMosaic) {
            valid = !m_draftItem.points.isEmpty();
        } else {
            m_draftItem.rect = m_draftItem.rect.normalized();
            valid = (m_draftItem.rect.width() >= 4.0 && m_draftItem.rect.height() >= 4.0);
        }
    }
    if (valid) {
        m_annotations.push(m_draftItem);
        m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
        rebuildOrientedCache();
    }
    m_draftItem = {};
}

void PinWindow::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QImage display = m_orientedCache;
    if (m_drawingAnnotation && !m_originalImage.isNull()) {
        AnnotationModel preview = m_annotations;
        preview.push(m_draftItem);
        QImage baked = preview.bake(activeBaseImage());
        baked.setDevicePixelRatio(1.0);
        if (m_rotationDeg != 0 || m_flipH || m_flipV) {
            baked = baked.transformed(originalToOrientedTransform(), Qt::SmoothTransformation);
        }
        display = baked;
    } else {
        display.setDevicePixelRatio(1.0);
    }

    p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 4.0);
    p.drawImage(rect(), display);

    // Subtle crisp border so white screenshots remain clearly visible (omit hard rect on rounded transparent pins unless annotating)
    if (!m_hasTransparentCorners) {
        p.setPen(QPen(QColor(0, 0, 0, 90), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
        p.setPen(QPen(m_annotateMode ? theme::kAccent : QColor(255, 255, 255, 48), 1.0));
        p.drawRect(rect().adjusted(1, 1, -2, -2));
    } else if (m_annotateMode) {
        p.setPen(QPen(theme::kAccent, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(1, 1, -2, -2));
    }

    if (m_ocrLayer.isActive()) {
        m_ocrLayer.paint(p, QRectF(rect()));
    }

    const QString bottomBadge = !m_toastText.isEmpty()
        ? m_toastText
        : (m_overlayTranslating ? QStringLiteral("正在覆盖翻译...") : QString());
    if (!bottomBadge.isEmpty() && width() >= 72) {
        QFont tf(QStringLiteral("Microsoft YaHei UI"));
        tf.setPixelSize(11);
        p.setFont(tf);
        const QFontMetrics fm(tf);
        const int tw = std::min(width() - 12, fm.horizontalAdvance(bottomBadge) + 20);
        const QRect tr((width() - tw) / 2, height() - 34, tw, 26);
        theme::paintMacGlassPanel(p, tr, 6.0);
        p.setPen(theme::kTextPrimary);
        p.drawText(tr, Qt::AlignCenter, bottomBadge);
    }
}

bool PinWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_hoverBar.data()) {
        if (event->type() == QEvent::Enter) {
            m_hoverBarHovered = true;
            m_hoverHideTimer.stop();
        } else if (event->type() == QEvent::Leave) {
            m_hoverBarHovered = false;
            m_hoverHideTimer.start(180);
        }
    }
    return QWidget::eventFilter(watched, event);
}

void PinWindow::enterEvent(QEnterEvent* event) {
    QWidget::enterEvent(event);
    m_hovered = true;
    m_hoverHideTimer.stop();
    positionFloatingBars();
}

void PinWindow::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    m_hovered = false;
    m_hoverHideTimer.start(180);
}

void PinWindow::hideEvent(QHideEvent* event) {
    m_dragPressed = false;
    m_draggingWindow = false;
    QWidget::hideEvent(event);
}

void PinWindow::focusOutEvent(QFocusEvent* event) {
    m_dragPressed = false;
    m_draggingWindow = false;
    QWidget::focusOutEvent(event);
}

void PinWindow::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;

    if (m_ocrLayer.isActive()) {
        if (m_ocrLayer.handleMousePress(event->position(), QRectF(rect()))) {
            update();
        }
        return;
    }

    if (m_annotateMode) {
        if (m_textEditor->isVisible()) {
            m_textEditor->finishAndCommit();
            return;
        }

        const QPointF origPt = widgetToOriginalImage(event->position());
        const qreal dpr = std::max(0.5, m_originalImage.devicePixelRatio());
        const qreal scale = dpr / std::max(0.15, m_zoom);

        if (m_activeTool == ToolType::Select) {
            const int hit = m_annotations.hitTest(origPt, 8.0 * scale);
            if (hit >= 0) {
                m_selectedAnnotationIdx = hit;
                m_annotations.recordUndoState();
                m_movingAnnotation = true;
                m_annDragLastOrig = origPt;
                update();
                return;
            }
            m_selectedAnnotationIdx = -1;
            update();
            return;
        } else {
            AnnotationStyle eff = m_style;
            eff.strokeWidth = std::max(1, qRound(m_style.strokeWidth * scale));
            eff.fontSize = std::max(12, qRound(m_style.fontSize * scale));
            eff.mosaicBlockSize = std::max(4, qRound(m_style.mosaicBlockSize * scale));

            if (m_activeTool == ToolType::Text) {
                m_textEditor->startAt(event->pos(), origPt, m_style.color, m_style.fontSize, rect());
                return;
            }
            if (m_activeTool == ToolType::NumberBadge) {
                AnnotationItem item;
                item.type = ToolType::NumberBadge;
                item.style = eff;
                item.start = origPt;
                item.badgeNumber = m_annotations.nextBadgeNumber();
                m_annotations.push(item);
                m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
                rebuildOrientedCache();
                update();
                return;
            }

            m_drawingAnnotation = true;
            m_draftItem = {};
            m_draftItem.type = m_activeTool;
            m_draftItem.style = eff;
            m_draftItem.strokeMosaic = m_strokeMosaic;
            m_draftItem.start = origPt;
            m_draftItem.end = origPt;
            m_draftItem.rect = QRectF(origPt, origPt);
            if (m_activeTool == ToolType::Brush || m_activeTool == ToolType::Highlighter ||
                ((m_activeTool == ToolType::Mosaic || m_activeTool == ToolType::Blur) && m_strokeMosaic)) {
                m_draftItem.points.push_back(origPt);
            }
            update();
            return;
        }
    }

    m_dragPressed = true;
    m_draggingWindow = false;
    m_dragPressGlobal = event->globalPosition();
    m_dragInitialWinPos = frameGeometry().topLeft();
}

void PinWindow::mouseMoveEvent(QMouseEvent* event) {
    if (m_ocrLayer.isActive()) {
        if (m_ocrLayer.handleMouseMove(event->position(), QRectF(rect()))) {
            update();
        }
        setCursor(m_ocrLayer.containsPoint(event->position(), QRectF(rect())) ? Qt::IBeamCursor : Qt::ArrowCursor);
        return;
    }

    if (m_drawingAnnotation) {
        const QPointF origPt = widgetToOriginalImage(event->position());
        m_draftItem.end = origPt;
        m_draftItem.rect = QRectF(m_draftItem.start, origPt);
        if (m_draftItem.type == ToolType::Brush || m_draftItem.type == ToolType::Highlighter ||
            ((m_draftItem.type == ToolType::Mosaic || m_draftItem.type == ToolType::Blur) && m_draftItem.strokeMosaic)) {
            if (m_draftItem.points.isEmpty() ||
                std::hypot(origPt.x() - m_draftItem.points.last().x(),
                           origPt.y() - m_draftItem.points.last().y()) >= 2.0) {
                m_draftItem.points.push_back(origPt);
            }
        }
        update();
        return;
    }

    if (m_movingAnnotation) {
        const QPointF origPt = widgetToOriginalImage(event->position());
        m_annotations.moveItem(m_selectedAnnotationIdx, origPt - m_annDragLastOrig);
        m_annDragLastOrig = origPt;
        rebuildOrientedCache();
        update();
        return;
    }

    if (m_dragPressed || m_draggingWindow) {
        if (!(event->buttons() & Qt::LeftButton)) {
            m_dragPressed = false;
            m_draggingWindow = false;
            return;
        }
        const QPointF delta = event->globalPosition() - m_dragPressGlobal;
        if (!m_draggingWindow && std::hypot(delta.x(), delta.y()) < 3.0) {
            return;
        }
        m_draggingWindow = true;
        move(m_dragInitialWinPos + delta.toPoint());
        positionFloatingBars();
    }
}

void PinWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;

    if (m_ocrLayer.isActive()) {
        QString copied;
        if (m_ocrLayer.handleMouseRelease(event->position(), QRectF(rect()), &copied)) {
            if (!copied.isEmpty()) {
                QApplication::clipboard()->setText(copied);
                showToast(QStringLiteral("已复制识别文字"));
            }
            m_ocrBar->setHasSelection(!m_ocrLayer.selectedText().isEmpty());
            update();
        }
        return;
    }

    if (m_drawingAnnotation) {
        m_drawingAnnotation = false;
        commitDraftAnnotation();
        update();
        return;
    }

    if (m_movingAnnotation) {
        m_movingAnnotation = false;
        m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
        update();
        return;
    }

    m_dragPressed = false;
    m_draggingWindow = false;
}

void PinWindow::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || m_annotateMode || m_ocrLayer.isActive()) return;
    if (m_doubleClickAction == QLatin1String("thumbnail")) {
        toggleThumbnailMode();
    } else {
        emit closeRequested(this);
        close();
    }
}

void PinWindow::wheelEvent(QWheelEvent* event) {
    const int delta = event->angleDelta().y();
    if (delta == 0) return;

    if (event->modifiers() & Qt::ControlModifier) {
        const double step = (delta > 0) ? 0.06 : -0.06;
        m_opacity = std::clamp(m_opacity + step, 0.15, 1.0);
        setWindowOpacity(m_opacity);
        showToast(QStringLiteral("透明度 %1%").arg(qRound(m_opacity * 100.0)));
        return;
    }

    if (m_thumbnailMode) return;
    const double oldZoom = m_zoom;
    const double factor = (delta > 0) ? 1.1 : (1.0 / 1.1);
    m_zoom = std::clamp(m_zoom * factor, 0.15, 8.0);
    const QPoint anchorGlobal = event->globalPosition().toPoint();
    updateWindowGeometryFromZoom(&anchorGlobal, oldZoom);
    showToast(QStringLiteral("%1%").arg(qRound(m_zoom * 100.0)));
}

void PinWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (m_textEditor && m_textEditor->isVisible()) {
            m_textEditor->finishAndCommit();
            return;
        }
        if (m_ocrLayer.isActive()) {
            exitOcrMode();
            return;
        }
        if (m_annotateMode) {
            exitAnnotateMode();
            return;
        }
        emit closeRequested(this);
        close();
        return;
    }

    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_C) {
        if (m_ocrLayer.isActive()) {
            const QString t = m_ocrLayer.selectedText().isEmpty() ? m_ocrLayer.fullText() : m_ocrLayer.selectedText();
            if (!t.isEmpty()) {
                QApplication::clipboard()->setText(t);
                showToast(QStringLiteral("已复制识别文字"));
            }
        } else {
            copyImageToClipboard();
        }
        return;
    }

    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_S) {
        emit saveRequested(bakedOrientedImage());
        return;
    }

    if (m_annotateMode) {
        if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_Z) {
            if (m_annotations.undo()) {
                m_selectedAnnotationIdx = -1;
                m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
                rebuildOrientedCache();
                update();
            }
            return;
        }
        if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_Y) {
            if (m_annotations.redo()) {
                m_selectedAnnotationIdx = -1;
                m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
                rebuildOrientedCache();
                update();
            }
            return;
        }
        if (event->key() == Qt::Key_Delete && m_selectedAnnotationIdx >= 0) {
            m_annotations.removeItem(m_selectedAnnotationIdx);
            m_selectedAnnotationIdx = -1;
            m_toolbar->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
            rebuildOrientedCache();
            update();
            return;
        }
    }

    switch (event->key()) {
        case Qt::Key_O:
            triggerOcr();
            break;
        case Qt::Key_T:
            if (event->modifiers() & Qt::ShiftModifier) {
                triggerTranslate();
            } else {
                triggerOverlayTranslate();
            }
            break;
        case Qt::Key_Tab:
            toggleOverlayTranslationView();
            break;
        case Qt::Key_Space:
            toggleAnnotateMode();
            break;
        case Qt::Key_L:
            rotateBy(-90);
            break;
        case Qt::Key_R:
            rotateBy(90);
            break;
        case Qt::Key_H:
            flipHorizontal();
            break;
        case Qt::Key_V:
            flipVertical();
            break;
        case Qt::Key_0:
        case Qt::Key_1:
            resetView();
            break;
        default:
            QWidget::keyPressEvent(event);
            break;
    }
}

void PinWindow::contextMenuEvent(QContextMenuEvent* event) {
    m_dragPressed = false;
    m_draggingWindow = false;
    QMenu menu(this);
    theme::polishDarkMenu(&menu);

    menu.addAction(makeIcon(IconId::Copy), QStringLiteral("复制图像 (Ctrl+C)"), this, &PinWindow::copyImageToClipboard);
    if (!m_sourceText.isEmpty() || (m_ocrLayer.isActive() && !m_ocrLayer.fullText().isEmpty())) {
        menu.addAction(QStringLiteral("复制文本"), this, &PinWindow::copyTextToClipboard);
    }
    menu.addAction(makeIcon(IconId::Save), QStringLiteral("另存为... (Ctrl+S)"), this, [this]() {
        emit saveRequested(bakedOrientedImage());
    });
    menu.addSeparator();

    menu.addAction(makeIcon(IconId::Ocr, theme::kAccent), QStringLiteral("识别文字 OCR (O)"), this, &PinWindow::triggerOcr);
    menu.addAction(makeIcon(IconId::OverlayTranslate, theme::kAccent), QStringLiteral("贴图覆盖翻译 (T)"), this, &PinWindow::triggerOverlayTranslate);
    menu.addAction(makeIcon(IconId::Translate, theme::kAccent), QStringLiteral("对照翻译弹窗 (Shift+T)"), this, &PinWindow::triggerTranslate);
    if (!m_overlayTranslatedImage.isNull()) {
        QAction* toggleTransAct = menu.addAction(QStringLiteral("显示覆盖译文 (Tab)"), this, &PinWindow::toggleOverlayTranslationView);
        toggleTransAct->setCheckable(true);
        toggleTransAct->setChecked(m_showingOverlayTranslation);
    }

    QAction* annAct = menu.addAction(makeIcon(IconId::Brush), QStringLiteral("二次标注 (Space)"), this, &PinWindow::toggleAnnotateMode);
    annAct->setCheckable(true);
    annAct->setChecked(m_annotateMode);

    QAction* ctAct = menu.addAction(makeIcon(IconId::MouseThrough), QStringLiteral("鼠标穿透"), this, [this](bool on) {
        setClickThrough(on);
    });
    ctAct->setCheckable(true);
    ctAct->setChecked(m_clickThrough);

    QMenu* transMenu = menu.addMenu(QStringLiteral("旋转与镜像"));
    theme::polishDarkMenu(transMenu);
    transMenu->addAction(makeIcon(IconId::RotateLeft), QStringLiteral("逆时针旋转 90° (L)"), this, [this]() { rotateBy(-90); });
    transMenu->addAction(makeIcon(IconId::RotateRight), QStringLiteral("顺时针旋转 90° (R)"), this, [this]() { rotateBy(90); });
    transMenu->addAction(makeIcon(IconId::FlipH), QStringLiteral("水平镜像 (H)"), this, &PinWindow::flipHorizontal);
    transMenu->addAction(makeIcon(IconId::FlipV), QStringLiteral("垂直镜像 (V)"), this, &PinWindow::flipVertical);
    transMenu->addSeparator();
    transMenu->addAction(QStringLiteral("重置视图 (0)"), this, &PinWindow::resetView);

    QAction* thumbAct = menu.addAction(makeIcon(IconId::Thumbnail), QStringLiteral("缩略图模式"), this, &PinWindow::toggleThumbnailMode);
    thumbAct->setCheckable(true);
    thumbAct->setChecked(m_thumbnailMode);

    menu.addSeparator();
    menu.addAction(makeIcon(IconId::Close, theme::kDanger), QStringLiteral("关闭贴图 (Esc)"), this, [this]() {
        emit closeRequested(this);
        close();
    });

    QPointer<PinWindow> guard(this);
    menu.exec(event->globalPos());
    if (!guard) return;
}
