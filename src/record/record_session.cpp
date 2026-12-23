#include "record/record_session.h"

#include "platform/win_window_style.h"
#include "record/frame_capturer.h"
#include "record/gif_encoder.h"
#include "record/mp4_encoder.h"
#include "ui/mac_controls.h"
#include "ui/theme.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QWidget>
#include <algorithm>
#include <atomic>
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

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(255, 69, 58, 224), 3.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5), 4.0, 4.0);
    }
};

class RecordControlBar : public QWidget {
public:
    explicit RecordControlBar(std::function<void()> onEsc) : QWidget(nullptr), m_onEsc(std::move(onEsc)) {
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
        if (queue.size() >= 12) {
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

        const qint64 defaultDurMs = std::max<qint64>(16, 1000 / std::max(1, fps));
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
                if (havePrev) {
                    const qint64 durMs = std::max<qint64>(16, next.tsMs - prev.tsMs);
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
      m_fps(std::clamp(defaultFps, 10, 60)),
      m_recordCursor(defaultCursor) {
    m_frameWin = new RecordBorderWidget();
    const QRect borderGeom = (m_target.mode == RecordMode::FullScreen)
        ? m_target.logicalRect
        : m_target.logicalRect.adjusted(-3, -3, 3, 3);
    m_frameWin->setGeometry(borderGeom);

    m_barWin = new RecordControlBar([this]() { stopAndDiscard(); });
    auto* lay = new QHBoxLayout(m_barWin);
    lay->setContentsMargins(12, 8, 12, 8);
    lay->setSpacing(7);

    m_modeBadge = new QLabel(recordModeDisplayName(m_target.mode), m_barWin);
    m_modeBadge->setStyleSheet(QStringLiteral(
        "background: rgba(10, 132, 255, 68); color: #BCE6FF; "
        "border: 1px solid rgba(99, 210, 255, 110); border-radius: 7px; "
        "padding: 2px 8px; font-size: 11px; font-weight: 600;"));

    const QString comboQss = QStringLiteral(
        "QComboBox { background: rgba(255,255,255,16); color: #F5F8FF; border: 1px solid rgba(255,255,255,28); border-radius: 7px; padding: 3px 8px; font-size: 12px; outline: none; }"
        "QComboBox:hover { background: rgba(255,255,255,26); }"
        "QComboBox::drop-down { border: none; width: 16px; }"
        "QComboBoxPrivateContainer { background: #161B28; border: 1px solid rgba(255,255,255,34); }"
        "QComboBox QAbstractItemView { background: #161B28; color: #F5F8FF; border: none; outline: none; selection-background-color: #0A84FF; }");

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
    for (int f : {15, 24, 30, 60}) {
        m_fpsCombo->addItem(QStringLiteral("%1 FPS").arg(f), f);
    }
    int fpsIdx = m_fpsCombo->findData(m_fps);
    if (fpsIdx < 0) fpsIdx = (m_fps >= 45) ? 3 : ((m_fps >= 27) ? 2 : ((m_fps >= 20) ? 1 : 0));
    m_fpsCombo->setCurrentIndex(fpsIdx);
    theme::polishDarkCombo(m_fpsCombo);

    m_cursorWrap = new QWidget(m_barWin);
    auto* curLay = new QHBoxLayout(m_cursorWrap);
    curLay->setContentsMargins(2, 0, 2, 0);
    curLay->setSpacing(6);
    auto* curLbl = new QLabel(QStringLiteral("光标"), m_cursorWrap);
    curLbl->setStyleSheet(QStringLiteral("color: #E2E8F4; font-size: 12px;"));
    m_cursorSwitch = new MacSwitch(m_cursorWrap);
    m_cursorSwitch->setChecked(m_recordCursor);
    curLay->addWidget(curLbl);
    curLay->addWidget(m_cursorSwitch);

    m_statusLabel = new QLabel(
        QStringLiteral("%1×%2").arg(m_target.physicalRect.width()).arg(m_target.physicalRect.height()),
        m_barWin);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #F2F5FA; font-family: Consolas; font-size: 12px;"));

    auto makeBtn = [&](const QString& text, const QColor& bg, const QColor& border, auto slot) {
        auto* b = new QPushButton(text, m_barWin);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: #FFFFFF; border: 1px solid %2; border-radius: 8px; padding: 5px 12px; font-size: 12px; font-weight: 600; }"
            "QPushButton:hover { opacity: 0.92; }")
            .arg(bg.name(QColor::HexArgb), border.name(QColor::HexArgb)));
        connect(b, &QPushButton::clicked, this, slot);
        return b;
    };

    m_startBtn = makeBtn(QStringLiteral("● 开始录制"), theme::kDanger, QColor(255, 255, 255, 52), &RecordSession::startRecording);
    m_pauseBtn = makeBtn(QStringLiteral("暂停"), QColor(255, 255, 255, 24), QColor(255, 255, 255, 36), &RecordSession::togglePause);
    m_stopBtn = makeBtn(QStringLiteral("■ 停止保存"), theme::kAccent, QColor(186, 228, 255, 96), &RecordSession::stopAndSave);
    m_cancelBtn = makeBtn(QStringLiteral("取消"), QColor(255, 255, 255, 22), QColor(255, 255, 255, 32), &RecordSession::stopAndDiscard);

    m_pauseBtn->setVisible(false);
    m_stopBtn->setVisible(false);

    lay->addWidget(m_modeBadge);
    lay->addWidget(m_fmtCombo);
    lay->addWidget(m_fpsCombo);
    lay->addWidget(m_cursorWrap);
    lay->addWidget(m_statusLabel);
    lay->addWidget(m_startBtn);
    lay->addWidget(m_pauseBtn);
    lay->addWidget(m_stopBtn);
    lay->addWidget(m_cancelBtn);
    m_barWin->adjustSize();

    const QScreen* scr = QGuiApplication::screenAt(m_target.logicalRect.center());
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    const QSize sz = m_barWin->sizeHint();
    int bx = std::clamp(m_target.logicalRect.right() - sz.width(),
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
}

RecordSession::~RecordSession() {
    m_statusTimer.stop();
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
    setExcludeFromCapture(m_frameWin, true);

    m_barWin->show();
    prepareFloatingToolWindow(m_barWin);
    setExcludeFromCapture(m_barWin, true);
    m_barWin->raise();
}

void RecordSession::startRecording() {
    if (m_recording || m_stopping) return;

    m_format = normalizeRecFormat(m_fmtCombo->currentData().toString());
    m_fps = std::clamp(m_fpsCombo->currentData().toInt(), 10, 60);
    m_recordCursor = m_cursorSwitch->isChecked();

    const QString dir = m_saveDir.isEmpty() ? QDir::homePath() : m_saveDir;
    QDir().mkpath(dir);
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString outPath = QDir(dir).filePath(QStringLiteral("WhitePin_Rec_%1.%2").arg(ts, m_format));

    m_fmtCombo->setVisible(false);
    m_fpsCombo->setVisible(false);
    m_cursorWrap->setVisible(false);
    m_startBtn->setVisible(false);
    m_pauseBtn->setVisible(true);
    m_stopBtn->setVisible(true);
    m_barWin->adjustSize();

    m_recording = true;
    m_paused = false;
    m_pausedAccumMs = 0;
    m_capturedFrames = 0;
    m_elapsed.start();

    QPointer<RecordSession> guard(this);
    m_worker = std::make_unique<EncoderWorker>();
    m_worker->start(
        outPath,
        m_format == QLatin1String("gif"),
        m_target.physicalRect.width(),
        m_target.physicalRect.height(),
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
        [workerPtr = m_worker.get()](const QImage& frame, qint64 activeMs) {
            if (workerPtr) workerPtr->enqueue(frame, activeMs);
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

void RecordSession::onWindowBoundsUpdated(const QRect& physRect, const QRect& logRect) {
    m_target.physicalRect = physRect;
    m_target.logicalRect = logRect;
    if (m_frameWin) {
        m_frameWin->setGeometry(logRect.adjusted(-3, -3, 3, 3));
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
    m_statusLabel->setStyleSheet(QStringLiteral("color: %1; font-family: Consolas; font-size: 12px;")
                                     .arg(m_paused ? QStringLiteral("#FACC15") : QStringLiteral("#FF6961")));
}

void RecordSession::stopAndSave() {
    if (!m_recording) {
        emit canceled();
        return;
    }
    if (m_stopping) return;
    m_stopping = true;
    m_statusTimer.stop();
    if (m_capturer) {
        m_capturer->stop();
        m_capturer.reset();
    }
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
    emit recordingFinished(path);
}
