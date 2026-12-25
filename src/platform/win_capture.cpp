#include "platform/win_capture.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QGuiApplication>
#include <QScreen>
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace {

struct ScopedScreenDc {
    HDC dc = nullptr;
    ScopedScreenDc() : dc(::GetDC(nullptr)) {}
    ~ScopedScreenDc() {
        if (dc) {
            ::ReleaseDC(nullptr, dc);
        }
    }
    ScopedScreenDc(const ScopedScreenDc&) = delete;
    ScopedScreenDc& operator=(const ScopedScreenDc&) = delete;
};

struct ScopedMemDc {
    HDC dc = nullptr;
    explicit ScopedMemDc(HDC compat) : dc(::CreateCompatibleDC(compat)) {}
    ~ScopedMemDc() {
        if (dc) {
            ::DeleteDC(dc);
        }
    }
    ScopedMemDc(const ScopedMemDc&) = delete;
    ScopedMemDc& operator=(const ScopedMemDc&) = delete;
};

struct ScopedBitmap {
    HBITMAP bmp = nullptr;
    ~ScopedBitmap() {
        if (bmp) {
            ::DeleteObject(bmp);
        }
    }
    ScopedBitmap() = default;
    ScopedBitmap(const ScopedBitmap&) = delete;
    ScopedBitmap& operator=(const ScopedBitmap&) = delete;
};

struct RawMonitorInfo {
    QRect physicalRect;
    QString deviceName;
};

BOOL CALLBACK monitorEnumProc(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<RawMonitorInfo>*>(lParam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (::GetMonitorInfoW(hMon, &mi)) {
        const RECT& r = mi.rcMonitor;
        RawMonitorInfo info;
        info.physicalRect = QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
        info.deviceName = QString::fromWCharArray(mi.szDevice);
        if (!info.physicalRect.isEmpty()) {
            list->push_back(std::move(info));
        }
    }
    return TRUE;
}

const QScreen* matchQScreen(const RawMonitorInfo& raw, const QList<QScreen*>& screens) {
    for (const QScreen* scr : screens) {
        if (scr && scr->name().compare(raw.deviceName, Qt::CaseInsensitive) == 0) {
            return scr;
        }
    }
    const QScreen* best = nullptr;
    qint64 bestOverlap = -1;
    for (const QScreen* scr : screens) {
        if (!scr) continue;
        const qreal dpr = scr->devicePixelRatio();
        const QRect g = scr->geometry();
        const QRect approxPhys(
            qRound(g.x() * dpr), qRound(g.y() * dpr),
            qRound(g.width() * dpr), qRound(g.height() * dpr));
        const QRect inter = approxPhys.intersected(raw.physicalRect);
        const qint64 area = static_cast<qint64>(inter.width()) * inter.height();
        if (area > bestOverlap) {
            bestOverlap = area;
            best = scr;
        }
    }
    if (best) return best;
    return screens.isEmpty() ? nullptr : screens.front();
}

}  // namespace

DesktopSnapshot captureAllMonitors() {
    DesktopSnapshot snapshot;

    std::vector<RawMonitorInfo> rawMonitors;
    ::EnumDisplayMonitors(nullptr, nullptr, monitorEnumProc, reinterpret_cast<LPARAM>(&rawMonitors));
    snapshot.detectedMonitorCount = rawMonitors.size();

    const int vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    QRect virtRect(vx, vy, vw, vh);
    if (virtRect.isEmpty()) {
        for (const auto& m : rawMonitors) {
            virtRect = virtRect.united(m.physicalRect);
        }
    }
    snapshot.virtualPhysicalRect = virtRect;

    if (virtRect.isEmpty() || rawMonitors.empty()) {
        return snapshot;
    }

    ScopedScreenDc screenDc;
    if (!screenDc.dc) return snapshot;

    ScopedMemDc memDc(screenDc.dc);
    if (!memDc.dc) return snapshot;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = virtRect.width();
    bmi.bmiHeader.biHeight = -virtRect.height();  // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dibBits = nullptr;
    ScopedBitmap dib;
    dib.bmp = ::CreateDIBSection(screenDc.dc, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
    if (!dib.bmp || !dibBits) return snapshot;

    HGDIOBJ oldObj = ::SelectObject(memDc.dc, dib.bmp);
    BOOL ok = ::BitBlt(
        memDc.dc,
        0,
        0,
        virtRect.width(),
        virtRect.height(),
        screenDc.dc,
        virtRect.x(),
        virtRect.y(),
        SRCCOPY | CAPTUREBLT);
    if (!ok) {
        ok = ::BitBlt(
            memDc.dc,
            0,
            0,
            virtRect.width(),
            virtRect.height(),
            screenDc.dc,
            virtRect.x(),
            virtRect.y(),
            SRCCOPY);
    }
    if (!ok) {
        snapshot.lastError = static_cast<uint32_t>(::GetLastError());
    }
    ::GdiFlush();
    ::SelectObject(memDc.dc, oldObj);

    if (!ok) return snapshot;

    const auto* srcBase = static_cast<const uint32_t*>(dibBits);
    const int virtStride = virtRect.width();
    const QList<QScreen*> screens = QGuiApplication::screens();

    snapshot.monitors.reserve(rawMonitors.size());
    for (const auto& raw : rawMonitors) {
        const QRect clipped = raw.physicalRect.intersected(virtRect);
        if (clipped.isEmpty()) continue;

        MonitorSnapshot mon;
        mon.physicalRect = clipped;
        mon.deviceName = raw.deviceName;

        const QScreen* scr = matchQScreen(raw, screens);
        if (scr) {
            mon.logicalRect = scr->geometry();
            mon.dpr = scr->devicePixelRatio();
            if (mon.logicalRect.width() > 0) {
                const double exactDpr = static_cast<double>(clipped.width()) / mon.logicalRect.width();
                if (exactDpr >= 0.5 && exactDpr <= 6.0) {
                    mon.dpr = exactDpr;
                }
            }
        } else {
            mon.logicalRect = clipped;
            mon.dpr = 1.0;
        }

        QImage img(clipped.width(), clipped.height(), QImage::Format_ARGB32_Premultiplied);
        if (img.isNull()) continue;

        const int offsetX = clipped.x() - virtRect.x();
        const int offsetY = clipped.y() - virtRect.y();
        const int w = clipped.width();
        const int h = clipped.height();

        for (int row = 0; row < h; ++row) {
            const uint32_t* srcRow = srcBase + (offsetY + row) * virtStride + offsetX;
            auto* dstRow = reinterpret_cast<uint32_t*>(img.scanLine(row));
            for (int col = 0; col < w; ++col) {
                dstRow[col] = srcRow[col] | 0xFF000000u;
            }
        }
        img.setDevicePixelRatio(mon.dpr);
        mon.image = std::move(img);
        snapshot.monitors.push_back(std::move(mon));
    }

    return snapshot;
}

void prewarmScreenCapture() {}
