#pragma once

#include <QPoint>
#include <QRect>
#include <QString>
#include <algorithm>
#include <cmath>
#include <vector>

#ifdef __OBJC__
#import <Cocoa/Cocoa.h>
#endif
#include <CoreGraphics/CoreGraphics.h>

namespace mac_coords {

struct DisplayCoordInfo {
    CGDirectDisplayID displayId = kCGNullDirectDisplay;
    CGRect cgBounds = CGRectZero;
    QRect logicalRect;
    QRect physicalRect;
    double dpr = 1.0;
    QString deviceName;
};

struct DisplayTopology {
    std::vector<DisplayCoordInfo> displays;
    double maxDpr = 1.0;
};

#ifdef __OBJC__
inline double queryDisplayScale(CGDirectDisplayID did) {
    double scale = 1.0;
    CGDisplayModeRef mode = CGDisplayCopyDisplayMode(did);
    if (mode) {
        const size_t lw = CGDisplayModeGetWidth(mode);
        const size_t pw = CGDisplayModeGetPixelWidth(mode);
        if (lw > 0 && pw >= lw) {
            scale = static_cast<double>(pw) / static_cast<double>(lw);
        }
        CGDisplayModeRelease(mode);
    }
    if (scale <= 1.0) {
        const CGRect b = CGDisplayBounds(did);
        if (b.size.width > 0.0) {
            const double pw = static_cast<double>(CGDisplayPixelsWide(did));
            if (pw > b.size.width) {
                scale = pw / b.size.width;
            }
        }
    }
    return scale > 0.0 ? scale : 1.0;
}

inline DisplayTopology queryTopology() {
    DisplayTopology topo;
    CGDirectDisplayID ids[32]{};
    uint32_t count = 0;
    if (CGGetActiveDisplayList(32, ids, &count) != kCGErrorSuccess || count == 0) {
        return topo;
    }

    topo.displays.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        const CGDirectDisplayID did = ids[i];
        const CGRect cg = CGDisplayBounds(did);
        double dpr = queryDisplayScale(did);

        DisplayCoordInfo info;
        info.displayId = did;
        info.cgBounds = cg;
        info.dpr = dpr;
        info.logicalRect = QRect(
            qRound(cg.origin.x),
            qRound(cg.origin.y),
            std::max(1, qRound(cg.size.width)),
            std::max(1, qRound(cg.size.height)));
        info.deviceName = QStringLiteral("Display %1").arg(i + 1);

        if ([NSThread isMainThread]) {
            @autoreleasepool {
                for (NSScreen* scr in [NSScreen screens]) {
                    NSNumber* num = scr.deviceDescription[@"NSScreenNumber"];
                    if (num && static_cast<CGDirectDisplayID>(num.unsignedIntValue) == did) {
                        if (scr.backingScaleFactor > 0.0) {
                            info.dpr = static_cast<double>(scr.backingScaleFactor);
                        }
                        if (scr.localizedName && scr.localizedName.length > 0) {
                            info.deviceName = QString::fromNSString(scr.localizedName);
                        }
                        break;
                    }
                }
            }
        }
        topo.maxDpr = std::max(topo.maxDpr, info.dpr);
        topo.displays.push_back(std::move(info));
    }

    for (auto& d : topo.displays) {
        d.physicalRect = QRect(
            qRound(d.cgBounds.origin.x * topo.maxDpr),
            qRound(d.cgBounds.origin.y * topo.maxDpr),
            std::max(1, qRound(d.cgBounds.size.width * d.dpr)),
            std::max(1, qRound(d.cgBounds.size.height * d.dpr)));
    }
    return topo;
}
#endif  // __OBJC__

inline double rectDistSq(const QRectF& r, double x, double y) {
    const double dx = x < r.left() ? (r.left() - x) : (x > r.right() ? (x - r.right()) : 0.0);
    const double dy = y < r.top() ? (r.top() - y) : (y > r.bottom() ? (y - r.bottom()) : 0.0);
    return dx * dx + dy * dy;
}

inline const DisplayCoordInfo* findDisplayForCgPoint(const DisplayTopology& topo, CGPoint pt) {
    if (topo.displays.empty()) return nullptr;
    for (const auto& d : topo.displays) {
        if (CGRectContainsPoint(d.cgBounds, pt)) {
            return &d;
        }
    }
    const DisplayCoordInfo* best = &topo.displays.front();
    double bestD = rectDistSq(QRectF(best->cgBounds.origin.x, best->cgBounds.origin.y, best->cgBounds.size.width, best->cgBounds.size.height), pt.x, pt.y);
    for (size_t i = 1; i < topo.displays.size(); ++i) {
        const auto& d = topo.displays[i];
        const double dist = rectDistSq(QRectF(d.cgBounds.origin.x, d.cgBounds.origin.y, d.cgBounds.size.width, d.cgBounds.size.height), pt.x, pt.y);
        if (dist < bestD) {
            bestD = dist;
            best = &d;
        }
    }
    return best;
}

inline const DisplayCoordInfo* findDisplayForPhysPoint(const DisplayTopology& topo, const QPoint& pt) {
    if (topo.displays.empty()) return nullptr;
    for (const auto& d : topo.displays) {
        if (d.physicalRect.contains(pt)) {
            return &d;
        }
    }
    const DisplayCoordInfo* best = &topo.displays.front();
    double bestD = rectDistSq(QRectF(best->physicalRect), pt.x(), pt.y());
    for (size_t i = 1; i < topo.displays.size(); ++i) {
        const auto& d = topo.displays[i];
        const double dist = rectDistSq(QRectF(d.physicalRect), pt.x(), pt.y());
        if (dist < bestD) {
            bestD = dist;
            best = &d;
        }
    }
    return best;
}

inline QPoint cgPointToPhysical(const DisplayTopology& topo, CGPoint pt) {
    const DisplayCoordInfo* d = findDisplayForCgPoint(topo, pt);
    if (!d) return QPoint(qRound(pt.x), qRound(pt.y));
    return QPoint(
        d->physicalRect.left() + qRound((pt.x - d->cgBounds.origin.x) * d->dpr),
        d->physicalRect.top() + qRound((pt.y - d->cgBounds.origin.y) * d->dpr));
}

inline CGPoint physicalPointToCg(const DisplayTopology& topo, const QPoint& physPt) {
    const DisplayCoordInfo* d = findDisplayForPhysPoint(topo, physPt);
    if (!d) return CGPointMake(physPt.x(), physPt.y());
    const double inv = d->dpr > 0.0 ? (1.0 / d->dpr) : 1.0;
    return CGPointMake(
        d->cgBounds.origin.x + (physPt.x() - d->physicalRect.left()) * inv,
        d->cgBounds.origin.y + (physPt.y() - d->physicalRect.top()) * inv);
}

inline QRect cgRectToPhysical(const DisplayTopology& topo, CGRect rc) {
    if (rc.size.width <= 0.0 || rc.size.height <= 0.0) return {};
    const CGPoint center = CGPointMake(CGRectGetMidX(rc), CGRectGetMidY(rc));
    const DisplayCoordInfo* d = findDisplayForCgPoint(topo, center);
    if (!d) {
        return QRect(qRound(rc.origin.x), qRound(rc.origin.y),
                     qRound(rc.size.width), qRound(rc.size.height));
    }
    return QRect(
        d->physicalRect.left() + qRound((rc.origin.x - d->cgBounds.origin.x) * d->dpr),
        d->physicalRect.top() + qRound((rc.origin.y - d->cgBounds.origin.y) * d->dpr),
        std::max(1, qRound(rc.size.width * d->dpr)),
        std::max(1, qRound(rc.size.height * d->dpr)));
}

inline CGRect physicalRectToCg(const DisplayTopology& topo, const QRect& physRect, const DisplayCoordInfo** outDisp = nullptr) {
    const DisplayCoordInfo* d = findDisplayForPhysPoint(topo, physRect.center());
    if (outDisp) *outDisp = d;
    if (!d) {
        return CGRectMake(physRect.x(), physRect.y(), physRect.width(), physRect.height());
    }
    const double inv = d->dpr > 0.0 ? (1.0 / d->dpr) : 1.0;
    return CGRectMake(
        d->cgBounds.origin.x + (physRect.x() - d->physicalRect.left()) * inv,
        d->cgBounds.origin.y + (physRect.y() - d->physicalRect.top()) * inv,
        physRect.width() * inv,
        physRect.height() * inv);
}

}  // namespace mac_coords
