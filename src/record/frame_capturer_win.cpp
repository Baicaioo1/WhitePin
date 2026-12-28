#include "record/frame_capturer.h"

#include "platform/win_window_detector.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>

#include <QImage>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

namespace {

struct ScopedTimerResolution {
    bool active = false;
    explicit ScopedTimerResolution(UINT ms) {
        active = (::timeBeginPeriod(ms) == TIMERR_NOERROR);
    }
    ~ScopedTimerResolution() {
        if (active) ::timeEndPeriod(1);
    }
};

struct ReusableCaptureDc {
    HDC screenDc = nullptr;
    HDC memDc = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ oldObj = nullptr;
    void* bits = nullptr;
    int width = 0;
    int height = 0;

    ~ReusableCaptureDc() { releaseAll(); }

    void releaseSurface() {
        if (memDc && oldObj) {
            ::SelectObject(memDc, oldObj);
            oldObj = nullptr;
        }
        if (dib) {
            ::DeleteObject(dib);
            dib = nullptr;
        }
        bits = nullptr;
        width = 0;
        height = 0;
    }

    void releaseAll() {
        releaseSurface();
        if (memDc) {
            ::DeleteDC(memDc);
            memDc = nullptr;
        }
        if (screenDc) {
            ::ReleaseDC(nullptr, screenDc);
            screenDc = nullptr;
        }
    }

    bool ensure(int w, int h) {
        if (w <= 0 || h <= 0) return false;
        if (!screenDc) screenDc = ::GetDC(nullptr);
        if (!screenDc) return false;
        if (!memDc) memDc = ::CreateCompatibleDC(screenDc);
        if (!memDc) return false;
        if (dib && bits && width == w && height == h) return true;

        releaseSurface();
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        dib = ::CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) return false;
        oldObj = ::SelectObject(memDc, dib);
        width = w;
        height = h;
        return true;
    }
};

}  // namespace

struct PlatformFrameCapturer::Impl {
    std::atomic<bool> stopFlag{false};
    std::atomic<bool> paused{false};
    std::thread worker;

    RecordTarget target;
    int fps = 30;
    bool captureCursor = true;
    FrameCallback onFrame;
    BoundsCallback onBoundsChanged;
    WindowClosedCallback onWindowClosed;
    ErrorCallback onError;

    void stopLoop() {
        stopFlag.store(true);
        if (worker.joinable()) {
            worker.join();
        }
    }

    void run() {
        ScopedTimerResolution timerRes(1);
        ReusableCaptureDc dc;

        const auto frameInterval = std::chrono::microseconds(1000000 / std::clamp(fps, 1, 120));
        auto nextDeadline = std::chrono::steady_clock::now();
        auto lastEmitBounds = std::chrono::steady_clock::now();
        const auto startTime = std::chrono::steady_clock::now();

        bool wasPaused = false;
        auto pauseStart = startTime;
        std::chrono::steady_clock::duration pausedTotal{};

        QRect lastPhys = target.physicalRect;
        QRect lastLog = target.logicalRect;

        while (!stopFlag.load()) {
            const auto now = std::chrono::steady_clock::now();
            const bool isPaused = paused.load();
            if (isPaused != wasPaused) {
                if (isPaused) {
                    pauseStart = now;
                } else {
                    pausedTotal += (now - pauseStart);
                    nextDeadline = now;
                }
                wasPaused = isPaused;
            }

            if (isPaused) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                continue;
            }

            QRect capPhys = lastPhys;
            if (target.mode == RecordMode::Window && target.windowId != 0) {
                QRect winPhys;
                QRect winLog;
                bool minimized = false;
                if (!queryWindowBounds(target.windowId, &winPhys, &winLog, &minimized)) {
                    if (onWindowClosed) onWindowClosed();
                    return;
                }
                if (minimized) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                    nextDeadline = std::chrono::steady_clock::now() + frameInterval;
                    continue;
                }
                capPhys = winPhys;
                if (winPhys != lastPhys || winLog != lastLog) {
                    lastPhys = winPhys;
                    lastLog = winLog;
                    if (onBoundsChanged &&
                        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastEmitBounds).count() >= 45) {
                        lastEmitBounds = now;
                        onBoundsChanged(winPhys, winLog);
                    }
                }
            }

            if (capPhys.width() >= 2 && capPhys.height() >= 2 && dc.ensure(capPhys.width(), capPhys.height())) {
                BOOL ok = ::BitBlt(
                    dc.memDc, 0, 0, capPhys.width(), capPhys.height(),
                    dc.screenDc, capPhys.x(), capPhys.y(),
                    SRCCOPY | CAPTUREBLT);
                if (!ok) {
                    ok = ::BitBlt(
                        dc.memDc, 0, 0, capPhys.width(), capPhys.height(),
                        dc.screenDc, capPhys.x(), capPhys.y(),
                        SRCCOPY);
                }
                if (ok) {
                    if (captureCursor) {
                        CURSORINFO ci{};
                        ci.cbSize = sizeof(ci);
                        if (::GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor != nullptr) {
                            const QRect margin = capPhys.adjusted(-48, -48, 48, 48);
                            if (margin.contains(ci.ptScreenPos.x, ci.ptScreenPos.y)) {
                                ICONINFO ii{};
                                if (::GetIconInfo(ci.hCursor, &ii)) {
                                    const int dx = ci.ptScreenPos.x - capPhys.x() - static_cast<int>(ii.xHotspot);
                                    const int dy = ci.ptScreenPos.y - capPhys.y() - static_cast<int>(ii.yHotspot);
                                    ::DrawIconEx(dc.memDc, dx, dy, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
                                    if (ii.hbmMask) ::DeleteObject(ii.hbmMask);
                                    if (ii.hbmColor) ::DeleteObject(ii.hbmColor);
                                }
                            }
                        }
                    }
                    ::GdiFlush();

                    QImage frame(capPhys.width(), capPhys.height(), QImage::Format_ARGB32_Premultiplied);
                    if (!frame.isNull()) {
                        const auto* srcBase = static_cast<const uint32_t*>(dc.bits);
                        const int w = capPhys.width();
                        const int h = capPhys.height();
                        for (int y = 0; y < h; ++y) {
                            const uint32_t* srcRow = srcBase + y * w;
                            auto* dstRow = reinterpret_cast<uint32_t*>(frame.scanLine(y));
                            for (int x = 0; x < w; ++x) {
                                dstRow[x] = srcRow[x] | 0xFF000000u;
                            }
                        }
                        const qint64 activeMs = std::max<qint64>(
                            0,
                            std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - startTime - pausedTotal).count());
                        if (onFrame) onFrame(frame, activeMs);
                    }
                }
            }

            nextDeadline += frameInterval;
            const auto after = std::chrono::steady_clock::now();
            if (nextDeadline > after) {
                std::this_thread::sleep_until(nextDeadline);
            } else {
                nextDeadline = after;
            }
        }
    }
};

PlatformFrameCapturer::PlatformFrameCapturer() : m_impl(std::make_unique<Impl>()) {}

PlatformFrameCapturer::~PlatformFrameCapturer() {
    stop();
}

bool PlatformFrameCapturer::start(
    const RecordTarget& target,
    int fps,
    bool captureCursor,
    FrameCallback onFrame,
    BoundsCallback onBoundsChanged,
    WindowClosedCallback onWindowClosed,
    ErrorCallback onError) {
    stop();
    if (target.physicalRect.width() < 16 || target.physicalRect.height() < 16) {
        if (onError) onError(QStringLiteral("录制区域过小（至少 16×16 像素）"));
        return false;
    }

    m_impl->stopFlag.store(false);
    m_impl->paused.store(false);
    m_impl->target = target;
    m_impl->fps = std::clamp(fps, 1, 120);
    m_impl->captureCursor = captureCursor;
    m_impl->onFrame = std::move(onFrame);
    m_impl->onBoundsChanged = std::move(onBoundsChanged);
    m_impl->onWindowClosed = std::move(onWindowClosed);
    m_impl->onError = std::move(onError);
    m_impl->worker = std::thread([this]() { m_impl->run(); });
    return true;
}

void PlatformFrameCapturer::setPaused(bool paused) {
    m_impl->paused.store(paused);
}

void PlatformFrameCapturer::stop() {
    if (m_impl) {
        m_impl->stopLoop();
    }
}
