#pragma once

#include "record/record_types.h"

#include <QImage>
#include <QRect>
#include <QString>
#include <functional>
#include <memory>

class PlatformFrameCapturer {
public:
    using FrameCallback = std::function<void(const QImage& frame, qint64 activeMs)>;
    using BoundsCallback = std::function<void(const QRect& physicalRect, const QRect& logicalRect)>;
    using WindowClosedCallback = std::function<void()>;
    using ErrorCallback = std::function<void(const QString& error)>;

    PlatformFrameCapturer();
    ~PlatformFrameCapturer();

    PlatformFrameCapturer(const PlatformFrameCapturer&) = delete;
    PlatformFrameCapturer& operator=(const PlatformFrameCapturer&) = delete;

    bool start(
        const RecordTarget& target,
        int fps,
        bool captureCursor,
        FrameCallback onFrame,
        BoundsCallback onBoundsChanged = {},
        WindowClosedCallback onWindowClosed = {},
        ErrorCallback onError = {});

    void setPaused(bool paused);
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
