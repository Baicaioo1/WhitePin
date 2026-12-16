#pragma once

#include <QImage>
#include <QString>
#include <cstdint>
#include <fstream>
#include <vector>

class GifEncoder {
public:
    GifEncoder() = default;
    ~GifEncoder();

    bool open(const QString& filePath, int width, int height);
    bool writeFrame(const QImage& frame, int delayCentiseconds);
    bool finish();

    int width() const { return m_width; }
    int height() const { return m_height; }

private:
    bool m_opened = false;
    bool m_finished = false;
    int m_width = 0;
    int m_height = 0;
    int m_frameIndex = 0;
    std::ofstream m_file;
    std::vector<uint8_t> m_prevRgb;  // 3 bytes per pixel
};
