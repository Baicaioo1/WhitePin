#include "platform/win_scroll_input.h"

#include <QGuiApplication>
#include <QPixmap>
#include <QScreen>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>

namespace {

struct ScopedScreenDc {
    HDC dc = nullptr;
    ScopedScreenDc() : dc(::GetDC(nullptr)) {}
    ~ScopedScreenDc() {
        if (dc) ::ReleaseDC(nullptr, dc);
    }
};

struct ScopedMemDc {
    HDC dc = nullptr;
    explicit ScopedMemDc(HDC compat) : dc(::CreateCompatibleDC(compat)) {}
    ~ScopedMemDc() {
        if (dc) ::DeleteDC(dc);
    }
};

struct ScopedBitmap {
    HBITMAP bmp = nullptr;
    ~ScopedBitmap() {
        if (bmp) ::DeleteObject(bmp);
    }
};

bool isImageAllBlackOrTransparent(const QImage& img) {
    if (img.isNull() || img.width() <= 0 || img.height() <= 0) return true;
    const int w = img.width();
    const int h = img.height();
    for (int gy = 0; gy < 8; ++gy) {
        const int y = std::clamp((h * (gy * 2 + 1)) / 16, 0, h - 1);
        for (int gx = 0; gx < 8; ++gx) {
            const int x = std::clamp((w * (gx * 2 + 1)) / 16, 0, w - 1);
            const QRgb px = img.pixel(x, y);
            if (qAlpha(px) >= 8 && (qRed(px) + qGreen(px) + qBlue(px)) > 6) {
                return false;
            }
        }
    }
    return true;
}

QImage grabRegionWithQtFallback(const QRect& physRect) {
    if (QScreen* scr = QGuiApplication::primaryScreen()) {
        const double dpr = scr->devicePixelRatio() > 0.0 ? scr->devicePixelRatio() : 1.0;
        const QRect logRect(
            qRound(physRect.x() / dpr),
            qRound(physRect.y() / dpr),
            std::max(1, qRound(physRect.width() / dpr)),
            std::max(1, qRound(physRect.height() / dpr)));
        QPixmap pm = scr->grabWindow(0, logRect.x(), logRect.y(), logRect.width(), logRect.height());
        if (!pm.isNull()) {
            QImage fb = pm.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (fb.size() != physRect.size()) {
                fb = fb.scaled(physRect.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
            return fb;
        }
    }
    return {};
}

void moveWinCursorForScroll(const QPoint& globalPhysPt) {
    ::SetCursorPos(globalPhysPt.x(), globalPhysPt.y());
    POINT cur{};
    if (!::GetCursorPos(&cur) ||
        std::abs(cur.x - globalPhysPt.x()) > 12 ||
        std::abs(cur.y - globalPhysPt.y()) > 12) {
        const int vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int vw = std::max(1, ::GetSystemMetrics(SM_CXVIRTUALSCREEN));
        const int vh = std::max(1, ::GetSystemMetrics(SM_CYVIRTUALSCREEN));
        INPUT moveIn{};
        moveIn.type = INPUT_MOUSE;
        moveIn.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        moveIn.mi.dx = static_cast<LONG>(std::lround((static_cast<double>(globalPhysPt.x() - vx) * 65535.0) / std::max(1, vw - 1)));
        moveIn.mi.dy = static_cast<LONG>(std::lround((static_cast<double>(globalPhysPt.y() - vy) * 65535.0) / std::max(1, vh - 1)));
        ::SendInput(1, &moveIn, sizeof(INPUT));
    }
}

}  // namespace

QImage capturePhysicalRegion(const QRect& physRect, bool drawCursor, uint32_t* lastErrorOut) {
    if (lastErrorOut) *lastErrorOut = 0;
    if (physRect.width() <= 0 || physRect.height() <= 0) return {};

    ScopedScreenDc screenDc;
    if (!screenDc.dc) {
        if (lastErrorOut) *lastErrorOut = ::GetLastError();
        return {};
    }

    ScopedMemDc memDc(screenDc.dc);
    if (!memDc.dc) {
        if (lastErrorOut) *lastErrorOut = ::GetLastError();
        return {};
    }

    const int w = physRect.width();
    const int h = physRect.height();

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dibBits = nullptr;
    ScopedBitmap dib;
    dib.bmp = ::CreateDIBSection(screenDc.dc, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
    if (!dib.bmp || !dibBits) {
        if (lastErrorOut) *lastErrorOut = ::GetLastError();
        return {};
    }

    HGDIOBJ oldObj = ::SelectObject(memDc.dc, dib.bmp);
    BOOL ok = ::BitBlt(
        memDc.dc,
        0,
        0,
        w,
        h,
        screenDc.dc,
        physRect.x(),
        physRect.y(),
        SRCCOPY | CAPTUREBLT);
    if (!ok) {
        ok = ::BitBlt(
            memDc.dc,
            0,
            0,
            w,
            h,
            screenDc.dc,
            physRect.x(),
            physRect.y(),
            SRCCOPY);
    }

    if (!ok) {
        if (lastErrorOut) *lastErrorOut = ::GetLastError();
        ::SelectObject(memDc.dc, oldObj);
        QImage fb = grabRegionWithQtFallback(physRect);
        if (!fb.isNull()) {
            if (lastErrorOut) *lastErrorOut = 0;
            return fb;
        }
        return {};
    }

    if (drawCursor) {
        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        if (::GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor != nullptr) {
            const QRect margin = physRect.adjusted(-48, -48, 48, 48);
            if (margin.contains(ci.ptScreenPos.x, ci.ptScreenPos.y)) {
                ICONINFO ii{};
                if (::GetIconInfo(ci.hCursor, &ii)) {
                    const int dx = ci.ptScreenPos.x - physRect.x() - static_cast<int>(ii.xHotspot);
                    const int dy = ci.ptScreenPos.y - physRect.y() - static_cast<int>(ii.yHotspot);
                    ::DrawIconEx(memDc.dc, dx, dy, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
                    if (ii.hbmMask) ::DeleteObject(ii.hbmMask);
                    if (ii.hbmColor) ::DeleteObject(ii.hbmColor);
                }
            }
        }
    }

    ::GdiFlush();
    ::SelectObject(memDc.dc, oldObj);

    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    if (img.isNull()) return {};

    const auto* srcBase = static_cast<const uint32_t*>(dibBits);
    for (int row = 0; row < h; ++row) {
        const uint32_t* srcRow = srcBase + row * w;
        auto* dstRow = reinterpret_cast<uint32_t*>(img.scanLine(row));
        for (int col = 0; col < w; ++col) {
            dstRow[col] = srcRow[col] | 0xFF000000u;
        }
    }
    if (isImageAllBlackOrTransparent(img)) {
        QImage fb = grabRegionWithQtFallback(physRect);
        if (!fb.isNull() && !isImageAllBlackOrTransparent(fb)) {
            return fb;
        }
    }
    return img;
}

QPoint currentCursorPhysicalPos() {
    POINT cur{};
    if (::GetCursorPos(&cur)) {
        return QPoint(cur.x, cur.y);
    }
    return QPoint(INT_MIN, INT_MIN);
}

void sendMouseWheel(const QPoint& globalPhysPt, bool moveCursor, int notches, bool scrollUp) {
    if (moveCursor) {
        moveWinCursorForScroll(globalPhysPt);
    }

    const int delta = WHEEL_DELTA * std::max(1, notches) * (scrollUp ? 1 : -1);
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>(delta);
    ::SendInput(1, &input, sizeof(INPUT));
}

void sendSmoothScrollPixels(const QPoint& globalPhysPt, bool moveCursor, int pixelDelta, bool scrollUp) {
    if (moveCursor) {
        moveWinCursorForScroll(globalPhysPt);
    }

    const int delta = std::clamp(qRound(pixelDelta * 1.15), 40, WHEEL_DELTA * 4) * (scrollUp ? 1 : -1);
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>(delta);
    ::SendInput(1, &input, sizeof(INPUT));
}

void resetScrollCaptureCache() {}

bool isRemoteDesktopSession() {
    return ::GetSystemMetrics(SM_REMOTESESSION) != 0;
}
