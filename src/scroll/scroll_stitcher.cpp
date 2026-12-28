#include "scroll/scroll_stitcher.h"

#include <QPainter>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace {

std::vector<uint8_t> toGrayBuffer(const QImage& img) {
    const int w = img.width();
    const int h = img.height();
    std::vector<uint8_t> gray(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        uint8_t* dst = gray.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            const QRgb px = row[x];
            dst[x] = static_cast<uint8_t>((77 * qRed(px) + 150 * qGreen(px) + 29 * qBlue(px)) >> 8);
        }
    }
    return gray;
}

double rowMad(const uint8_t* a, const uint8_t* b, int w, int y, int x0, int x1) {
    const uint8_t* ra = a + static_cast<size_t>(y) * w;
    const uint8_t* rb = b + static_cast<size_t>(y) * w;
    uint64_t sum = 0;
    const int count = std::max(1, x1 - x0);
    for (int x = x0; x < x1; ++x) {
        sum += std::abs(static_cast<int>(ra[x]) - static_cast<int>(rb[x]));
    }
    return static_cast<double>(sum) / count;
}

bool bandHasTexture(const uint8_t* g, int w, int y0, int y1, int x0, int x1) {
    uint8_t minV = 255;
    uint8_t maxV = 0;
    for (int y = y0; y < y1; y += 2) {
        const uint8_t* r = g + static_cast<size_t>(y) * w;
        for (int x = x0; x < x1; x += 4) {
            minV = std::min(minV, r[x]);
            maxV = std::max(maxV, r[x]);
            if (maxV - minV >= 8) return true;
        }
    }
    return false;
}

bool colHasTextureOrEdge(const uint8_t* g, int w, int h, int x, int adjX) {
    uint8_t minV = 255;
    uint8_t maxV = 0;
    int maxEdge = 0;
    for (int y = 0; y < h; y += 2) {
        const uint8_t v = g[static_cast<size_t>(y) * w + x];
        minV = std::min(minV, v);
        maxV = std::max(maxV, v);
        if (adjX >= 0 && adjX < w) {
            const uint8_t va = g[static_cast<size_t>(y) * w + adjX];
            maxEdge = std::max(maxEdge, std::abs(static_cast<int>(v) - static_cast<int>(va)));
        }
        if ((maxV - minV) >= 12 || maxEdge >= 12) return true;
    }
    return false;
}

double rectMad(
    const uint8_t* a,
    const uint8_t* b,
    int w,
    int yA,
    int yB,
    int height,
    int x0,
    int x1,
    int rowStep,
    int colStep) {
    uint64_t sum = 0;
    uint64_t count = 0;
    for (int dy = 0; dy < height; dy += rowStep) {
        const uint8_t* ra = a + static_cast<size_t>(yA + dy) * w;
        const uint8_t* rb = b + static_cast<size_t>(yB + dy) * w;
        for (int x = x0; x < x1; x += colStep) {
            sum += std::abs(static_cast<int>(ra[x]) - static_cast<int>(rb[x]));
            ++count;
        }
    }
    return count > 0 ? (static_cast<double>(sum) / count) : 255.0;
}

double trimmedRectMad(
    const uint8_t* a,
    const uint8_t* b,
    int w,
    int yA,
    int yB,
    int height,
    int x0,
    int x1,
    int rowStep,
    int colStep,
    double keepFraction = 0.75) {
    if (height <= 0 || x1 <= x0) return 255.0;
    const int estRows = (height + rowStep - 1) / std::max(1, rowStep);
    std::vector<double> rowMads;
    rowMads.reserve(static_cast<size_t>(std::max(1, estRows)));
    for (int dy = 0; dy < height; dy += rowStep) {
        const uint8_t* ra = a + static_cast<size_t>(yA + dy) * w;
        const uint8_t* rb = b + static_cast<size_t>(yB + dy) * w;
        uint64_t sum = 0;
        uint64_t count = 0;
        for (int x = x0; x < x1; x += colStep) {
            sum += std::abs(static_cast<int>(ra[x]) - static_cast<int>(rb[x]));
            ++count;
        }
        if (count > 0) {
            rowMads.push_back(static_cast<double>(sum) / count);
        }
    }
    if (rowMads.empty()) return 255.0;
    std::sort(rowMads.begin(), rowMads.end());
    const size_t keep = std::clamp<size_t>(
        static_cast<size_t>(std::ceil(rowMads.size() * keepFraction)),
        1,
        rowMads.size());
    double acc = 0.0;
    for (size_t i = 0; i < keep; ++i) {
        acc += rowMads[i];
    }
    return acc / static_cast<double>(keep);
}

double patchTextureScore(const uint8_t* g, int w, int y0, int height, int x0, int x1) {
    double sum = 0.0;
    double sumSq = 0.0;
    double gradSum = 0.0;
    int count = 0;
    int gradCount = 0;
    for (int dy = 0; dy < height; dy += 2) {
        const uint8_t* r = g + static_cast<size_t>(y0 + dy) * w;
        for (int x = x0; x < x1; x += 4) {
            const double v = r[x];
            sum += v;
            sumSq += v * v;
            ++count;
            if (x + 4 < x1) {
                gradSum += std::abs(static_cast<int>(r[x + 4]) - static_cast<int>(r[x]));
                ++gradCount;
            }
        }
    }
    if (count <= 0) return 0.0;
    const double mean = sum / count;
    const double var = std::max(0.0, (sumSq / count) - mean * mean);
    const double stdDev = std::sqrt(var);
    const double meanGrad = gradCount > 0 ? (gradSum / gradCount) : 0.0;
    return stdDev + meanGrad * 1.4;
}

struct XInterval {
    int left = 0;
    int right = 0;
};

bool detectMovingHorizontalPane(
    const uint8_t* prevGray,
    const uint8_t* currGray,
    int w,
    int h,
    int* movLOut,
    int* movROut,
    int* paneLOut,
    int* paneROut) {
    std::vector<double> colMad(w, 0.0);
    const int sampleRows = std::max(1, (h + 1) / 2);
    for (int x = 0; x < w; ++x) {
        uint64_t sum = 0;
        for (int y = 0; y < h; y += 2) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            sum += std::abs(static_cast<int>(prevGray[idx]) - static_cast<int>(currGray[idx]));
        }
        colMad[x] = static_cast<double>(sum) / sampleRows;
    }

    std::vector<double> smooth(w, 0.0);
    for (int x = 0; x < w; ++x) {
        double acc = 0.0;
        int cnt = 0;
        for (int k = std::max(0, x - 2); k <= std::min(w - 1, x + 2); ++k) {
            acc += colMad[k];
            ++cnt;
        }
        smooth[x] = acc / cnt;
    }

    auto collectIntervals = [&](double minDelta) -> std::vector<XInterval> {
        std::vector<XInterval> raw;
        bool inSeg = false;
        int segStart = 0;
        for (int x = 0; x < w; ++x) {
            const bool active = (smooth[x] >= minDelta);
            if (active && !inSeg) {
                inSeg = true;
                segStart = x;
            } else if (!active && inSeg) {
                inSeg = false;
                raw.push_back({segStart, x});
            }
        }
        if (inSeg) {
            raw.push_back({segStart, w});
        }
        return raw;
    };

    std::vector<XInterval> rawIntervals = collectIntervals(1.25);
    if (rawIntervals.empty()) {
        // Fallback threshold for dark-mode / low-contrast apps (Cursor, VS Code, Slack, dark web pages)
        rawIntervals = collectIntervals(0.9);
    }
    if (rawIntervals.empty()) return false;

    // Merge intervals separated by clean whitespace gaps <= 56px
    std::vector<XInterval> merged;
    merged.push_back(rawIntervals.front());
    for (size_t i = 1; i < rawIntervals.size(); ++i) {
        if (rawIntervals[i].left - merged.back().right <= 56) {
            merged.back().right = rawIntervals[i].right;
        } else {
            merged.push_back(rawIntervals[i]);
        }
    }

    // Pick widest interval >= 32px (filters blinking cursors and standalone scrollbars)
    int bestWidth = 0;
    XInterval best{};
    for (const XInterval& iv : merged) {
        const int len = iv.right - iv.left;
        if (len >= 32 && len > bestWidth) {
            bestWidth = len;
            best = iv;
        }
    }
    if (bestWidth < 32) return false;

    int paneL = best.left;
    while (paneL > 0 && !colHasTextureOrEdge(prevGray, w, h, paneL - 1, paneL)) {
        --paneL;
    }
    int paneR = best.right;
    while (paneR < w && !colHasTextureOrEdge(prevGray, w, h, paneR, paneR - 1)) {
        ++paneR;
    }

    if (paneL <= 24) paneL = 0;
    if (w - paneR <= 24) paneR = w;

    *movLOut = best.left;
    *movROut = best.right;
    *paneLOut = paneL;
    *paneROut = paneR;
    return true;
}

}  // namespace

void ScrollStitcher::reset(int maxHeight) {
    m_maxHeight = std::max(256, maxHeight);
    m_width = 0;
    m_frameHeight = 0;
    m_dpr = 1.0;
    m_frameCount = 0;
    m_bandTop = 0;
    m_bandBottom = 0;
    m_bandLocked = false;
    m_paneLeft = 0;
    m_paneRight = 0;
    m_firstFrame = {};
    m_lastFrame = {};
    m_header = {};
    m_footer = {};
    m_bodyStrips.clear();
    m_bodyHeight = 0;
}

bool ScrollStitcher::hasStaticSidebars() const {
    return m_bandLocked && (m_paneLeft > 0 || m_paneRight < m_width) && (m_paneRight - m_paneLeft) >= 32;
}

QRect ScrollStitcher::detectedActiveRect() const {
    if (!m_bandLocked) return {};
    return QRect(m_paneLeft, m_bandTop, m_paneRight - m_paneLeft, m_bandBottom - m_bandTop);
}

int ScrollStitcher::totalHeight() const {
    if (m_firstFrame.isNull()) return 0;
    if (!m_bandLocked) return m_firstFrame.height();
    return m_header.height() + m_bodyHeight + m_footer.height();
}

bool ScrollStitcher::framesNearlyIdentical(const QImage& a, const QImage& b) {
    if (a.isNull() || b.isNull() || a.size() != b.size()) return false;
    const QImage fa = a.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage fb = b.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = fa.width();
    const int h = fa.height();
    if (w < 8 || h < 8) return true;
    const std::vector<uint8_t> ga = toGrayBuffer(fa);
    const std::vector<uint8_t> gb = toGrayBuffer(fb);
    // Ignore narrow scrollbar strip on far right
    const int x1 = std::max(8, w - std::min(20, w / 12));
    return rectMad(ga.data(), gb.data(), w, 0, 0, h, 0, x1, 3, 4) < 1.6;
}

StitchOutcome ScrollStitcher::appendFrame(const QImage& rawFrame) {
    StitchOutcome out;
    if (rawFrame.isNull() || rawFrame.width() < 32 || rawFrame.height() < 48) return out;

    QImage curr = rawFrame.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const double rawDpr = rawFrame.devicePixelRatio() > 0.0 ? rawFrame.devicePixelRatio() : 1.0;
    curr.setDevicePixelRatio(1.0);

    if (m_firstFrame.isNull()) {
        m_width = curr.width();
        m_frameHeight = curr.height();
        m_dpr = rawDpr;
        m_paneLeft = 0;
        m_paneRight = m_width;
        m_firstFrame = curr;
        m_lastFrame = curr;
        m_frameCount = 1;
        out.matched = true;
        out.totalHeight = m_frameHeight;
        return out;
    }

    if (curr.width() != m_width || curr.height() != m_frameHeight || m_width < 32 || m_frameHeight < 48) {
        return out;
    }

    const int w = m_width;
    const int h = m_frameHeight;

    const std::vector<uint8_t> prevGray = toGrayBuffer(m_lastFrame);
    const std::vector<uint8_t> currGray = toGrayBuffer(curr);

    int movL = 0, movR = w, paneL = 0, paneR = w;
    if (!detectMovingHorizontalPane(prevGray.data(), currGray.data(), w, h, &movL, &movR, &paneL, &paneR)) {
        const double wholeMad = rectMad(prevGray.data(), currGray.data(), w, 0, 0, h, 0, std::max(8, w - 16), 2, 4);
        if (wholeMad < 1.5) {
            out.duplicate = true;
            out.totalHeight = totalHeight();
            return out;
        }
        movL = 0;
        movR = w;
        paneL = 0;
        paneR = w;
    }

    const int movW = movR - movL;
    int matchX0 = movL + std::min(4, movW / 40);
    int matchX1 = movR - std::min(18, movW / 10);
    if (matchX1 - matchX0 < 20) {
        matchX0 = movL;
        matchX1 = movR;
    }

    int bandTop = m_bandTop;
    int bandBottom = m_bandBottom;

    if (!m_bandLocked) {
        const int maxStaticBand = (h * 2) / 5;
        int staticTop = 0;
        while (staticTop < maxStaticBand && rowMad(prevGray.data(), currGray.data(), w, staticTop, matchX0, matchX1) < 2.5) {
            ++staticTop;
        }
        if (staticTop > 0 && !bandHasTexture(prevGray.data(), w, 0, staticTop, matchX0, matchX1)) {
            staticTop = 0;
        }

        int staticBot = 0;
        while (staticBot < maxStaticBand && rowMad(prevGray.data(), currGray.data(), w, h - 1 - staticBot, matchX0, matchX1) < 2.5) {
            ++staticBot;
        }
        if (staticBot > 0 && !bandHasTexture(prevGray.data(), w, h - staticBot, h, matchX0, matchX1)) {
            staticBot = 0;
        }

        if ((h - staticTop - staticBot) >= 48) {
            bandTop = staticTop;
            bandBottom = h - staticBot;
        } else {
            bandTop = 0;
            bandBottom = h;
        }
    }

    const int bandH = bandBottom - bandTop;
    if (bandH < 40) return out;

    if (rectMad(prevGray.data(), currGray.data(), w, bandTop, bandTop, bandH, matchX0, matchX1, 2, 4) < 1.8) {
        out.duplicate = true;
        out.totalHeight = totalHeight();
        return out;
    }

    const int tplH = std::clamp(bandH / 4, 24, 96);
    const int maxTplStart = std::max(bandTop, bandBottom - tplH);

    auto anchorWithMinTexture = [&](int preferredY) -> int {
        const int startY = std::clamp(preferredY, bandTop, maxTplStart);
        double bestScore = patchTextureScore(prevGray.data(), w, startY, tplH, matchX0, matchX1);
        if (bestScore >= 3.0) {
            return startY;
        }
        int bestY = startY;
        for (int probe = startY - 8; probe >= bandTop; probe -= 8) {
            const double sc = patchTextureScore(prevGray.data(), w, probe, tplH, matchX0, matchX1);
            if (sc >= 3.0) {
                return probe;
            }
            if (sc > bestScore) {
                bestScore = sc;
                bestY = probe;
            }
        }
        return bestY;
    };

    // 3 downward-scroll templates preserving maximum detectable dy while dodging bottom-corner floating overlays
    const int tplA = anchorWithMinTexture(bandBottom - 4 - tplH);
    const int tplB = anchorWithMinTexture(bandBottom - 4 - tplH - std::max(24, tplH));
    const int tplC = anchorWithMinTexture(bandTop + (bandH - tplH) / 2);

    struct Cand {
        double mad = 255.0;
        int dy = 0;
    };
    const int minDy = 4;
    const int maxDy = bandH - 12;

    auto runMatchPass = [&](bool useTrimmed) -> int {
        std::vector<Cand> cands;
        cands.reserve(512);
        auto collectForTemplate = [&](int tplStart) {
            std::vector<Cand> local;
            for (int y = tplStart - minDy; y >= bandTop; y -= 2) {
                const int dy = tplStart - y;
                if (dy < minDy || dy > maxDy) continue;
                const double mad = useTrimmed
                    ? trimmedRectMad(prevGray.data(), currGray.data(), w, tplStart, y, tplH, matchX0, matchX1, 2, 4, 0.80)
                    : rectMad(prevGray.data(), currGray.data(), w, tplStart, y, tplH, matchX0, matchX1, 2, 4);
                local.push_back({mad, dy});
            }
            std::sort(local.begin(), local.end(), [](const Cand& a, const Cand& b) { return a.mad < b.mad; });
            const int take = std::min<int>(4, static_cast<int>(local.size()));
            for (int i = 0; i < take; ++i) {
                cands.push_back(local[i]);
            }
        };

        collectForTemplate(tplA);
        if (std::abs(tplB - tplA) >= 12) {
            collectForTemplate(tplB);
        }
        if (std::abs(tplC - tplA) >= 12 && std::abs(tplC - tplB) >= 12) {
            collectForTemplate(tplC);
        }
        if (cands.empty()) return -1;

        int foundDy = -1;
        double bestMad = std::numeric_limits<double>::max();
        double secondDistinctMad = std::numeric_limits<double>::max();

        for (const Cand& c : cands) {
            for (int dy = c.dy - 2; dy <= c.dy + 2; ++dy) {
                if (dy < minDy || dy > maxDy) continue;
                const int overlapH = bandH - dy;
                const double mad = useTrimmed
                    ? trimmedRectMad(prevGray.data(), currGray.data(), w, bandTop + dy, bandTop, overlapH, matchX0, matchX1, 2, 3, 0.80)
                    : rectMad(prevGray.data(), currGray.data(), w, bandTop + dy, bandTop, overlapH, matchX0, matchX1, 2, 3);
                if (mad < bestMad) {
                    if (foundDy >= 0 && std::abs(dy - foundDy) > 6) {
                        secondDistinctMad = std::min(secondDistinctMad, bestMad);
                    }
                    bestMad = mad;
                    foundDy = dy;
                } else if (std::abs(dy - foundDy) > 6) {
                    secondDistinctMad = std::min(secondDistinctMad, mad);
                }
            }
        }

        if (foundDy < minDy) return -1;
        const int overlapH = bandH - foundDy;
        const double threshold = useTrimmed
            ? ((overlapH < 48) ? 10.0 : 14.0)
            : ((overlapH < 48) ? 10.5 : 14.5);
        if (bestMad >= threshold) return -1;

        const double overlapTex = patchTextureScore(prevGray.data(), w, bandTop + foundDy, overlapH, matchX0, matchX1);
        const double minTex = useTrimmed ? 3.0 : 2.0;
        const double minGap = useTrimmed ? 0.8 : 0.6;
        if (overlapTex < minTex && secondDistinctMad < bestMad + minGap) {
            return -1;
        }
        if (useTrimmed && secondDistinctMad < bestMad + 0.35 && overlapTex < 12.0) {
            return -1;
        }
        return foundDy;
    };

    // Pass 1: exact full-overlap MAD (preserves pixel-accurate alignment on clean pages)
    int bestDy = runMatchPass(false);
    // Pass 2: trimmed 80%-best-row MAD fallback (immune to floating buttons, blinking cursors, sticky toasts)
    if (bestDy < minDy) {
        bestDy = runMatchPass(true);
    }
    if (bestDy < minDy) return out;

    // Commit band & pane bounds
    if (!m_bandLocked) {
        m_bandTop = bandTop;
        m_bandBottom = bandBottom;
        m_bandLocked = true;
        m_paneLeft = paneL;
        m_paneRight = paneR;
        if (m_bandTop > 0) {
            m_header = m_firstFrame.copy(0, 0, w, m_bandTop);
        }
        if (m_bandBottom < h) {
            m_footer = m_firstFrame.copy(0, m_bandBottom, w, h - m_bandBottom);
        }
        m_bodyStrips.push_back(m_firstFrame.copy(0, m_bandTop, w, m_bandBottom - m_bandTop));
        m_bodyHeight = m_bandBottom - m_bandTop;
    } else {
        if (movL < m_paneLeft && paneL < m_paneLeft) {
            m_paneLeft = paneL;
        }
        if (movR > m_paneRight && paneR > m_paneRight) {
            m_paneRight = paneR;
        }
    }

    const int projectedTotal = m_header.height() + m_bodyHeight + bestDy + (h - m_bandBottom);
    int appendDy = bestDy;
    if (projectedTotal > m_maxHeight) {
        const int room = m_maxHeight - (m_header.height() + m_bodyHeight + (h - m_bandBottom));
        if (room <= 0) {
            out.limitReached = true;
            out.totalHeight = totalHeight();
            return out;
        }
        appendDy = room;
        out.limitReached = true;
    }

    QImage newStrip = curr.copy(0, m_bandBottom - bestDy, w, appendDy);
    m_bodyStrips.push_back(std::move(newStrip));
    m_bodyHeight += appendDy;

    if (m_bandBottom < h) {
        m_footer = curr.copy(0, m_bandBottom, w, h - m_bandBottom);
    } else {
        m_footer = {};
    }

    m_lastFrame = std::move(curr);
    ++m_frameCount;
    out.matched = true;
    out.deltaY = appendDy;
    out.totalHeight = totalHeight();
    return out;
}

QImage ScrollStitcher::resultImage() const {
    if (m_firstFrame.isNull()) return {};
    if (!m_bandLocked) {
        QImage out = m_firstFrame;
        out.setDevicePixelRatio(m_dpr);
        return out;
    }

    const int totalH = totalHeight();
    const bool splitPane = hasStaticSidebars();

    if (splitPane && m_cropStaticSidebars) {
        const int cropW = m_paneRight - m_paneLeft;
        QImage out(cropW, totalH, QImage::Format_ARGB32_Premultiplied);
        if (out.isNull()) return {};
        out.setDevicePixelRatio(1.0);

        QPainter p(&out);
        int y = 0;
        if (!m_header.isNull()) {
            p.drawImage(0, y, m_header, m_paneLeft, 0, cropW, m_header.height());
            y += m_header.height();
        }
        for (const QImage& strip : m_bodyStrips) {
            p.drawImage(0, y, strip, m_paneLeft, 0, cropW, strip.height());
            y += strip.height();
        }
        if (!m_footer.isNull()) {
            p.drawImage(0, y, m_footer, m_paneLeft, 0, cropW, m_footer.height());
        }
        p.end();
        out.setDevicePixelRatio(m_dpr);
        return out;
    }

    QImage out(m_width, totalH, QImage::Format_ARGB32_Premultiplied);
    if (out.isNull()) return {};
    out.setDevicePixelRatio(1.0);

    QPainter p(&out);
    if (splitPane) {
        // Draw static left/right sidebars cleanly once without repeating them vertically
        const int sampleRow = std::max(0, m_bandBottom - 1);
        if (m_paneLeft > 0) {
            p.fillRect(0, 0, m_paneLeft, totalH, m_firstFrame.pixelColor(std::min(8, m_paneLeft - 1), sampleRow));
            p.drawImage(0, 0, m_firstFrame, 0, 0, m_paneLeft, m_bandBottom);
            if (!m_footer.isNull()) {
                p.drawImage(0, totalH - m_footer.height(), m_footer, 0, 0, m_paneLeft, m_footer.height());
            }
        }
        const int rightW = m_width - m_paneRight;
        if (rightW > 0) {
            p.fillRect(m_paneRight, 0, rightW, totalH,
                       m_firstFrame.pixelColor(std::min(m_width - 1, m_paneRight + std::min(8, rightW - 1)), sampleRow));
            p.drawImage(m_paneRight, 0, m_firstFrame, m_paneRight, 0, rightW, m_bandBottom);
            if (!m_footer.isNull()) {
                p.drawImage(m_paneRight, totalH - m_footer.height(), m_footer, m_paneRight, 0, rightW, m_footer.height());
            }
        }

        const int centerW = m_paneRight - m_paneLeft;
        int y = 0;
        if (!m_header.isNull()) {
            p.drawImage(m_paneLeft, y, m_header, m_paneLeft, 0, centerW, m_header.height());
            y += m_header.height();
        }
        for (const QImage& strip : m_bodyStrips) {
            p.drawImage(m_paneLeft, y, strip, m_paneLeft, 0, centerW, strip.height());
            y += strip.height();
        }
        if (!m_footer.isNull()) {
            p.drawImage(m_paneLeft, y, m_footer, m_paneLeft, 0, centerW, m_footer.height());
        }
    } else {
        int y = 0;
        if (!m_header.isNull()) {
            p.drawImage(0, y, m_header);
            y += m_header.height();
        }
        for (const QImage& strip : m_bodyStrips) {
            p.drawImage(0, y, strip);
            y += strip.height();
        }
        if (!m_footer.isNull()) {
            p.drawImage(0, y, m_footer);
        }
    }
    p.end();

    out.setDevicePixelRatio(m_dpr);
    return out;
}

QImage ScrollStitcher::previewImage(int maxWidth, int maxHeight) const {
    if (maxWidth <= 0 || maxHeight <= 0 || m_firstFrame.isNull() || m_width <= 0) return {};
    const int totH = totalHeight();
    if (totH <= 0) return {};

    const bool cropSides = m_bandLocked && hasStaticSidebars() && m_cropStaticSidebars;
    const int srcX = cropSides ? m_paneLeft : 0;
    const int srcW = cropSides ? (m_paneRight - m_paneLeft) : m_width;
    if (srcW <= 0) return {};

    const double scale = std::min(static_cast<double>(maxWidth) / srcW,
                                  static_cast<double>(maxHeight) / totH);
    const int outW = std::max(1, static_cast<int>(std::lround(srcW * scale)));
    const int outH = std::max(1, static_cast<int>(std::lround(totH * scale)));
    QImage out(outW, outH, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (!m_bandLocked) {
        // Show frame 1 immediately instead of a transparent/black preview before the first match locks.
        p.drawImage(QRectF(0.0, 0.0, outW, outH), m_firstFrame);
        p.end();
        return out;
    }

    int y = 0;
    auto drawSlice = [&](const QImage& img) {
        if (img.isNull() || img.height() <= 0) return;
        const QRectF dst(0.0, y * scale, outW, std::max(1.0, img.height() * scale));
        p.drawImage(dst, img, QRectF(srcX, 0, srcW, img.height()));
        y += img.height();
    };
    if (!m_header.isNull()) drawSlice(m_header);
    for (const QImage& s : m_bodyStrips) drawSlice(s);
    if (!m_footer.isNull()) drawSlice(m_footer);
    p.end();
    return out;
}
