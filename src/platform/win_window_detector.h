#pragma once

#include <QPoint>
#include <QRect>
#include <QString>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

struct DetectedRect {
    QRect physicalRect;
    uintptr_t hwnd = 0;
    int zOrder = 0;
    bool isSubElement = false;
    QString title;
};

std::vector<DetectedRect> snapshotVisibleWindows(uint32_t excludePid);
bool queryWindowBounds(
    uintptr_t hwnd,
    QRect* physRectOut,
    QRect* logicalRectOut = nullptr,
    bool* minimizedOut = nullptr);
QString queryWindowTitle(uintptr_t hwnd);

uintptr_t topmostWindowAt(const QPoint& physPt, const std::vector<DetectedRect>& windows);

class UiaElementCache {
public:
    UiaElementCache();
    ~UiaElementCache();

    UiaElementCache(const UiaElementCache&) = delete;
    UiaElementCache& operator=(const UiaElementCache&) = delete;

    void reset();
    void requestForWindow(uintptr_t hwnd, std::function<void()> onReady);
    void requestAtPoint(uintptr_t hwnd, const QPoint& globalPhysPt, std::function<void()> onReady);
    std::vector<QRect> elementsForWindow(uintptr_t hwnd) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

std::vector<QRect> hitTestRectStack(
    const QPoint& physPt,
    const std::vector<DetectedRect>& windows,
    const UiaElementCache& uiaCache);

QRect hitTestBestRect(
    const QPoint& physPt,
    const std::vector<DetectedRect>& windows,
    const UiaElementCache& uiaCache);
