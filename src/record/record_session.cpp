#include "record/record_session.h"

#include "app/update_installer.h"
#include "platform/win_scroll_input.h"
#include "platform/win_window_style.h"
#include "record/frame_capturer.h"
#include "record/gif_encoder.h"
#include "record/mp4_encoder.h"
#include "ui/glass_controls.h"
#include "ui/icon_factory.h"
#include "ui/mac_controls.h"
#include "ui/theme.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QToolButton>
#include <QUrl>
#include <QWidget>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace {

class RecordBorderWidget : public QWidget {
public:
    RecordBorderWidget() : QWidget(nullptr) {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
    }

    void setCountdownNumber(int n) {
        m_countdown = n;
        update();
    }

    void setAnnotateEnabled(bool on, int borderInsetPx) {
        m_annotate = on;
        m_borderInsetPx = std::max(0, borderInsetPx);
        setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
        update();
    }

    void setStrokeCallback(std::function<void(const QPolygonF&)> onStrokeCommitted) {
        m_onStrokeCommitted = std::move(onStrokeCommitted);
    }

    void setClearStrokes() {
        m_liveStrokes.clear();
        m_activeStroke.clear();
        update();
    }

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (!m_annotate || e->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(e);
            return;
        }
        m_drawing = true;
        m_activeStroke.clear();
        m_activeStroke.push_back(toNormPoint(e->position()));
        update();
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (!m_annotate || !m_drawing) {
            QWidget::mouseMoveEvent(e);
            return;
        }
        const QPointF np = toNormPoint(e->position());
        if (m_activeStroke.isEmpty() ||
            std::hypot(np.x() - m_activeStroke.last().x(), np.y() - m_activeStroke.last().y()) >= 0.002) {
            m_activeStroke.push_back(np);
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        if (!m_annotate || !m_drawing || e->button() != Qt::LeftButton) {
            QWidget::mouseReleaseEvent(e);
            return;
        }
        m_drawing = false;
        if (m_activeStroke.size() >= 2) {
            m_liveStrokes.push_back(m_activeStroke);
            if (m_onStrokeCommitted) {
                m_onStrokeCommitted(m_activeStroke);
            }
        }
        m_activeStroke.clear();
        update();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        // Subtle interactive veil when annotation mode is armed so pointer events are reliably captured
        if (m_annotate) {
            p.fillRect(rect().adjusted(m_borderInsetPx, m_borderInsetPx, -m_borderInsetPx, -m_borderInsetPx),
                       QColor(0, 0, 0, 1));
        }

        const QColor borderCol = m_annotate ? QColor(255, 179, 64, 236) : QColor(255, 69, 58, 224);
        p.setPen(QPen(borderCol, 2.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5), 4.0, 4.0);

        const QRectF inner = innerRect();
        if (!m_liveStrokes.isEmpty() || m_activeStroke.size() >= 2) {
            p.setPen(QPen(QColor(255, 69, 58, 238), 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            auto drawNormPoly = [&](const QPolygonF& normPoly) {
                if (normPoly.size() < 2) return;
                QPolygonF mapped;
                mapped.reserve(normPoly.size());
                for (const QPointF& pt : normPoly) {
                    mapped.push_back(QPointF(inner.left() + pt.x() * inner.width(),
                                             inner.top() + pt.y() * inner.height()));
                }
                p.drawPolyline(mapped);
            };
            for (const QPolygonF& s : m_liveStrokes) drawNormPoly(s);
            drawNormPoly(m_activeStroke);
        }

        if (m_countdown > 0) {
            const qreal side = std::min<qreal>(96.0, std::min(width(), height()) * 0.42);
            const QRectF badge((width() - side) * 0.5, (height() - side) * 0.5, side, side);
            theme::paintSmoothRoundedRect(
                p, badge, side * 0.5, QColor(20, 20, 24, 224), QColor(255, 255, 255, 48), 1.5);
            QFont f = font();
            f.setFamily(theme::uiFontFamily());
            f.setPixelSize(std::max(24, qRound(side * 0.52)));
            f.setWeight(QFont::Bold);
            p.setFont(f);
            p.setPen(Qt::white);
            p.drawText(badge, Qt::AlignCenter, QString::number(m_countdown));
        }
    }

private:
    QRectF innerRect() const {
        const QRectF r(rect());
        const qreal inset = static_cast<qreal>(m_borderInsetPx);
        return (r.width() > inset * 2.0 + 4.0 && r.height() > inset * 2.0 + 4.0)
            ? r.adjusted(inset, inset, -inset, -inset)
            : r;
    }

    QPointF toNormPoint(const QPointF& localPt) const {
        const QRectF in = innerRect();
        const qreal nx = std::clamp<qreal>((localPt.x() - in.left()) / std::max<qreal>(1.0, in.width()), 0.0, 1.0);
        const qreal ny = std::clamp<qreal>((localPt.y() - in.top()) / std::max<qreal>(1.0, in.height()), 0.0, 1.0);
        return QPointF(nx, ny);
    }

    int m_countdown = 0;
    bool m_annotate = false;
    bool m_drawing = false;
    int m_borderInsetPx = 4;
    QVector<QPolygonF> m_liveStrokes;
    QPolygonF m_activeStroke;
    std::function<void(const QPolygonF&)> m_onStrokeCommitted;
};

void revealRecordedFileInManager(const QString& filePath) {
    if (filePath.isEmpty()) return;
#ifdef Q_OS_MACOS
    update_installer::revealInFinder({filePath});
#elif defined(Q_OS_WIN)
    QProcess::startDetached(
        QStringLiteral("explorer.exe"),
        {QStringLiteral("/select,"), QDir::toNativeSeparators(filePath)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(filePath).absolutePath()));
#endif
}

QString formatFileSizeShort(qint64 bytes) {
    if (bytes >= 1024LL * 1024LL) {
        return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
    }
    return QStringLiteral("%1 KB").arg(std::max<qint64>(1, bytes / 1024LL));
}

class RecordControlBar : public QWidget {
public:
    explicit RecordControlBar(std::function<void()> onEsc) : QWidget(nullptr), m_onEsc(std::move(onEsc)) {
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

QString normalizeRecFormat(const QString& fmt) {
    const QString f = fmt.trimmed().toLower();
    if (f == QLatin1String("mov")) return QStringLiteral("mov");
    if (f == QLatin1String("gif")) return QStringLiteral("gif");
    return QStringLiteral("mp4");
}

}  // namespace

struct RecordSession::EncoderWorker {
    struct FrameJob {
        QImage image;
        qint64 tsMs = 0;
    };

    std::mutex mutex;
    std::condition_variable cv;
    std::deque<FrameJob> queue;
    bool finishRequested = false;
    bool discardRequested = false;
    std::atomic<int> acceptedFrames{0};

    QString outPath;
    bool isGif = false;
    int width = 0;
    int height = 0;
    int fps = 30;
    std::function<void(bool, const QString&, const QString&)> onDone;

    std::thread thread;

    void start(
        const QString& path,
        bool gifMode,
        int w,
        int h,
        int targetFps,
        std::function<void(bool, const QString&, const QString&)> doneCb) {
        outPath = path;
        isGif = gifMode;
        width = w;
        height = h;
        fps = targetFps;
        acceptedFrames.store(0);
        onDone = std::move(doneCb);
        thread = std::thread([this]() { run(); });
    }

    ~EncoderWorker() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            discardRequested = true;
            queue.clear();
        }
        cv.notify_all();
        if (thread.joinable()) {
            thread.join();
        }
    }

    void enqueue(const QImage& img, qint64 tsMs) {
        std::lock_guard<std::mutex> lock(mutex);
        if (finishRequested || discardRequested) return;
        const size_t maxQueued = (fps > 60) ? 24u : 12u;
        if (queue.size() >= maxQueued) {
            return;  // drop frame gracefully when encoder falls behind at high FPS
        }
        queue.push_back({img, tsMs});
        acceptedFrames.fetch_add(1);
        cv.notify_one();
    }

    void requestFinish(bool discard) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (discard) {
                discardRequested = true;
                queue.clear();
            } else {
                finishRequested = true;
            }
        }
        cv.notify_all();
    }

    void run() {
        GifEncoder gif;
        Mp4Encoder mp4;
        QString initErr;
        bool openOk = false;

        if (isGif) {
            openOk = gif.open(outPath, width, height);
            if (!openOk) initErr = QStringLiteral("无法创建 GIF 文件：%1").arg(outPath);
        } else {
            openOk = mp4.open(outPath, width, height, fps, &initErr);
        }

        if (!openOk) {
            if (onDone) onDone(false, outPath, initErr);
            return;
        }

        const qint64 minFrameDurMs = (fps > 60) ? 8 : 16;
        const qint64 defaultDurMs = std::max<qint64>(minFrameDurMs, 1000 / std::max(1, fps));
        bool havePrev = false;
        FrameJob prev;

        while (true) {
            FrameJob next;
            bool hasNext = false;
            bool doFinish = false;
            bool doDiscard = false;

            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() {
                    return discardRequested || !queue.empty() || finishRequested;
                });
                if (discardRequested) {
                    doDiscard = true;
                } else if (!queue.empty()) {
                    next = std::move(queue.front());
                    queue.pop_front();
                    hasNext = true;
                } else if (finishRequested) {
                    doFinish = true;
                }
            }

            if (doDiscard) {
                if (isGif) gif.finish();
                else mp4.finish();
                QFile::remove(outPath);
                if (onDone) onDone(false, outPath, QString());
                return;
            }

            if (hasNext) {
                if (next.image.width() != width || next.image.height() != height) {
                    next.image = next.image.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                }
                if (havePrev) {
                    const qint64 durMs = std::max<qint64>(minFrameDurMs, next.tsMs - prev.tsMs);
                    if (isGif) {
                        gif.writeFrame(prev.image, static_cast<int>(std::max<qint64>(2, (durMs + 5) / 10)));
                    } else {
                        mp4.writeFrame(prev.image, prev.tsMs, durMs);
                    }
                }
                prev = std::move(next);
                havePrev = true;
                continue;
            }

            if (doFinish) {
                if (havePrev) {
                    if (isGif) {
                        gif.writeFrame(prev.image, static_cast<int>(std::max<qint64>(2, (defaultDurMs + 5) / 10)));
                    } else {
                        mp4.writeFrame(prev.image, prev.tsMs, defaultDurMs);
                    }
                }
                const bool ok = isGif ? gif.finish() : mp4.finish();
                if (onDone) {
                    onDone(ok, outPath, ok ? QString() : QStringLiteral("编码封装收尾失败"));
                }
                return;
            }
        }
    }
};

RecordSession::RecordSession(
    const QRect& physicalRect,
    const QRect& logicalRect,
    const QString& saveDir,
    const QString& defaultFormat,
    int defaultFps,
    bool defaultCursor,
    QObject* parent)
    : RecordSession(
          RecordTarget{RecordMode::Region, physicalRect, logicalRect, 0, QString(), 1.0},
          saveDir,
          defaultFormat,
          defaultFps,
          defaultCursor,
          parent) {}

RecordSession::RecordSession(
    const RecordTarget& target,
    const QString& saveDir,
    const QString& defaultFormat,
    int defaultFps,
    bool defaultCursor,
    QObject* parent)
    : QObject(parent),
      m_target(target),
      m_saveDir(saveDir),
      m_format(normalizeRecFormat(defaultFormat)),
      m_fps(std::clamp(defaultFps, 10, 120)),
      m_recordCursor(defaultCursor) {
    auto* borderWidget = new RecordBorderWidget();
    m_frameWin = borderWidget;
    const QRect borderGeom = (m_target.mode == RecordMode::FullScreen)
        ? m_target.logicalRect
        : m_target.logicalRect.adjusted(-4, -4, 4, 4);
    m_frameWin->setGeometry(borderGeom);
    borderWidget->setStrokeCallback([this](const QPolygonF& poly) {
        std::lock_guard<std::mutex> lock(m_overlayMu);
        m_strokes.push_back(poly);
    });

    m_barWin = new RecordControlBar([this]() {
        if (m_finished) {
            const QString p = m_savedFilePath;
            emit recordingFinished(p);
        } else {
            stopAndDiscard();
        }
    });
    auto* lay = new QHBoxLayout(m_barWin);
    lay->setContentsMargins(11, 7, 11, 7);
    lay->setSpacing(6);

    m_modeBadge = new QLabel(recordModeDisplayName(m_target.mode), m_barWin);
    m_modeBadge->setStyleSheet(QStringLiteral(
        "background: rgba(10, 132, 255, 58); color: #BCE6FF; "
        "border: none; border-radius: 6px; "
        "padding: 3px 9px; font-size: 11.5px; font-weight: 600;"));

    const QString comboQss = QStringLiteral(
        "QComboBox { background: rgba(255,255,255,15); color: #F4F4F8; border: 1px solid rgba(255,255,255,24); border-radius: 6px; padding: 3px 20px 3px 8px; font-size: 12px; outline: none; }"
        "QComboBox:hover { background: rgba(255,255,255,24); }"
        "QComboBox::drop-down { border: none; width: 16px; background: transparent; }"
        "QComboBox::down-arrow { image: url(:/chevron_down.png); width: 9px; height: 9px; }"
        "QComboBoxPrivateContainer { background: #1E1E23; border: 1px solid rgba(255,255,255,30); }"
        "QComboBox QAbstractItemView { background: #1E1E23; color: #F4F4F8; border: none; outline: none; selection-background-color: #0A84FF; }");

    m_fmtCombo = new QComboBox(m_barWin);
    m_fmtCombo->setStyleSheet(comboQss);
    m_fmtCombo->addItem(QStringLiteral("MOV"), QStringLiteral("mov"));
    m_fmtCombo->addItem(QStringLiteral("MP4"), QStringLiteral("mp4"));
    m_fmtCombo->addItem(QStringLiteral("GIF"), QStringLiteral("gif"));
    const int fmtIdx = m_fmtCombo->findData(m_format);
    m_fmtCombo->setCurrentIndex(fmtIdx >= 0 ? fmtIdx : 1);
    theme::polishDarkCombo(m_fmtCombo);

    m_fpsCombo = new QComboBox(m_barWin);
    m_fpsCombo->setStyleSheet(comboQss);
    for (int f : {15, 24, 30, 60, 120}) {
        m_fpsCombo->addItem(QStringLiteral("%1 FPS").arg(f), f);
    }
    int fpsIdx = m_fpsCombo->findData(m_fps);
    if (fpsIdx < 0) {
        fpsIdx = (m_fps >= 90) ? 4 : ((m_fps >= 45) ? 3 : ((m_fps >= 27) ? 2 : ((m_fps >= 20) ? 1 : 0)));
    }
    m_fpsCombo->setCurrentIndex(fpsIdx);
    theme::polishDarkCombo(m_fpsCombo);

    m_scaleCombo = new QComboBox(m_barWin);
    m_scaleCombo->setStyleSheet(comboQss);
    m_scaleCombo->setToolTip(QStringLiteral("输出分辨率 / 画质缩放档位"));
    m_scaleCombo->addItem(QStringLiteral("原画"), 0);
    m_scaleCombo->addItem(QStringLiteral("1080p"), 1080);
    m_scaleCombo->addItem(QStringLiteral("720p"), 720);
    m_scaleCombo->addItem(QStringLiteral("50% 轻量化"), 50);
    connect(m_scaleCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_scalePreset = m_scaleCombo->currentData().toInt();
        const QSize outSz = computeOutputSize();
        m_statusLabel->setText(QStringLiteral("%1×%2").arg(outSz.width()).arg(outSz.height()));
    });
    theme::polishDarkCombo(m_scaleCombo);

    m_countdownCombo = new QComboBox(m_barWin);
    m_countdownCombo->setStyleSheet(comboQss);
    m_countdownCombo->setToolTip(QStringLiteral("开始录制前倒计时"));
    m_countdownCombo->addItem(QStringLiteral("无倒计时"), 0);
    m_countdownCombo->addItem(QStringLiteral("3s 倒计时"), 3);
    m_countdownCombo->addItem(QStringLiteral("5s 倒计时"), 5);
    connect(m_countdownCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_countdownSec = m_countdownCombo->currentData().toInt();
    });
    theme::polishDarkCombo(m_countdownCombo);

    m_cursorWrap = new QWidget(m_barWin);
    auto* curLay = new QHBoxLayout(m_cursorWrap);
    curLay->setContentsMargins(2, 0, 2, 0);
    curLay->setSpacing(5);
    auto* curLbl = new QLabel(QStringLiteral("光标"), m_cursorWrap);
    curLbl->setStyleSheet(QStringLiteral("color: #E2E8F4; font-size: 12px;"));
    m_cursorSwitch = new MacSwitch(m_cursorWrap);
    m_cursorSwitch->setChecked(m_recordCursor);
    curLay->addWidget(curLbl);
    curLay->addWidget(m_cursorSwitch);

    m_clickHlWrap = new QWidget(m_barWin);
    auto* hlLay = new QHBoxLayout(m_clickHlWrap);
    hlLay->setContentsMargins(2, 0, 2, 0);
    hlLay->setSpacing(5);
    auto* hlLbl = new QLabel(QStringLiteral("点击高亮"), m_clickHlWrap);
    hlLbl->setStyleSheet(QStringLiteral("color: #E2E8F4; font-size: 12px;"));
    m_clickHlSwitch = new MacSwitch(m_clickHlWrap);
    m_clickHlSwitch->setChecked(false);
    m_clickHlSwitch->setToolTip(QStringLiteral("录制时在鼠标点击处绘制高亮波纹"));
    hlLay->addWidget(hlLbl);
    hlLay->addWidget(m_clickHlSwitch);

    auto* dirBtn = new GlassToolButton(m_barWin);
    dirBtn->setIcon(makeIcon(IconId::Folder, QColor(228, 232, 240), 16));
    dirBtn->setIconSize(QSize(16, 16));
    dirBtn->setFixedSize(28, 28);
    dirBtn->setCornerRadius(6.0);
    dirBtn->setToolTip(QStringLiteral("更改保存目录：%1").arg(m_saveDir.isEmpty() ? QDir::homePath() : m_saveDir));
    connect(dirBtn, &QToolButton::clicked, this, &RecordSession::chooseSaveDirectory);
    m_dirBtn = dirBtn;

    m_statusLabel = new QLabel(
        QStringLiteral("%1×%2").arg(m_target.physicalRect.width()).arg(m_target.physicalRect.height()),
        m_barWin);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #F2F5FA; font-family: Menlo, Consolas, monospace; font-size: 12px;"));

    auto makeBtn = [&](const QString& text, GlassActionButton::Variant variant, auto slot) {
        auto* b = new GlassActionButton(text, variant, m_barWin);
        b->setCornerRadius(6.0);
        b->setPadding(11, 5);
        connect(b, &QPushButton::clicked, this, slot);
        return b;
    };

    m_startBtn = makeBtn(QStringLiteral("● 开始录制"), GlassActionButton::Variant::Danger, &RecordSession::beginStartFlow);
    m_annotateBtn = makeBtn(QStringLiteral("画笔标注"), GlassActionButton::Variant::Neutral, &RecordSession::toggleAnnotateMode);
    m_annotateBtn->setToolTip(QStringLiteral("录制中开启/关闭屏幕实时红笔画笔标注"));
    m_clearDrawBtn = makeBtn(QStringLiteral("清屏"), GlassActionButton::Variant::Neutral, &RecordSession::clearAnnotations);
    m_clearDrawBtn->setToolTip(QStringLiteral("清除所有实时标注笔画"));
    m_snapFrameBtn = makeBtn(QStringLiteral("截帧"), GlassActionButton::Variant::Neutral, &RecordSession::captureSnapshotFrame);
    m_snapFrameBtn->setToolTip(QStringLiteral("保存当前画面为 PNG 并复制到剪贴板"));
    m_pauseBtn = makeBtn(QStringLiteral("暂停"), GlassActionButton::Variant::Neutral, &RecordSession::togglePause);
    m_stopBtn = makeBtn(QStringLiteral("■ 停止保存"), GlassActionButton::Variant::Primary, &RecordSession::stopAndSave);
    m_openVideoBtn = makeBtn(QStringLiteral("播放预览"), GlassActionButton::Variant::Primary, [this]() {
        if (!m_savedFilePath.isEmpty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_savedFilePath));
        }
    });
    m_revealDirBtn = makeBtn(QStringLiteral("打开目录"), GlassActionButton::Variant::Neutral, [this]() {
        revealRecordedFileInManager(m_savedFilePath);
    });
    m_copyPathBtn = makeBtn(QStringLiteral("复制路径"), GlassActionButton::Variant::Neutral, [this]() {
        if (!m_savedFilePath.isEmpty()) {
            QApplication::clipboard()->setText(QDir::toNativeSeparators(m_savedFilePath));
            m_statusLabel->setText(QStringLiteral("已复制文件路径"));
        }
    });
    m_doneBtn = makeBtn(QStringLiteral("完成"), GlassActionButton::Variant::Neutral, [this]() {
        const QString p = m_savedFilePath;
        emit recordingFinished(p);
    });
    m_cancelBtn = makeBtn(QStringLiteral("取消"), GlassActionButton::Variant::Neutral, &RecordSession::stopAndDiscard);

    m_annotateBtn->setVisible(false);
    m_clearDrawBtn->setVisible(false);
    m_snapFrameBtn->setVisible(false);
    m_pauseBtn->setVisible(false);
    m_stopBtn->setVisible(false);
    m_openVideoBtn->setVisible(false);
    m_revealDirBtn->setVisible(false);
    m_copyPathBtn->setVisible(false);
    m_doneBtn->setVisible(false);

    lay->addWidget(m_modeBadge);
    lay->addWidget(m_fmtCombo);
    lay->addWidget(m_fpsCombo);
    lay->addWidget(m_scaleCombo);
    lay->addWidget(m_countdownCombo);
    lay->addWidget(m_cursorWrap);
    lay->addWidget(m_clickHlWrap);
    lay->addWidget(m_dirBtn);
    lay->addWidget(m_statusLabel);
    lay->addWidget(m_startBtn);
    lay->addWidget(m_annotateBtn);
    lay->addWidget(m_clearDrawBtn);
    lay->addWidget(m_snapFrameBtn);
    lay->addWidget(m_pauseBtn);
    lay->addWidget(m_stopBtn);
    lay->addWidget(m_openVideoBtn);
    lay->addWidget(m_revealDirBtn);
    lay->addWidget(m_copyPathBtn);
    lay->addWidget(m_doneBtn);
    lay->addWidget(m_cancelBtn);
    m_barWin->adjustSize();

    const QScreen* scr = QGuiApplication::screenAt(m_target.logicalRect.center());
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    const QSize sz = m_barWin->sizeHint();
    int bx = std::clamp(m_target.logicalRect.center().x() - sz.width() / 2,
                        avail.left() + 8,
                        std::max(avail.left() + 8, avail.right() - sz.width() - 8));
    int by = m_target.logicalRect.bottom() + 12;
    if (m_target.mode == RecordMode::FullScreen) {
        bx = avail.center().x() - sz.width() / 2;
        by = avail.bottom() - sz.height() - 18;
    } else if (by + sz.height() > avail.bottom() - 8) {
        by = m_target.logicalRect.top() - sz.height() - 12;
    }
    if (by < avail.top() + 8) {
        by = avail.bottom() - sz.height() - 10;
    }
    m_barWin->move(bx, by);

    m_statusTimer.setInterval(120);
    connect(&m_statusTimer, &QTimer::timeout, this, &RecordSession::updateStatusLabel);

    m_countdownTimer.setInterval(1000);
    connect(&m_countdownTimer, &QTimer::timeout, this, [this]() {
        --m_countdownRemaining;
        if (auto* bw = static_cast<RecordBorderWidget*>(m_frameWin)) {
            bw->setCountdownNumber(std::max(0, m_countdownRemaining));
        }
        if (m_countdownRemaining <= 0) {
            m_countdownTimer.stop();
            startRecordingNow();
        } else {
            m_statusLabel->setText(QStringLiteral("准备录制 %1s...").arg(m_countdownRemaining));
        }
    });

    m_clickPollTimer.setInterval(35);
    connect(&m_clickPollTimer, &QTimer::timeout, this, &RecordSession::updateClickHighlightState);
}

RecordSession::~RecordSession() {
    m_statusTimer.stop();
    m_countdownTimer.stop();
    m_clickPollTimer.stop();
    if (m_capturer) {
        m_capturer->stop();
        m_capturer.reset();
    }
    m_worker.reset();
    if (m_frameWin) {
        m_frameWin->hide();
        m_frameWin->deleteLater();
        m_frameWin = nullptr;
    }
    if (m_barWin) {
        m_barWin->hide();
        m_barWin->deleteLater();
        m_barWin = nullptr;
    }
}

void RecordSession::showSetup() {
    m_frameWin->show();
    prepareFloatingToolWindow(m_frameWin);
    setClickThrough(m_frameWin, true);
#ifdef Q_OS_MACOS
    setExcludeFromCapture(m_frameWin, true);
#else
    if (!isRemoteDesktopSession() && m_target.mode == RecordMode::FullScreen) {
        setExcludeFromCapture(m_frameWin, true);
    }
#endif

    m_barWin->show();
    prepareFloatingToolWindow(m_barWin);
#ifdef Q_OS_MACOS
    setExcludeFromCapture(m_barWin, true);
#else
    if (!isRemoteDesktopSession() && m_barWin->frameGeometry().intersects(m_target.logicalRect)) {
        setExcludeFromCapture(m_barWin, true);
    }
#endif
    m_barWin->raise();
}

QSize RecordSession::computeOutputSize() const {
    int w = std::max(16, m_target.physicalRect.width());
    int h = std::max(16, m_target.physicalRect.height());
    if (m_scalePreset == 50) {
        w = std::max(16, w / 2);
        h = std::max(16, h / 2);
    } else if ((m_scalePreset == 1080 || m_scalePreset == 720) && h > m_scalePreset) {
        const double ratio = static_cast<double>(m_scalePreset) / static_cast<double>(h);
        w = std::max(16, qRound(w * ratio));
        h = m_scalePreset;
    }
    // Keep even pixel dimensions for H.264/MP4/MOV encoders
    w = std::max(16, (w / 2) * 2);
    h = std::max(16, (h / 2) * 2);
    return QSize(w, h);
}

void RecordSession::chooseSaveDirectory() {
    if (m_recording || m_stopping) return;
    const QString initDir = m_saveDir.isEmpty() ? QDir::homePath() : m_saveDir;
    const QString picked = QFileDialog::getExistingDirectory(m_barWin, QStringLiteral("选择录屏保存目录"), initDir);
    if (!picked.isEmpty()) {
        m_saveDir = picked;
        if (m_dirBtn) {
            m_dirBtn->setToolTip(QStringLiteral("保存目录：%1").arg(m_saveDir));
        }
        m_statusLabel->setText(QStringLiteral("目录已更新"));
    }
}

void RecordSession::beginStartFlow() {
    if (m_recording || m_stopping || m_countdownTimer.isActive()) return;

    m_format = normalizeRecFormat(m_fmtCombo->currentData().toString());
    m_fps = std::clamp(m_fpsCombo->currentData().toInt(), 10, 120);
    m_scalePreset = m_scaleCombo->currentData().toInt();
    m_countdownSec = m_countdownCombo->currentData().toInt();
    m_recordCursor = m_cursorSwitch->isChecked();
    m_clickHighlight = m_clickHlSwitch->isChecked();

    m_fmtCombo->setVisible(false);
    m_fpsCombo->setVisible(false);
    m_scaleCombo->setVisible(false);
    m_countdownCombo->setVisible(false);
    m_cursorWrap->setVisible(false);
    m_clickHlWrap->setVisible(false);
    m_dirBtn->setVisible(false);
    m_startBtn->setVisible(false);
    m_barWin->adjustSize();

    if (m_countdownSec > 0) {
        m_countdownRemaining = m_countdownSec;
        m_statusLabel->setText(QStringLiteral("准备录制 %1s...").arg(m_countdownRemaining));
        m_statusLabel->setStyleSheet(QStringLiteral("color: #FFB340; font-family: Menlo, Consolas, monospace; font-size: 12px; font-weight: 600;"));
        if (auto* bw = static_cast<RecordBorderWidget*>(m_frameWin)) {
            bw->setCountdownNumber(m_countdownRemaining);
        }
        m_countdownTimer.start();
        return;
    }
    startRecordingNow();
}

void RecordSession::startRecordingNow() {
    if (m_recording || m_stopping) return;

    const QString dir = m_saveDir.isEmpty() ? QDir::homePath() : m_saveDir;
    QDir().mkpath(dir);
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString outPath = QDir(dir).filePath(QStringLiteral("WhitePin_Rec_%1.%2").arg(ts, m_format));
    const QSize outSz = computeOutputSize();

    m_annotateBtn->setVisible(true);
    m_clearDrawBtn->setVisible(true);
    m_snapFrameBtn->setVisible(true);
    m_pauseBtn->setVisible(true);
    m_stopBtn->setVisible(true);
    m_barWin->adjustSize();

    m_recording = true;
    m_paused = false;
    m_pausedAccumMs = 0;
    m_capturedFrames = 0;
    m_elapsed.start();

    if (m_clickHighlight) {
        m_prevMouseDown = false;
        m_clickPollTimer.start();
    }

    QPointer<RecordSession> guard(this);
    m_worker = std::make_unique<EncoderWorker>();
    m_worker->start(
        outPath,
        m_format == QLatin1String("gif"),
        outSz.width(),
        outSz.height(),
        m_fps,
        [guard](bool ok, const QString& path, const QString& err) {
            if (auto* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(
                    app,
                    [guard, ok, path, err]() {
                        if (guard) guard->onWorkerFinished(ok, path, err);
                    },
                    Qt::QueuedConnection);
            }
        });

    m_capturer = std::make_unique<PlatformFrameCapturer>();
    const bool capOk = m_capturer->start(
        m_target,
        m_fps,
        m_recordCursor,
        [this, workerPtr = m_worker.get()](const QImage& frame, qint64 activeMs) {
            QImage outFrame = frame;
            QVector<QPolygonF> strokesCopy;
            QVector<ClickRipple> ripplesCopy;
            {
                std::lock_guard<std::mutex> lock(m_overlayMu);
                m_latestFrame = frame;
                strokesCopy = m_strokes;
                if (!m_ripples.isEmpty()) {
                    const qint64 nowMs = m_elapsed.elapsed();
                    QVector<ClickRipple> alive;
                    for (const ClickRipple& r : m_ripples) {
                        if (nowMs - r.startMs <= 380) {
                            alive.push_back(r);
                        }
                    }
                    m_ripples = alive;
                    ripplesCopy = alive;
                }
            }

            if (!strokesCopy.isEmpty() || !ripplesCopy.isEmpty()) {
                outFrame = outFrame.copy();
                QPainter p(&outFrame);
                p.setRenderHint(QPainter::Antialiasing, true);
                const qreal fw = outFrame.width();
                const qreal fh = outFrame.height();
                if (!strokesCopy.isEmpty()) {
                    const qreal pw = std::max<qreal>(3.0, std::min(fw, fh) * 0.0045);
                    p.setPen(QPen(QColor(255, 69, 58, 238), pw, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    for (const QPolygonF& s : strokesCopy) {
                        if (s.size() < 2) continue;
                        QPolygonF mapped;
                        mapped.reserve(s.size());
                        for (const QPointF& pt : s) {
                            mapped.push_back(QPointF(pt.x() * fw, pt.y() * fh));
                        }
                        p.drawPolyline(mapped);
                    }
                }
                if (!ripplesCopy.isEmpty()) {
                    const qint64 nowMs = m_elapsed.elapsed();
                    for (const ClickRipple& r : ripplesCopy) {
                        const qreal t = std::clamp<qreal>(static_cast<qreal>(nowMs - r.startMs) / 380.0, 0.0, 1.0);
                        const qreal rad = (10.0 + t * 28.0) * std::max<qreal>(1.0, m_target.dpr);
                        const int alpha = qRound((1.0 - t) * 215.0);
                        p.setPen(QPen(QColor(255, 214, 10, alpha), 3.0 * std::max<qreal>(1.0, m_target.dpr)));
                        p.setBrush(QColor(255, 214, 10, alpha / 4));
                        p.drawEllipse(QPointF(r.pos.x() * fw, r.pos.y() * fh), rad, rad);
                    }
                }
            }
            if (workerPtr) workerPtr->enqueue(outFrame, activeMs);
        },
        [guard](const QRect& phys, const QRect& log) {
            if (auto* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(
                    app,
                    [guard, phys, log]() {
                        if (guard) guard->onWindowBoundsUpdated(phys, log);
                    },
                    Qt::QueuedConnection);
            }
        },
        [guard]() {
            if (auto* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(
                    app,
                    [guard]() {
                        if (guard) guard->stopAndSave();
                    },
                    Qt::QueuedConnection);
            }
        },
        [guard](const QString& err) {
            if (auto* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(
                    app,
                    [guard, err]() {
                        if (guard && guard->m_statusLabel) {
                            guard->m_statusLabel->setText(err);
                        }
                    },
                    Qt::QueuedConnection);
            }
        });
    if (!capOk) {
        stopAndDiscard();
        return;
    }
    m_statusTimer.start();
    updateStatusLabel();
}

void RecordSession::toggleAnnotateMode() {
    if (!m_recording || m_stopping) return;
    m_annotateMode = !m_annotateMode;
    const int inset = (m_target.mode == RecordMode::FullScreen) ? 0 : 4;
    if (auto* bw = static_cast<RecordBorderWidget*>(m_frameWin)) {
        bw->setAnnotateEnabled(m_annotateMode, inset);
    }
    setClickThrough(m_frameWin, !m_annotateMode);
    if (m_annotateMode && m_frameWin) {
        m_frameWin->raise();
        if (m_barWin) m_barWin->raise();
    }
    m_annotateBtn->setText(m_annotateMode ? QStringLiteral("退出画笔") : QStringLiteral("画笔标注"));
    m_barWin->adjustSize();
}

void RecordSession::clearAnnotations() {
    {
        std::lock_guard<std::mutex> lock(m_overlayMu);
        m_strokes.clear();
    }
    if (auto* bw = static_cast<RecordBorderWidget*>(m_frameWin)) {
        bw->setClearStrokes();
    }
}

void RecordSession::captureSnapshotFrame() {
    if (!m_recording) return;
    QImage snap;
    {
        std::lock_guard<std::mutex> lock(m_overlayMu);
        snap = m_latestFrame;
    }
    if (snap.isNull()) return;
    const QString dir = m_saveDir.isEmpty() ? QDir::homePath() : m_saveDir;
    QDir().mkpath(dir);
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    const QString path = QDir(dir).filePath(QStringLiteral("WhitePin_Frame_%1.png").arg(ts));
    std::thread([snap, path]() {
        snap.save(path, "PNG");
    }).detach();
    QApplication::clipboard()->setImage(snap);
    m_statusLabel->setText(QStringLiteral("✓ 已截帧并复制"));
}

void RecordSession::updateClickHighlightState() {
    if (!m_recording || m_paused || !m_clickHighlight) return;
    const bool down = (QApplication::mouseButtons() & (Qt::LeftButton | Qt::RightButton)) != Qt::NoButton;
    if (down && !m_prevMouseDown) {
        const QPoint logPt = QCursor::pos();
        if (m_target.logicalRect.contains(logPt)) {
            const qreal nx = static_cast<qreal>(logPt.x() - m_target.logicalRect.left()) /
                             std::max(1, m_target.logicalRect.width());
            const qreal ny = static_cast<qreal>(logPt.y() - m_target.logicalRect.top()) /
                             std::max(1, m_target.logicalRect.height());
            std::lock_guard<std::mutex> lock(m_overlayMu);
            m_ripples.push_back({QPointF(nx, ny), m_elapsed.elapsed()});
        }
    }
    m_prevMouseDown = down;
}

void RecordSession::onWindowBoundsUpdated(const QRect& physRect, const QRect& logRect) {
    m_target.physicalRect = physRect;
    m_target.logicalRect = logRect;
    if (m_frameWin) {
        m_frameWin->setGeometry(logRect.adjusted(-4, -4, 4, 4));
    }
}

void RecordSession::togglePause() {
    if (!m_recording || m_stopping) return;
    if (!m_paused) {
        m_paused = true;
        m_pauseStartMs = m_elapsed.elapsed();
        m_pauseBtn->setText(QStringLiteral("继续"));
    } else {
        m_pausedAccumMs += (m_elapsed.elapsed() - m_pauseStartMs);
        m_paused = false;
        m_pauseBtn->setText(QStringLiteral("暂停"));
    }
    if (m_capturer) m_capturer->setPaused(m_paused);
    updateStatusLabel();
}

void RecordSession::updateStatusLabel() {
    if (m_worker) {
        m_capturedFrames = m_worker->acceptedFrames.load();
    }
    const qint64 activeMs = m_paused
        ? std::max<qint64>(0, m_pauseStartMs - m_pausedAccumMs)
        : std::max<qint64>(0, m_elapsed.elapsed() - m_pausedAccumMs);
    const int sec = static_cast<int>(activeMs / 1000);
    m_statusLabel->setText(QStringLiteral("%1 %2:%3 · %4帧 · %5")
                               .arg(m_paused ? QStringLiteral("⏸") : QStringLiteral("●"))
                               .arg(sec / 60, 2, 10, QLatin1Char('0'))
                               .arg(sec % 60, 2, 10, QLatin1Char('0'))
                               .arg(m_capturedFrames)
                               .arg(m_format.toUpper()));
    m_statusLabel->setStyleSheet(QStringLiteral("color: %1; font-family: Menlo, Consolas, monospace; font-size: 12px;")
                                     .arg(m_paused ? QStringLiteral("#FACC15") : QStringLiteral("#FF6961")));
}

void RecordSession::stopAndSave() {
    if (!m_recording) {
        m_countdownTimer.stop();
        emit canceled();
        return;
    }
    if (m_stopping) return;
    m_stopping = true;
    m_statusTimer.stop();
    m_clickPollTimer.stop();
    if (m_annotateMode) {
        m_annotateMode = false;
        setClickThrough(m_frameWin, true);
    }
    if (m_capturer) {
        m_capturer->stop();
        m_capturer.reset();
    }
    m_annotateBtn->setEnabled(false);
    m_clearDrawBtn->setEnabled(false);
    m_snapFrameBtn->setEnabled(false);
    m_pauseBtn->setEnabled(false);
    m_stopBtn->setEnabled(false);
    m_cancelBtn->setEnabled(false);
    m_statusLabel->setText(QStringLiteral("正在编码保存..."));
    if (m_worker) {
        m_worker->requestFinish(false);
    }
}

void RecordSession::stopAndDiscard() {
    m_statusTimer.stop();
    m_countdownTimer.stop();
    m_clickPollTimer.stop();
    if (m_finished) {
        emit canceled();
        return;
    }
    if (m_capturer) {
        m_capturer->stop();
        m_capturer.reset();
    }
    if (!m_recording) {
        emit canceled();
        return;
    }
    if (m_stopping) return;
    m_stopping = true;
    if (m_worker) {
        m_worker->requestFinish(true);
    } else {
        emit canceled();
    }
}

void RecordSession::enterFinishedState(const QString& path) {
    m_finished = true;
    m_recording = false;
    m_stopping = false;
    m_savedFilePath = path;

    if (m_frameWin) {
        m_frameWin->hide();
    }
    m_annotateBtn->setVisible(false);
    m_clearDrawBtn->setVisible(false);
    m_snapFrameBtn->setVisible(false);
    m_pauseBtn->setVisible(false);
    m_stopBtn->setVisible(false);
    m_cancelBtn->setVisible(false);

    const QFileInfo fi(path);
    m_modeBadge->setText(QStringLiteral("录制完成"));
    m_modeBadge->setStyleSheet(QStringLiteral(
        "background: rgba(48, 209, 88, 46); color: #6EE78F; "
        "border: none; border-radius: 6px; padding: 3px 9px; font-size: 11.5px; font-weight: 600;"));
    m_statusLabel->setStyleSheet(QStringLiteral("color: #DCE2F0; font-family: Menlo, Consolas, monospace; font-size: 12px;"));
    m_statusLabel->setText(QStringLiteral("%1 (%2)").arg(fi.fileName(), formatFileSizeShort(fi.size())));

    m_openVideoBtn->setVisible(true);
    m_revealDirBtn->setVisible(true);
    m_copyPathBtn->setVisible(true);
    m_doneBtn->setVisible(true);
    m_barWin->adjustSize();
    m_barWin->raise();
}

void RecordSession::onWorkerFinished(bool ok, const QString& path, const QString& err) {
    if (!m_recording) {
        emit canceled();
        return;
    }
    if (!ok) {
        if (err.isEmpty()) {
            emit canceled();
        } else {
            emit recordingFailed(err);
        }
        return;
    }
    enterFinishedState(path);
}
