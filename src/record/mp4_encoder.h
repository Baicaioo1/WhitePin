#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <memory>

class Mp4Encoder {
public:
    Mp4Encoder();
    ~Mp4Encoder();

    Mp4Encoder(const Mp4Encoder&) = delete;
    Mp4Encoder& operator=(const Mp4Encoder&) = delete;

    bool open(const QString& filePath, int width, int height, int fps, QString* errorOut = nullptr);
    bool writeFrame(const QImage& frame, qint64 timestampMs, qint64 durationMs);
    bool finish();

    QSize encodedSize() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
