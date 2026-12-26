#include "platform/win_scroll_input.h"
#include "platform/mac_coords.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <cmath>
#include <dispatch/dispatch.h>
#include <memory>
#include <mutex>

namespace {

struct CachedScFilter {
    CGDirectDisplayID displayId = 0;
    SCContentFilter* filter = nil;
    QElapsedTimer age;
};

std::mutex g_scCacheMu;
CachedScFilter g_scCache;

SCContentFilter* acquireCachedFilter(CGDirectDisplayID displayId, uint32_t* lastErrorOut) {
    {
        std::lock_guard<std::mutex> lock(g_scCacheMu);
        if (g_scCache.filter && g_scCache.displayId == displayId &&
            g_scCache.age.isValid() && g_scCache.age.elapsed() < 2500) {
            return g_scCache.filter;
        }
    }

    __block SCShareableContent* content = nil;
    __block NSError* scErr = nil;
    dispatch_semaphore_t scSema = dispatch_semaphore_create(0);
    [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                              onScreenWindowsOnly:YES
                                                completionHandler:^(SCShareableContent* c, NSError* err) {
                                                    content = c;
                                                    scErr = err;
                                                    dispatch_semaphore_signal(scSema);
                                                }];
    if (dispatch_semaphore_wait(scSema, dispatch_time(DISPATCH_TIME_NOW, 3LL * NSEC_PER_SEC)) != 0 ||
        scErr || !content) {
        if (lastErrorOut) *lastErrorOut = scErr ? static_cast<uint32_t>(scErr.code) : 2u;
        return nil;
    }

    SCDisplay* targetDisplay = nil;
    for (SCDisplay* d in content.displays) {
        if (d.displayID == displayId) {
            targetDisplay = d;
            break;
        }
    }
    if (!targetDisplay) {
        if (lastErrorOut) *lastErrorOut = 3;
        return nil;
    }

    const pid_t selfPid = static_cast<pid_t>(QCoreApplication::applicationPid());
    NSMutableArray<SCRunningApplication*>* excludedApps = [NSMutableArray array];
    for (SCRunningApplication* app in content.applications) {
        if (app.processID == selfPid) {
            [excludedApps addObject:app];
        }
    }

    SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:targetDisplay
                                                  excludingApplications:excludedApps
                                                       exceptingWindows:@[]];
    {
        std::lock_guard<std::mutex> lock(g_scCacheMu);
        g_scCache.displayId = displayId;
        g_scCache.filter = filter;
        g_scCache.age.restart();
    }
    return filter;
}

QImage cgImageToQImageCopy(CGImageRef cgImg, double dpr) {
    if (!cgImg) return {};
    const size_t w = CGImageGetWidth(cgImg);
    const size_t h = CGImageGetHeight(cgImg);
    if (w == 0 || h == 0) return {};

    QImage out(static_cast<int>(w), static_cast<int>(h), QImage::Format_ARGB32_Premultiplied);
    if (out.isNull()) return {};

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(
        out.bits(),
        w,
        h,
        8,
        static_cast<size_t>(out.bytesPerLine()),
        cs,
        kCGBitmapByteOrder32Host | kCGImageAlphaPremultipliedFirst);
    CGColorSpaceRelease(cs);
    if (!ctx) return {};

    CGContextSetBlendMode(ctx, kCGBlendModeCopy);
    CGContextDrawImage(ctx, CGRectMake(0, 0, static_cast<CGFloat>(w), static_cast<CGFloat>(h)), cgImg);
    CGContextRelease(ctx);
    out.setDevicePixelRatio(dpr > 0.0 ? dpr : 1.0);
    return out;
}

}  // namespace

QImage capturePhysicalRegion(const QRect& physRect, bool drawCursor, uint32_t* lastErrorOut) {
    if (lastErrorOut) *lastErrorOut = 0;
    if (physRect.width() <= 0 || physRect.height() <= 0) return {};

    @autoreleasepool {
        const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
        const mac_coords::DisplayCoordInfo* disp = nullptr;
        const CGRect globalCg = mac_coords::physicalRectToCg(topo, physRect, &disp);
        if (!disp) {
            if (lastErrorOut) *lastErrorOut = 1;
            return {};
        }

        SCContentFilter* filter = acquireCachedFilter(disp->displayId, lastErrorOut);
        if (!filter) {
            return {};
        }

        // Convert global Quartz coordinates into display-local sourceRect
        CGRect localSource = CGRectMake(
            globalCg.origin.x - disp->cgBounds.origin.x,
            globalCg.origin.y - disp->cgBounds.origin.y,
            globalCg.size.width,
            globalCg.size.height);
        const CGRect dispLocalBounds = CGRectMake(0, 0, disp->cgBounds.size.width, disp->cgBounds.size.height);
        localSource = CGRectIntersection(localSource, dispLocalBounds);
        if (CGRectIsEmpty(localSource) || localSource.size.width <= 0.5 || localSource.size.height <= 0.5) {
            return {};
        }

        SCStreamConfiguration* cfg = [[SCStreamConfiguration alloc] init];
        cfg.sourceRect = localSource;
        cfg.width = static_cast<size_t>(std::max(1, qRound(localSource.size.width * disp->dpr)));
        cfg.height = static_cast<size_t>(std::max(1, qRound(localSource.size.height * disp->dpr)));
        cfg.showsCursor = drawCursor ? YES : NO;
        cfg.capturesAudio = NO;
        cfg.pixelFormat = kCVPixelFormatType_32BGRA;

        struct CaptureState {
            std::mutex mtx;
            bool timedOut = false;
            CGImageRef img = nullptr;
            uint32_t errCode = 0;
        };
        auto capState = std::make_shared<CaptureState>();
        dispatch_semaphore_t capSema = dispatch_semaphore_create(0);
        [SCScreenshotManager captureImageWithFilter:filter
                                      configuration:cfg
                                  completionHandler:^(CGImageRef img, NSError* err) {
                                      std::lock_guard<std::mutex> lock(capState->mtx);
                                      if (!capState->timedOut) {
                                          if (err) {
                                              capState->errCode = static_cast<uint32_t>(err.code);
                                          } else if (img) {
                                              capState->img = CGImageRetain(img);
                                          }
                                      }
                                      dispatch_semaphore_signal(capSema);
                                  }];
        const long waitRes = dispatch_semaphore_wait(capSema, dispatch_time(DISPATCH_TIME_NOW, 3LL * NSEC_PER_SEC));
        CGImageRef captured = nullptr;
        uint32_t errCode = 0;
        {
            std::lock_guard<std::mutex> lock(capState->mtx);
            if (waitRes != 0) {
                capState->timedOut = true;
                if (capState->img) {
                    CGImageRelease(capState->img);
                    capState->img = nullptr;
                }
                errCode = 4u;
            } else {
                captured = capState->img;
                capState->img = nullptr;
                errCode = capState->errCode;
            }
        }
        if (waitRes != 0 || errCode != 0 || !captured) {
            if (captured) CGImageRelease(captured);
            if (lastErrorOut) *lastErrorOut = errCode != 0 ? errCode : 4u;
            return {};
        }

        QImage result = cgImageToQImageCopy(captured, disp->dpr);
        CGImageRelease(captured);
        if (result.size() != physRect.size() && !result.isNull()) {
            result = result.scaled(physRect.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            result.setDevicePixelRatio(disp->dpr);
        }
        return result;
    }
}

QPoint currentCursorPhysicalPos() {
    const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
    CGEventRef evt = CGEventCreate(nullptr);
    const CGPoint cgPt = evt ? CGEventGetLocation(evt) : CGPointZero;
    if (evt) CFRelease(evt);
    return mac_coords::cgPointToPhysical(topo, cgPt);
}

void sendMouseWheel(const QPoint& globalPhysPt, bool moveCursor, int notches, bool scrollUp) {
    const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
    const CGPoint cgPt = mac_coords::physicalPointToCg(topo, globalPhysPt);

    if (moveCursor) {
        CGEventRef moveEvt = CGEventCreateMouseEvent(nullptr, kCGEventMouseMoved, cgPt, kCGMouseButtonLeft);
        if (moveEvt) {
            CGEventPost(kCGHIDEventTap, moveEvt);
            CFRelease(moveEvt);
        }
    }

    const int deltaLines = std::max(1, notches) * 2 * (scrollUp ? 1 : -1);
    CGEventRef scrollEvt = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitLine, 1, deltaLines);
    if (scrollEvt) {
        CGEventSetLocation(scrollEvt, cgPt);
        CGEventPost(kCGHIDEventTap, scrollEvt);
        CFRelease(scrollEvt);
    }
}

void resetScrollCaptureCache() {
    std::lock_guard<std::mutex> lock(g_scCacheMu);
    g_scCache.displayId = 0;
    g_scCache.filter = nil;
    g_scCache.age.invalidate();
}

bool isRemoteDesktopSession() {
    return false;
}
