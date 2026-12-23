#include "scroll/scroll_capture_session.h"

#include "pin/card_renderer.h"
#include "platform/win_scroll_input.h"
#include "platform/win_window_style.h"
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
        p.setPen(QPen(m_color, 2.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(rect().adjusted(1, 1, -2, -2), 3, 3);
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
        theme::paintMacGlassPanel(p, rect(), 12.0);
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
    QObject* parent)
    : QObject(parent),
      m_physicalRect(physicalRect),
      m_logicalRect(logicalRect),
      m_dpr(dpr > 0.0 ? dpr : 1.0),
      m_cornerRadius(std::clamp(cornerRadius, 0, 48)) {
    m_stitcher.reset(24000);

    m_frameWin = new HollowBorderWidget(theme::kAccent);
    m_frameWin->setGeometry(m_logicalRect.adjusted(-3, -3, 3, 3));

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
        "background: rgba(12, 14, 20, 178); border: 1px solid rgba(255, 255, 255, 22); border-radius: 5px;"));
    root->addWidget(m_previewLabel);

    m_statsLabel = new QLabel(QStringLiteral("准备中..."), m_hudWin);
    m_statsLabel->setStyleSheet(QStringLiteral("color: #F2F5FA; font-family: Consolas; font-size: 12px;"));
    root->addWidget(m_statsLabel);

    m_statusLabel = new QLabel(QStringLiteral("正在自动滚动拼接..."), m_hudWin);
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
    m_cropSideSwitch->setChecked(true);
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

    m_modeBtn = new QPushButton(QStringLiteral("切换为手动滚动"), m_hudWin);
    m_modeBtn->setCursor(Qt::PointingHandCursor);
    m_modeBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: rgba(255,255,255,14); color: #F2F5FA; border: 1px solid rgba(255,255,255,24); border-radius: 5px; padding: 5px; font-size: 12px; }"
        "QPushButton:hover { background: rgba(255,255,255,24); }"));
    connect(m_modeBtn, &QPushButton::clicked, this, &ScrollCaptureSession::toggleAutoMode);
    root->addWidget(m_modeBtn);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(6);

    auto makeActBtn = [&](const QString& txt, const QString& tip, bool primary, auto slot) {
        auto* b = new QPushButton(txt, m_hudWin);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: #FFFFFF; border: 1px solid %2; border-radius: 5px; padding: 5px 9px; font-size: 12px; font-weight: %4; }"
            "QPushButton:hover { background: %3; }")
            .arg(primary ? QStringLiteral("#0A84FF") : QStringLiteral("rgba(255,255,255,14)"))
            .arg(primary ? QStringLiteral("rgba(255,255,255,35)") : QStringLiteral("rgba(255,255,255,22)"))
            .arg(primary ? QStringLiteral("#2492FF") : QStringLiteral("rgba(255,255,255,26)"))
            .arg(primary ? QStringLiteral("600") : QStringLiteral("400")));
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
    setExcludeFromCapture(m_frameWin, true);

    m_hudWin->show();
    prepareFloatingToolWindow(m_hudWin);
    setExcludeFromCapture(m_hudWin, true);
    m_hudWin->raise();

    captureTick();
    m_timer.start(m_autoMode ? 280 : 160);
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
        m_modeBtn->setText(QStringLiteral("切换为手动滚动"));
        m_statusLabel->setText(QStringLiteral("正在自动滚动拼接..."));
        m_timer.start(280);
    } else {
        pauseAutoMode(QStringLiteral("请手动滚动页面内容..."));
    }
}

void ScrollCaptureSession::captureTick() {
    uint32_t err = 0;
    const QImage frame = capturePhysicalRegion(m_physicalRect, false, &err);
    if (frame.isNull()) {
        m_statusLabel->setText(QStringLiteral("抓取画面失败 (err=%1)").arg(err));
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
        if (out.limitReached) {
            m_scrollEnded = true;
            m_autoMode = false;
            m_autoCursorPlaced = false;
            m_timer.stop();
            m_modeBtn->setText(QStringLiteral("恢复自动滚动"));
            m_statusLabel->setText(QStringLiteral("已达到最大长度限制 (24000 px)"));
        }
        updateHud();
    } else if (out.duplicate || (out.matched && out.deltaY == 0)) {
        ++m_dupStreak;
        ++m_noProgressStreak;
    } else {
        ++m_missStreak;
        ++m_noProgressStreak;
        if (m_missStreak >= 3) {
            m_statusLabel->setText(QStringLiteral("滚动过快或内容变化过大，请放慢速度"));
        }
    }

    if (m_autoMode && !m_scrollEnded && (m_dupStreak >= 3 || m_noProgressStreak >= 6)) {
        m_scrollEnded = true;
        m_autoMode = false;
        m_autoCursorPlaced = false;
        m_timer.stop();
        m_modeBtn->setText(QStringLiteral("恢复自动滚动"));
        m_statusLabel->setText(QStringLiteral("已滚动到底部，鼠标已自由，可点击完成/贴图/保存"));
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

        if (!m_autoCursorPlaced) {
            if (overHud) {
                pauseAutoMode(QStringLiteral("指针位于控制面板上，已暂停自动滚动"));
                return;
            }
            sendMouseWheelDown(wheelTarget, true, 3);
            m_autoCursorPlaced = true;
            m_lastAutoCursorPhys = currentCursorPhysicalPos();
            if (m_lastAutoCursorPhys.x() == INT_MIN) {
                m_lastAutoCursorPhys = wheelTarget;
            }
        } else if (overHud ||
                   (cursorValid && (!m_physicalRect.contains(cursorPhys) ||
                                    (cursorPhys - m_lastAutoCursorPhys).manhattanLength() > 28))) {
            pauseAutoMode(QStringLiteral("检测到鼠标移出，已暂停自动滚动（可手动滚动或点击按钮）"));
        } else if (!m_paneCursorAdjusted && m_stitcher.hasStaticSidebars()) {
            sendMouseWheelDown(wheelTarget, true, 3);
            m_paneCursorAdjusted = true;
            m_lastAutoCursorPhys = currentCursorPhysicalPos();
            if (m_lastAutoCursorPhys.x() == INT_MIN) {
                m_lastAutoCursorPhys = wheelTarget;
            }
        } else {
            sendMouseWheelDown(wheelTarget, false, 3);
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
