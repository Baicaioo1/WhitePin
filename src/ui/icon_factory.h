#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>

enum class IconId {
    Select,
    Rect,
    Ellipse,
    Arrow,
    Brush,
    Highlighter,
    Mosaic,
    Blur,
    Number,
    Text,
    Undo,
    Redo,
    Ocr,
    Pin,
    Save,
    Copy,
    Close,
    RotateLeft,
    RotateRight,
    FlipH,
    FlipV,
    Opacity,
    MouseThrough,
    Settings,
    Trash,
    Check,
    Thumbnail,
    ScrollCapture,
    Record,
    Stop,
    Pause,
    Play,
    Translate,
    OverlayTranslate,
    Folder,
    Update,
    Shield,
    Crop,
    VideoCam,
    Gif
};

QPixmap makeIconPixmap(IconId id, const QColor& color = QColor(235, 240, 248), int logicalSize = 18);
QIcon makeIcon(IconId id, const QColor& color = QColor(235, 240, 248), int logicalSize = 18);
QIcon makeMenuTemplateIcon(IconId id, int logicalSize = 16);
