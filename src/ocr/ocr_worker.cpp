#include "ocr/ocr_worker.h"

#include "platform/win_ocr.h"

#include <QColor>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace {

QImage applyLightUnsharpArgb32(const QImage& src) {
    if (src.width() < 3 || src.height() < 3) return src;
    QImage out = src.copy();
    const int w = src.width();
    const int h = src.height();
    for (int y = 1; y < h - 1; ++y) {
        const QRgb* prev = reinterpret_cast<const QRgb*>(src.constScanLine(y - 1));
        const QRgb* curr = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        const QRgb* next = reinterpret_cast<const QRgb*>(src.constScanLine(y + 1));
        QRgb* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 1; x < w - 1; ++x) {
            const int sr = qRed(prev[x]) + qRed(curr[x - 1]) + qRed(curr[x]) + qRed(curr[x + 1]) + qRed(next[x]);
            const int sg = qGreen(prev[x]) + qGreen(curr[x - 1]) + qGreen(curr[x]) + qGreen(curr[x + 1]) + qGreen(next[x]);
            const int sb = qBlue(prev[x]) + qBlue(curr[x - 1]) + qBlue(curr[x]) + qBlue(curr[x + 1]) + qBlue(next[x]);
            const int cR = qRed(curr[x]);
            const int cG = qGreen(curr[x]);
            const int cB = qBlue(curr[x]);
            const int nR = std::clamp(cR + qRound((cR - sr / 5.0) * 0.40), 0, 255);
            const int nG = std::clamp(cG + qRound((cG - sg / 5.0) * 0.40), 0, 255);
            const int nB = std::clamp(cB + qRound((cB - sb / 5.0) * 0.40), 0, 255);
            dst[x] = qRgba(nR, nG, nB, qAlpha(curr[x]));
        }
    }
    return out;
}

QColor samplePerimeterMedian(const QImage& img) {
    const int w = img.width();
    const int h = img.height();
    if (w <= 0 || h <= 0) return Qt::white;
    std::vector<int> rs, gs, bs;
    rs.reserve(64);
    gs.reserve(64);
    bs.reserve(64);
    auto pushPx = [&](int x, int y) {
        const QRgb px = img.pixel(std::clamp(x, 0, w - 1), std::clamp(y, 0, h - 1));
        rs.push_back(qRed(px));
        gs.push_back(qGreen(px));
        bs.push_back(qBlue(px));
    };
    const int stepX = std::max(1, w / 24);
    const int stepY = std::max(1, h / 16);
    for (int x = 0; x < w; x += stepX) {
        pushPx(x, 0);
        pushPx(x, h - 1);
    }
    for (int y = 0; y < h; y += stepY) {
        pushPx(0, y);
        pushPx(w - 1, y);
    }
    const size_t mid = rs.size() / 2;
    std::nth_element(rs.begin(), rs.begin() + mid, rs.end());
    std::nth_element(gs.begin(), gs.begin() + mid, gs.end());
    std::nth_element(bs.begin(), bs.begin() + mid, bs.end());
    return QColor(rs[mid], gs[mid], bs[mid]);
}

win_ocr::OcrResult runPass(QImage img, bool invertRgb, const std::wstring& langW) {
    if (invertRgb) {
        const int w = img.width();
        const int h = img.height();
        for (int y = 0; y < h; ++y) {
            QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < w; ++x) {
                const QRgb px = row[x];
                row[x] = qRgba(255 - qRed(px), 255 - qGreen(px), 255 - qBlue(px), 255);
            }
        }
    }

    const QImage rgba = img.convertToFormat(QImage::Format_RGBA8888);
    const int w = rgba.width();
    const int h = rgba.height();
    const int bpl = rgba.bytesPerLine();
    const uint8_t* ptr = rgba.constBits();

    std::vector<uint8_t> packed;
    if (bpl != w * 4) {
        packed.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
        for (int y = 0; y < h; ++y) {
            std::memcpy(packed.data() + static_cast<size_t>(y) * w * 4u, rgba.constScanLine(y), static_cast<size_t>(w) * 4u);
        }
        ptr = packed.data();
    }
    return win_ocr::recognizeRgba(ptr, w, h, langW);
}

OcrQtResult runOcrSync(const QImage& sourceImg, const QString& langTag) {
    OcrQtResult out;
    if (sourceImg.isNull()) {
        out.error = QStringLiteral("当前没有可识别的图片。");
        return out;
    }

    QImage work = sourceImg.convertToFormat(QImage::Format_ARGB32);
    work.setDevicePixelRatio(1.0);
    const int origW = work.width();
    const int origH = work.height();
    if (origW <= 0 || origH <= 0) {
        out.error = QStringLiteral("当前没有可识别的图片。");
        return out;
    }

    const int minDim = std::min(origW, origH);
    const int maxDim = std::max(origW, origH);
    double upScale = 1.0;
    if (maxDim > 3600) {
        upScale = 3600.0 / maxDim;
    } else if (minDim < 90 || maxDim < 240) {
        upScale = std::min(3.0, 2400.0 / std::max(1, maxDim));
    } else if (minDim < 260 || maxDim < 720) {
        upScale = std::min(2.0, 2800.0 / std::max(1, maxDim));
    } else if (maxDim < 1400) {
        upScale = std::min(1.5, 2800.0 / std::max(1, maxDim));
    }

    if (std::abs(upScale - 1.0) > 1e-3) {
        const int targetW = std::max(1, qRound(origW * upScale));
        const int targetH = std::max(1, qRound(origH * upScale));
        work = work.scaled(targetW, targetH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        upScale = static_cast<double>(work.width()) / std::max(1, origW);
    }
    if (upScale >= 1.45) {
        work = applyLightUnsharpArgb32(work);
    }

    const QColor bgCol = samplePerimeterMedian(work);
    const int bgLum = qRound(0.299 * bgCol.red() + 0.587 * bgCol.green() + 0.114 * bgCol.blue());
    const int padPx = std::clamp(qRound(std::min(work.width(), work.height()) * 0.14), 28, 64);

    QImage canvas(work.width() + padPx * 2, work.height() + padPx * 2, QImage::Format_ARGB32);
    canvas.fill(bgCol);
    {
        QPainter cp(&canvas);
        cp.setCompositionMode(QPainter::CompositionMode_Source);
        cp.drawImage(padPx, padPx, work);
    }

    const std::wstring langW = langTag.toStdWString();
#ifdef Q_OS_MACOS
    // macOS Vision handles mixed dark/light UI natively; avoid inverting colorful cards first.
    const bool primaryInvert = false;
#else
    const bool primaryInvert = (bgLum < 115);
#endif
    win_ocr::OcrResult raw = runPass(canvas, primaryInvert, langW);

    if (raw.error.empty() && (raw.lines.empty() || raw.fullText.size() <= 1)) {
        win_ocr::OcrResult alt = runPass(canvas, !primaryInvert, langW);
        if (!alt.lines.empty() && alt.fullText.size() > raw.fullText.size()) {
            raw = std::move(alt);
        }
    }

    out.fullText = QString::fromStdWString(raw.fullText);
    out.language = QString::fromStdWString(raw.language);
    out.error = QString::fromStdWString(raw.error);

    auto mapRectBack = [&](const win_ocr::OcrRect& r) -> QRectF {
        const qreal x = std::clamp((static_cast<qreal>(r.x) - padPx) / upScale, 0.0, static_cast<qreal>(origW));
        const qreal y = std::clamp((static_cast<qreal>(r.y) - padPx) / upScale, 0.0, static_cast<qreal>(origH));
        const qreal w = std::clamp(static_cast<qreal>(r.width) / upScale, 0.0, static_cast<qreal>(origW) - x);
        const qreal h = std::clamp(static_cast<qreal>(r.height) / upScale, 0.0, static_cast<qreal>(origH) - y);
        return QRectF(x, y, w, h);
    };

    out.lines.reserve(static_cast<int>(raw.lines.size()));
    for (const auto& ln : raw.lines) {
        OcrQtLine ql;
        ql.text = QString::fromStdWString(ln.text);
        ql.rect = mapRectBack(ln.rect);
        ql.words.reserve(static_cast<int>(ln.words.size()));
        for (const auto& wd : ln.words) {
            OcrQtWord qw;
            qw.text = QString::fromStdWString(wd.text);
            qw.rect = mapRectBack(wd.rect);
            ql.words.push_back(std::move(qw));
        }
        out.lines.push_back(std::move(ql));
    }
    return out;
}

}  // namespace

#include <atomic>

struct OcrService::Impl {
    struct Job {
        quint64 reqId = 0;
        QImage image;
        QString langTag;
    };

    OcrService* owner = nullptr;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Job> queue;
    std::atomic<bool> stop{false};
    std::thread worker;

    explicit Impl(OcrService* o) : owner(o) {
        worker = std::thread([this]() { loop(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop.store(true);
            queue.clear();
        }
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
    }

    void loop() {
        while (true) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() { return stop.load() || !queue.empty(); });
                if (stop.load()) break;
                job = std::move(queue.front());
                queue.pop_front();
            }
            const OcrQtResult res = runOcrSync(job.image, job.langTag);
            if (!stop.load()) {
                emit owner->ocrFinished(job.reqId, res);
            }
        }
    }
};

OcrService::OcrService(QObject* parent) : QObject(parent) {
    qRegisterMetaType<OcrQtResult>("OcrQtResult");
    m_impl = std::make_unique<Impl>(this);
}

OcrService::~OcrService() = default;

quint64 OcrService::recognizeAsync(const QImage& image, const QString& langTag) {
    const quint64 id = m_nextId.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        m_impl->queue.push_back({id, image, langTag});
    }
    m_impl->cv.notify_one();
    return id;
}

QVector<QPair<QString, QString>> OcrService::availableLanguages() {
    QVector<QPair<QString, QString>> out;
    const auto raw = win_ocr::listAvailableLanguages();
    out.reserve(static_cast<int>(raw.size()));
    for (const auto& info : raw) {
        out.push_back({QString::fromStdWString(info.tag), QString::fromStdWString(info.displayName)});
    }
    return out;
}
