#include "platform/win_scroll_input.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <climits>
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
    return img;
}

QPoint currentCursorPhysicalPos() {
    POINT cur{};
    if (::GetCursorPos(&cur)) {
        return QPoint(cur.x, cur.y);
    }
    return QPoint(INT_MIN, INT_MIN);
}

void sendMouseWheelDown(const QPoint& globalPhysPt, bool moveCursor, int notches) {
    if (moveCursor) {
        ::SetCursorPos(globalPhysPt.x(), globalPhysPt.y());
    }

    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>(-WHEEL_DELTA * std::max(1, notches));
    ::SendInput(1, &input, sizeof(INPUT));
}
