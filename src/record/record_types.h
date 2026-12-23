#pragma once

#include <QMetaType>
#include <QRect>
#include <QString>
#include <cstdint>

enum class RecordMode {
    Region,
    Window,
    FullScreen
};

struct RecordTarget {
    RecordMode mode = RecordMode::Region;
    QRect physicalRect;
    QRect logicalRect;
    uintptr_t windowId = 0;
    QString label;
    double dpr = 1.0;
};

Q_DECLARE_METATYPE(RecordMode)
Q_DECLARE_METATYPE(RecordTarget)

inline QString recordModeToKey(RecordMode mode) {
    switch (mode) {
        case RecordMode::Window:     return QStringLiteral("window");
        case RecordMode::FullScreen: return QStringLiteral("fullscreen");
        case RecordMode::Region:
        default:                     return QStringLiteral("region");
    }
}

inline RecordMode recordModeFromKey(const QString& key) {
    const QString k = key.trimmed().toLower();
    if (k == QLatin1String("window")) return RecordMode::Window;
    if (k == QLatin1String("fullscreen")) return RecordMode::FullScreen;
    return RecordMode::Region;
}

inline QString recordModeDisplayName(RecordMode mode) {
    switch (mode) {
        case RecordMode::Window:     return QStringLiteral("App 窗口");
        case RecordMode::FullScreen: return QStringLiteral("全局全屏");
        case RecordMode::Region:
        default:                     return QStringLiteral("框选区域");
    }
}
