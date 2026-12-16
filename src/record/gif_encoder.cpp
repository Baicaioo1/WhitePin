#include "record/gif_encoder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace {

struct ColorBox {
    std::vector<uint16_t> keys;
    uint8_t rMin = 31, rMax = 0;
    uint8_t gMin = 31, gMax = 0;
    uint8_t bMin = 31, bMax = 0;
};

void computeBoxBounds(ColorBox& box) {
    box.rMin = 31; box.rMax = 0;
    box.gMin = 31; box.gMax = 0;
    box.bMin = 31; box.bMax = 0;
    for (uint16_t k : box.keys) {
        const uint8_t r = static_cast<uint8_t>((k >> 10) & 31);
        const uint8_t g = static_cast<uint8_t>((k >> 5) & 31);
        const uint8_t b = static_cast<uint8_t>(k & 31);
        box.rMin = std::min(box.rMin, r); box.rMax = std::max(box.rMax, r);
        box.gMin = std::min(box.gMin, g); box.gMax = std::max(box.gMax, g);
        box.bMin = std::min(box.bMin, b); box.bMax = std::max(box.bMax, b);
    }
}

void writeU16(std::ofstream& out, uint16_t v) {
    const uint8_t buf[2] = {static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>((v >> 8) & 0xFFu)};
    out.write(reinterpret_cast<const char*>(buf), 2);
}

class LzwWriter {
public:
    explicit LzwWriter(std::ofstream& out) : m_out(out) {
        m_hashKeys.fill(0xFFFFFFFFu);
    }

    void encode(const std::vector<uint8_t>& indices) {
        const uint8_t minCodeSize = 8;
        m_out.put(static_cast<char>(minCodeSize));

        resetTable();
        emitCode(kClearCode);

        if (indices.empty()) {
            emitCode(kEoiCode);
            flushBits();
            m_out.put('\0');
            return;
        }

        uint16_t prefix = indices[0];
        for (size_t i = 1; i < indices.size(); ++i) {
            const uint8_t ch = indices[i];
            const uint32_t combined = (static_cast<uint32_t>(prefix) << 8) | ch;
            const int found = lookup(combined);
            if (found >= 0) {
                prefix = static_cast<uint16_t>(found);
            } else {
                emitCode(prefix);
                if (m_nextCode < kMaxTableSize) {
                    insert(combined, m_nextCode);
                    ++m_nextCode;
                    if (m_nextCode > (1u << m_codeBits) && m_codeBits < 12) {
                        ++m_codeBits;
                    }
                } else {
                    emitCode(kClearCode);
                    resetTable();
                }
                prefix = ch;
            }
        }

        emitCode(prefix);
        emitCode(kEoiCode);
        flushBits();
        flushSubBlock();
        m_out.put('\0');  // block terminator
    }

private:
    static constexpr uint16_t kClearCode = 256;
    static constexpr uint16_t kEoiCode = 257;
    static constexpr uint16_t kMaxTableSize = 4096;
    static constexpr size_t kHashSize = 8192;

    std::ofstream& m_out;
    std::array<uint32_t, kHashSize> m_hashKeys{};
    std::array<uint16_t, kHashSize> m_hashVals{};
    std::array<uint8_t, 255> m_subBlock{};
    uint8_t m_subLen = 0;

    uint32_t m_bitBuf = 0;
    int m_bitCount = 0;
    uint16_t m_nextCode = 258;
    int m_codeBits = 9;

    void resetTable() {
        m_hashKeys.fill(0xFFFFFFFFu);
        m_nextCode = 258;
        m_codeBits = 9;
    }

    int lookup(uint32_t key) const {
        size_t idx = (key * 2654435761u) & (kHashSize - 1);
        while (m_hashKeys[idx] != 0xFFFFFFFFu) {
            if (m_hashKeys[idx] == key) return m_hashVals[idx];
            idx = (idx + 1) & (kHashSize - 1);
        }
        return -1;
    }

    void insert(uint32_t key, uint16_t code) {
        size_t idx = (key * 2654435761u) & (kHashSize - 1);
        while (m_hashKeys[idx] != 0xFFFFFFFFu) {
            idx = (idx + 1) & (kHashSize - 1);
        }
        m_hashKeys[idx] = key;
        m_hashVals[idx] = code;
    }

    void emitByte(uint8_t b) {
        m_subBlock[m_subLen++] = b;
        if (m_subLen == 255) {
            flushSubBlock();
        }
    }

    void flushSubBlock() {
        if (m_subLen > 0) {
            m_out.put(static_cast<char>(m_subLen));
            m_out.write(reinterpret_cast<const char*>(m_subBlock.data()), m_subLen);
            m_subLen = 0;
        }
    }

    void emitCode(uint16_t code) {
        m_bitBuf |= (static_cast<uint32_t>(code) << m_bitCount);
        m_bitCount += m_codeBits;
        while (m_bitCount >= 8) {
            emitByte(static_cast<uint8_t>(m_bitBuf & 0xFFu));
            m_bitBuf >>= 8;
            m_bitCount -= 8;
        }
    }

    void flushBits() {
        if (m_bitCount > 0) {
            emitByte(static_cast<uint8_t>(m_bitBuf & 0xFFu));
            m_bitBuf = 0;
            m_bitCount = 0;
        }
    }
};

}  // namespace

GifEncoder::~GifEncoder() {
    if (m_opened && !m_finished) {
        finish();
    }
}

bool GifEncoder::open(const QString& filePath, int width, int height) {
    if (width <= 0 || height <= 0 || width > 65535 || height > 65535) return false;
    m_file.open(filePath.toStdWString(), std::ios::binary | std::ios::trunc);
    if (!m_file.is_open()) return false;

    m_width = width;
    m_height = height;
    m_frameIndex = 0;
    m_opened = true;
    m_finished = false;
    m_prevRgb.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 3u, 0);

    // Header + Logical Screen Descriptor (no global color table)
    m_file.write("GIF89a", 6);
    writeU16(m_file, static_cast<uint16_t>(width));
    writeU16(m_file, static_cast<uint16_t>(height));
    const uint8_t lsd[3] = {0x70, 0x00, 0x00};
    m_file.write(reinterpret_cast<const char*>(lsd), 3);

    // NETSCAPE2.0 infinite loop extension
    const uint8_t netscape[19] = {
        0x21, 0xFF, 0x0B,
        'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
        0x03, 0x01, 0x00, 0x00, 0x00
    };
    m_file.write(reinterpret_cast<const char*>(netscape), sizeof(netscape));
    return m_file.good();
}

bool GifEncoder::writeFrame(const QImage& rawFrame, int delayCentiseconds) {
    if (!m_opened || m_finished || rawFrame.isNull()) return false;

    QImage img = rawFrame;
    img.setDevicePixelRatio(1.0);
    if (img.width() != m_width || img.height() != m_height) {
        img = img.scaled(m_width, m_height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    img = img.convertToFormat(QImage::Format_RGB32);

    const size_t totalPx = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
    std::vector<uint32_t> hist(32768, 0);
    std::vector<uint8_t> currRgb(totalPx * 3u);
    std::vector<uint8_t> isTransparent(totalPx, 0);

    const bool useDelta = (m_frameIndex > 0);
    bool anyTransparent = false;

    for (int y = 0; y < m_height; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        const size_t rowBase = static_cast<size_t>(y) * m_width;
        for (int x = 0; x < m_width; ++x) {
            const size_t idx = rowBase + x;
            const QRgb px = row[x];
            const uint8_t r = static_cast<uint8_t>(qRed(px));
            const uint8_t g = static_cast<uint8_t>(qGreen(px));
            const uint8_t b = static_cast<uint8_t>(qBlue(px));
            currRgb[idx * 3u + 0] = r;
            currRgb[idx * 3u + 1] = g;
            currRgb[idx * 3u + 2] = b;

            if (useDelta) {
                const int dr = std::abs(static_cast<int>(r) - static_cast<int>(m_prevRgb[idx * 3u + 0]));
                const int dg = std::abs(static_cast<int>(g) - static_cast<int>(m_prevRgb[idx * 3u + 1]));
                const int db = std::abs(static_cast<int>(b) - static_cast<int>(m_prevRgb[idx * 3u + 2]));
                if (dr + dg + db <= 6) {
                    isTransparent[idx] = 1;
                    anyTransparent = true;
                    continue;
                }
            }

            const uint16_t key = static_cast<uint16_t>(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
            ++hist[key];
        }
    }

    // Build Median-Cut palette up to 255 colors (index 255 reserved for transparent)
    ColorBox initialBox;
    for (uint32_t k = 0; k < 32768; ++k) {
        if (hist[k] > 0) {
            initialBox.keys.push_back(static_cast<uint16_t>(k));
        }
    }
    if (initialBox.keys.empty()) {
        initialBox.keys.push_back(0);
        hist[0] = 1;
    }
    computeBoxBounds(initialBox);

    std::vector<ColorBox> boxes;
    boxes.reserve(255);
    boxes.push_back(std::move(initialBox));

    while (boxes.size() < 255) {
        int splitIdx = -1;
        int bestSpan = 0;
        for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
            if (boxes[i].keys.size() < 2) continue;
            const int span = std::max({
                static_cast<int>(boxes[i].rMax - boxes[i].rMin),
                static_cast<int>(boxes[i].gMax - boxes[i].gMin),
                static_cast<int>(boxes[i].bMax - boxes[i].bMin)});
            if (span > bestSpan) {
                bestSpan = span;
                splitIdx = i;
            }
        }
        if (splitIdx < 0 || bestSpan == 0) break;

        ColorBox box = std::move(boxes[splitIdx]);
        boxes.erase(boxes.begin() + splitIdx);

        const int rSpan = box.rMax - box.rMin;
        const int gSpan = box.gMax - box.gMin;
        const int bSpan = box.bMax - box.bMin;
        int channel = 0;
        if (gSpan >= rSpan && gSpan >= bSpan) channel = 1;
        else if (bSpan >= rSpan && bSpan >= gSpan) channel = 2;

        std::sort(box.keys.begin(), box.keys.end(), [channel](uint16_t a, uint16_t b) {
            if (channel == 0) return ((a >> 10) & 31) < ((b >> 10) & 31);
            if (channel == 1) return ((a >> 5) & 31) < ((b >> 5) & 31);
            return (a & 31) < (b & 31);
        });

        uint64_t totalCount = 0;
        for (uint16_t k : box.keys) totalCount += hist[k];

        size_t mid = 1;
        uint64_t acc = hist[box.keys[0]];
        while (mid + 1 < box.keys.size() && acc * 2 < totalCount) {
            acc += hist[box.keys[mid]];
            ++mid;
        }

        ColorBox leftBox, rightBox;
        leftBox.keys.assign(box.keys.begin(), box.keys.begin() + mid);
        rightBox.keys.assign(box.keys.begin() + mid, box.keys.end());
        computeBoxBounds(leftBox);
        computeBoxBounds(rightBox);
        boxes.push_back(std::move(leftBox));
        boxes.push_back(std::move(rightBox));
    }

    std::array<uint8_t, 256 * 3> palette{};
    const int palCount = static_cast<int>(boxes.size());
    for (int i = 0; i < palCount; ++i) {
        uint64_t sr = 0, sg = 0, sb = 0, sw = 0;
        for (uint16_t k : boxes[i].keys) {
            const uint64_t c = hist[k];
            const uint8_t r = static_cast<uint8_t>((((k >> 10) & 31) * 255) / 31);
            const uint8_t g = static_cast<uint8_t>((((k >> 5) & 31) * 255) / 31);
            const uint8_t b = static_cast<uint8_t>(((k & 31) * 255) / 31);
            sr += r * c;
            sg += g * c;
            sb += b * c;
            sw += c;
        }
        if (sw > 0) {
            palette[i * 3 + 0] = static_cast<uint8_t>(sr / sw);
            palette[i * 3 + 1] = static_cast<uint8_t>(sg / sw);
            palette[i * 3 + 2] = static_cast<uint8_t>(sb / sw);
        }
    }

    // Build O(1) lookup table for active RGB555 keys
    std::vector<uint8_t> keyToIndex(32768, 0);
    for (int i = 0; i < palCount; ++i) {
        for (uint16_t k : boxes[i].keys) {
            keyToIndex[k] = static_cast<uint8_t>(i);
        }
    }

    std::vector<uint8_t> indices(totalPx);
    for (size_t idx = 0; idx < totalPx; ++idx) {
        if (isTransparent[idx]) {
            indices[idx] = 255;
            continue;
        }
        const uint8_t r = currRgb[idx * 3u + 0];
        const uint8_t g = currRgb[idx * 3u + 1];
        const uint8_t b = currRgb[idx * 3u + 2];
        const uint16_t key = static_cast<uint16_t>(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
        const uint8_t pIdx = keyToIndex[key];
        indices[idx] = pIdx;
        m_prevRgb[idx * 3u + 0] = palette[pIdx * 3u + 0];
        m_prevRgb[idx * 3u + 1] = palette[pIdx * 3u + 1];
        m_prevRgb[idx * 3u + 2] = palette[pIdx * 3u + 2];
    }

    // Graphic Control Extension (keep frame disposal = 1)
    const uint16_t delay = static_cast<uint16_t>(std::clamp(delayCentiseconds, 2, 65535));
    const uint8_t gce[8] = {
        0x21, 0xF9, 0x04,
        static_cast<uint8_t>(anyTransparent ? 0x05 : 0x04),
        static_cast<uint8_t>(delay & 0xFFu),
        static_cast<uint8_t>((delay >> 8) & 0xFFu),
        255,
        0x00
    };
    m_file.write(reinterpret_cast<const char*>(gce), sizeof(gce));

    // Image Descriptor + Local Color Table (256 entries)
    m_file.put(0x2C);
    writeU16(m_file, 0);
    writeU16(m_file, 0);
    writeU16(m_file, static_cast<uint16_t>(m_width));
    writeU16(m_file, static_cast<uint16_t>(m_height));
    m_file.put(static_cast<char>(0x87));  // local color table, size=2^(7+1)=256
    m_file.write(reinterpret_cast<const char*>(palette.data()), static_cast<std::streamsize>(palette.size()));

    LzwWriter lzw(m_file);
    lzw.encode(indices);

    ++m_frameIndex;
    return m_file.good();
}

bool GifEncoder::finish() {
    if (!m_opened || m_finished) return m_finished;
    m_finished = true;
    m_file.put(0x3B);  // GIF trailer
    m_file.flush();
    const bool ok = m_file.good();
    m_file.close();
    m_prevRgb.clear();
    return ok;
}
