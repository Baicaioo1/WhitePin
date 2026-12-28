#include "capture/capture_overlay.h"

#include "annotation/text_editor_overlay.h"
#include "capture/capture_toolbar.h"
#include "capture/color_utils.h"
#include "capture/magnifier_widget.h"
#include "ocr/ocr_worker.h"
#include "pin/card_renderer.h"
#include "translate/overlay_translator.h"
#include "platform/win_window_style.h"
#include "ui/glass_controls.h"
#include "ui/icon_factory.h"
#include "ui/mac_controls.h"
#include "ui/theme.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QCursor>
#include <QEvent>
#include <QHBoxLayout>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointer>
#include <QResizeEvent>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <thread>

namespace {

constexpr int kMinSelPx = 4;
constexpr int kHandleRadius = 5;

}  // namespace

CaptureOverlay::CaptureOverlay(
    const MonitorSnapshot& snapshot,
    const std::vector<DetectedRect>* windows,
    UiaElementCache* uiaCache,
    OcrService* ocrService,
    const QString& ocrLang,
    Intent intent,
    int initialCornerRadius,
    const QString& translateDisplayMode,
    TranslateService* translateService,
    const TranslateConfig& translateConfig,
    RecordMode initialRecordMode,
    QWidget* parent)
    : QWidget(parent),
      m_snap(snapshot),
      m_windows(windows),
      m_uiaCache(uiaCache),
      m_ocrService(ocrService),
      m_translateService(translateService),
      m_translateConfig(translateConfig),
      m_ocrLang(ocrLang),
      m_intent(intent),
      m_recordMode(initialRecordMode),
      m_cornerRadius(std::clamp(initialCornerRadius, 0, 48)),
      m_translateDisplayMode(overlay_translator::normalizeTranslateDisplayMode(translateDisplayMode)) {
#ifdef Q_OS_MACOS
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
#else
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
#endif
    setAttribute(Qt::WA_DeleteOnClose, false);
    setAttribute(Qt::WA_Hover, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
    setGeometry(m_snap.logicalRect);
    syncOriginOffset();

    // Match CaptureToolbar default style so lazy creation avoids first-frame widget overhead.
    m_style.color = QColor(255, 59, 48);
    m_style.strokeWidth = 3;
    m_style.fontSize = 18;
    m_style.mosaicBlockSize = 10;

    if (!m_snap.image.isNull()) {
        m_snapPixmap = QPixmap::fromImage(m_snap.image, Qt::NoFormatConversion);
    }

    // Run frosted-glass backdrop blur off the main UI thread so first-frame capture never stutters.
    if (!m_snap.image.isNull()) {
        QPointer<CaptureOverlay> guard(this);
        QImage snapCopy = m_snap.image;
        QTimer::singleShot(0, this, [guard, snapCopy]() {
            if (!guard) return;
            std::thread([guard, snapCopy]() {
                QImage blurred = blurBackdropImage(snapCopy, 8, 3);
                if (auto* app = QCoreApplication::instance()) {
                    QMetaObject::invokeMethod(
                        app,
                        [guard, blurred = std::move(blurred)]() mutable {
                            if (!guard) return;
                            guard->m_blurredBackdrop = std::move(blurred);
                            if (guard->m_toolbar && guard->m_toolbar->isVisible()) guard->m_toolbar->update();
                            if (guard->m_ocrBar && guard->m_ocrBar->isVisible()) guard->m_ocrBar->update();
                            if (guard->m_transBar && guard->m_transBar->isVisible()) guard->m_transBar->update();
                            guard->update();
                        },
                        Qt::QueuedConnection);
                }
            }).detach();
        });
    }

    if (m_intent == Intent::Record) {
        m_recordModeBar = new LiquidSegmentedBar(this);
        m_recordModeBar->addTab(makeIcon(IconId::Select, Qt::white, 14), QStringLiteral("框选区域"), static_cast<int>(RecordMode::Region));
        m_recordModeBar->addTab(makeIcon(IconId::Rect, Qt::white, 14), QStringLiteral("App 窗口"), static_cast<int>(RecordMode::Window));
        m_recordModeBar->addTab(makeIcon(IconId::Record, theme::kDanger, 14), QStringLiteral("全局录制"), static_cast<int>(RecordMode::FullScreen));
        m_recordModeBar->setCurrentIndex(static_cast<int>(m_recordMode), false);
        m_recordModeBar->adjustSize();
        connect(m_recordModeBar, &LiquidSegmentedBar::currentChanged, this, [this](int idx) {
            const RecordMode nextMode = static_cast<RecordMode>(std::clamp(idx, 0, 2));
            if (nextMode == RecordMode::Window) {
                emit windowPickerRequested();
                return;
            }
            if (nextMode != m_recordMode) {
                m_recordMode = nextMode;
                emit recordModeChanged(nextMode);
                m_hoverDepthIndex = 0;
                updateHoverHighlight(m_cursorLogical);
                update();
            }
        });
        updateRecordModeBarPos();
        m_recordModeBar->show();
    }

    if (m_ocrService) {
        connect(m_ocrService, &OcrService::ocrFinished, this, [this](quint64 reqId, const OcrQtResult& res) {
            if (reqId == m_activeTransOcrReq && m_inSelectionTransMode) {
                m_activeTransOcrReq = 0;
                SelectionTranslateBar* bar = ensureTransBar();
                if (!res.error.isEmpty()) {
                    bar->setTranslating(false);
                    bar->setStatusText(res.error);
                    positionTransBar();
                    return;
                }
                if (res.lines.isEmpty()) {
                    bar->setTranslating(false);
                    bar->setStatusText(QStringLiteral("选区内未识别到文字，可调整选区或点弹窗对照"));
                    positionTransBar();
                    return;
                }
                m_transOcrLines = res.lines;
                m_transSourceText = res.fullText;
                runSelectionTranslationForLines();
                return;
            }

            if (reqId != m_activeOcrReq) return;
            if (!m_ocrLayer.acceptResult(reqId, res)) return;

            OcrActionBar* ocrBar = ensureOcrBar();
            if (!res.error.isEmpty()) {
                ocrBar->setStatusText(res.error);
            } else if (res.lines.isEmpty()) {
                ocrBar->setStatusText(QStringLiteral("未检测到可识别的文字"));
            } else {
                ocrBar->setStatusText(QStringLiteral("已识别 %1 行 · 点击或拖选复制").arg(res.lines.size()));
            }
            ocrBar->setHasSelection(false);
            ocrBar->positionNear(toLocalLogicalInt(m_selectionPhys), rect());
            ocrBar->show();
            update();
        });
    }

    if (m_translateService) {
        connect(m_translateService, &TranslateService::translateFinished, this,
                [this](quint64 reqId, const TranslateResult& res) {
                    if (reqId != m_activeTransReq || !m_inSelectionTransMode) return;
                    m_activeTransReq = 0;
                    SelectionTranslateBar* bar = ensureTransBar();
                    bar->setTranslating(false);
                    if (!res.error.isEmpty()) {
                        bar->setStatusText(QStringLiteral("翻译失败：%1").arg(res.error));
                        positionTransBar();
                        return;
                    }
                    const QStringList transBlocks = overlay_translator::unpackTranslatedLines(
                        res.translatedText, m_transBlocks.size());
                    m_translatedOverlayImg = overlay_translator::renderTranslatedBlocksImage(
                        m_transBaseNoCorners, m_transBlocks, transBlocks, m_transOcrLines);
                    m_translatedText = res.translatedText;
                    m_showingTranslation = !m_translatedOverlayImg.isNull();
                    bar->setHasTranslation(m_showingTranslation, m_showingTranslation);
                    bar->setStatusText(m_activeTransDisplayMode == QLatin1String("compare")
                                           ? QStringLiteral("对照已译 %1 块 (%2 行) · Tab 切覆盖")
                                                 .arg(m_transBlocks.size())
                                                 .arg(m_transFilteredLines.size())
                                           : QStringLiteral("选区已译 %1 块 (%2 行) · Tab 切换")
                                                 .arg(m_transBlocks.size())
                                                 .arg(m_transFilteredLines.size()));
                    positionTransBar();
                    update();
                });
    }

    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, this, [this]() {
        m_toastText.clear();
        update();
    });

    m_cursorLogical = mapFromGlobal(QCursor::pos());
    if (rect().contains(m_cursorLogical)) {
        updateHoverHighlight(m_cursorLogical);
    }
}

CaptureToolbar* CaptureOverlay::ensureToolbar() {
    if (m_toolbar) return m_toolbar;
    const QSize canvasSize = m_snap.logicalRect.size().isEmpty() ? m_snap.image.size() : m_snap.logicalRect.size();
    m_toolbar = new CaptureToolbar(CaptureToolbar::Mode::Capture, this, false);
    m_toolbar->setCornerRadius(m_cornerRadius);
    m_toolbar->setDefaultTranslateDisplayMode(m_translateDisplayMode);
    m_toolbar->setBackdropSource(&m_blurredBackdrop, canvasSize, this);
    m_toolbar->installEventFilter(this);
    if (QWidget* mp = m_toolbar->mainPanel()) mp->installEventFilter(this);
    if (QWidget* sp = m_toolbar->stylePanel()) sp->installEventFilter(this);
    m_toolbar->hide();
    m_style = m_toolbar->currentStyle();

    connect(m_toolbar, &CaptureToolbar::toolChanged, this, [this](ToolType tool) {
        if (m_textEditor && m_textEditor->isVisible()) {
            m_textEditor->finishAndCommit();
        }
        m_activeTool = tool;
        m_selectedAnnotationIdx = -1;
        if (m_state == State::Selected) {
            syncToolbar();
        }
        setFocus();
        update();
    });
    connect(m_toolbar, &CaptureToolbar::styleChanged, this, [this](const AnnotationStyle& s) {
        m_style = s;
        setFocus();
    });
    connect(m_toolbar, &CaptureToolbar::strokeMosaicChanged, this, [this](bool on) {
        m_strokeMosaic = on;
        setFocus();
    });
    connect(m_toolbar, &CaptureToolbar::cornerRadiusChanged, this, [this](int r) {
        m_cornerRadius = std::clamp(r, 0, 48);
        emit cornerRadiusChanged(m_cornerRadius);
        if (m_state == State::Selected) {
            syncToolbar();
        }
        setFocus();
        update();
    });
    connect(m_toolbar, &CaptureToolbar::undoClicked, this, [this]() {
        if (m_annotations.undo()) {
            m_selectedAnnotationIdx = -1;
            syncToolbar();
            update();
        }
        setFocus();
    });
    connect(m_toolbar, &CaptureToolbar::redoClicked, this, [this]() {
        if (m_annotations.redo()) {
            m_selectedAnnotationIdx = -1;
            syncToolbar();
            update();
        }
        setFocus();
    });
    connect(m_toolbar, &CaptureToolbar::ocrClicked, this, &CaptureOverlay::triggerOcr);
    connect(m_toolbar, &CaptureToolbar::translateModeRequested, this, &CaptureOverlay::triggerTranslateWithMode);
    connect(m_toolbar, &CaptureToolbar::scrollCaptureClicked, this, &CaptureOverlay::triggerScrollCapture);
    connect(m_toolbar, &CaptureToolbar::recordClicked, this, &CaptureOverlay::triggerRecord);
    connect(m_toolbar, &CaptureToolbar::pinClicked, this, &CaptureOverlay::triggerPin);
    connect(m_toolbar, &CaptureToolbar::saveClicked, this, &CaptureOverlay::triggerSave);
    connect(m_toolbar, &CaptureToolbar::copyClicked, this, &CaptureOverlay::triggerCopy);
    connect(m_toolbar, &CaptureToolbar::closeClicked, this, &CaptureOverlay::cancelRequested);
    return m_toolbar;
}

TextEditorOverlay* CaptureOverlay::ensureTextEditor() {
    if (m_textEditor) return m_textEditor;
    m_textEditor = new TextEditorOverlay(this);
    connect(m_textEditor, &TextEditorOverlay::committed, this,
            [this](const QString& text, const QPointF& imgPos, const QRectF& hint) {
                AnnotationItem item;
                item.type = ToolType::Text;
                item.style = m_style;
                item.style.fontSize = qRound(m_style.fontSize * m_snap.dpr);
                item.start = imgPos;
                item.rect = QRectF(
                    imgPos.x(),
                    imgPos.y(),
                    hint.width() * m_snap.dpr,
                    hint.height() * m_snap.dpr);
                item.text = text;
                m_annotations.push(item);
                syncToolbar();
                setFocus();
                update();
            });
    connect(m_textEditor, &TextEditorOverlay::canceled, this, [this]() {
        setFocus();
        update();
    });
    return m_textEditor;
}

OcrActionBar* CaptureOverlay::ensureOcrBar() {
    if (m_ocrBar) return m_ocrBar;
    const QSize canvasSize = m_snap.logicalRect.size().isEmpty() ? m_snap.image.size() : m_snap.logicalRect.size();
    m_ocrBar = new OcrActionBar(this, false);
    m_ocrBar->setBackdropSource(&m_blurredBackdrop, canvasSize, this);
    m_ocrBar->installEventFilter(this);
    m_ocrBar->hide();
    connect(m_ocrBar, &OcrActionBar::copySelectedClicked, this, [this]() {
        const QString sel = m_ocrLayer.selectedText();
        if (!sel.isEmpty()) {
            QApplication::clipboard()->setText(sel);
            showToast(QStringLiteral("已复制选中文字"));
        }
    });
    connect(m_ocrBar, &OcrActionBar::copyAllClicked, this, [this]() {
        const QString all = m_ocrLayer.fullText();
        if (!all.isEmpty()) {
            QApplication::clipboard()->setText(all);
            showToast(QStringLiteral("已复制全部识别文字"));
        }
    });
    connect(m_ocrBar, &OcrActionBar::translateOverlayClicked, this, [this]() {
        const OcrQtResult pre = m_ocrLayer.result();
        const bool hasLines = !pre.lines.isEmpty();
        m_activeOcrReq = 0;
        m_ocrLayer.clear();
        m_ocrBar->hide();
        startInSelectionOverlayTranslate(hasLines ? &pre : nullptr, QStringLiteral("overlay"));
    });
    connect(m_ocrBar, &OcrActionBar::translateCompareClicked, this, [this]() {
        const OcrQtResult pre = m_ocrLayer.result();
        const bool hasLines = !pre.lines.isEmpty();
        m_activeOcrReq = 0;
        m_ocrLayer.clear();
        m_ocrBar->hide();
        startInSelectionOverlayTranslate(hasLines ? &pre : nullptr, QStringLiteral("compare"));
    });
    connect(m_ocrBar, &OcrActionBar::translateClicked, this, [this]() {
        const QString txt = m_ocrLayer.selectedText().isEmpty() ? m_ocrLayer.fullText() : m_ocrLayer.selectedText();
        if (!txt.isEmpty()) {
            const QPoint anchor = mapToGlobal(toLocalLogicalInt(m_selectionPhys).topRight());
            emit translateTextRequested(txt, anchor);
        }
    });
    connect(m_ocrBar, &OcrActionBar::closeClicked, this, &CaptureOverlay::exitOcrMode);
    return m_ocrBar;
}

SelectionTranslateBar* CaptureOverlay::ensureTransBar() {
    if (m_transBar) return m_transBar;
    const QSize canvasSize = m_snap.logicalRect.size().isEmpty() ? m_snap.image.size() : m_snap.logicalRect.size();
    m_transBar = new SelectionTranslateBar(this);
    m_transBar->setBackdropSource(&m_blurredBackdrop, canvasSize, this);
    m_transBar->setTargetLanguage(m_translateConfig.targetLang);
    m_transBar->setActiveDisplayMode(m_activeTransDisplayMode);
    m_transBar->installEventFilter(this);
    m_transBar->hide();
    connect(m_transBar, &SelectionTranslateBar::targetLangChanged, this, [this](const QString& langCode) {
        m_translateConfig.targetLang = langCode;
        if (m_inSelectionTransMode && !m_transOcrLines.isEmpty()) {
            runSelectionTranslationForLines();
        }
    });
    connect(m_transBar, &SelectionTranslateBar::toggleOriginalClicked, this, &CaptureOverlay::toggleSelectionTranslationView);
    connect(m_transBar, &SelectionTranslateBar::switchDisplayModeRequested, this, &CaptureOverlay::triggerTranslateWithMode);
    connect(m_transBar, &SelectionTranslateBar::copyTextClicked, this, [this]() {
        if (!m_translatedText.trimmed().isEmpty()) {
            QApplication::clipboard()->setText(m_translatedText);
            showToast(QStringLiteral("已复制选区译文"));
        }
    });
    connect(m_transBar, &SelectionTranslateBar::copyImageClicked, this, &CaptureOverlay::triggerCopy);
    connect(m_transBar, &SelectionTranslateBar::pinImageClicked, this, &CaptureOverlay::triggerPin);
    connect(m_transBar, &SelectionTranslateBar::closeClicked, this, &CaptureOverlay::exitSelectionTranslateMode);
    return m_transBar;
}

void CaptureOverlay::positionTransBar() {
    if (!m_transBar) return;
    const QRect selLog = toLocalLogicalInt(m_selectionPhys);
    QRect avoidRect;
    if (m_activeTransDisplayMode == QLatin1String("compare") && !selLog.isEmpty()) {
        m_comparePanelLog = overlay_translator::computeComparePanelRect(QRectF(selLog), rect(), 12.0, 8.0);
        avoidRect = m_comparePanelLog.toAlignedRect();
    } else {
        m_comparePanelLog = {};
    }
    m_transBar->positionNear(selLog, rect(), avoidRect);
}

void CaptureOverlay::syncOriginOffset() {
    m_cachedOriginOffset = captureOverlayOriginOffset(this, m_snap.logicalRect);
}

QPoint CaptureOverlay::monitorOriginOffset() const {
    return m_cachedOriginOffset;
}

double CaptureOverlay::scaleX() const {
    if (m_snap.logicalRect.width() > 0 && m_snap.image.width() > 0) {
        return static_cast<double>(m_snap.image.width()) / m_snap.logicalRect.width();
    }
    return m_snap.dpr > 0.0 ? m_snap.dpr : 1.0;
}

double CaptureOverlay::scaleY() const {
    if (m_snap.logicalRect.height() > 0 && m_snap.image.height() > 0) {
        return static_cast<double>(m_snap.image.height()) / m_snap.logicalRect.height();
    }
    return m_snap.dpr > 0.0 ? m_snap.dpr : 1.0;
}

QPointF CaptureOverlay::toLocalPhysical(const QPointF& logicalPt) const {
    const QPoint off = monitorOriginOffset();
    const qreal px = std::clamp((logicalPt.x() + off.x()) * scaleX(), 0.0, static_cast<qreal>(m_snap.image.width()));
    const qreal py = std::clamp((logicalPt.y() + off.y()) * scaleY(), 0.0, static_cast<qreal>(m_snap.image.height()));
    return QPointF(px, py);
}

QPoint CaptureOverlay::toLocalPhysicalInt(const QPoint& logicalPt) const {
    const QPoint off = monitorOriginOffset();
    const int maxX = std::max(0, m_snap.image.width() - 1);
    const int maxY = std::max(0, m_snap.image.height() - 1);
    const int px = std::clamp(qRound((logicalPt.x() + off.x()) * scaleX()), 0, maxX);
    const int py = std::clamp(qRound((logicalPt.y() + off.y()) * scaleY()), 0, maxY);
    return QPoint(px, py);
}

QRectF CaptureOverlay::toLocalLogical(const QRectF& physRect) const {
    const QPoint off = monitorOriginOffset();
    const double sx = scaleX();
    const double sy = scaleY();
    return QRectF(
        physRect.x() / sx - off.x(),
        physRect.y() / sy - off.y(),
        physRect.width() / sx,
        physRect.height() / sy);
}

QRect CaptureOverlay::toLocalLogicalInt(const QRect& physRect) const {
    return toLocalLogical(QRectF(physRect)).toAlignedRect();
}

void CaptureOverlay::clearHoverState() {
    m_suppressHover = true;
    m_externalHoverActive = false;
    m_hoverStackPhys.clear();
    m_hoverDepthIndex = 0;
    m_hoverPhys = {};
    m_hoverWindowId = 0;
    m_hoverWindowTitle.clear();
    if (m_state == State::Hovering || m_state == State::Selected) {
        update();
    }
}

void CaptureOverlay::clearSelection() {
    if (m_state == State::Hovering && m_selectionPhys.isEmpty()) return;
    if (m_textEditor && m_textEditor->isVisible()) m_textEditor->hide();
    if (m_ocrLayer.isActive()) {
        m_activeOcrReq = 0;
        m_ocrLayer.clear();
    }
    if (m_inSelectionTransMode) {
        m_activeTransOcrReq = 0;
        m_activeTransReq = 0;
        m_inSelectionTransMode = false;
        m_showingTranslation = false;
        m_translatedOverlayImg = {};
    }
    m_state = State::Hovering;
    m_selectionPhys = {};
    m_compareOverflowConfirmed = false;
    hideCompareOverflowPrompt();
    m_annotations.clear();
    m_selectedAnnotationIdx = -1;
    m_externalHoverActive = false;
    if (m_toolbar) m_toolbar->hide();
    if (m_ocrBar) m_ocrBar->hide();
    if (m_transBar) m_transBar->hide();
    update();
}

void CaptureOverlay::setRecordMode(RecordMode mode) {
    if (m_recordMode == mode) return;
    m_recordMode = mode;
    if (m_recordModeBar) {
        const QSignalBlocker b(m_recordModeBar);
        m_recordModeBar->setCurrentIndex(static_cast<int>(mode), false);
    }
    m_hoverDepthIndex = 0;
    if (m_state == State::Hovering) {
        updateHoverHighlight(m_cursorLogical);
    }
    update();
}

void CaptureOverlay::updateRecordModeBarPos() {
    if (!m_recordModeBar) return;
    const QSize sz = m_recordModeBar->sizeHint();
    const int bx = std::clamp(width() / 2 - sz.width() / 2, 12, std::max(12, width() - sz.width() - 12));
    m_recordModeBar->setGeometry(bx, 18, sz.width(), sz.height());
    m_recordModeBar->raise();
}

void CaptureOverlay::emitRecordTargetForCurrentHover() {
    const QRect imgBounds(0, 0, m_snap.image.width(), m_snap.image.height());
    const QRect localPhys = (m_recordMode == RecordMode::FullScreen)
        ? imgBounds
        : m_hoverPhys.intersected(imgBounds);
    if (localPhys.width() < 16 || localPhys.height() < 16) {
        showToast(QStringLiteral("请选择有效窗口或区域"));
        return;
    }
    RecordTarget target;
    target.mode = m_recordMode;
    target.physicalRect = localPhys.translated(m_snap.physicalRect.topLeft());
    const QRect localLog = toLocalLogicalInt(localPhys);
    const QPoint globalTopLeft =
        m_snap.logicalRect.topLeft() +
        QPoint(qRound(localPhys.x() / scaleX()), qRound(localPhys.y() / scaleY()));
    target.logicalRect = QRect(globalTopLeft, localLog.size());
    target.dpr = m_snap.dpr;
    if (m_recordMode == RecordMode::Window) {
        target.windowId = m_hoverWindowId;
        target.label = m_hoverWindowTitle.isEmpty() ? QStringLiteral("应用窗口") : m_hoverWindowTitle;
    } else if (m_recordMode == RecordMode::FullScreen) {
        target.label = m_snap.deviceName.isEmpty() ? QStringLiteral("主屏幕") : m_snap.deviceName;
    }
    emit recordTargetRequested(target);
}

bool CaptureOverlay::isPointOverFloatingBar(const QPoint& logicalPos) const {
    if (m_toolbar && m_toolbar->isVisible() &&
        m_toolbar->containsPanelPoint(m_toolbar->mapFromParent(logicalPos))) {
        return true;
    }
    if (m_ocrBar && m_ocrBar->isVisible() && m_ocrBar->geometry().contains(logicalPos)) {
        return true;
    }
    if (m_transBar && m_transBar->isVisible() && m_transBar->geometry().contains(logicalPos)) {
        return true;
    }
    if (m_recordModeBar && m_recordModeBar->isVisible() && m_recordModeBar->geometry().contains(logicalPos)) {
        return true;
    }
    if (m_compareOverflowPrompt && m_compareOverflowPrompt->isVisible() &&
        m_compareOverflowPrompt->geometry().contains(logicalPos)) {
        return true;
    }
    return false;
}

bool CaptureOverlay::isExternalSmartReselectActive(const QPoint& logicalPos) const {
    if (m_intent != Intent::Normal || m_state != State::Selected || m_activeTool != ToolType::Select) {
        return false;
    }
    if (m_ocrLayer.isActive() || m_inSelectionTransMode || (m_textEditor && m_textEditor->isVisible())) {
        return false;
    }
    if (m_suppressHover || !rect().contains(logicalPos) || isPointOverFloatingBar(logicalPos)) {
        return false;
    }
    return hitTestHandle(logicalPos) == Handle::None;
}

void CaptureOverlay::detachExternalState() {
    m_windows = nullptr;
    m_uiaCache = nullptr;
    m_suppressHover = true;
    m_externalHoverActive = false;
    m_activeOcrReq = 0;
    m_activeTransOcrReq = 0;
    m_activeTransReq = 0;
    if (m_toolbar) m_toolbar->hide();
    if (m_recordModeBar) m_recordModeBar->hide();
    if (m_ocrBar) m_ocrBar->hide();
    if (m_transBar) m_transBar->hide();
    if (m_textEditor) m_textEditor->hide();
}

void CaptureOverlay::refreshDetectedHighlight() {
    const bool allowRefresh =
        (m_state == State::Hovering) ||
        (m_state == State::Selected && m_externalHoverActive && isExternalSmartReselectActive(m_cursorLogical));
    if (allowRefresh && !m_suppressHover && rect().contains(m_cursorLogical)) {
        updateHoverHighlight(m_cursorLogical);
        update();
    }
}

void CaptureOverlay::updateHoverHighlight(const QPoint& logicalPos) {
    const QRect imgBounds(0, 0, m_snap.image.width(), m_snap.image.height());
    if (imgBounds.isEmpty()) return;

    if (m_intent == Intent::Record && m_recordMode == RecordMode::FullScreen) {
        m_hoverStackPhys = {imgBounds};
        m_hoverDepthIndex = 0;
        m_hoverPhys = imgBounds;
        m_hoverWindowId = 0;
        m_hoverWindowTitle = m_snap.deviceName;
        return;
    }

    if (!m_windows) return;
    const QPoint localPhys = toLocalPhysicalInt(logicalPos);
    const QPoint globalPhys = m_snap.physicalRect.topLeft() + localPhys;

    // App window recording snaps strictly to top-level windows (ignoring sub-controls).
    if (m_intent == Intent::Record && m_recordMode == RecordMode::Window) {
        m_hoverStackPhys.clear();
        m_hoverWindowId = 0;
        m_hoverWindowTitle.clear();
        int bestZ = std::numeric_limits<int>::max();
        QRect bestRect;
        for (const DetectedRect& dr : *m_windows) {
            if (dr.isSubElement || !dr.physicalRect.contains(globalPhys)) continue;
            if (dr.zOrder < bestZ) {
                const QRect lr = dr.physicalRect.translated(-m_snap.physicalRect.topLeft()).intersected(imgBounds);
                if (lr.width() >= 24 && lr.height() >= 24) {
                    bestZ = dr.zOrder;
                    bestRect = lr;
                    m_hoverWindowId = dr.hwnd;
                    m_hoverWindowTitle = dr.title;
                }
            }
        }
        if (!bestRect.isEmpty()) {
            m_hoverPhys = bestRect;
            m_hoverStackPhys.push_back(bestRect);
        } else {
            m_hoverPhys = imgBounds;
            m_hoverWindowId = 0;
            m_hoverWindowTitle = m_snap.deviceName;
            m_hoverStackPhys.push_back(imgBounds);
        }
        m_hoverDepthIndex = 0;
        return;
    }

    const bool isFreshProbe = (globalPhys - m_lastHoverProbePhys).manhattanLength() > 4;
    if (isFreshProbe) {
        m_lastHoverProbePhys = globalPhys;
        m_hoverDepthIndex = 0;
    }

    if (m_uiaCache) {
        const uintptr_t hwnd = topmostWindowAt(globalPhys, *m_windows);
        if (hwnd != 0) {
            QPointer<CaptureOverlay> guard(this);
            m_uiaCache->requestAtPoint(hwnd, globalPhys, [guard]() {
                if (auto* app = QCoreApplication::instance()) {
                    QMetaObject::invokeMethod(
                        app,
                        [guard]() {
                            if (guard) guard->refreshDetectedHighlight();
                        },
                        Qt::QueuedConnection);
                }
            });
        }
    }

    m_hoverStackPhys.clear();
    if (m_uiaCache) {
        const std::vector<QRect> globalStack = hitTestRectStack(globalPhys, *m_windows, *m_uiaCache);
        m_hoverStackPhys.reserve(globalStack.size());
        for (const QRect& gr : globalStack) {
            const QRect lr = gr.translated(-m_snap.physicalRect.topLeft()).intersected(imgBounds);
            if (lr.width() >= 4 && lr.height() >= 4) {
                if (m_hoverStackPhys.empty() || m_hoverStackPhys.back() != lr) {
                    m_hoverStackPhys.push_back(lr);
                }
            }
        }
    }

    if (!m_hoverStackPhys.empty()) {
        if (m_state == State::Selected && !m_selectionPhys.isEmpty() && isFreshProbe &&
            m_hoverStackPhys.size() > 1 && m_hoverStackPhys[0] == m_selectionPhys) {
            for (size_t i = 1; i < m_hoverStackPhys.size(); ++i) {
                if (m_hoverStackPhys[i] != m_selectionPhys) {
                    m_hoverDepthIndex = static_cast<int>(i);
                    break;
                }
            }
        }
        m_hoverDepthIndex = std::clamp(m_hoverDepthIndex, 0, static_cast<int>(m_hoverStackPhys.size()) - 1);
        m_hoverPhys = m_hoverStackPhys[static_cast<size_t>(m_hoverDepthIndex)];
    } else {
        m_hoverDepthIndex = 0;
        m_hoverPhys = imgBounds;
    }
}

CaptureOverlay::Handle CaptureOverlay::hitTestHandle(const QPoint& logicalPos) const {
    if (m_selectionPhys.isEmpty()) return Handle::None;
    const QRect r = toLocalLogicalInt(m_selectionPhys);
    constexpr int kHit = 8;

    const bool nearL = std::abs(logicalPos.x() - r.left()) <= kHit;
    const bool nearR = std::abs(logicalPos.x() - r.right()) <= kHit;
    const bool nearT = std::abs(logicalPos.y() - r.top()) <= kHit;
    const bool nearB = std::abs(logicalPos.y() - r.bottom()) <= kHit;

    const bool inX = logicalPos.x() >= r.left() - kHit && logicalPos.x() <= r.right() + kHit;
    const bool inY = logicalPos.y() >= r.top() - kHit && logicalPos.y() <= r.bottom() + kHit;

    if (nearT && nearL) return Handle::TopLeft;
    if (nearT && nearR) return Handle::TopRight;
    if (nearB && nearL) return Handle::BottomLeft;
    if (nearB && nearR) return Handle::BottomRight;
    if (nearT && inX) return Handle::Top;
    if (nearB && inX) return Handle::Bottom;
    if (nearL && inY) return Handle::Left;
    if (nearR && inY) return Handle::Right;

    if (r.contains(logicalPos)) return Handle::Move;
    return Handle::None;
}

Qt::CursorShape CaptureOverlay::cursorForHandle(Handle h) const {
    switch (h) {
        case Handle::TopLeft:
        case Handle::BottomRight:
            return Qt::SizeFDiagCursor;
        case Handle::TopRight:
        case Handle::BottomLeft:
            return Qt::SizeBDiagCursor;
        case Handle::Top:
        case Handle::Bottom:
            return Qt::SizeVerCursor;
        case Handle::Left:
        case Handle::Right:
            return Qt::SizeHorCursor;
        case Handle::Move:
            return Qt::SizeAllCursor;
        case Handle::None:
            return Qt::CrossCursor;
    }
    return Qt::CrossCursor;
}

void CaptureOverlay::syncToolbar() {
    if (m_state == State::Selected || m_state == State::DrawingAnnotation || m_state == State::MovingAnnotation) {
        if (!m_ocrLayer.isActive() && !m_inSelectionTransMode) {
            CaptureToolbar* tb = ensureToolbar();
            tb->setUndoRedoEnabled(m_annotations.canUndo(), m_annotations.canRedo());
            tb->positionNear(toLocalLogicalInt(m_selectionPhys), rect());
            tb->show();
            tb->raise();
        } else if (m_toolbar) {
            m_toolbar->hide();
        }
    } else if (m_toolbar) {
        m_toolbar->hide();
    }
}

QImage CaptureOverlay::bakeSelection(bool applyCorners) const {
    if (m_selectionPhys.isEmpty()) return {};
    const QRect clamped = m_selectionPhys.intersected(QRect(0, 0, m_snap.image.width(), m_snap.image.height()));
    if (clamped.isEmpty()) return {};

    QImage cropped;
    if (m_inSelectionTransMode &&
        (m_showingTranslation || m_activeTransDisplayMode == QLatin1String("compare")) &&
        !m_translatedOverlayImg.isNull() &&
        m_translatedOverlayImg.size() == clamped.size()) {
        cropped = m_translatedOverlayImg.copy().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    } else {
        cropped = m_snap.image.copy(clamped).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        cropped.setDevicePixelRatio(1.0);

        if (!m_annotations.isEmpty()) {
            AnnotationModel shifted;
            const QPointF offset(-clamped.x(), -clamped.y());
            for (AnnotationItem item : m_annotations.items()) {
                item.rect.translate(offset);
                item.start += offset;
                item.end += offset;
                for (QPointF& pt : item.points) pt += offset;
                shifted.push(item);
            }
            cropped = shifted.bake(cropped);
        }
    }

    cropped.setDevicePixelRatio(m_snap.dpr);
    if (applyCorners && m_cornerRadius > 0) {
        cropped = card_renderer::applyRoundedCorners(cropped, m_cornerRadius);
    }
    return cropped;
}

void CaptureOverlay::triggerCopy() {
    if (m_textEditor && m_textEditor->isVisible()) {
        m_textEditor->finishAndCommit();
    }
    const QImage baked = bakeSelection();
    if (!baked.isNull()) {
        emit copyAndCloseRequested(baked);
    }
}

void CaptureOverlay::pinCurrentSelection() {
    triggerPin();
}

void CaptureOverlay::triggerPin() {
    if (m_textEditor && m_textEditor->isVisible()) {
        m_textEditor->finishAndCommit();
    }
    const QImage baked = bakeSelection();
    if (!baked.isNull()) {
        const QPoint globalTopLeft =
            m_snap.logicalRect.topLeft() +
            QPoint(qRound(m_selectionPhys.x() / scaleX()), qRound(m_selectionPhys.y() / scaleY()));
        emit pinAndCloseRequested(baked, globalTopLeft, m_snap.dpr);
    }
}

void CaptureOverlay::triggerSave() {
    if (m_textEditor && m_textEditor->isVisible()) {
        m_textEditor->finishAndCommit();
    }
    const QImage baked = bakeSelection();
    if (!baked.isNull()) {
        emit saveRequested(this, baked);
    }
}

void CaptureOverlay::triggerOcr() {
    if (!m_ocrService || m_selectionPhys.isEmpty()) return;
    if (m_textEditor && m_textEditor->isVisible()) {
        m_textEditor->finishAndCommit();
    }
    const QImage baked = bakeSelection(false);
    if (baked.isNull()) return;

    if (m_toolbar) m_toolbar->hide();
    OcrActionBar* ocrBar = ensureOcrBar();
    m_activeOcrReq = m_ocrService->recognizeAsync(baked, m_ocrLang);
    m_ocrLayer.beginLoading(m_activeOcrReq, baked.size());
    ocrBar->setStatusText(QStringLiteral("正在离线识别文字..."));
    ocrBar->setHasSelection(false);
    ocrBar->positionNear(toLocalLogicalInt(m_selectionPhys), rect());
    ocrBar->show();
    update();
}

void CaptureOverlay::triggerTranslate(bool alternateMode) {
    if (!alternateMode) {
        triggerTranslateWithMode(m_translateDisplayMode);
        return;
    }
    const QString cur = m_inSelectionTransMode ? m_activeTransDisplayMode : m_translateDisplayMode;
    QString next = QStringLiteral("compare");
    if (cur == QLatin1String("compare")) {
        next = QStringLiteral("popup");
    } else if (cur == QLatin1String("popup")) {
        next = QStringLiteral("overlay");
    }
    triggerTranslateWithMode(next);
}

void CaptureOverlay::triggerTranslateWithMode(const QString& mode) {
    if (m_selectionPhys.isEmpty()) return;
    if (m_textEditor && m_textEditor->isVisible()) {
        m_textEditor->finishAndCommit();
    }
    const QString norm = overlay_translator::normalizeTranslateDisplayMode(mode);
    if (norm == QLatin1String("popup")) {
        const QPoint anchor = mapToGlobal(toLocalLogicalInt(m_selectionPhys).topRight());
        if (m_inSelectionTransMode && !m_transSourceText.trimmed().isEmpty()) {
            emit translateTextRequested(m_transSourceText, anchor);
            return;
        }
        const QImage baked = m_transBaseNoCorners.isNull() ? bakeSelection(true) : m_transBaseNoCorners;
        if (!baked.isNull()) {
            emit translateImageRequested(baked, anchor);
        }
        return;
    }

    // Instant zero-request switch between overlay <-> compare when already in translation mode.
    if (m_inSelectionTransMode) {
        if (m_activeTransDisplayMode == norm) return;
        if (norm == QLatin1String("compare") && !m_compareOverflowConfirmed &&
            !overlay_translator::canPlaceComparePanelOneToOne(toLocalLogical(QRectF(m_selectionPhys)), rect(), 12.0, 8.0)) {
            showCompareOverflowPrompt(nullptr, true);
            return;
        }
        hideCompareOverflowPrompt();
        m_activeTransDisplayMode = norm;
        if (norm == QLatin1String("overlay") && !m_translatedOverlayImg.isNull()) {
            m_showingTranslation = true;
        }
        SelectionTranslateBar* bar = ensureTransBar();
        bar->setActiveDisplayMode(m_activeTransDisplayMode);
        const bool ready = !m_translatedOverlayImg.isNull();
        bar->setHasTranslation(ready, m_showingTranslation);
        if (ready) {
            bar->setStatusText(norm == QLatin1String("compare")
                                   ? QStringLiteral("对照已译 %1 块 (%2 行) · Tab 切覆盖")
                                         .arg(m_transBlocks.size())
                                         .arg(m_transFilteredLines.size())
                                   : QStringLiteral("选区已译 %1 块 (%2 行) · Tab 切换")
                                         .arg(m_transBlocks.size())
                                         .arg(m_transFilteredLines.size()));
        }
        positionTransBar();
        bar->show();
        bar->raise();
        update();
        return;
    }

    startInSelectionOverlayTranslate(nullptr, norm);
}

bool CaptureOverlay::isCompareOverflowPromptVisible() const {
    return m_compareOverflowPrompt && m_compareOverflowPrompt->isVisible();
}

void CaptureOverlay::hideCompareOverflowPrompt() {
    m_hasPendingCompareOcr = false;
    m_pendingCompareOcr = {};
    m_pendingCompareFromActive = false;
    if (m_compareOverflowPrompt) {
        m_compareOverflowPrompt->hide();
    }
}

void CaptureOverlay::confirmCompareOverflowKeep() {
    const bool fromActive = m_pendingCompareFromActive;
    const bool hasOcr = m_hasPendingCompareOcr;
    const OcrQtResult preOcr = m_pendingCompareOcr;
    hideCompareOverflowPrompt();
    m_compareOverflowConfirmed = true;
    if (fromActive) {
        triggerTranslateWithMode(QStringLiteral("compare"));
    } else {
        startInSelectionOverlayTranslate(hasOcr ? &preOcr : nullptr, QStringLiteral("compare"));
    }
}

void CaptureOverlay::confirmCompareOverflowSwitchToOverlay() {
    const bool fromActive = m_pendingCompareFromActive;
    const bool hasOcr = m_hasPendingCompareOcr;
    const OcrQtResult preOcr = m_pendingCompareOcr;
    hideCompareOverflowPrompt();
    if (fromActive) {
        triggerTranslateWithMode(QStringLiteral("overlay"));
    } else {
        startInSelectionOverlayTranslate(hasOcr ? &preOcr : nullptr, QStringLiteral("overlay"));
    }
}

void CaptureOverlay::showCompareOverflowPrompt(const OcrQtResult* precomputedOcr, bool fromActiveTrans) {
    m_pendingCompareFromActive = fromActiveTrans;
    m_hasPendingCompareOcr = (precomputedOcr != nullptr && !precomputedOcr->lines.isEmpty());
    m_pendingCompareOcr = m_hasPendingCompareOcr ? *precomputedOcr : OcrQtResult{};

    if (!m_compareOverflowPrompt) {
        const QSize canvasSize = m_snap.logicalRect.size().isEmpty() ? m_snap.image.size() : m_snap.logicalRect.size();
        m_compareOverflowPrompt = new GlassPanelWidget(11.0, this);
        m_compareOverflowPrompt->setBackdropSource(&m_blurredBackdrop, canvasSize, this);
        m_compareOverflowPrompt->installEventFilter(this);

        auto* lay = new QVBoxLayout(m_compareOverflowPrompt);
        lay->setContentsMargins(18, 15, 18, 15);
        lay->setSpacing(10);

        auto* titleLbl = new QLabel(QStringLiteral("当前选区较大，无法 1:1 摆放对照译图"), m_compareOverflowPrompt);
        titleLbl->setStyleSheet(QStringLiteral("color: #F4F4F8; font-size: 14px; font-weight: 700; background: transparent;"));
        auto* descLbl = new QLabel(
            QStringLiteral("屏幕剩余空间不足以按原尺寸并排展示译图，你可以缩放继续对照，或直接切换为覆盖翻译。"),
            m_compareOverflowPrompt);
        descLbl->setWordWrap(true);
        descLbl->setFixedWidth(330);
        descLbl->setStyleSheet(QStringLiteral("color: #C2C5D2; font-size: 12.5px; background: transparent;"));

        auto* btnRow = new QHBoxLayout();
        btnRow->setContentsMargins(0, 4, 0, 0);
        btnRow->setSpacing(8);

        auto* cancelBtn = new GlassActionButton(QStringLiteral("取消"), GlassActionButton::Variant::Neutral, m_compareOverflowPrompt);
        cancelBtn->setCornerRadius(6.0);
        cancelBtn->setPadding(11, 5);
        connect(cancelBtn, &QPushButton::clicked, this, [this]() {
            hideCompareOverflowPrompt();
            setFocus();
            update();
        });

        auto* keepBtn = new GlassActionButton(QStringLiteral("仍要对照"), GlassActionButton::Variant::Neutral, m_compareOverflowPrompt);
        keepBtn->setCornerRadius(6.0);
        keepBtn->setPadding(12, 5);
        connect(keepBtn, &QPushButton::clicked, this, &CaptureOverlay::confirmCompareOverflowKeep);

        auto* switchBtn = new GlassActionButton(QStringLiteral("切换覆盖翻译"), GlassActionButton::Variant::Primary, m_compareOverflowPrompt);
        switchBtn->setCornerRadius(6.0);
        switchBtn->setPadding(13, 5);
        connect(switchBtn, &QPushButton::clicked, this, &CaptureOverlay::confirmCompareOverflowSwitchToOverlay);

        btnRow->addWidget(cancelBtn);
        btnRow->addStretch(1);
        btnRow->addWidget(keepBtn);
        btnRow->addWidget(switchBtn);

        lay->addWidget(titleLbl);
        lay->addWidget(descLbl);
        lay->addLayout(btnRow);
    }

    m_compareOverflowPrompt->adjustSize();
    const QSize sz = m_compareOverflowPrompt->sizeHint();
    const int px = std::clamp((width() - sz.width()) / 2, 12, std::max(12, width() - sz.width() - 12));
    const int py = std::clamp((height() - sz.height()) / 2, 12, std::max(12, height() - sz.height() - 12));
    m_compareOverflowPrompt->move(px, py);
    m_compareOverflowPrompt->show();
    m_compareOverflowPrompt->raise();
    update();
}

void CaptureOverlay::startInSelectionOverlayTranslate(const OcrQtResult* precomputedOcr, const QString& mode) {
    if (m_selectionPhys.isEmpty()) return;
    const QString targetMode = (mode == QLatin1String("compare"))
        ? QStringLiteral("compare")
        : QStringLiteral("overlay");
    if (targetMode == QLatin1String("compare") && !m_compareOverflowConfirmed &&
        !overlay_translator::canPlaceComparePanelOneToOne(toLocalLogical(QRectF(m_selectionPhys)), rect(), 12.0, 8.0)) {
        showCompareOverflowPrompt(precomputedOcr, false);
        return;
    }
    hideCompareOverflowPrompt();
    if (m_textEditor && m_textEditor->isVisible()) {
        m_textEditor->finishAndCommit();
    }
    if (m_ocrLayer.isActive()) {
        m_activeOcrReq = 0;
        m_ocrLayer.clear();
        if (m_ocrBar) m_ocrBar->hide();
    }

    m_inSelectionTransMode = false;
    m_showingTranslation = false;
    m_activeTransDisplayMode = targetMode;
    m_comparePanelLog = {};
    m_translatedOverlayImg = {};
    m_transOcrLines.clear();
    m_transFilteredLines.clear();
    m_transBlocks.clear();
    m_transSourceText.clear();
    m_translatedText.clear();
    m_activeTransOcrReq = 0;
    m_activeTransReq = 0;

    m_transBaseNoCorners = bakeSelection(false);
    if (m_transBaseNoCorners.isNull()) return;

    m_inSelectionTransMode = true;
    if (m_toolbar) m_toolbar->hide();
    SelectionTranslateBar* bar = ensureTransBar();
    bar->setTargetLanguage(m_translateConfig.targetLang);
    bar->setActiveDisplayMode(m_activeTransDisplayMode);
    bar->setHasTranslation(false, false);

    if (!m_ocrService || !m_translateService) {
        bar->setTranslating(false);
        bar->setStatusText(QStringLiteral("OCR 或翻译服务未就绪"));
        positionTransBar();
        bar->show();
        bar->raise();
        update();
        return;
    }

    if (precomputedOcr && !precomputedOcr->lines.isEmpty()) {
        m_transOcrLines = precomputedOcr->lines;
        m_transSourceText = precomputedOcr->fullText;
        positionTransBar();
        bar->show();
        bar->raise();
        runSelectionTranslationForLines();
        update();
        return;
    }

    bar->setTranslating(true);
    bar->setStatusText(m_activeTransDisplayMode == QLatin1String("compare")
                           ? QStringLiteral("正在识别文字并生成对照...")
                           : QStringLiteral("正在识别选区文字..."));
    positionTransBar();
    bar->show();
    bar->raise();
    m_activeTransOcrReq = m_ocrService->recognizeAsync(m_transBaseNoCorners, m_ocrLang);
    update();
}

void CaptureOverlay::runSelectionTranslationForLines() {
    if (!m_translateService || m_transOcrLines.isEmpty()) return;
    SelectionTranslateBar* bar = ensureTransBar();
    bool autoFlipped = false;
    m_transFilteredLines = overlay_translator::filterTranslatableLines(
        m_transOcrLines, m_translateConfig.targetLang);
    if (m_transFilteredLines.isEmpty()) {
        const QString altLang = overlay_translator::suggestFallbackTargetLang(
            m_transOcrLines, m_translateConfig.targetLang);
        if (!altLang.isEmpty()) {
            m_translateConfig.targetLang = altLang;
            bar->setTargetLanguage(altLang);
            m_transFilteredLines = overlay_translator::filterTranslatableLines(m_transOcrLines, altLang);
            autoFlipped = !m_transFilteredLines.isEmpty();
        }
    }
    if (m_transFilteredLines.isEmpty()) {
        bar->setTranslating(false);
        bar->setHasTranslation(false, false);
        m_showingTranslation = false;
        m_translatedOverlayImg = {};
        bar->setStatusText(QStringLiteral("选区内仅含数字或无需翻译的内容"));
        positionTransBar();
        update();
        return;
    }
    m_transBlocks = overlay_translator::buildTranslationBlocks(
        m_transBaseNoCorners, m_transFilteredLines, m_transOcrLines);
    const bool useMarkers = translator_util::isLlmProvider(m_translateConfig.provider);
    const QString packed = overlay_translator::packBlocksForTranslation(m_transBlocks, useMarkers);
    bar->setTranslating(true);
    if (autoFlipped) {
        const QString langName = m_translateConfig.targetLang.startsWith(QStringLiteral("en"))
            ? QStringLiteral("英文") : QStringLiteral("中文");
        bar->setStatusText(QStringLiteral("已自动切换译为%1 (%2 块/%3 行)...")
                               .arg(langName)
                               .arg(m_transBlocks.size())
                               .arg(m_transFilteredLines.size()));
    } else {
        bar->setStatusText(QStringLiteral("正在翻译 (%1 块/%2 行)...")
                               .arg(m_transBlocks.size())
                               .arg(m_transFilteredLines.size()));
    }
    positionTransBar();
    m_activeTransReq = m_translateService->translateAsync(m_translateConfig, packed);
}

void CaptureOverlay::toggleSelectionTranslationView() {
    if (!m_inSelectionTransMode || m_translatedOverlayImg.isNull()) return;
    if (m_activeTransDisplayMode == QLatin1String("compare")) {
        triggerTranslateWithMode(QStringLiteral("overlay"));
        return;
    }
    m_showingTranslation = !m_showingTranslation;
    SelectionTranslateBar* bar = ensureTransBar();
    bar->setHasTranslation(true, m_showingTranslation);
    bar->setStatusText(m_showingTranslation
                           ? QStringLiteral("显示选区译文 · Tab 切换")
                           : QStringLiteral("显示原始选区 · Tab 切换"));
    positionTransBar();
    update();
}

void CaptureOverlay::exitSelectionTranslateMode() {
    m_activeTransOcrReq = 0;
    m_activeTransReq = 0;
    m_inSelectionTransMode = false;
    m_showingTranslation = false;
    m_compareOverflowConfirmed = false;
    hideCompareOverflowPrompt();
    m_activeTransDisplayMode = QStringLiteral("overlay");
    m_comparePanelLog = {};
    m_transBaseNoCorners = {};
    m_translatedOverlayImg = {};
    m_transOcrLines.clear();
    m_transFilteredLines.clear();
    m_transBlocks.clear();
    m_transSourceText.clear();
    m_translatedText.clear();
    if (m_transBar) m_transBar->hide();
    syncToolbar();
    setFocus();
    update();
}

void CaptureOverlay::triggerScrollCapture() {
    if (m_selectionPhys.isEmpty()) return;
    if (m_selectionPhys.width() < 32 || m_selectionPhys.height() < 48) {
        showToast(QStringLiteral("长截图区域至少需 32×48 像素"));
        return;
    }
    const QRect globalPhys = m_selectionPhys.translated(m_snap.physicalRect.topLeft());
    const QRect localLog = toLocalLogicalInt(m_selectionPhys);
    const QPoint globalTopLeft =
        m_snap.logicalRect.topLeft() +
        QPoint(qRound(m_selectionPhys.x() / scaleX()), qRound(m_selectionPhys.y() / scaleY()));
    const QRect globalLog(globalTopLeft, localLog.size());
    emit scrollCaptureRequested(globalPhys, globalLog, m_snap.dpr);
}

void CaptureOverlay::triggerRecord() {
    if (m_selectionPhys.isEmpty()) return;
    if (m_selectionPhys.width() < 16 || m_selectionPhys.height() < 16) {
        showToast(QStringLiteral("录屏区域至少需 16×16 像素"));
        return;
    }
    const QRect globalPhys = m_selectionPhys.translated(m_snap.physicalRect.topLeft());
    const QRect localLog = toLocalLogicalInt(m_selectionPhys);
    const QPoint globalTopLeft =
        m_snap.logicalRect.topLeft() +
        QPoint(qRound(m_selectionPhys.x() / scaleX()), qRound(m_selectionPhys.y() / scaleY()));
    const QRect globalLog(globalTopLeft, localLog.size());
    RecordTarget target;
    target.mode = RecordMode::Region;
    target.physicalRect = globalPhys;
    target.logicalRect = globalLog;
    target.dpr = m_snap.dpr;
    emit recordTargetRequested(target);
    emit recordRequested(globalPhys, globalLog, m_snap.dpr);
}

void CaptureOverlay::exitOcrMode() {
    m_activeOcrReq = 0;
    m_ocrLayer.clear();
    if (m_ocrBar) m_ocrBar->hide();
    syncToolbar();
    setFocus();
    update();
}

void CaptureOverlay::showToast(const QString& msg) {
    m_toastText = msg;
    m_toastTimer.start(1600);
    update();
}

void CaptureOverlay::commitDragAnnotation() {
    const ToolType t = m_draftItem.type;
    bool valid = false;
    if (t == ToolType::Rect || t == ToolType::Ellipse) {
        m_draftItem.rect = m_draftItem.rect.normalized();
        valid = (m_draftItem.rect.width() >= 3.0 || m_draftItem.rect.height() >= 3.0);
    } else if (t == ToolType::Arrow) {
        valid = std::hypot(m_draftItem.end.x() - m_draftItem.start.x(),
                           m_draftItem.end.y() - m_draftItem.start.y()) >= 6.0;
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
    }
    m_draftItem = {};
    syncToolbar();
}

void CaptureOverlay::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    syncOriginOffset();
    m_cursorLogical = mapFromGlobal(QCursor::pos());
    if (m_state == State::Hovering && !m_suppressHover && rect().contains(m_cursorLogical)) {
        updateHoverHighlight(m_cursorLogical);
    } else if (m_state == State::Selected) {
        syncToolbar();
    }
    update();
}

void CaptureOverlay::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    syncOriginOffset();
    m_cursorLogical = mapFromGlobal(QCursor::pos());
    if (m_state == State::Hovering && !m_suppressHover && rect().contains(m_cursorLogical)) {
        updateHoverHighlight(m_cursorLogical);
    } else if (m_state == State::Selected) {
        syncToolbar();
    }
    update();
}

void CaptureOverlay::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    syncOriginOffset();
    m_cursorLogical = mapFromGlobal(QCursor::pos());
    updateRecordModeBarPos();
    if (m_state == State::Hovering && !m_suppressHover && rect().contains(m_cursorLogical)) {
        updateHoverHighlight(m_cursorLogical);
    } else if (m_state == State::Selected) {
        syncToolbar();
    }
    update();
}

void CaptureOverlay::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    const QPoint imgOrigin = -monitorOriginOffset();
    const QRect imgTargetRect(imgOrigin, m_snap.logicalRect.size().isEmpty() ? rect().size() : m_snap.logicalRect.size());
    const double sx = scaleX();
    const double sy = scaleY();

    // Draw backing snapshot and dim veil directly without keeping a second full-resolution dimmed pixmap.
    if (!m_snapPixmap.isNull()) {
        p.drawPixmap(imgTargetRect, m_snapPixmap);
        p.fillRect(imgTargetRect, QColor(0, 0, 0, 128));
    } else if (!m_snap.image.isNull()) {
        p.drawImage(imgTargetRect, m_snap.image);
        p.fillRect(rect(), QColor(0, 0, 0, 128));
    }

    auto drawSnapSubRect = [&](const QRectF& targetLogRect, qreal rad) {
        if (m_snapPixmap.isNull() || targetLogRect.isEmpty()) return;
        const QRectF localInImg = targetLogRect.translated(-imgOrigin);
        const QRectF srcPx(
            localInImg.x() * sx,
            localInImg.y() * sy,
            localInImg.width() * sx,
            localInImg.height() * sy);
        const QRectF clampedSrc = srcPx.intersected(QRectF(0, 0, m_snapPixmap.width(), m_snapPixmap.height()));
        if (clampedSrc.isEmpty()) return;
        const QRectF clampedDst(
            imgOrigin.x() + clampedSrc.x() / sx,
            imgOrigin.y() + clampedSrc.y() / sy,
            clampedSrc.width() / sx,
            clampedSrc.height() / sy);
        p.save();
        if (rad > 0.0) {
            p.setRenderHint(QPainter::Antialiasing, true);
            QPainterPath clipPath;
            clipPath.addRoundedRect(targetLogRect, rad, rad);
            p.setClipPath(clipPath);
        } else {
            p.setClipRect(targetLogRect);
        }
        p.drawPixmap(clampedDst, m_snapPixmap, clampedSrc);
        p.restore();
    };

    const QRect highlightPhys = (m_state == State::Hovering) ? m_hoverPhys : m_selectionPhys;
    const QRectF highlightLog = highlightPhys.isEmpty() ? QRectF() : toLocalLogical(QRectF(highlightPhys));
    const qreal rLog = (m_state != State::Hovering && m_cornerRadius > 0 && !highlightLog.isEmpty())
        ? std::min<qreal>(m_cornerRadius, std::min(highlightLog.width(), highlightLog.height()) * 0.5)
        : 0.0;

    if (!highlightLog.isEmpty()) {
        drawSnapSubRect(highlightLog, rLog);
    }

    if (!highlightLog.isEmpty()) {
        const bool isCompareTrans =
            (m_state != State::Hovering && m_inSelectionTransMode &&
             m_activeTransDisplayMode == QLatin1String("compare"));
        if (!isCompareTrans && m_state != State::Hovering && m_inSelectionTransMode &&
            m_showingTranslation && !m_translatedOverlayImg.isNull()) {
            p.save();
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            if (rLog > 0.0) {
                QPainterPath clipPath;
                clipPath.addRoundedRect(highlightLog, rLog, rLog);
                p.setClipPath(clipPath);
            } else {
                p.setClipRect(highlightLog);
            }
            p.drawImage(highlightLog, m_translatedOverlayImg);
            p.restore();
        } else if (!m_annotations.isEmpty() || m_state == State::DrawingAnnotation) {
            // Render annotations clipped strictly inside selection
            p.save();
            if (rLog > 0.0) {
                QPainterPath clipPath;
                clipPath.addRoundedRect(highlightLog, rLog, rLog);
                p.setClipPath(clipPath);
            } else {
                p.setClipRect(highlightLog);
            }
            p.translate(imgOrigin);
            p.scale(1.0 / scaleX(), 1.0 / scaleY());
            QImage rawBase = m_snap.image;
            rawBase.setDevicePixelRatio(1.0);
            m_annotations.render(p, rawBase, m_selectedAnnotationIdx);
            if (m_state == State::DrawingAnnotation) {
                AnnotationModel draftPreview;
                draftPreview.push(m_draftItem);
                draftPreview.render(p, rawBase, -1);
            }
            p.restore();
        }

        // Inline OCR selection boxes
        if (m_ocrLayer.isActive()) {
            m_ocrLayer.paint(p, highlightLog);
        }

        // Selection border + compact circular resize handles
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(theme::kAccent, (m_state == State::Hovering) ? 2.0 : 1.6));
        p.setBrush(Qt::NoBrush);
        if (rLog > 0.0) {
            p.drawRoundedRect(highlightLog.adjusted(0, 0, -0.5, -0.5), rLog, rLog);
        } else {
            p.drawRect(highlightLog.adjusted(0, 0, -0.5, -0.5));
        }

        if (m_state != State::Hovering && !m_ocrLayer.isActive()) {
            const QRect hr = highlightLog.toAlignedRect();
            const QPoint pts[8] = {
                hr.topLeft(),
                QPoint(hr.center().x(), hr.top()),
                hr.topRight(),
                QPoint(hr.right(), hr.center().y()),
                hr.bottomRight(),
                QPoint(hr.center().x(), hr.bottom()),
                hr.bottomLeft(),
                QPoint(hr.left(), hr.center().y()),
            };
            p.setPen(QPen(theme::kAccent, 1.5));
            p.setBrush(Qt::white);
            for (const QPoint& pt : pts) {
                p.drawEllipse(QPointF(pt), 3.5, 3.5);
            }
        }

        // Compare translation floating panel (same layout & aspect ratio, placed above selection by default)
        const bool isComparePanelShown =
            (m_state != State::Hovering && m_inSelectionTransMode &&
             m_activeTransDisplayMode == QLatin1String("compare"));
        if (isComparePanelShown) {
            m_comparePanelLog = overlay_translator::computeComparePanelRect(highlightLog, rect(), 12.0, 8.0);
            if (!m_comparePanelLog.isEmpty()) {
                const qreal cRad = (m_cornerRadius > 0)
                    ? std::min<qreal>(m_cornerRadius, std::min(m_comparePanelLog.width(), m_comparePanelLog.height()) * 0.5)
                    : 6.0;
                p.save();
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setRenderHint(QPainter::SmoothPixmapTransform, true);
                // Soft layered drop shadow for clear visual separation from dimmed backdrop
                for (int si = 3; si >= 1; --si) {
                    const qreal spread = si * 2.5;
                    p.setPen(Qt::NoPen);
                    p.setBrush(QColor(0, 0, 0, 32 + (4 - si) * 18));
                    p.drawRoundedRect(
                        m_comparePanelLog.adjusted(-spread, -spread + 2.0, spread, spread + 2.0),
                        cRad + spread * 0.5, cRad + spread * 0.5);
                }

                QPainterPath cmpClip;
                cmpClip.addRoundedRect(m_comparePanelLog, cRad, cRad);
                p.save();
                p.setClipPath(cmpClip);
                if (!m_translatedOverlayImg.isNull()) {
                    p.drawImage(m_comparePanelLog, m_translatedOverlayImg);
                } else {
                    const QRect cmpInt = m_comparePanelLog.toAlignedRect();
                    theme::paintMacGlassPanel(
                        p, m_comparePanelLog, cRad, &m_blurredBackdrop,
                        mapBackdropSourceRect(cmpInt, &m_blurredBackdrop, imgTargetRect.size()));
                    QFont cf(theme::uiFontFamily());
                    cf.setPixelSize(13);
                    p.setFont(cf);
                    p.setPen(theme::kTextPrimary);
                    p.drawText(m_comparePanelLog, Qt::AlignCenter, QStringLiteral("正在生成对照译文..."));
                }
                p.restore();

                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(QColor(76, 194, 255, 228), 1.6));
                p.drawRoundedRect(m_comparePanelLog.adjusted(0.5, 0.5, -0.5, -0.5), cRad, cRad);

                // Compact "对照译文" tag pill on top edge of compare panel
                const QString tag = QStringLiteral("对照译文");
                QFont tagFont(theme::uiFontFamily());
                tagFont.setPixelSize(11);
                tagFont.setWeight(QFont::DemiBold);
                p.setFont(tagFont);
                const QFontMetrics tfm(tagFont);
                const int tw = tfm.horizontalAdvance(tag) + 14;
                const int th = 20;
                const int tx = std::clamp(qRound(m_comparePanelLog.left()) + 6, 4, std::max(4, width() - tw - 4));
                int ty = qRound(m_comparePanelLog.top()) - th - 5;
                if (ty < 4) ty = qRound(m_comparePanelLog.top()) + 6;
                const QRect tagRect(tx, ty, tw, th);
                theme::paintMacGlassPanel(
                    p, tagRect, 5.0, &m_blurredBackdrop,
                    mapBackdropSourceRect(tagRect, &m_blurredBackdrop, imgTargetRect.size()));
                p.setPen(QColor(220, 240, 255));
                p.drawText(tagRect, Qt::AlignCenter, tag);
                p.restore();
            }
        } else if (m_inSelectionTransMode) {
            m_comparePanelLog = {};
        }

        // Dimension pill above selection (relocate inside bottom-right when compare panel sits right above)
        const QString dimBadge = QStringLiteral("%1 × %2")
            .arg(highlightPhys.width())
            .arg(highlightPhys.height());
        QFont f(theme::monoFontFamily());
        f.setPixelSize(12);
        p.setFont(f);
        const QFontMetrics fm(f);
        const int bw = fm.horizontalAdvance(dimBadge) + 18;
        const int bh = 24;
        int bx = qRound(highlightLog.left());
        int by = qRound(highlightLog.top()) - bh - 7;
        if (isComparePanelShown && !m_comparePanelLog.isEmpty() && m_comparePanelLog.bottom() <= highlightLog.top() + 2.0) {
            bx = qRound(highlightLog.right()) - bw - 6;
            by = qRound(highlightLog.bottom()) - bh - 6;
        } else if (by < 4) {
            by = qRound(highlightLog.top()) + 7;
        }
        bx = std::clamp(bx, 4, std::max(4, width() - bw - 4));
        const QRect badgeRect(bx, by, bw, bh);
        theme::paintMacGlassPanel(
            p, badgeRect, 5.0, &m_blurredBackdrop,
            mapBackdropSourceRect(badgeRect, &m_blurredBackdrop, imgTargetRect.size()));
        p.setPen(theme::kTextPrimary);
        p.drawText(badgeRect, Qt::AlignCenter, dimBadge);
        p.restore();
    }

    // External smart re-selection preview while already in Selected state
    if (m_state == State::Selected && m_externalHoverActive &&
        !m_hoverPhys.isEmpty() && m_hoverPhys != m_selectionPhys) {
        const QRectF extLog = toLocalLogical(QRectF(m_hoverPhys));
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        // Reveal the hovered external target cleanly via partial pixmap blit
        drawSnapSubRect(extLog, 4.0);
        QPainterPath extClip;
        extClip.addRoundedRect(extLog, 4.0, 4.0);
        p.save();
        p.setClipPath(extClip);
        p.fillRect(extLog, QColor(0, 0, 0, 32));
        p.fillRect(extLog, QColor(10, 132, 255, 22));
        p.restore();

        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(56, 182, 255, 240), 1.75));
        p.drawRoundedRect(extLog.adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);

        QString hint = QStringLiteral("点击重选 · %1×%2").arg(m_hoverPhys.width()).arg(m_hoverPhys.height());
        if (m_hoverStackPhys.size() > 1) {
            hint += QStringLiteral("  [%1/%2 · Tab/滚轮]")
                        .arg(m_hoverDepthIndex + 1)
                        .arg(m_hoverStackPhys.size());
        }
        QFont hf(theme::uiFontFamily());
        hf.setPixelSize(11);
        p.setFont(hf);
        const QFontMetrics hfm(hf);
        const int hw = hfm.horizontalAdvance(hint) + 18;
        const int hh = 24;
        int hx = std::clamp(qRound(extLog.left()), 4, std::max(4, width() - hw - 4));
        int hy = qRound(extLog.top()) - hh - 6;
        if (hy < 4) hy = qRound(extLog.top()) + 6;
        const QRect hRect(hx, hy, hw, hh);
        theme::paintMacGlassPanel(
            p, hRect, 6.0, &m_blurredBackdrop,
            mapBackdropSourceRect(hRect, &m_blurredBackdrop, imgTargetRect.size()));
        p.setPen(QColor(232, 242, 255));
        p.drawText(hRect, Qt::AlignCenter, hint);
        p.restore();
    }

    // Magnifier HUD during Hovering or DraggingNewSelection / ResizingSelection
    const bool showMag =
        (m_state == State::Hovering && !m_suppressHover && rect().contains(m_cursorLogical) &&
         !(m_intent == Intent::Record && m_recordMode != RecordMode::Region)) ||
        m_state == State::DraggingNewSelection ||
        m_state == State::ResizingSelection;
    if (showMag && !m_ocrLayer.isActive() && !m_snap.image.isNull()) {
        const QPoint curPhys = toLocalPhysicalInt(m_cursorLogical);
        const int sx = std::clamp(curPhys.x(), 0, std::max(0, m_snap.image.width() - 1));
        const int sy = std::clamp(curPhys.y(), 0, std::max(0, m_snap.image.height() - 1));

        MagnifierSample sample;
        sample.cursorLogical = m_cursorLogical;
        sample.cursorPhysical = curPhys;
        sample.pixelColor = m_snap.image.pixelColor(sx, sy);
        sample.selectionPhysical = (m_state == State::Hovering) ? m_hoverPhys : m_selectionPhys;
        sample.hasSelection = (m_state != State::Hovering && !m_selectionPhys.isEmpty());
        sample.showRgb = m_showRgb;
        sample.hoverDepthIndex = m_hoverDepthIndex;
        sample.hoverStackCount = (m_state == State::Hovering) ? static_cast<int>(m_hoverStackPhys.size()) : 0;
        paintMagnifierHud(p, rect(), m_snap.image, sample, &m_blurredBackdrop);
    }

    // Transient toast pill or mode prompt
    QString banner = m_toastText;
    if (banner.isEmpty() && m_state == State::Hovering && m_intent != Intent::Normal) {
        if (m_intent == Intent::Scroll) {
            banner = QStringLiteral("请点击窗口或拖选要滚动长截图的区域 (Esc 取消)");
        } else if (m_intent == Intent::Translate) {
            banner = QStringLiteral("翻译截图：点击窗口或拖选要翻译的区域 (Esc 取消)");
        } else if (m_recordMode == RecordMode::Window) {
            const QString appLabel = m_hoverWindowTitle.isEmpty() ? QStringLiteral("当前窗口") : m_hoverWindowTitle;
            banner = QStringLiteral("App 窗口录制：%1 · %2×%3 · 点击锁定开始 (Esc 取消)")
                         .arg(appLabel)
                         .arg(m_hoverPhys.width())
                         .arg(m_hoverPhys.height());
        } else if (m_recordMode == RecordMode::FullScreen) {
            banner = QStringLiteral("全局录制：%1 · %2×%3 · 点击任意处开始 (Esc 取消)")
                         .arg(m_snap.deviceName.isEmpty() ? QStringLiteral("当前屏幕") : m_snap.deviceName)
                         .arg(m_snap.image.width())
                         .arg(m_snap.image.height());
        } else {
            banner = QStringLiteral("框选区域录制：点击窗口或拖选区域 (Esc 取消)");
        }
    }
    if (!banner.isEmpty()) {
        p.save();
        QFont tf(theme::uiFontFamily());
        tf.setPixelSize(13);
        p.setFont(tf);
        const QFontMetrics fm(tf);
        const int tw = fm.horizontalAdvance(banner) + 32;
        const int by = (m_recordModeBar && m_recordModeBar->isVisible()) ? 64 : 26;
        const QRect tr(width() / 2 - tw / 2, by, tw, 32);
        theme::paintMacGlassPanel(
            p, tr, 7.0, &m_blurredBackdrop,
            mapBackdropSourceRect(tr, &m_blurredBackdrop, imgTargetRect.size()));
        p.setPen(theme::kTextPrimary);
        p.drawText(tr, Qt::AlignCenter, banner);
        p.restore();
    }
}

void CaptureOverlay::mousePressEvent(QMouseEvent* event) {
    m_cursorLogical = event->pos();
    emit activated(this);
    m_suppressHover = false;

    if (isPointOverFloatingBar(event->pos())) {
        event->accept();
        return;
    }

    if (event->button() == Qt::RightButton) {
        if (m_textEditor && m_textEditor->isVisible()) {
            m_textEditor->finishAndCommit();
            return;
        }
        if (m_ocrLayer.isActive()) {
            exitOcrMode();
            return;
        }
        if (m_inSelectionTransMode) {
            exitSelectionTranslateMode();
            return;
        }
        if (m_state != State::Hovering) {
            if (m_activeTool != ToolType::Select) {
                m_activeTool = ToolType::Select;
                if (m_toolbar) m_toolbar->setActiveTool(ToolType::Select);
                update();
            } else {
                m_state = State::Hovering;
                m_selectionPhys = {};
                m_annotations.clear();
                m_selectedAnnotationIdx = -1;
                syncToolbar();
                updateHoverHighlight(event->pos());
                update();
            }
            return;
        }
        emit cancelRequested();
        return;
    }

    if (event->button() != Qt::LeftButton) return;

    if (m_ocrLayer.isActive()) {
        const QRectF disp = toLocalLogical(QRectF(m_selectionPhys));
        if (m_ocrLayer.handleMousePress(event->position(), disp)) {
            update();
        }
        return;
    }

    if (m_textEditor && m_textEditor->isVisible()) {
        m_textEditor->finishAndCommit();
        return;
    }

    if (m_inSelectionTransMode) {
        const bool inCompare = (m_activeTransDisplayMode == QLatin1String("compare") &&
                                !m_comparePanelLog.isEmpty() &&
                                m_comparePanelLog.contains(event->position()));
        if (!toLocalLogicalInt(m_selectionPhys).contains(event->pos()) && !inCompare) {
            exitSelectionTranslateMode();
        } else {
            return;
        }
    }

    const QPoint physPt = toLocalPhysicalInt(event->pos());

    if (m_state == State::Hovering) {
        if (m_intent == Intent::Record && m_recordMode != RecordMode::Region) {
            updateHoverHighlight(event->pos());
            emitRecordTargetForCurrentHover();
            return;
        }
        emit selectionStarted(this);
        m_state = State::DraggingNewSelection;
        m_externalHoverActive = false;
        m_dragOriginPhys = physPt;
        m_dragMoved = false;
        m_selectionPhys = QRect(physPt, physPt);
        syncToolbar();
        update();
        return;
    }

    if (m_state == State::Selected) {
        const QRect selLog = toLocalLogicalInt(m_selectionPhys);

        if (m_activeTool != ToolType::Select && selLog.contains(event->pos())) {
            const QPointF pPhys = toLocalPhysical(event->position());
            AnnotationStyle effStyle = m_style;
            effStyle.strokeWidth = std::max(1, qRound(m_style.strokeWidth * m_snap.dpr));
            effStyle.fontSize = std::max(12, qRound(m_style.fontSize * m_snap.dpr));
            effStyle.mosaicBlockSize = std::max(4, qRound(m_style.mosaicBlockSize * m_snap.dpr));

            if (m_activeTool == ToolType::Text) {
                ensureTextEditor()->startAt(
                    event->pos(),
                    pPhys,
                    m_style.color,
                    m_style.fontSize,
                    selLog);
                return;
            }
            if (m_activeTool == ToolType::NumberBadge) {
                AnnotationItem item;
                item.type = ToolType::NumberBadge;
                item.style = effStyle;
                item.start = pPhys;
                item.badgeNumber = m_annotations.nextBadgeNumber();
                m_annotations.push(item);
                syncToolbar();
                update();
                return;
            }

            m_state = State::DrawingAnnotation;
            m_draftItem = {};
            m_draftItem.type = m_activeTool;
            m_draftItem.style = effStyle;
            m_draftItem.strokeMosaic = m_strokeMosaic;
            m_draftItem.start = pPhys;
            m_draftItem.end = pPhys;
            m_draftItem.rect = QRectF(pPhys, pPhys);
            if (m_activeTool == ToolType::Brush || m_activeTool == ToolType::Highlighter ||
                ((m_activeTool == ToolType::Mosaic || m_activeTool == ToolType::Blur) && m_strokeMosaic)) {
                m_draftItem.points.push_back(pPhys);
            }
            if (m_toolbar) m_toolbar->hide();
            update();
            return;
        }

        // In Select mode, check existing annotations first
        if (m_activeTool == ToolType::Select && selLog.contains(event->pos())) {
            const QPointF pPhys = toLocalPhysical(event->position());
            const int hitIdx = m_annotations.hitTest(pPhys, 8.0 * m_snap.dpr);
            if (hitIdx >= 0) {
                m_selectedAnnotationIdx = hitIdx;
                m_annotations.recordUndoState();
                m_state = State::MovingAnnotation;
                m_annDragLastPhys = pPhys;
                update();
                return;
            }
            m_selectedAnnotationIdx = -1;
        }

        // Check resize handles or move
        const Handle h = hitTestHandle(event->pos());
        if (h == Handle::Move) {
            m_externalHoverActive = false;
            m_state = State::MovingSelection;
            m_dragOriginPhys = physPt;
            m_dragInitialSelectionPhys = m_selectionPhys;
            if (m_toolbar) m_toolbar->hide();
            update();
            return;
        }
        if (h != Handle::None) {
            m_externalHoverActive = false;
            m_state = State::ResizingSelection;
            m_activeHandle = h;
            m_dragOriginPhys = physPt;
            m_dragInitialSelectionPhys = m_selectionPhys;
            if (m_toolbar) m_toolbar->hide();
            update();
            return;
        }

        // Keep active annotation tool intact when clicking outside selection; re-select only in Select mode
        if (m_activeTool != ToolType::Select) {
            return;
        }

        // Clicked outside selection: smart-snap to hovered external element or drag new selection
        if (!m_externalHoverActive || m_hoverPhys.isEmpty()) {
            updateHoverHighlight(event->pos());
        }
        m_externalHoverActive = false;
        emit selectionStarted(this);
        m_state = State::DraggingNewSelection;
        m_annotations.clear();
        m_selectedAnnotationIdx = -1;
        m_dragOriginPhys = physPt;
        m_dragMoved = false;
        m_selectionPhys = QRect(physPt, physPt);
        syncToolbar();
        update();
    }
}

bool CaptureOverlay::eventFilter(QObject* watched, QEvent* event) {
    const bool isFloatingBar =
        (watched == m_toolbar) ||
        (m_toolbar && (watched == m_toolbar->mainPanel() || watched == m_toolbar->stylePanel())) ||
        (watched == m_ocrBar) ||
        (watched == m_transBar);
    if (isFloatingBar && event->type() == QEvent::Enter) {
        if (m_externalHoverActive) {
            m_externalHoverActive = false;
            m_hoverPhys = {};
            m_hoverStackPhys.clear();
            update();
        }
    }
    return QWidget::eventFilter(watched, event);
}

bool CaptureOverlay::event(QEvent* event) {
    if (event->type() == QEvent::HoverMove && QApplication::mouseButtons() == Qt::NoButton) {
        auto* he = static_cast<QHoverEvent*>(event);
        const QPoint pos = he->position().toPoint();
        if (isPointOverFloatingBar(pos)) {
            if (m_externalHoverActive) {
                m_externalHoverActive = false;
                m_hoverPhys = {};
                m_hoverStackPhys.clear();
                update();
            }
        } else if ((m_state == State::Hovering || m_state == State::Selected) && !m_ocrLayer.isActive()) {
            const bool externalShouldActive = (m_state == State::Selected) && isExternalSmartReselectActive(pos);
            if (pos != m_cursorLogical || (m_state == State::Selected && m_externalHoverActive != externalShouldActive)) {
                handleHoverMoveAt(pos);
            }
        }
    }
    return QWidget::event(event);
}

void CaptureOverlay::handleHoverMoveAt(const QPoint& pos) {
    if (isPointOverFloatingBar(pos)) {
        if (m_externalHoverActive) {
            m_externalHoverActive = false;
            m_hoverPhys = {};
            m_hoverStackPhys.clear();
            update();
        }
        return;
    }
    if (pos == m_lastHoverHandledPos && m_state == m_lastHoverHandledState && !m_suppressHover) {
        return;
    }
    m_lastHoverHandledPos = pos;
    m_lastHoverHandledState = m_state;
    m_cursorLogical = pos;
    if (m_suppressHover) {
        m_suppressHover = false;
        emit activated(this);
    }

    if (m_state == State::Hovering) {
        setCursor(Qt::CrossCursor);
        updateHoverHighlight(pos);
        update();
        return;
    }

    if (m_state == State::Selected) {
        if (isExternalSmartReselectActive(pos)) {
            m_externalHoverActive = true;
            setCursor(Qt::CrossCursor);
            updateHoverHighlight(pos);
            update();
            return;
        }
        if (m_externalHoverActive) {
            m_externalHoverActive = false;
            m_hoverPhys = {};
            m_hoverStackPhys.clear();
            update();
        }
        const QRect selLog = toLocalLogicalInt(m_selectionPhys);
        if (m_activeTool != ToolType::Select && selLog.contains(pos)) {
            setCursor(m_activeTool == ToolType::Text ? Qt::IBeamCursor : Qt::CrossCursor);
        } else {
            setCursor(cursorForHandle(hitTestHandle(pos)));
        }
    }
}

void CaptureOverlay::mouseMoveEvent(QMouseEvent* event) {
    m_cursorLogical = event->pos();
    if (m_suppressHover) {
        m_suppressHover = false;
        emit activated(this);
    }

    if (m_ocrLayer.isActive()) {
        const QRectF disp = toLocalLogical(QRectF(m_selectionPhys));
        if (m_ocrLayer.handleMouseMove(event->position(), disp)) {
            update();
        }
        setCursor(m_ocrLayer.containsPoint(event->position(), disp) ? Qt::IBeamCursor : Qt::ArrowCursor);
        return;
    }

    const QPoint physPt = toLocalPhysicalInt(event->pos());

    switch (m_state) {
        case State::Hovering:
        case State::Selected:
            handleHoverMoveAt(event->pos());
            break;

        case State::DraggingNewSelection: {
            const int dragThreshPhys = std::max(4, qRound(4.0 * std::max(scaleX(), scaleY())));
            if ((physPt - m_dragOriginPhys).manhattanLength() >= dragThreshPhys) {
                m_dragMoved = true;
            }
            m_selectionPhys = QRect(m_dragOriginPhys, physPt).normalized();
            update();
            break;
        }

        case State::MovingSelection: {
            const QPoint delta = physPt - m_dragOriginPhys;
            const QRect bounds(0, 0, m_snap.image.width(), m_snap.image.height());
            QRect moved = m_dragInitialSelectionPhys.translated(delta);
            if (moved.left() < 0) moved.moveLeft(0);
            if (moved.top() < 0) moved.moveTop(0);
            if (moved.right() > bounds.right()) moved.moveRight(bounds.right());
            if (moved.bottom() > bounds.bottom()) moved.moveBottom(bounds.bottom());
            m_selectionPhys = moved;
            update();
            break;
        }

        case State::ResizingSelection: {
            QRect r = m_dragInitialSelectionPhys;
            switch (m_activeHandle) {
                case Handle::TopLeft:     r.setTopLeft(physPt); break;
                case Handle::Top:         r.setTop(physPt.y()); break;
                case Handle::TopRight:    r.setTopRight(physPt); break;
                case Handle::Right:       r.setRight(physPt.x()); break;
                case Handle::BottomRight: r.setBottomRight(physPt); break;
                case Handle::Bottom:      r.setBottom(physPt.y()); break;
                case Handle::BottomLeft:  r.setBottomLeft(physPt); break;
                case Handle::Left:        r.setLeft(physPt.x()); break;
                default: break;
            }
            m_selectionPhys = r.normalized();
            update();
            break;
        }

        case State::DrawingAnnotation: {
            const QPointF pPhys = toLocalPhysical(event->position());
            m_draftItem.end = pPhys;
            m_draftItem.rect = QRectF(m_draftItem.start, pPhys);
            if (m_draftItem.type == ToolType::Brush || m_draftItem.type == ToolType::Highlighter ||
                ((m_draftItem.type == ToolType::Mosaic || m_draftItem.type == ToolType::Blur) && m_draftItem.strokeMosaic)) {
                if (m_draftItem.points.isEmpty() ||
                    std::hypot(pPhys.x() - m_draftItem.points.last().x(),
                               pPhys.y() - m_draftItem.points.last().y()) >= 2.0) {
                    m_draftItem.points.push_back(pPhys);
                }
            }
            update();
            break;
        }

        case State::MovingAnnotation: {
            const QPointF pPhys = toLocalPhysical(event->position());
            m_annotations.moveItem(m_selectedAnnotationIdx, pPhys - m_annDragLastPhys);
            m_annDragLastPhys = pPhys;
            update();
            break;
        }
    }
}

void CaptureOverlay::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;

    if (m_ocrLayer.isActive()) {
        const QRectF disp = toLocalLogical(QRectF(m_selectionPhys));
        QString copied;
        if (m_ocrLayer.handleMouseRelease(event->position(), disp, &copied)) {
            if (!copied.isEmpty()) {
                QApplication::clipboard()->setText(copied);
                showToast(QStringLiteral("已复制识别文字"));
            }
            if (m_ocrBar) m_ocrBar->setHasSelection(!m_ocrLayer.selectedText().isEmpty());
            update();
        }
        return;
    }

    if (m_state == State::DraggingNewSelection) {
        if (!m_dragMoved && m_hoverPhys.width() >= kMinSelPx && m_hoverPhys.height() >= kMinSelPx) {
            m_selectionPhys = m_hoverPhys;
        } else {
            m_selectionPhys = m_selectionPhys.normalized();
        }
        if (m_selectionPhys.width() >= kMinSelPx && m_selectionPhys.height() >= kMinSelPx) {
            m_state = State::Selected;
            if (m_intent == Intent::Scroll) {
                if (m_selectionPhys.width() >= 32 && m_selectionPhys.height() >= 48) {
                    triggerScrollCapture();
                    return;
                }
                showToast(QStringLiteral("长截图区域至少需 32×48 像素"));
            } else if (m_intent == Intent::Record) {
                if (m_selectionPhys.width() >= 16 && m_selectionPhys.height() >= 16) {
                    triggerRecord();
                    return;
                }
                showToast(QStringLiteral("录屏区域至少需 16×16 像素"));
            } else if (m_intent == Intent::Translate) {
                triggerTranslate(false);
                return;
            }
        } else {
            m_state = State::Hovering;
            m_selectionPhys = {};
        }
        syncToolbar();
        update();
        return;
    }

    if (m_state == State::MovingSelection || m_state == State::ResizingSelection) {
        m_compareOverflowConfirmed = false;
        hideCompareOverflowPrompt();
        if (m_selectionPhys.width() < kMinSelPx || m_selectionPhys.height() < kMinSelPx) {
            m_selectionPhys.setSize(QSize(std::max(kMinSelPx, m_selectionPhys.width()),
                                          std::max(kMinSelPx, m_selectionPhys.height())));
        }
        m_state = State::Selected;
        m_activeHandle = Handle::None;
        syncToolbar();
        update();
        return;
    }

    if (m_state == State::DrawingAnnotation) {
        m_state = State::Selected;
        commitDragAnnotation();
        update();
        return;
    }

    if (m_state == State::MovingAnnotation) {
        m_state = State::Selected;
        syncToolbar();
        update();
    }
}

void CaptureOverlay::mouseDoubleClickEvent(QMouseEvent* event) {
    if (isPointOverFloatingBar(event->pos())) {
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && m_state == State::Selected &&
        m_activeTool == ToolType::Select && !m_ocrLayer.isActive()) {
        if (toLocalLogicalInt(m_selectionPhys).contains(event->pos())) {
            triggerCopy();
        }
    }
}

void CaptureOverlay::wheelEvent(QWheelEvent* event) {
    if (isPointOverFloatingBar(event->position().toPoint())) {
        event->accept();
        return;
    }
    const bool allowCycle =
        (m_state == State::Hovering || (m_state == State::Selected && m_externalHoverActive)) &&
        m_hoverStackPhys.size() > 1;
    if (allowCycle) {
        const int delta = event->angleDelta().y();
        if (delta != 0) {
            const int maxIdx = static_cast<int>(m_hoverStackPhys.size()) - 1;
            m_hoverDepthIndex = (delta > 0)
                ? std::min(m_hoverDepthIndex + 1, maxIdx)
                : std::max(m_hoverDepthIndex - 1, 0);
            m_hoverPhys = m_hoverStackPhys[static_cast<size_t>(m_hoverDepthIndex)];
            update();
            event->accept();
            return;
        }
    }
    QWidget::wheelEvent(event);
}

void CaptureOverlay::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Tab &&
        (m_state == State::Hovering || (m_state == State::Selected && m_externalHoverActive)) &&
        m_hoverStackPhys.size() > 1) {
        m_hoverDepthIndex = (m_hoverDepthIndex + 1) % static_cast<int>(m_hoverStackPhys.size());
        m_hoverPhys = m_hoverStackPhys[static_cast<size_t>(m_hoverDepthIndex)];
        update();
        return;
    }

    if (event->key() == Qt::Key_Shift) {
        m_showRgb = !m_showRgb;
        update();
        return;
    }

    if (event->key() == Qt::Key_Escape) {
        if (isCompareOverflowPromptVisible()) {
            hideCompareOverflowPrompt();
            setFocus();
            update();
            return;
        }
        if (m_textEditor && m_textEditor->isVisible()) {
            m_textEditor->finishAndCommit();
            return;
        }
        if (m_ocrLayer.isActive()) {
            exitOcrMode();
            return;
        }
        if (m_inSelectionTransMode) {
            exitSelectionTranslateMode();
            return;
        }
        if (m_activeTool != ToolType::Select) {
            m_activeTool = ToolType::Select;
            if (m_toolbar) m_toolbar->setActiveTool(ToolType::Select);
            update();
            return;
        }
        if (m_state != State::Hovering) {
            m_state = State::Hovering;
            m_selectionPhys = {};
            m_annotations.clear();
            m_selectedAnnotationIdx = -1;
            syncToolbar();
            update();
            return;
        }
        emit cancelRequested();
        return;
    }

    if (event->key() == Qt::Key_C && !(event->modifiers() & Qt::ControlModifier)) {
        const QPoint curPhys = toLocalPhysicalInt(m_cursorLogical);
        const int sx = std::clamp(curPhys.x(), 0, std::max(0, m_snap.image.width() - 1));
        const int sy = std::clamp(curPhys.y(), 0, std::max(0, m_snap.image.height() - 1));
        const QColor col = m_snap.image.pixelColor(sx, sy);
        const QString val = m_showRgb ? color_utils::formatRgb(col) : color_utils::formatHex(col);
        QApplication::clipboard()->setText(val);
        showToast(QStringLiteral("已复制色值：%1").arg(val));
        return;
    }

    if (m_ocrLayer.isActive()) {
        if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_C) {
            const QString txt = m_ocrLayer.selectedText().isEmpty() ? m_ocrLayer.fullText() : m_ocrLayer.selectedText();
            if (!txt.isEmpty()) {
                QApplication::clipboard()->setText(txt);
                showToast(QStringLiteral("已复制识别文字"));
            }
        }
        return;
    }

    if (m_inSelectionTransMode) {
        if (event->key() == Qt::Key_Tab) {
            toggleSelectionTranslationView();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
            ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_C)) {
            triggerCopy();
            return;
        }
        if (((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_T) ||
            event->key() == Qt::Key_F3) {
            triggerPin();
            return;
        }
        if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_S) {
            triggerSave();
            return;
        }
        return;
    }

    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_Z) {
        if (m_annotations.undo()) {
            m_selectedAnnotationIdx = -1;
            syncToolbar();
            update();
        }
        return;
    }
    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_Y) {
        if (m_annotations.redo()) {
            m_selectedAnnotationIdx = -1;
            syncToolbar();
            update();
        }
        return;
    }

    if (m_state == State::Selected) {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
            ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_C)) {
            triggerCopy();
            return;
        }
        if (((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_T) ||
            event->key() == Qt::Key_F3) {
            triggerPin();
            return;
        }
        if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_S) {
            triggerSave();
            return;
        }
        if (event->key() == Qt::Key_O) {
            triggerOcr();
            return;
        }
        if (event->key() == Qt::Key_T && !(event->modifiers() & Qt::ControlModifier)) {
            triggerTranslate((event->modifiers() & Qt::ShiftModifier) != 0);
            return;
        }
        if (event->key() == Qt::Key_Delete && m_selectedAnnotationIdx >= 0) {
            m_annotations.removeItem(m_selectedAnnotationIdx);
            m_selectedAnnotationIdx = -1;
            syncToolbar();
            update();
            return;
        }

        // Precision 1px / 10px nudge or resize
        int dx = 0, dy = 0;
        switch (event->key()) {
            case Qt::Key_Left:  case Qt::Key_A: dx = -1; break;
            case Qt::Key_Right: case Qt::Key_D: dx = 1; break;
            case Qt::Key_Up:    case Qt::Key_W: dy = -1; break;
            case Qt::Key_Down:  case Qt::Key_S:
                if (!(event->modifiers() & Qt::ControlModifier)) dy = 1;
                break;
            default: break;
        }
        if (dx != 0 || dy != 0) {
            const int step = (event->modifiers() & Qt::ShiftModifier) ? 10 : 1;
            const QRect bounds(0, 0, m_snap.image.width(), m_snap.image.height());
            if (event->modifiers() & Qt::ControlModifier) {
                QRect r = m_selectionPhys.adjusted(0, 0, dx * step, dy * step).intersected(bounds);
                if (r.width() >= kMinSelPx && r.height() >= kMinSelPx) {
                    m_selectionPhys = r;
                }
            } else {
                QRect r = m_selectionPhys.translated(dx * step, dy * step);
                if (r.left() >= 0 && r.top() >= 0 && r.right() <= bounds.right() && r.bottom() <= bounds.bottom()) {
                    m_selectionPhys = r;
                }
            }
            syncToolbar();
            update();
            return;
        }
    }
}

void CaptureOverlay::keyReleaseEvent(QKeyEvent* event) {
    QWidget::keyReleaseEvent(event);
}
