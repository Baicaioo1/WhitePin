#include "record/record_session.h"

#include "platform/win_scroll_input.h"
#include "platform/win_window_style.h"
#include "record/gif_encoder.h"
#include "record/mp4_encoder.h"
#include "ui/icon_factory.h"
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
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(QPen(theme::kDanger, 3.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(1, 1, -2, -2));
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

    QString outPath;
    bool isGif = false;
    int width = 0;
    int height = 0;
    int fps = 15;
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
        if (queue.size() >= 8) {
            return;  // drop frame gracefully when encoder falls behind
        }
        queue.push_back({img, tsMs});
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
    : QObject(parent),
      m_physicalRect(physicalRect),
      m_logicalRect(logicalRect),
      m_saveDir(saveDir),
      m_format(defaultFormat.toLower() == QLatin1String("gif") ? QStringLiteral("gif") : QStringLiteral("mp4")),
      m_fps(std::clamp(defaultFps, 10, 30)),
      m_recordCursor(defaultCursor) {
    m_frameWin = new RecordBorderWidget();
    m_frameWin->setGeometry(m_logicalRect.adjusted(-3, -3, 3, 3));

    m_barWin = new RecordControlBar([this]() { stopAndDiscard(); });
    auto* lay = new QHBoxLayout(m_barWin);
    lay->setContentsMargins(10, 7, 10, 7);
    lay->setSpacing(6);

    const QString comboQss = QStringLiteral(
        "QComboBox { background: rgba(255,255,255,14); color: #F5F7FC; border: 1px solid rgba(255,255,255,24); border-radius: 5px; padding: 3px 8px; font-size: 12px; outline: none; }"
        "QComboBox::drop-down { border: none; width: 16px; }"
        "QComboBoxPrivateContainer { background: transparent; border: none; }"
        "QComboBox QAbstractItemView { background: #1E2028; color: #F5F7FC; border: 1px solid #323644; border-radius: 5px; outline: none; selection-background-color: #0A84FF; }");

    m_fmtCombo = new QComboBox(m_barWin);
    m_fmtCombo->setStyleSheet(comboQss);
    m_fmtCombo->addItem(QStringLiteral("MP4"), QStringLiteral("mp4"));
    m_fmtCombo->addItem(QStringLiteral("GIF"), QStringLiteral("gif"));
    m_fmtCombo->setCurrentIndex(m_format == QLatin1String("gif") ? 1 : 0);
    theme::polishDarkCombo(m_fmtCombo);

    m_fpsCombo = new QComboBox(m_barWin);
    m_fpsCombo->setStyleSheet(comboQss);
    for (int f : {10, 15, 24, 30}) {
        m_fpsCombo->addItem(QStringLiteral("%1 FPS").arg(f), f);
    }
    const int fpsIdx = m_fpsCombo->findData(m_fps);
    m_fpsCombo->setCurrentIndex(fpsIdx >= 0 ? fpsIdx : 1);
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

    m_statusLabel = new QLabel(QStringLiteral("%1×%2").arg(m_physicalRect.width()).arg(m_physicalRect.height()), m_barWin);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #F2F5FA; font-family: Consolas; font-size: 12px;"));

    auto makeBtn = [&](const QString& text, const QColor& bg, const QColor& border, auto slot) {
        auto* b = new QPushButton(text, m_barWin);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: #FFFFFF; border: 1px solid %2; border-radius: 5px; padding: 5px 11px; font-size: 12px; font-weight: 600; }"
            "QPushButton:hover { opacity: 0.92; }")
            .arg(bg.name(QColor::HexArgb), border.name(QColor::HexArgb)));
        connect(b, &QPushButton::clicked, this, slot);
        return b;
    };

    m_startBtn = makeBtn(QStringLiteral("● 开始录制"), theme::kDanger, QColor(255, 255, 255, 40), &RecordSession::startRecording);
    m_pauseBtn = makeBtn(QStringLiteral("暂停"), QColor(255, 255, 255, 20), QColor(255, 255, 255, 28), &RecordSession::togglePause);
    m_stopBtn = makeBtn(QStringLiteral("■ 停止保存"), theme::kAccent, QColor(255, 255, 255, 40), &RecordSession::stopAndSave);
    m_cancelBtn = makeBtn(QStringLiteral("取消"), QColor(255, 255, 255, 20), QColor(255, 255, 255, 28), &RecordSession::stopAndDiscard);

    m_pauseBtn->setVisible(false);
    m_stopBtn->setVisible(false);

    lay->addWidget(m_fmtCombo);
    lay->addWidget(m_fpsCombo);
    lay->addWidget(m_cursorWrap);
    lay->addWidget(m_statusLabel);
    lay->addWidget(m_startBtn);
    lay->addWidget(m_pauseBtn);
    lay->addWidget(m_stopBtn);
    lay->addWidget(m_cancelBtn);
    m_barWin->adjustSize();

    // Position bar below or above recording frame
    const QScreen* scr = QGuiApplication::screenAt(m_logicalRect.center());
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    const QSize sz = m_barWin->sizeHint();
    int bx = std::clamp(m_logicalRect.right() - sz.width(), avail.left() + 8, std::max(avail.left() + 8, avail.right() - sz.width() - 8));
    int by = m_logicalRect.bottom() + 12;
    if (by + sz.height() > avail.bottom() - 8) {
        by = m_logicalRect.top() - sz.height() - 12;
    }
    if (by < avail.top() + 8) {
        by = avail.bottom() - sz.height() - 10;
    }
    m_barWin->move(bx, by);

    connect(&m_timer, &QTimer::timeout, this, &RecordSession::captureFrameTick);
}

RecordSession::~RecordSession() {
    m_timer.stop();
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

    m_format = m_fmtCombo->currentData().toString();
    m_fps = m_fpsCombo->currentData().toInt();
    m_recordCursor = m_cursorSwitch->isChecked();

    const QString dir = m_saveDir.isEmpty() ? QDir::homePath() : m_saveDir;
    QDir().mkpath(dir);
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString ext = (m_format == QLatin1String("gif")) ? QStringLiteral("gif") : QStringLiteral("mp4");
    const QString outPath = QDir(dir).filePath(QStringLiteral("WhitePin_Rec_%1.%2").arg(ts, ext));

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
        m_physicalRect.width(),
        m_physicalRect.height(),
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

    captureFrameTick();
    m_timer.start(std::max(16, qRound(1000.0 / m_fps)));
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
    updateStatusLabel();
}

void RecordSession::captureFrameTick() {
    if (!m_recording || m_paused || m_stopping || !m_worker) return;

    const qint64 activeMs = std::max<qint64>(0, m_elapsed.elapsed() - m_pausedAccumMs);
    const QImage frame = capturePhysicalRegion(m_physicalRect, m_recordCursor);
    if (!frame.isNull()) {
        m_worker->enqueue(frame, activeMs);
        ++m_capturedFrames;
    }
    updateStatusLabel();
}

void RecordSession::updateStatusLabel() {
    const qint64 activeMs = m_paused
        ? std::max<qint64>(0, m_pauseStartMs - m_pausedAccumMs)
        : std::max<qint64>(0, m_elapsed.elapsed() - m_pausedAccumMs);
    const int sec = static_cast<int>(activeMs / 1000);
    m_statusLabel->setText(QStringLiteral("%1 %2:%3 · %4帧")
                               .arg(m_paused ? QStringLiteral("⏸") : QStringLiteral("●"))
                               .arg(sec / 60, 2, 10, QLatin1Char('0'))
                               .arg(sec % 60, 2, 10, QLatin1Char('0'))
                               .arg(m_capturedFrames));
    m_statusLabel->setStyleSheet(QStringLiteral("color: %1; font-family: Consolas; font-size: 12px;")
                                     .arg(m_paused ? QStringLiteral("#FACC15") : QStringLiteral("#F87171")));
}

void RecordSession::stopAndSave() {
    if (!m_recording) {
        emit canceled();
        return;
    }
    if (m_stopping) return;
    m_stopping = true;
    m_timer.stop();
    m_pauseBtn->setEnabled(false);
    m_stopBtn->setEnabled(false);
    m_cancelBtn->setEnabled(false);
    m_statusLabel->setText(QStringLiteral("正在编码保存..."));
    if (m_worker) {
        m_worker->requestFinish(false);
    }
}

void RecordSession::stopAndDiscard() {
    m_timer.stop();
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
