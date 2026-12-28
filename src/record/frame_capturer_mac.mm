#include "record/frame_capturer.h"

#include "platform/mac_coords.h"
#include "platform/win_window_detector.h"

#include <QCoreApplication>
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <dispatch/dispatch.h>
#include <memory>
#include <mutex>
#include <thread>

namespace {

struct MacCaptureShared {
    std::mutex mtx;
    std::atomic<bool> stopped{false};
    std::atomic<bool> paused{false};
    bool wasPaused = false;
    std::chrono::steady_clock::time_point startTime{};
    std::chrono::steady_clock::time_point pauseStart{};
    std::chrono::steady_clock::duration pausedTotal{};
    PlatformFrameCapturer::FrameCallback onFrame;
    PlatformFrameCapturer::ErrorCallback onError;
};

}  // namespace

@interface WhitePinStreamOutput : NSObject <SCStreamOutput, SCStreamDelegate>
- (instancetype)initWithShared:(std::shared_ptr<MacCaptureShared>)shared;
@end

@implementation WhitePinStreamOutput {
    std::shared_ptr<MacCaptureShared> _shared;
}

- (instancetype)initWithShared:(std::shared_ptr<MacCaptureShared>)shared {
    self = [super init];
    if (self) {
        _shared = std::move(shared);
    }
    return self;
}

- (void)stream:(SCStream*)stream
didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
        ofType:(SCStreamOutputType)type {
    (void)stream;
    if (type != SCStreamOutputTypeScreen || !_shared || _shared->stopped.load()) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    bool skip = false;
    qint64 activeMs = 0;
    PlatformFrameCapturer::FrameCallback cb;
    {
        std::lock_guard<std::mutex> lock(_shared->mtx);
        const bool isPaused = _shared->paused.load();
        if (isPaused != _shared->wasPaused) {
            if (isPaused) {
                _shared->pauseStart = now;
            } else {
                _shared->pausedTotal += (now - _shared->pauseStart);
            }
            _shared->wasPaused = isPaused;
        }
        if (isPaused || _shared->stopped.load()) {
            skip = true;
        } else {
            activeMs = std::max<qint64>(
                0,
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    now - _shared->startTime - _shared->pausedTotal).count());
            cb = _shared->onFrame;
        }
    }
    if (skip || !cb || !CMSampleBufferIsValid(sampleBuffer)) {
        return;
    }

    // Ignore idle / blank status frames from ScreenCaptureKit
    CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, false);
    if (attachments && CFArrayGetCount(attachments) > 0) {
        NSDictionary* dict = (__bridge NSDictionary*)CFArrayGetValueAtIndex(attachments, 0);
        NSNumber* statusNum = dict[SCStreamFrameInfoStatus];
        if (statusNum && static_cast<SCFrameStatus>(statusNum.integerValue) != SCFrameStatusComplete) {
            return;
        }
    }

    CVImageBufferRef pb = CMSampleBufferGetImageBuffer(sampleBuffer);
    if (!pb) return;

    CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
    const size_t w = CVPixelBufferGetWidth(pb);
    const size_t h = CVPixelBufferGetHeight(pb);
    const size_t srcStride = CVPixelBufferGetBytesPerRow(pb);
    const uint8_t* src = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddress(pb));

    QImage img;
    if (src && w > 0 && h > 0 && srcStride >= w * 4u) {
        img = QImage(static_cast<int>(w), static_cast<int>(h), QImage::Format_ARGB32_Premultiplied);
        if (!img.isNull()) {
            const size_t rowBytes = w * 4u;
            for (size_t y = 0; y < h; ++y) {
                std::memcpy(img.scanLine(static_cast<int>(y)), src + y * srcStride, rowBytes);
            }
        }
    }
    CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);

    if (!img.isNull()) {
        cb(img, activeMs);
    }
}

- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
    (void)stream;
    if (!_shared || _shared->stopped.load() || !error) return;
    PlatformFrameCapturer::ErrorCallback cb;
    {
        std::lock_guard<std::mutex> lock(_shared->mtx);
        cb = _shared->onError;
    }
    if (cb) {
        cb(QStringLiteral("ScreenCaptureKit 录屏中断：%1")
               .arg(QString::fromNSString(error.localizedDescription ?: @"未知错误")));
    }
}

@end

struct PlatformFrameCapturer::Impl {
    std::shared_ptr<MacCaptureShared> shared;
    SCStream* stream = nil;
    WhitePinStreamOutput* output = nil;
    dispatch_queue_t sampleQueue = nil;
    std::atomic<bool> pollStop{false};
    std::thread boundsPollThread;

    void stopAll() {
        pollStop.store(true);
        if (boundsPollThread.joinable()) {
            boundsPollThread.join();
        }
        if (shared) {
            shared->stopped.store(true);
            std::lock_guard<std::mutex> lock(shared->mtx);
            shared->onFrame = {};
            shared->onError = {};
        }
        @autoreleasepool {
            if (stream) {
                dispatch_semaphore_t sema = dispatch_semaphore_create(0);
                [stream stopCaptureWithCompletionHandler:^(NSError*) {
                    dispatch_semaphore_signal(sema);
                }];
                dispatch_semaphore_wait(sema, dispatch_time(DISPATCH_TIME_NOW, 3LL * NSEC_PER_SEC));
                stream = nil;
            }
            output = nil;
            if (sampleQueue) {
                dispatch_sync(sampleQueue, ^{});
                sampleQueue = nil;
            }
        }
    }
};

PlatformFrameCapturer::PlatformFrameCapturer() : m_impl(std::make_unique<Impl>()) {}

PlatformFrameCapturer::~PlatformFrameCapturer() {
    stop();
}

bool PlatformFrameCapturer::start(
    const RecordTarget& target,
    int fps,
    bool captureCursor,
    FrameCallback onFrame,
    BoundsCallback onBoundsChanged,
    WindowClosedCallback onWindowClosed,
    ErrorCallback onError) {
    stop();
    if (target.physicalRect.width() < 16 || target.physicalRect.height() < 16) {
        if (onError) onError(QStringLiteral("录制区域过小（至少 16×16 像素）"));
        return false;
    }

    @autoreleasepool {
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
        if (dispatch_semaphore_wait(scSema, dispatch_time(DISPATCH_TIME_NOW, 4LL * NSEC_PER_SEC)) != 0 ||
            scErr || !content) {
            if (onError) {
                onError(scErr
                            ? QStringLiteral("无法获取屏幕采集内容：%1").arg(QString::fromNSString(scErr.localizedDescription ?: @""))
                            : QStringLiteral("获取屏幕采集内容超时，请检查屏幕录制权限"));
            }
            return false;
        }

        const int clampedFps = std::clamp(fps, 1, 120);
        SCContentFilter* filter = nil;
        SCStreamConfiguration* cfg = [[SCStreamConfiguration alloc] init];
        cfg.minimumFrameInterval = CMTimeMake(1, clampedFps);
        cfg.queueDepth = (clampedFps > 60) ? 8 : 6;
        cfg.showsCursor = captureCursor ? YES : NO;
        cfg.capturesAudio = NO;
        cfg.pixelFormat = kCVPixelFormatType_32BGRA;
        cfg.scalesToFit = YES;

        const int evenW = std::max(16, target.physicalRect.width() & ~1);
        const int evenH = std::max(16, target.physicalRect.height() & ~1);
        cfg.width = static_cast<size_t>(evenW);
        cfg.height = static_cast<size_t>(evenH);

        if (target.mode == RecordMode::Window && target.windowId != 0) {
            SCWindow* matchedWin = nil;
            for (SCWindow* w in content.windows) {
                if (static_cast<uintptr_t>(w.windowID) == target.windowId) {
                    matchedWin = w;
                    break;
                }
            }
            if (matchedWin) {
                filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:matchedWin];
            }
        }

        if (!filter) {
            const mac_coords::DisplayTopology topo = mac_coords::queryTopology();
            const mac_coords::DisplayCoordInfo* disp = nullptr;
            const CGRect globalCg = mac_coords::physicalRectToCg(topo, target.physicalRect, &disp);
            if (!disp) {
                if (onError) onError(QStringLiteral("未找到目标显示器"));
                return false;
            }
            SCDisplay* targetDisp = nil;
            for (SCDisplay* d in content.displays) {
                if (d.displayID == disp->displayId) {
                    targetDisp = d;
                    break;
                }
            }
            if (!targetDisp) {
                if (onError) onError(QStringLiteral("无法匹配目标显示器采集源"));
                return false;
            }

            const pid_t selfPid = static_cast<pid_t>(QCoreApplication::applicationPid());
            NSMutableArray<SCRunningApplication*>* excludedApps = [NSMutableArray array];
            for (SCRunningApplication* app in content.applications) {
                if (app.processID == selfPid) {
                    [excludedApps addObject:app];
                }
            }
            filter = [[SCContentFilter alloc] initWithDisplay:targetDisp
                                        excludingApplications:excludedApps
                                             exceptingWindows:@[]];

            if (target.mode == RecordMode::FullScreen) {
                cfg.sourceRect = CGRectMake(0, 0, disp->cgBounds.size.width, disp->cgBounds.size.height);
            } else {
                CGRect localSrc = CGRectMake(
                    globalCg.origin.x - disp->cgBounds.origin.x,
                    globalCg.origin.y - disp->cgBounds.origin.y,
                    globalCg.size.width,
                    globalCg.size.height);
                const CGRect dispBounds = CGRectMake(0, 0, disp->cgBounds.size.width, disp->cgBounds.size.height);
                localSrc = CGRectIntersection(localSrc, dispBounds);
                if (!CGRectIsEmpty(localSrc)) {
                    cfg.sourceRect = localSrc;
                }
            }
        }

        auto shared = std::make_shared<MacCaptureShared>();
        shared->startTime = std::chrono::steady_clock::now();
        shared->onFrame = std::move(onFrame);
        shared->onError = std::move(onError);
        m_impl->shared = shared;

        m_impl->output = [[WhitePinStreamOutput alloc] initWithShared:shared];
        m_impl->sampleQueue = dispatch_queue_create(
            "local.baicai.whitepin.scstream",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));

        NSError* addErr = nil;
        m_impl->stream = [[SCStream alloc] initWithFilter:filter configuration:cfg delegate:m_impl->output];
        if (![m_impl->stream addStreamOutput:m_impl->output
                                        type:SCStreamOutputTypeScreen
                          sampleHandlerQueue:m_impl->sampleQueue
                                       error:&addErr] || addErr) {
            if (shared->onError) {
                shared->onError(QStringLiteral("配置 ScreenCaptureKit 输出流失败：%1")
                                    .arg(addErr ? QString::fromNSString(addErr.localizedDescription ?: @"") : QStringLiteral("未知错误")));
            }
            m_impl->stopAll();
            return false;
        }

        __block NSError* startErr = nil;
        dispatch_semaphore_t startSema = dispatch_semaphore_create(0);
        [m_impl->stream startCaptureWithCompletionHandler:^(NSError* err) {
            startErr = err;
            dispatch_semaphore_signal(startSema);
        }];
        if (dispatch_semaphore_wait(startSema, dispatch_time(DISPATCH_TIME_NOW, 4LL * NSEC_PER_SEC)) != 0 || startErr) {
            if (shared->onError) {
                shared->onError(startErr
                                    ? QStringLiteral("启动录屏流失败：%1").arg(QString::fromNSString(startErr.localizedDescription ?: @""))
                                    : QStringLiteral("启动录屏流超时"));
            }
            m_impl->stopAll();
            return false;
        }

        if (target.mode == RecordMode::Window && target.windowId != 0 && (onBoundsChanged || onWindowClosed)) {
            m_impl->pollStop.store(false);
            const uintptr_t wid = target.windowId;
            QRect lastPhys = target.physicalRect;
            QRect lastLog = target.logicalRect;
            m_impl->boundsPollThread = std::thread([this, wid, lastPhys, lastLog, onBoundsChanged, onWindowClosed]() mutable {
                while (!m_impl->pollStop.load()) {
                    QRect pRect, lRect;
                    bool minimized = false;
                    if (!queryWindowBounds(wid, &pRect, &lRect, &minimized)) {
                        if (onWindowClosed) onWindowClosed();
                        return;
                    }
                    if (!minimized && (pRect != lastPhys || lRect != lastLog)) {
                        lastPhys = pRect;
                        lastLog = lRect;
                        if (onBoundsChanged) onBoundsChanged(pRect, lRect);
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(140));
                }
            });
        }
        return true;
    }
}

void PlatformFrameCapturer::setPaused(bool paused) {
    if (m_impl && m_impl->shared) {
        m_impl->shared->paused.store(paused);
    }
}

void PlatformFrameCapturer::stop() {
    if (m_impl) {
        m_impl->stopAll();
    }
}
