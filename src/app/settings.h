#pragma once

#include <QString>

struct AppSettings {
#ifdef Q_OS_MACOS
    QString hotkeyCapture = QStringLiteral("Alt+1");
    QString hotkeyTranslateCapture = QStringLiteral("Alt+2");
    QString hotkeyPin = QStringLiteral("Alt+3");
    QString hotkeyTogglePins = QStringLiteral("Alt+Shift+3");
    QString hotkeyDisableClickThrough = QStringLiteral("Alt+Ctrl+T");
#else
    QString hotkeyCapture = QStringLiteral("F1");
    QString hotkeyTranslateCapture = QStringLiteral("Alt+F1");
    QString hotkeyPin = QStringLiteral("F3");
    QString hotkeyTogglePins = QStringLiteral("Shift+F3");
    QString hotkeyDisableClickThrough = QStringLiteral("Ctrl+Alt+T");
#endif

    QString saveDir;
    QString saveFormat = QStringLiteral("png");
    int jpegQuality = 92;
    int captureCornerRadius = 0;

    QString pinDoubleClickAction = QStringLiteral("close");  // "close" or "thumbnail"
    QString ocrLanguage = QStringLiteral("auto");
    bool autostart = false;
    bool autostartElevated = true;

    // Screen recording defaults
    QString recordMode = QStringLiteral("region");  // "region" | "window" | "fullscreen"
    QString recordFormat = QStringLiteral("mp4");   // "mov" | "mp4" | "gif"
    int recordFps = 30;
    bool recordCursor = true;

    // Scroll capture defaults
    QString scrollMode = QStringLiteral("auto");     // "auto" | "manual"
    QString scrollSpeed = QStringLiteral("medium");  // "slow" | "medium" | "fast"
    int scrollMaxHeight = 24000;
    bool scrollCropSidebars = true;
    bool scrollAutoToTop = false;
    bool scrollAutoStop = true;

    // API Translation config
    QString translateProvider = QStringLiteral("google_free");
    QString translateServiceName;
    QString translateDisplayMode = QStringLiteral("overlay");  // "overlay" | "compare" | "popup"
    QString translateApiUrl = QStringLiteral("https://translate.googleapis.com/translate_a/single");
    QString translateApiKey;
    QString translateModel = QStringLiteral("gemini-3.8-flash");
    bool translateCustomModelEnabled = false;
    QString translateAppId;
    QString translateTargetLang = QStringLiteral("zh-CN");
    double translateTemperature = 0.2;
    double translateTopP = 1.0;
    int translateMaxTokens = 4096;
    QString translateThinkingLevel;  // "" | "off" | "low" | "medium" | "high"
    int translateTimeoutSec = 25;
    int translateMaxRps = 10;
    QString translatePromptPreset = QStringLiteral("general");
    QString translateSystemPrompt;
    QString translateUserPrompt = QStringLiteral("Translate to {{to}}:\n\n{{text}}");
    QString translateCustomPrompt;
    QString translateExtraBody;
    QString translateExtraHeaders;
    QString translateCustomBody = QStringLiteral(R"({"q": {{text_json}}, "target": "{{target}}"})");
    QString translateCustomResultPath = QStringLiteral("translatedText");
    QString translateCustomAuthHeader = QStringLiteral("Authorization: Bearer {{key}}");

    // Software update preferences
    bool autoCheckUpdates = true;
    bool suppressUpdatePrompts = false;
    QString updateMirrorMode = QStringLiteral("auto");  // "auto" | "mirror" | "direct"
    QString ignoredUpdateVersion;
    QString lastSeenVersion;
};

QString settingsFilePath();
AppSettings defaultAppSettings();
AppSettings loadAppSettings();
AppSettings loadAppSettings(const QString& filePath);
void saveAppSettings(const AppSettings& s);
void saveAppSettings(const AppSettings& s, const QString& filePath);
bool syncPlatformAutostart(bool enabled, bool elevated, QString* statusNoteOut = nullptr);
