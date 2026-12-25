#pragma once

#include <QImage>
#include <QRect>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <vector>

struct MonitorSnapshot {
    QImage image;
    QRect physicalRect;
    QRect logicalRect;
    double dpr = 1.0;
    QString deviceName;
};

struct DesktopSnapshot {
    std::vector<MonitorSnapshot> monitors;
    QRect virtualPhysicalRect;
    size_t detectedMonitorCount = 0;
    uint32_t lastError = 0;
};

DesktopSnapshot captureAllMonitors();
void prewarmScreenCapture();
