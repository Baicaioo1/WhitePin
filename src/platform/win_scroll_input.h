#pragma once

#include <QImage>
#include <QPoint>
#include <QRect>
#include <cstdint>

QImage capturePhysicalRegion(const QRect& physRect, bool drawCursor = false, uint32_t* lastErrorOut = nullptr);
QPoint currentCursorPhysicalPos();
void sendMouseWheelDown(const QPoint& globalPhysPt, bool moveCursor = false, int notches = 3);
