#include "record/mp4_encoder.h"

#include <QFile>
#include <QPainter>
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <dispatch/dispatch.h>
#include <thread>

struct Mp4Encoder::Impl {
    int width = 0;
    int height = 0;
    int fps = 15;
    qint64 lastPtsMs = -1;
    bool opened = false;
    bool finished = false;
    AVAssetWriter* writer = nil;
    AVAssetWriterInput* input = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;

    void cleanup() {
        adaptor = nil;
        input = nil;
        writer = nil;
        lastPtsMs = -1;
        opened = false;
    }
};

Mp4Encoder::Mp4Encoder() : m_impl(std::make_unique<Impl>()) {}

Mp4Encoder::~Mp4Encoder() {
    if (m_impl && m_impl->opened && !m_impl->finished) {
        finish();
    }
}

QSize Mp4Encoder::encodedSize() const {
    return QSize(m_impl->width, m_impl->height);
}

bool Mp4Encoder::open(const QString& filePath, int width, int height, int fps, QString* errorOut) {
    if (width < 16 || height < 16) {
        if (errorOut) *errorOut = QStringLiteral("录屏区域过小（至少 16×16 像素）");
        return false;
    }

    m_impl->width = std::max(16, width & ~1);
    m_impl->height = std::max(16, height & ~1);
    m_impl->fps = std::clamp(fps, 1, 120);
    m_impl->opened = false;
    m_impl->finished = false;

    @autoreleasepool {
        QFile::remove(filePath);
        NSURL* url = [NSURL fileURLWithPath:filePath.toNSString()];
        NSError* err = nil;
        const bool isMov = filePath.endsWith(QLatin1String(".mov"), Qt::CaseInsensitive);
        AVFileType fileType = isMov ? AVFileTypeQuickTimeMovie : AVFileTypeMPEG4;
        m_impl->writer = [AVAssetWriter assetWriterWithURL:url fileType:fileType error:&err];
        if (!m_impl->writer || err) {
            if (errorOut) {
                *errorOut = QStringLiteral("创建 AVAssetWriter 失败：%1")
                                .arg(err ? QString::fromNSString(err.localizedDescription ?: @"") : QStringLiteral("未知错误"));
            }
            m_impl->cleanup();
            return false;
        }

        const uint64_t calcBitrate =
            (static_cast<uint64_t>(m_impl->width) * static_cast<uint64_t>(m_impl->height) *
             static_cast<uint64_t>(m_impl->fps) * 14ULL) / 100ULL;
        const int bitrate = static_cast<int>(std::clamp<uint64_t>(calcBitrate, 2500000ULL, 60000000ULL));
        NSDictionary* compression = @{
            AVVideoAverageBitRateKey : @(bitrate),
            AVVideoExpectedSourceFrameRateKey : @(m_impl->fps),
            AVVideoMaxKeyFrameIntervalKey : @(m_impl->fps),
            AVVideoProfileLevelKey : AVVideoProfileLevelH264HighAutoLevel,
        };
        NSDictionary* outputSettings = @{
            AVVideoCodecKey : AVVideoCodecTypeH264,
            AVVideoWidthKey : @(m_impl->width),
            AVVideoHeightKey : @(m_impl->height),
            AVVideoCompressionPropertiesKey : compression,
        };

        m_impl->input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                          outputSettings:outputSettings];
        m_impl->input.expectsMediaDataInRealTime = YES;
        if (![m_impl->writer canAddInput:m_impl->input]) {
            if (errorOut) *errorOut = QStringLiteral("无法向 AVAssetWriter 添加 H.264 视频轨道");
            m_impl->cleanup();
            return false;
        }
        [m_impl->writer addInput:m_impl->input];

        NSDictionary* pbAttrs = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
            (NSString*)kCVPixelBufferWidthKey : @(m_impl->width),
            (NSString*)kCVPixelBufferHeightKey : @(m_impl->height),
        };
        m_impl->adaptor = [AVAssetWriterInputPixelBufferAdaptor
            assetWriterInputPixelBufferAdaptorWithAssetWriterInput:m_impl->input
                                       sourcePixelBufferAttributes:pbAttrs];

        if (![m_impl->writer startWriting]) {
            if (errorOut) {
                NSError* wErr = m_impl->writer.error;
                *errorOut = QStringLiteral("startWriting 失败：%1")
                                .arg(wErr ? QString::fromNSString(wErr.localizedDescription ?: @"") : QStringLiteral("未知错误"));
            }
            m_impl->cleanup();
            return false;
        }
        [m_impl->writer startSessionAtSourceTime:kCMTimeZero];
        m_impl->opened = true;
        return true;
    }
}

bool Mp4Encoder::writeFrame(const QImage& rawFrame, qint64 timestampMs, qint64) {
    if (!m_impl->opened || m_impl->finished || !m_impl->writer || !m_impl->input || !m_impl->adaptor || rawFrame.isNull()) {
        return false;
    }

    @autoreleasepool {
        for (int waitIter = 0; waitIter < 40 && !m_impl->input.readyForMoreMediaData; ++waitIter) {
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        if (!m_impl->input.readyForMoreMediaData) {
            return false;
        }

        QImage img = rawFrame;
        img.setDevicePixelRatio(1.0);
        if (img.width() != m_impl->width || img.height() != m_impl->height) {
            QImage canvas(m_impl->width, m_impl->height, QImage::Format_ARGB32);
            canvas.fill(Qt::black);
            const QImage scaled = img.scaled(m_impl->width, m_impl->height, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QPainter cp(&canvas);
            cp.drawImage((m_impl->width - scaled.width()) / 2, (m_impl->height - scaled.height()) / 2, scaled);
            cp.end();
            img = std::move(canvas);
        } else {
            img = img.convertToFormat(QImage::Format_ARGB32);
        }

        CVPixelBufferRef pb = nullptr;
        CVReturn cr = kCVReturnError;
        if (m_impl->adaptor.pixelBufferPool) {
            cr = CVPixelBufferPoolCreatePixelBuffer(nullptr, m_impl->adaptor.pixelBufferPool, &pb);
        }
        if (cr != kCVReturnSuccess || !pb) {
            cr = CVPixelBufferCreate(
                kCFAllocatorDefault,
                static_cast<size_t>(m_impl->width),
                static_cast<size_t>(m_impl->height),
                kCVPixelFormatType_32BGRA,
                nullptr,
                &pb);
        }
        if (cr != kCVReturnSuccess || !pb) {
            return false;
        }

        CVPixelBufferLockBaseAddress(pb, 0);
        uint8_t* dst = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(pb));
        const size_t dstStride = CVPixelBufferGetBytesPerRow(pb);
        const size_t rowBytes = static_cast<size_t>(m_impl->width) * 4u;
        if (dst && dstStride >= rowBytes) {
            for (int y = 0; y < m_impl->height; ++y) {
                std::memcpy(dst + static_cast<size_t>(y) * dstStride, img.constScanLine(y), rowBytes);
            }
        }
        CVPixelBufferUnlockBaseAddress(pb, 0);

        const qint64 rawMs = std::max<qint64>(0, timestampMs);
        const qint64 safeMs = (m_impl->lastPtsMs >= 0 && rawMs <= m_impl->lastPtsMs)
            ? (m_impl->lastPtsMs + 1)
            : rawMs;
        const CMTime pts = CMTimeMake(safeMs, 1000);
        const BOOL ok = [m_impl->adaptor appendPixelBuffer:pb withPresentationTime:pts];
        if (ok == YES) {
            m_impl->lastPtsMs = safeMs;
        }
        CVPixelBufferRelease(pb);
        return ok == YES;
    }
}

bool Mp4Encoder::finish() {
    if (!m_impl->opened || m_impl->finished) return m_impl->finished;
    m_impl->finished = true;

    bool ok = false;
    @autoreleasepool {
        if (m_impl->writer && m_impl->input) {
            [m_impl->input markAsFinished];
            dispatch_semaphore_t sema = dispatch_semaphore_create(0);
            [m_impl->writer finishWritingWithCompletionHandler:^{
                dispatch_semaphore_signal(sema);
            }];
            dispatch_semaphore_wait(sema, dispatch_time(DISPATCH_TIME_NOW, 10LL * NSEC_PER_SEC));
            ok = (m_impl->writer.status == AVAssetWriterStatusCompleted);
        }
        m_impl->cleanup();
    }
    return ok;
}
