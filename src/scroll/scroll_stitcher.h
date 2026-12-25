#pragma once

#include <QImage>
#include <QRect>
#include <vector>

struct StitchOutcome {
    bool matched = false;
    bool duplicate = false;
    bool limitReached = false;
    int deltaY = 0;
    int totalHeight = 0;
};

class ScrollStitcher {
public:
    void reset(int maxHeight = 24000);
    StitchOutcome appendFrame(const QImage& frame);
    static bool framesNearlyIdentical(const QImage& a, const QImage& b);

    void setCropStaticSidebars(bool crop) { m_cropStaticSidebars = crop; }
    bool cropStaticSidebars() const { return m_cropStaticSidebars; }
    bool hasStaticSidebars() const;
    QRect detectedActiveRect() const;

    QImage resultImage() const;
    QImage previewImage(int maxWidth, int maxHeight) const;

    int frameCount() const { return m_frameCount; }
    int totalHeight() const;
    bool isEmpty() const { return m_firstFrame.isNull(); }

private:
    int m_maxHeight = 24000;
    int m_width = 0;
    int m_frameHeight = 0;
    double m_dpr = 1.0;
    int m_frameCount = 0;

    int m_bandTop = 0;
    int m_bandBottom = 0;
    bool m_bandLocked = false;

    int m_paneLeft = 0;
    int m_paneRight = 0;
    bool m_cropStaticSidebars = true;

    QImage m_firstFrame;
    QImage m_lastFrame;
    QImage m_header;
    QImage m_footer;
    std::vector<QImage> m_bodyStrips;
    int m_bodyHeight = 0;
};
