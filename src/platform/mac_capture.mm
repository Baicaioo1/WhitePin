#include "platform/win_capture.h"
#include "platform/mac_coords.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <dispatch/dispatch.h>
#include <memory>
#include <mutex>

namespace {

std::mutex g_scContentMu;
SCShareableContent* g_cachedContent = nil;
QElapsedTimer g_cachedContentAge;
std::atomic<bool> g_refreshInFlight{false};
std::atomic<bool> g_shotWarmed{false};
std::once_flag g_displayCallbackOnce;

void refreshShareableContentAsync(bool warmTinyShot);

void onDisplayReconfigured(CGDirectDisplayID, CGDisplayChangeSummaryFlags flags, void*) {
    constexpr CGDisplayChangeSummaryFlags kRelevant =
        kCGDisplayAddFlag | kCGDisplayRemoveFlag | kCGDisplayMovedFlag |
        kCGDisplaySetModeFlag | kCGDisplayEnabledFlag | kCGDisplayDisabledFlag;
    if ((flags & kRelevant) == 0) return;
    {
        std::lock_guard<std::mutex> lock(g_scContentMu);
        g_cachedContent = nil;
        g_cachedContentAge.invalidate();
    }
    refreshShareableContentAsync(false);
}

void ensureDisplayReconfigCallback() {
    std::call_once(g_displayCallbackOnce, []() {
        CGDisplayRegisterReconfigurationCallback(onDisplayReconfigured, nullptr);
    });
}

void refreshShareableContentAsync(bool warmTinyShot) {
    ensureDisplayReconfigCallback();
    if (g_refreshInFlight.exchange(true)) return;
    const pid_t selfPid = static_cast<pid_t>(QCoreApplication::applicationPid());
    [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                              onScreenWindowsOnly:YES
                                                completionHandler:^(SCShareableContent* c, NSError* err) {
                                                    if (!err && c) {
                                                        {
                                                            std::lock_guard<std::mutex> lock(g_scContentMu);
                                                            g_cachedContent = c;
                                                            g_cachedContentAge.restart();
                                                        }
                                                        if (warmTinyShot && !g_shotWarmed.exchange(true) &&
                                                            c.displays.count > 0) {
                                                            SCDisplay* d = c.displays.firstObject;
                                                            NSMutableArray<SCRunningApplication*>* excluded = [NSMutableArray array];
                                                            for (SCRunningApplication* app in c.applications) {
                                                                if (app.processID == selfPid) {
                                                                    [excluded addObject:app];
                                                                }
                                                            }
                                                            SCContentFilter* f = [[SCContentFilter alloc]
                                                                initWithDisplay:d
                                                                excludingApplications:excluded
                                                                exceptingWindows:@[]];
                                                            SCStreamConfiguration* cfg = [[SCStreamConfiguration alloc] init];
                                                            cfg.sourceRect = CGRectMake(0, 0, 16, 16);
                                                            cfg.width = 16;
                                                            cfg.height = 16;
                                                            cfg.showsCursor = NO;
                                                            cfg.capturesAudio = NO;
                                                            cfg.pixelFormat = kCVPixelFormatType_32BGRA;
                                                            [SCScreenshotManager captureImageWithFilter:f
                                                                                          configuration:cfg
                                                                                      completionHandler:^(CGImageRef, NSError*) {}];
                                                        }
                                                    }
                                                    g_refreshInFlight.store(false);
                                                }];
}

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

    struct CaptureState {
        std::mutex mtx;
        bool timedOut = false;
        CGImageRef img = nullptr;
    };
    auto capState = std::make_shared<CaptureState>();
    dispatch_semaphore_t sema = dispatch_semaphore_create(0);
    [SCScreenshotManager captureImageWithFilter:filter
                                  configuration:config
                              completionHandler:^(CGImageRef sampleImage, NSError* error) {
                                  if (!error && sampleImage) {
                                      std::lock_guard<std::mutex> lock(capState->mtx);
                                      if (!capState->timedOut) {
                                          capState->img = CGImageRetain(sampleImage);
                                      }
                                  }
                                  dispatch_semaphore_signal(sema);
                              }];
    const long waitRes = dispatch_semaphore_wait(sema, dispatch_time(DISPATCH_TIME_NOW, 4LL * NSEC_PER_SEC));
    std::lock_guard<std::mutex> lock(capState->mtx);
    if (waitRes != 0) {
        capState->timedOut = true;
        if (capState->img) {
            CGImageRelease(capState->img);
            capState->img = nullptr;
        }
        return nullptr;
    }
    return capState->img;
}

}  // namespace

DesktopSnapshot captureAllMonitors() {
    ensureDisplayReconfigCallback();
    DesktopSnapshot snap;
    @autoreleasepool {
        const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
        snap.detectedMonitorCount = topo.displays.size();
        if (topo.displays.empty()) {
            snap.lastError = 1;
            return snap;
        }

        SCShareableContent* content = nil;
        {
            std::lock_guard<std::mutex> lock(g_scContentMu);
            if (g_cachedContent && g_cachedContentAge.isValid() && g_cachedContentAge.elapsed() < 600000) {
                bool allFound = true;
                for (const auto& d : topo.displays) {
                    bool found = false;
                    for (SCDisplay* scDisp in g_cachedContent.displays) {
                        if (scDisp.displayID == d.displayId) {
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        allFound = false;
                        break;
                    }
                }
                if (allFound) {
                    content = g_cachedContent;
                }
            }
        }

        if (!content) {
            struct ContentFetchState {
                std::mutex mtx;
                bool timedOut = false;
                SCShareableContent* content = nil;
                NSError* err = nil;
            };
            auto fetchState = std::make_shared<ContentFetchState>();
            dispatch_semaphore_t sema = dispatch_semaphore_create(0);
            [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                                      onScreenWindowsOnly:YES
                                                        completionHandler:^(SCShareableContent* c, NSError* err) {
                                                            {
                                                                std::lock_guard<std::mutex> lock(fetchState->mtx);
                                                                if (!fetchState->timedOut) {
                                                                    fetchState->content = c;
                                                                    fetchState->err = err;
                                                                }
                                                            }
                                                            dispatch_semaphore_signal(sema);
                                                        }];
            const long waitRes = dispatch_semaphore_wait(sema, dispatch_time(DISPATCH_TIME_NOW, 4LL * NSEC_PER_SEC));
            SCShareableContent* fetched = nil;
            NSError* scErr = nil;
            {
                std::lock_guard<std::mutex> lock(fetchState->mtx);
                if (waitRes != 0) {
                    fetchState->timedOut = true;
                } else {
                    fetched = fetchState->content;
                    scErr = fetchState->err;
                }
            }
            if (waitRes != 0 || scErr || !fetched) {
                snap.lastError = scErr ? static_cast<uint32_t>(scErr.code) : 2u;
                return snap;
            }
            content = fetched;
            std::lock_guard<std::mutex> lock(g_scContentMu);
            g_cachedContent = fetched;
            g_cachedContentAge.restart();
        } else {
            // Refresh asynchronously in the background so subsequent captures stay fresh.
            refreshShareableContentAsync(false);
        }

        const pid_t selfPid = static_cast<pid_t>(QCoreApplication::applicationPid());
        NSMutableArray<SCRunningApplication*>* excludedApps = [NSMutableArray array];
        for (SCRunningApplication* app in content.applications) {
            if (app.processID == selfPid) {
                [excludedApps addObject:app];
            }
        }

        const size_t nDisplays = topo.displays.size();
        struct ParallelResult {
            std::mutex mtx;
            bool timedOut = false;
            std::vector<CGImageRef> images;
            explicit ParallelResult(size_t n) : images(n, nullptr) {}
        };
        std::vector<CGImageRef> captured(nDisplays, nullptr);
        if (nDisplays == 1) {
            const auto& d = topo.displays[0];
            SCDisplay* matched = nil;
            for (SCDisplay* scDisp in content.displays) {
                if (scDisp.displayID == d.displayId) {
                    matched = scDisp;
                    break;
                }
            }
            if (matched) {
                captured[0] = captureDisplayWithScreenCaptureKit(
                    matched, excludedApps, d.cgBounds, d.physicalRect.width(), d.physicalRect.height());
            }
        } else {
            auto par = std::make_shared<ParallelResult>(nDisplays);
            dispatch_group_t grp = dispatch_group_create();
            for (size_t i = 0; i < nDisplays; ++i) {
                const auto& d = topo.displays[i];
                SCDisplay* matched = nil;
                for (SCDisplay* scDisp in content.displays) {
                    if (scDisp.displayID == d.displayId) {
                        matched = scDisp;
                        break;
                    }
                }
                if (!matched || d.physicalRect.width() <= 0 || d.physicalRect.height() <= 0) continue;
                SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:matched
                                                              excludingApplications:excludedApps ?: @[]
                                                                   exceptingWindows:@[]];
                SCStreamConfiguration* config = [[SCStreamConfiguration alloc] init];
                config.sourceRect = CGRectMake(0, 0, d.cgBounds.size.width, d.cgBounds.size.height);
                config.width = static_cast<size_t>(d.physicalRect.width());
                config.height = static_cast<size_t>(d.physicalRect.height());
                config.scalesToFit = YES;
                config.showsCursor = NO;
                config.capturesAudio = NO;
                config.pixelFormat = kCVPixelFormatType_32BGRA;
                dispatch_group_enter(grp);
                [SCScreenshotManager captureImageWithFilter:filter
                                              configuration:config
                                          completionHandler:^(CGImageRef sampleImage, NSError* error) {
                                              if (!error && sampleImage) {
                                                  std::lock_guard<std::mutex> lock(par->mtx);
                                                  if (!par->timedOut) {
                                                      par->images[i] = CGImageRetain(sampleImage);
                                                  }
                                              }
                                              dispatch_group_leave(grp);
                                          }];
            }
            const long grpRes = dispatch_group_wait(grp, dispatch_time(DISPATCH_TIME_NOW, 4LL * NSEC_PER_SEC));
            std::lock_guard<std::mutex> lock(par->mtx);
            if (grpRes != 0) {
                par->timedOut = true;
            }
            for (size_t i = 0; i < nDisplays; ++i) {
                captured[i] = par->images[i];
                par->images[i] = nullptr;
            }
        }

        QRect vRect;
        for (size_t i = 0; i < nDisplays; ++i) {
            CGImageRef cgImg = captured[i];
            if (!cgImg) continue;
            const auto& d = topo.displays[i];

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

void prewarmScreenCapture() {
    @autoreleasepool {
        // Warm ScreenCaptureKit XPC & screenshot pipeline asynchronously off the UI thread.
        refreshShareableContentAsync(true);
    }
}
