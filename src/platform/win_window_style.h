#pragma once

#include <QColor>
#include <QRect>

class QWidget;

void setClickThrough(QWidget* w, bool enabled);
void setExcludeFromCapture(QWidget* w, bool exclude);
void applyWin11RoundedCorners(QWidget* w, bool smallRadius = false, const QColor& borderColor = QColor(58, 64, 80));
void applyWin11DarkWindowChrome(
    QWidget* w,
    const QColor& captionColor = QColor(22, 24, 31),
    const QColor& borderColor = QColor(56, 62, 78));
void prepareLiquidGlassDialog(QWidget* w);
void applyLiquidGlassBackdrop(QWidget* w, bool acrylic = true);
bool setAutostartEnabled(bool enabled, bool elevated = false, QString* errorOut = nullptr);
bool isAutostartEnabled();
bool isAutostartElevatedEnabled();
bool isAutostartPathCurrent();
bool isProcessElevated();
bool relaunchElevated();
double currentProcessWorkingSetMB();
void prepareCaptureOverlayWindow(QWidget* w, const QRect& targetLogicalRect = QRect());
void revealCaptureOverlayWindow(QWidget* w, const QRect& targetLogicalRect, bool makeKey);
QPoint captureOverlayOriginOffset(const QWidget* w, const QRect& targetLogicalRect);
void prepareFloatingToolWindow(QWidget* w);
void activateAppForDialog(QWidget* w);
