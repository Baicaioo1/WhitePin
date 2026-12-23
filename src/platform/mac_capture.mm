#include "platform/win_capture.h"
#include "platform/mac_coords.h"

#include <QCoreApplication>
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <cstring>
#include <dispatch/dispatch.h>

namespace {

QImage cgImageToQImage(CGImageRef cgImg, double dpr) {
    if (!cgImg) return {};
    const size_t w = CGImageGetWidth(cgImg);
    const size_t h = CGImageGetHeight(cgImg);
    if (w == 0 || h == 0) return {};

    QImage out(static_cast<int>(w), static_cast<int>(h), QImage::Format_ARGB32_Premultiplied);
    if (out.isNull()) return {};

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    const CGBitmapInfo bitmapInfo = kCGBitmapByteOrder32Host | kCGImageAlphaPremultipliedFirst;
    CGContextRef ctx = CGBitmapContextCreate(
        out.bits(),
        w,
        h,
        8,
        static_cast<size_t>(out.bytesPerLine()),
        cs,
        bitmapInfo);
    CGColorSpaceRelease(cs);
    if (!ctx) return {};

    CGContextSetBlendMode(ctx, kCGBlendModeCopy);
    CGContextDrawImage(ctx, CGRectMake(0, 0, static_cast<CGFloat>(w), static_cast<CGFloat>(h)), cgImg);
    CGContextRelease(ctx);

    out.setDevicePixelRatio(dpr > 0.0 ? dpr : 1.0);
    return out;
}

CGImageRef captureDisplayWithScreenCaptureKit(
    SCDisplay* scDisp,
    NSArray<SCRunningApplication*>* excludedApps,
    CGRect sourceLogicalBounds,
    int outPixelW,
    int outPixelH) {
    if (!scDisp || outPixelW <= 0 || outPixelH <= 0) return nullptr;

    SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:scDisp
                                                  excludingApplications:excludedApps ?: @[]
                                                       exceptingWindows:@[]];
    SCStreamConfiguration* config = [[SCStreamConfiguration alloc] init];
    config.sourceRect = CGRectMake(0, 0, sourceLogicalBounds.size.width, sourceLogicalBounds.size.height);
    config.width = static_cast<size_t>(outPixelW);
    config.height = static_cast<size_t>(outPixelH);
    config.scalesToFit = YES;
    config.showsCursor = NO;
    config.capturesAudio = NO;
    config.pixelFormat = kCVPixelFormatType_32BGRA;

    __block CGImageRef captured = nullptr;
    dispatch_semaphore_t sema = dispatch_semaphore_create(0);
    [SCScreenshotManager captureImageWithFilter:filter
                                  configuration:config
                              completionHandler:^(CGImageRef sampleImage, NSError* error) {
                                  if (!error && sampleImage) {
                                      captured = CGImageRetain(sampleImage);
                                  }
                                  dispatch_semaphore_signal(sema);
                              }];
    dispatch_semaphore_wait(sema, dispatch_time(DISPATCH_TIME_NOW, 4LL * NSEC_PER_SEC));
    return captured;
}

}  // namespace

DesktopSnapshot captureAllMonitors() {
    DesktopSnapshot snap;
    @autoreleasepool {
        const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
        snap.detectedMonitorCount = topo.displays.size();
        if (topo.displays.empty()) {
            snap.lastError = 1;
            return snap;
        }

        __block SCShareableContent* content = nil;
        __block NSError* scErr = nil;
        dispatch_semaphore_t sema = dispatch_semaphore_create(0);
        [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                                  onScreenWindowsOnly:YES
                                                    completionHandler:^(SCShareableContent* c, NSError* err) {
                                                        content = c;
                                                        scErr = err;
                                                        dispatch_semaphore_signal(sema);
                                                    }];
        const long waitRes = dispatch_semaphore_wait(sema, dispatch_time(DISPATCH_TIME_NOW, 4LL * NSEC_PER_SEC));
        if (waitRes != 0 || scErr || !content) {
            snap.lastError = scErr ? static_cast<uint32_t>(scErr.code) : 2u;
            return snap;
        }

        const pid_t selfPid = static_cast<pid_t>(QCoreApplication::applicationPid());
        NSMutableArray<SCRunningApplication*>* excludedApps = [NSMutableArray array];
        for (SCRunningApplication* app in content.applications) {
            if (app.processID == selfPid) {
                [excludedApps addObject:app];
            }
        }

        QRect vRect;
        for (const auto& d : topo.displays) {
            SCDisplay* matched = nil;
            for (SCDisplay* scDisp in content.displays) {
                if (scDisp.displayID == d.displayId) {
                    matched = scDisp;
                    break;
                }
            }
            if (!matched) continue;

            CGImageRef cgImg = captureDisplayWithScreenCaptureKit(
                matched, excludedApps, d.cgBounds, d.physicalRect.width(), d.physicalRect.height());
            if (!cgImg) continue;

            MonitorSnapshot ms;
            ms.image = cgImageToQImage(cgImg, d.dpr);
            CGImageRelease(cgImg);
            if (ms.image.isNull()) continue;

            ms.logicalRect = d.logicalRect;
            ms.physicalRect = QRect(d.physicalRect.topLeft(), ms.image.size());
            ms.dpr = d.dpr;
            if (ms.logicalRect.width() > 0) {
                const double exactDpr = static_cast<double>(ms.image.width()) / ms.logicalRect.width();
                if (exactDpr >= 0.5 && exactDpr <= 6.0) {
                    ms.dpr = exactDpr;
                    ms.image.setDevicePixelRatio(exactDpr);
                }
            }
            ms.deviceName = d.deviceName;
            vRect = vRect.isNull() ? ms.physicalRect : vRect.united(ms.physicalRect);
            snap.monitors.push_back(std::move(ms));
        }

        snap.virtualPhysicalRect = vRect;
        if (snap.monitors.empty() && snap.lastError == 0) {
            snap.lastError = 3;
        }
    }
    return snap;
}
