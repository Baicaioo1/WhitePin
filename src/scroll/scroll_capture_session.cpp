#include "scroll/scroll_capture_session.h"

#include "pin/card_renderer.h"
#include "platform/win_scroll_input.h"
#include "platform/win_window_style.h"
#include "ui/glass_controls.h"
#include "ui/icon_factory.h"
#include "ui/mac_controls.h"
#include "ui/theme.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <climits>
#include <functional>

namespace {

class HollowBorderWidget : public QWidget {
public:
    explicit HollowBorderWidget(const QColor& borderColor)
        : QWidget(nullptr), m_color(borderColor) {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(m_color, 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5), 4.0, 4.0);
    }

private:
    QColor m_color;
};

class ScrollHudWidget : public QWidget {
public:
    explicit ScrollHudWidget(std::function<void()> onEsc) : QWidget(nullptr), m_onEsc(std::move(onEsc)) {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
        setAttribute(Qt::WA_TranslucentBackground, true);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        theme::paintMacGlassPanel(p, rect(), 8.0);
    }

    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape && m_onEsc) {
            m_onEsc();
            return;
        }
        QWidget::keyPressEvent(e);
    }

private:
    std::function<void()> m_onEsc;
};

}  // namespace

ScrollCaptureSession::ScrollCaptureSession(
    const QRect& physicalRect,
    const QRect& logicalRect,
    double dpr,
    int cornerRadius,
    const ScrollCaptureOptions& options,
    QObject* parent)
    : QObject(parent),
      m_physicalRect(physicalRect),
      m_logicalRect(logicalRect),
      m_dpr(dpr > 0.0 ? dpr : 1.0),
      m_cornerRadius(std::clamp(cornerRadius, 0, 48)),
      m_options(options) {
    m_options.maxHeight = std::clamp(m_options.maxHeight, 4000, 60000);
    m_autoMode = m_options.autoMode;
    m_phase = (m_autoMode && m_options.autoToTop) ? AutoPhase::DetectingTop : AutoPhase::ScrollingDown;

    const int logH = std::max(120, m_logicalRect.height());
    if (m_options.speed == QLatin1String("slow")) {
        m_scrollPixelStep = std::clamp(qRound(logH * 0.22), 70, 220);
        m_scrollNotches = 2;
    } else if (m_options.speed == QLatin1String("fast")) {
        m_scrollPixelStep = std::clamp(qRound(logH * 0.38), 120, 380);
        m_scrollNotches = 4;
    } else {
        m_scrollPixelStep = std::clamp(qRound(logH * 0.30), 90, 300);
        m_scrollNotches = 3;
    }

    m_stitcher.reset(m_options.maxHeight);
    m_stitcher.setCropStaticSidebars(m_options.cropSidebars);

    m_frameWin = new HollowBorderWidget(theme::kAccent);
    // Keep the 2px stroke strictly outside m_logicalRect so it never contaminates captured frames
    // and never needs WDA_EXCLUDEFROMCAPTURE (which hides windows on Windows remote desktop).
    m_frameWin->setGeometry(m_logicalRect.adjusted(-4, -4, 4, 4));

    m_hudWin = new ScrollHudWidget([this]() { stopAndCancel(); });
    auto* root = new QVBoxLayout(m_hudWin);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    auto* hdrRow = new QHBoxLayout();
    auto* dot = new QLabel(m_hudWin);
    dot->setFixedSize(8, 8);
    dot->setStyleSheet(QStringLiteral("background-color: #0A84FF; border-radius: 4px;"));
    auto* titleLbl = new QLabel(QStringLiteral("滚动长截图"), m_hudWin);
    titleLbl->setStyleSheet(QStringLiteral("color: #F5F7FC; font-weight: 600; font-size: 13px;"));
    hdrRow->addWidget(dot);
    hdrRow->addWidget(titleLbl);
    hdrRow->addStretch(1);
    root->addLayout(hdrRow);

    m_previewLabel = new QLabel(m_hudWin);
    m_previewLabel->setFixedSize(196, 276);
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setStyleSheet(QStringLiteral(
        "background: rgba(16, 16, 20, 210); border: none; border-radius: 6px;"));
    root->addWidget(m_previewLabel);

    m_statsLabel = new QLabel(QStringLiteral("准备中..."), m_hudWin);
    m_statsLabel->setStyleSheet(QStringLiteral("color: #F2F5FA; font-family: '%1'; font-size: 12px;")
                                    .arg(theme::monoFontFamily()));
    root->addWidget(m_statsLabel);

    const QString initStatus = !m_autoMode
        ? QStringLiteral("手动模式：请滚动鼠标滚轮向下浏览")
        : (m_phase == AutoPhase::DetectingTop
               ? QStringLiteral("正在自动识别页面顶部...")
               : QStringLiteral("正在准备自动向下拼接..."));
    m_statusLabel = new QLabel(initStatus, m_hudWin);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #9CA6BC; font-size: 11px;"));
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

    m_cropSideRow = new QWidget(m_hudWin);
    auto* cropLay = new QHBoxLayout(m_cropSideRow);
    cropLay->setContentsMargins(0, 2, 0, 2);
    cropLay->setSpacing(8);
    auto* cropLbl = new QLabel(QStringLiteral("仅保留滚动区"), m_cropSideRow);
    cropLbl->setStyleSheet(QStringLiteral("color: #DCE2F0; font-size: 12px;"));
    m_cropSideSwitch = new MacSwitch(m_cropSideRow);
    m_cropSideSwitch->setChecked(m_options.cropSidebars);
    m_cropSideSwitch->setToolTip(QStringLiteral("自动裁剪左右静止分栏，只拼接中间滚动内容"));
    connect(m_cropSideSwitch, &MacSwitch::toggled, this, [this](bool on) {
        m_stitcher.setCropStaticSidebars(on);
        updateHud();
    });
    cropLay->addWidget(cropLbl);
    cropLay->addStretch(1);
    cropLay->addWidget(m_cropSideSwitch);
    m_cropSideRow->setVisible(false);
    root->addWidget(m_cropSideRow);

    auto* modeBtn = new GlassActionButton(
        m_autoMode ? QStringLiteral("切换为手动滚动") : QStringLiteral("恢复自动滚动"),
        GlassActionButton::Variant::Neutral,
        m_hudWin);
    modeBtn->setCornerRadius(5.5);
    modeBtn->setPadding(10, 5);
    m_modeBtn = modeBtn;
    connect(m_modeBtn, &QPushButton::clicked, this, &ScrollCaptureSession::toggleAutoMode);
    root->addWidget(m_modeBtn);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(6);

    auto makeActBtn = [&](const QString& txt, const QString& tip, bool primary, auto slot) {
        auto* b = new GlassActionButton(
            txt,
            primary ? GlassActionButton::Variant::Primary : GlassActionButton::Variant::Neutral,
            m_hudWin);
        b->setCornerRadius(5.5);
        b->setPadding(9, 5);
        b->setToolTip(tip);
        connect(b, &QPushButton::clicked, this, slot);
        return b;
    };

    btnRow->addWidget(makeActBtn(QStringLiteral("完成"), QStringLiteral("复制长图到剪贴板"), true, [this]() { finishWithAction(0); }));
    btnRow->addWidget(makeActBtn(QStringLiteral("贴图"), QStringLiteral("贴图到桌面"), false, [this]() { finishWithAction(1); }));
    btnRow->addWidget(makeActBtn(QStringLiteral("保存"), QStringLiteral("保存长图到文件"), false, [this]() { finishWithAction(2); }));
    btnRow->addWidget(makeActBtn(QStringLiteral("取消"), QStringLiteral("取消 (Esc)"), false, [this]() { stopAndCancel(); }));
    root->addLayout(btnRow);

    m_hudWin->adjustSize();

    const QScreen* scr = QGuiApplication::screenAt(m_logicalRect.center());
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    const QSize hudSz = m_hudWin->sizeHint();
    int hx = m_logicalRect.right() + 14;
    if (hx + hudSz.width() > avail.right() - 8) {
        hx = m_logicalRect.left() - hudSz.width() - 14;
    }
    if (hx < avail.left() + 8) {
        hx = avail.right() - hudSz.width() - 12;
    }
    const int hy = std::clamp(m_logicalRect.top(), avail.top() + 8, std::max(avail.top() + 8, avail.bottom() - hudSz.height() - 8));
    m_hudWin->move(hx, hy);

    connect(&m_timer, &QTimer::timeout, this, &ScrollCaptureSession::captureTick);
}

ScrollCaptureSession::~ScrollCaptureSession() {
    m_timer.stop();
    resetScrollCaptureCache();
    if (m_frameWin) {
        m_frameWin->hide();
        m_frameWin->deleteLater();
        m_frameWin = nullptr;
    }
    if (m_hudWin) {
        m_hudWin->hide();
        m_hudWin->deleteLater();
        m_hudWin = nullptr;
    }
}

void ScrollCaptureSession::start() {
    m_frameWin->show();
    prepareFloatingToolWindow(m_frameWin);
    setClickThrough(m_frameWin, true);
#ifdef Q_OS_MACOS
    setExcludeFromCapture(m_frameWin, true);
#endif

    m_hudWin->show();
    prepareFloatingToolWindow(m_hudWin);
#ifdef Q_OS_MACOS
    setExcludeFromCapture(m_hudWin, true);
#else
    // On Windows remote desktop (RDP / ToDesk / Parsec / RustDesk), WDA_EXCLUDEFROMCAPTURE
    // makes the HUD invisible to the remote user. Only exclude if it physically overlaps the
    // capture rect AND we are not in a remote session.
    if (!isRemoteDesktopSession() && m_hudWin->frameGeometry().intersects(m_logicalRect)) {
        setExcludeFromCapture(m_hudWin, true);
    }
#endif
    m_hudWin->raise();

    resetScrollCaptureCache();
    // Give the compositor enough time to unmap CaptureOverlay before grabbing frame 0.
    QTimer::singleShot(120, this, [this]() {
        if (!m_hudWin) return;
        captureTick();
        m_timer.start(m_autoMode ? (m_phase == AutoPhase::DetectingTop ? 105 : tickIntervalMs()) : 140);
    });
}

int ScrollCaptureSession::tickIntervalMs() const {
    if (m_options.speed == QLatin1String("slow")) return 220;
    if (m_options.speed == QLatin1String("fast")) return 125;
    return 165;
}

int ScrollCaptureSession::pixelScrollStep() const {
    return std::max(48, m_scrollPixelStep);
}

void ScrollCaptureSession::dispatchScrollStep(const QPoint& wheelTarget, bool moveCursor, bool scrollUp) {
    if (m_useLineWheelFallback) {
        sendMouseWheel(wheelTarget, moveCursor, m_scrollNotches, scrollUp);
    } else {
        sendSmoothScrollPixels(wheelTarget, moveCursor, pixelScrollStep(), scrollUp);
    }
}

void ScrollCaptureSession::stopAndCancel() {
    m_timer.stop();
    emit canceled();
}

void ScrollCaptureSession::pauseAutoMode(const QString& reason) {
    m_autoMode = false;
    m_autoCursorPlaced = false;
    m_modeBtn->setText(QStringLiteral("恢复自动滚动"));
    m_statusLabel->setText(reason);
    if (!m_scrollEnded) {
        m_timer.start(160);
    } else {
        m_timer.stop();
    }
}

void ScrollCaptureSession::toggleAutoMode() {
    m_autoMode = !m_autoMode;
    m_scrollEnded = false;
    m_dupStreak = 0;
    m_missStreak = 0;
    m_noProgressStreak = 0;
    if (m_autoMode) {
        m_autoCursorPlaced = false;
        m_cursorGraceTicks = 0;
        if (m_stitcher.frameCount() > 0 || !m_options.autoToTop) {
            m_phase = AutoPhase::ScrollingDown;
            m_statusLabel->setText(QStringLiteral("正在自动向下拼接..."));
        } else {
            m_phase = AutoPhase::DetectingTop;
            m_rewindTicks = 0;
            m_rewindDupStreak = 0;
            m_rewindPrevFrame = {};
            m_statusLabel->setText(QStringLiteral("正在自动识别页面顶部..."));
        }
        m_useLineWheelFallback = false;
        m_modeBtn->setText(QStringLiteral("切换为手动滚动"));
        m_timer.start(m_phase == AutoPhase::DetectingTop ? 105 : tickIntervalMs());
    } else {
        m_phase = AutoPhase::ScrollingDown;
        pauseAutoMode(QStringLiteral("请手动滚动页面内容..."));
    }
}

void ScrollCaptureSession::handleDetectTopTick(const QImage& frame) {
    constexpr int kMaxRewindTicks = 18;
    const QPoint wheelTarget = m_physicalRect.center();
    const QPoint cursorLog = QCursor::pos();
    const bool overHud = m_hudWin && m_hudWin->isVisible() &&
                         m_hudWin->frameGeometry().adjusted(-8, -8, 8, 8).contains(cursorLog);

    if (m_rewindPrevFrame.isNull()) {
        m_rewindPrevFrame = frame;
        m_rewindTicks = 0;
        m_rewindDupStreak = 0;
        if (overHud) {
            // Do not hijack cursor if already hovering HUD; start stitching downward right away.
            m_phase = AutoPhase::ScrollingDown;
            m_timer.setInterval(135);
            m_statusLabel->setText(QStringLiteral("已就绪，正在向下拼接..."));
            return;
        }
        sendMouseWheel(wheelTarget, true, 12, true);
        m_autoCursorPlaced = true;
        m_cursorGraceTicks = 2;
        m_lastAutoCursorPhys = currentCursorPhysicalPos();
        if (m_lastAutoCursorPhys.x() == INT_MIN) {
            m_lastAutoCursorPhys = wheelTarget;
        }
        return;
    }

    const bool same = ScrollStitcher::framesNearlyIdentical(m_rewindPrevFrame, frame);
    m_rewindPrevFrame = frame;
    ++m_rewindTicks;

    if (same) {
        ++m_rewindDupStreak;
    } else {
        m_rewindDupStreak = 0;
        m_statusLabel->setText(QStringLiteral("正在快速回到页面顶部 (%1)...").arg(m_rewindTicks));
    }

    // Reached top boundary (immediate if already at top on tick 1, or after 2 identical frames, or safety cap)
    if ((same && m_rewindTicks == 1) || m_rewindDupStreak >= 2 || m_rewindTicks >= kMaxRewindTicks) {
        m_phase = AutoPhase::ScrollingDown;
        m_rewindPrevFrame = {};
        m_statusLabel->setText(QStringLiteral("已识别页面顶部，正在向下拼接..."));
        m_timer.setInterval(tickIntervalMs());

        QImage stamped = frame;
        stamped.setDevicePixelRatio(m_dpr);
        m_stitcher.appendFrame(stamped);
        updateHud();

        dispatchScrollStep(wheelTarget, false, false);
        return;
    }

    // Keep rewinding rapidly upward
    sendMouseWheel(wheelTarget, false, 12, true);
}

void ScrollCaptureSession::captureTick() {
    uint32_t err = 0;
    const QImage frame = capturePhysicalRegion(m_physicalRect, false, &err);
    if (frame.isNull()) {
        ++m_captureFailStreak;
        if (m_captureFailStreak >= 5) {
            m_timer.stop();
            m_statusLabel->setText(QStringLiteral("连续抓取失败，已暂停滚动捕获 (err=%1)").arg(err));
        } else {
            m_statusLabel->setText(QStringLiteral("抓取画面失败 (err=%1)").arg(err));
        }
        return;
    }
    m_captureFailStreak = 0;

    if (m_autoMode && m_phase == AutoPhase::DetectingTop) {
        handleDetectTopTick(frame);
        return;
    }

    QImage stamped = frame;
    stamped.setDevicePixelRatio(m_dpr);
    const StitchOutcome out = m_stitcher.appendFrame(stamped);

    if (out.matched && (out.deltaY > 0 || m_stitcher.frameCount() == 1)) {
        m_dupStreak = 0;
        m_missStreak = 0;
        m_noProgressStreak = 0;
        if (m_stitcher.hasStaticSidebars() && !m_cropSideRow->isVisible()) {
            m_cropSideRow->setVisible(true);
            m_hudWin->adjustSize();
            m_statusLabel->setText(QStringLiteral("已识别分栏并锁定中间滚动区"));
        }
        // Adapt scroll step to page step size for smooth yet seamless stitching
        if (out.deltaY > 0) {
            const int bandH = std::max(64, m_stitcher.detectedActiveRect().isEmpty()
                                               ? m_physicalRect.height()
                                               : m_stitcher.detectedActiveRect().height());
            if (out.deltaY < bandH / 5) {
                if (m_useLineWheelFallback && m_scrollNotches < 8) ++m_scrollNotches;
                else if (!m_useLineWheelFallback) m_scrollPixelStep = std::min(420, m_scrollPixelStep + 24);
            } else if (out.deltaY > (bandH * 3) / 5) {
                if (m_useLineWheelFallback && m_scrollNotches > 1) --m_scrollNotches;
                else if (!m_useLineWheelFallback) m_scrollPixelStep = std::max(64, m_scrollPixelStep - 28);
            }
        }
        if (out.limitReached) {
            m_scrollEnded = true;
            m_autoMode = false;
            m_phase = AutoPhase::Done;
            m_autoCursorPlaced = false;
            m_timer.stop();
            m_modeBtn->setText(QStringLiteral("恢复自动滚动"));
            m_statusLabel->setText(QStringLiteral("已达到最大长度限制 (%1 px)").arg(m_options.maxHeight));
        }
        updateHud();
    } else if (out.duplicate || (out.matched && out.deltaY == 0)) {
        ++m_dupStreak;
        ++m_noProgressStreak;
        // If pixel-unit smooth scrolling produces duplicate frames (legacy app), fall back to line wheel once
        if (m_autoMode && !m_useLineWheelFallback && m_dupStreak >= 2) {
            m_useLineWheelFallback = true;
            m_dupStreak = 0;
            m_statusLabel->setText(QStringLiteral("正在切换兼容滚轮模式继续滚动..."));
        }
    } else {
        ++m_missStreak;
        ++m_noProgressStreak;
        if (m_autoMode) {
            if (m_useLineWheelFallback && m_scrollNotches > 1) {
                m_scrollNotches = std::max(1, m_scrollNotches - 1);
            } else if (!m_useLineWheelFallback) {
                m_scrollPixelStep = std::max(60, m_scrollPixelStep - 36);
            }
            if (m_missStreak >= 3) {
                m_statusLabel->setText(QStringLiteral("滚动过快或内容变化过大，已自动降速"));
            }
        } else if (m_missStreak >= 2) {
            m_statusLabel->setText(QStringLiteral("滚动过快，请稍微回滚或放慢速度以继续拼接"));
        }
    }

    if (m_autoMode && m_options.autoStop && !m_scrollEnded &&
        ((m_useLineWheelFallback && m_dupStreak >= 4) || m_noProgressStreak >= 8)) {
        m_scrollEnded = true;
        m_autoMode = false;
        m_phase = AutoPhase::Done;
        m_autoCursorPlaced = false;
        m_timer.stop();
        m_modeBtn->setText(QStringLiteral("恢复自动滚动"));
        m_statusLabel->setText(QStringLiteral("已识别页面底部并完成拼接，可点击完成/贴图/保存"));
    }

    if (m_autoMode && !m_scrollEnded && m_timer.isActive()) {
        const QRect active = m_stitcher.detectedActiveRect();
        const QPoint wheelTarget = !active.isEmpty()
            ? (m_physicalRect.topLeft() + active.center())
            : m_physicalRect.center();
        const QPoint cursorLog = QCursor::pos();
        const QPoint cursorPhys = currentCursorPhysicalPos();
        const bool cursorValid = (cursorPhys.x() != INT_MIN);
        const bool overHud = m_hudWin && m_hudWin->isVisible() &&
                             m_hudWin->frameGeometry().adjusted(-8, -8, 8, 8).contains(cursorLog);
        const int moveTolerance = isRemoteDesktopSession() ? 64 : 44;

        if (!m_autoCursorPlaced) {
            if (overHud) {
                pauseAutoMode(QStringLiteral("指针位于控制面板上，已暂停自动滚动"));
                return;
            }
            dispatchScrollStep(wheelTarget, true, false);
            m_autoCursorPlaced = true;
            m_cursorGraceTicks = 2;
            m_lastAutoCursorPhys = currentCursorPhysicalPos();
            if (m_lastAutoCursorPhys.x() == INT_MIN) {
                m_lastAutoCursorPhys = wheelTarget;
            }
        } else if (m_cursorGraceTicks > 0) {
            --m_cursorGraceTicks;
            if (cursorValid && m_physicalRect.contains(cursorPhys)) {
                m_lastAutoCursorPhys = cursorPhys;
            }
            dispatchScrollStep(wheelTarget, false, false);
        } else if (overHud ||
                   (cursorValid && (!m_physicalRect.contains(cursorPhys) ||
                                    (cursorPhys - m_lastAutoCursorPhys).manhattanLength() > moveTolerance))) {
            pauseAutoMode(QStringLiteral("检测到鼠标移出，已暂停自动滚动（可手动滚动或点击按钮）"));
        } else if (!m_paneCursorAdjusted && m_stitcher.hasStaticSidebars()) {
            dispatchScrollStep(wheelTarget, true, false);
            m_paneCursorAdjusted = true;
            m_cursorGraceTicks = 2;
            m_lastAutoCursorPhys = currentCursorPhysicalPos();
            if (m_lastAutoCursorPhys.x() == INT_MIN) {
                m_lastAutoCursorPhys = wheelTarget;
            }
        } else {
            dispatchScrollStep(wheelTarget, false, false);
        }
    }
}

void ScrollCaptureSession::updateHud() {
    const QRect active = m_stitcher.detectedActiveRect();
    const int outW = (m_stitcher.hasStaticSidebars() && m_stitcher.cropStaticSidebars() && !active.isEmpty())
        ? active.width()
        : m_physicalRect.width();
    const int totalH = m_stitcher.totalHeight();
    m_statsLabel->setText(QStringLiteral("%1 × %2 px · %3 帧")
                              .arg(outW)
                              .arg(totalH)
                              .arg(m_stitcher.frameCount()));
    const QImage prev = m_stitcher.previewImage(188, 268);
    if (!prev.isNull()) {
        m_previewLabel->setPixmap(QPixmap::fromImage(prev));
    }
}

void ScrollCaptureSession::finishWithAction(int actionKind) {
    m_timer.stop();
    QImage finalImg = m_stitcher.resultImage();
    if (finalImg.isNull()) {
        emit canceled();
        return;
    }
    if (m_cornerRadius > 0) {
        finalImg = card_renderer::applyRoundedCorners(finalImg, m_cornerRadius);
    }
    if (actionKind == 0) {
        QApplication::clipboard()->setImage(finalImg);
        emit finishedCopy(finalImg);
    } else if (actionKind == 1) {
        emit finishedPin(finalImg, m_logicalRect.topLeft(), m_dpr);
    } else {
        emit finishedSave(finalImg);
    }
}
