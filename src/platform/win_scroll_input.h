#pragma once

#include <QImage>
#include <QPoint>
#include <QRect>
#include <cstdint>

QImage capturePhysicalRegion(const QRect& physRect, bool drawCursor = false, uint32_t* lastErrorOut = nullptr);
QPoint currentCursorPhysicalPos();
void sendMouseWheel(const QPoint& globalPhysPt, bool moveCursor = false, int notches = 3, bool scrollUp = false);
void sendSmoothScrollPixels(const QPoint& globalPhysPt, bool moveCursor, int pixelDelta, bool scrollUp = false);
inline void sendMouseWheelDown(const QPoint& globalPhysPt, bool moveCursor = false, int notches = 3) {
    sendMouseWheel(globalPhysPt, moveCursor, notches, false);
}
void resetScrollCaptureCache();
bool isRemoteDesktopSession();
