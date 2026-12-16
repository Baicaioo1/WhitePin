#include "platform/win_window_detector.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr int kMinValidSize = 4;

bool sameRectNear(const QRect& a, const QRect& b) {
    return std::abs(a.left() - b.left()) <= 1 &&
           std::abs(a.top() - b.top()) <= 1 &&
           std::abs(a.right() - b.right()) <= 1 &&
           std::abs(a.bottom() - b.bottom()) <= 1;
}

}  // namespace

uintptr_t topmostWindowAt(const QPoint& physPt, const std::vector<DetectedRect>& windows) {
    for (const auto& dr : windows) {
        if (!dr.isSubElement && dr.physicalRect.contains(physPt)) {
            return dr.hwnd;
        }
    }
    return 0;
}

std::vector<QRect> hitTestRectStack(
    const QPoint& physPt,
    const std::vector<DetectedRect>& windows,
    const UiaElementCache& uiaCache) {
    const DetectedRect* topWin = nullptr;
    for (const auto& dr : windows) {
        if (!dr.isSubElement && dr.physicalRect.contains(physPt)) {
            topWin = &dr;
            break;
        }
    }
    if (!topWin) return {};

    std::vector<QRect> candidates;
    candidates.reserve(32);

    auto collect = [&](const QRect& r) {
        if (r.width() < kMinValidSize || r.height() < kMinValidSize) return;
        if (!r.contains(physPt)) return;
        candidates.push_back(r);
    };

    collect(topWin->physicalRect);
    for (const auto& dr : windows) {
        if (dr.isSubElement && dr.zOrder == topWin->zOrder) {
            collect(dr.physicalRect);
        }
    }
    const std::vector<QRect> uiaRects = uiaCache.elementsForWindow(topWin->hwnd);
    for (const QRect& r : uiaRects) {
        collect(r);
    }

    std::sort(candidates.begin(), candidates.end(), [](const QRect& a, const QRect& b) {
        const qint64 areaA = static_cast<qint64>(a.width()) * a.height();
        const qint64 areaB = static_cast<qint64>(b.width()) * b.height();
        if (areaA != areaB) return areaA < areaB;
        return a.width() < b.width();
    });

    std::vector<QRect> stack;
    stack.reserve(candidates.size());
    for (const QRect& r : candidates) {
        if (stack.empty() || !sameRectNear(stack.back(), r)) {
            stack.push_back(r);
        }
    }
    return stack;
}

QRect hitTestBestRect(
    const QPoint& physPt,
    const std::vector<DetectedRect>& windows,
    const UiaElementCache& uiaCache) {
    const std::vector<QRect> stack = hitTestRectStack(physPt, windows, uiaCache);
    return stack.empty() ? QRect() : stack.front();
}
