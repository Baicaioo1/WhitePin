#include "platform/win_scroll_input.h"
#include "platform/mac_coords.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <dispatch/dispatch.h>
#include <memory>
#include <mutex>

namespace {

std::atomic<bool> g_useFullDisplayCrop{false};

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

void moveMacCursorForScroll(const CGPoint& cgPt) {
    // CGWarpMouseCursorPosition moves the real cursor WindowServer routes scroll events to.
    CGWarpMouseCursorPosition(cgPt);
    CGAssociateMouseAndMouseCursorPosition(true);
    CGEventRef moveEvt = CGEventCreateMouseEvent(nullptr, kCGEventMouseMoved, cgPt, kCGMouseButtonLeft);
    if (moveEvt) {
        CGEventPost(kCGHIDEventTap, moveEvt);
        CFRelease(moveEvt);
    }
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

        // Align display-local sourceRect to integral points so SCScreenshotManager avoids HiDPI black frames
        CGRect localSource = CGRectMake(
            globalCg.origin.x - disp->cgBounds.origin.x,
            globalCg.origin.y - disp->cgBounds.origin.y,
            globalCg.size.width,
            globalCg.size.height);
        const CGRect dispLocalBounds = CGRectMake(0, 0, disp->cgBounds.size.width, disp->cgBounds.size.height);
        localSource = CGRectIntersection(CGRectIntegral(localSource), dispLocalBounds);
        if (CGRectIsEmpty(localSource) || localSource.size.width <= 0.5 || localSource.size.height <= 0.5) {
            return {};
        }

        auto captureWithConfig = [&](CGRect srcRect, size_t outW, size_t outH, uint32_t* errOut) -> QImage {
            SCStreamConfiguration* cfg = [[SCStreamConfiguration alloc] init];
            cfg.sourceRect = srcRect;
            cfg.width = std::max<size_t>(1, outW);
            cfg.height = std::max<size_t>(1, outH);
            cfg.scalesToFit = YES;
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
                if (errOut) *errOut = errCode != 0 ? errCode : 4u;
                return {};
            }

            QImage img = cgImageToQImageCopy(captured, disp->dpr);
            CGImageRelease(captured);
            return img;
        };

        QImage result;
        uint32_t subErr = 0;
        if (!g_useFullDisplayCrop.load(std::memory_order_relaxed)) {
            result = captureWithConfig(
                localSource,
                static_cast<size_t>(std::max(1, qRound(localSource.size.width * disp->dpr))),
                static_cast<size_t>(std::max(1, qRound(localSource.size.height * disp->dpr))),
                &subErr);
        }

        // Fall back to full-display capture + CPU crop when sub-rect capture returns null or black frames.
        if (result.isNull() || isImageAllBlackOrTransparent(result)) {
            uint32_t fullErr = 0;
            const size_t fullW = static_cast<size_t>(std::max(1, qRound(disp->cgBounds.size.width * disp->dpr)));
            const size_t fullH = static_cast<size_t>(std::max(1, qRound(disp->cgBounds.size.height * disp->dpr)));
            QImage fullImg = captureWithConfig(dispLocalBounds, fullW, fullH, &fullErr);
            if (!fullImg.isNull()) {
                const QRect cropRect = QRect(
                    qRound((globalCg.origin.x - disp->cgBounds.origin.x) * disp->dpr),
                    qRound((globalCg.origin.y - disp->cgBounds.origin.y) * disp->dpr),
                    std::max(1, qRound(globalCg.size.width * disp->dpr)),
                    std::max(1, qRound(globalCg.size.height * disp->dpr))).intersected(fullImg.rect());
                if (cropRect.isValid() && !cropRect.isEmpty()) {
                    QImage cropped = fullImg.copy(cropRect);
                    cropped.setDevicePixelRatio(disp->dpr);
                    if (!isImageAllBlackOrTransparent(cropped)) {
                        g_useFullDisplayCrop.store(true, std::memory_order_relaxed);
                        result = std::move(cropped);
                    } else if (result.isNull()) {
                        result = std::move(cropped);
                    }
                }
            } else if (result.isNull() && lastErrorOut) {
                *lastErrorOut = fullErr != 0 ? fullErr : subErr;
            }
        }

        if (result.isNull()) {
            if (lastErrorOut && *lastErrorOut == 0) *lastErrorOut = subErr != 0 ? subErr : 4u;
            return {};
        }
        if (result.size() != physRect.size()) {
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
        moveMacCursorForScroll(cgPt);
    }

    const int deltaLines = std::max(1, notches) * (scrollUp ? 1 : -1);
    CGEventRef scrollEvt = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitLine, 1, deltaLines);
    if (scrollEvt) {
        CGEventSetLocation(scrollEvt, cgPt);
        CGEventPost(kCGHIDEventTap, scrollEvt);
        CFRelease(scrollEvt);
    }
}

void sendSmoothScrollPixels(const QPoint& globalPhysPt, bool moveCursor, int pixelDelta, bool scrollUp) {
    const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
    const CGPoint cgPt = mac_coords::physicalPointToCg(topo, globalPhysPt);

    if (moveCursor) {
        moveMacCursorForScroll(cgPt);
    }

    const int total = std::max(24, pixelDelta) * (scrollUp ? 1 : -1);
    const int first = total / 2;
    const int second = total - first;
    for (int step : {first, second}) {
        if (step == 0) continue;
        CGEventRef scrollEvt = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel, 1, step);
        if (scrollEvt) {
            CGEventSetLocation(scrollEvt, cgPt);
            CGEventPost(kCGHIDEventTap, scrollEvt);
            CFRelease(scrollEvt);
        }
    }
}

void resetScrollCaptureCache() {
    g_useFullDisplayCrop.store(false, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(g_scCacheMu);
    g_scCache.displayId = 0;
    g_scCache.filter = nil;
    g_scCache.age.invalidate();
}

bool isRemoteDesktopSession() {
    return false;
}
