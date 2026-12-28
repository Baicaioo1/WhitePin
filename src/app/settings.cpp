#include "app/settings.h"

#include "platform/win_window_style.h"
#include "translate/translator.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>

QString settingsFilePath() {
    const QString exeDir = QCoreApplication::applicationDirPath();
    QString targetIni;
#ifdef Q_OS_MACOS
    // Always store settings outside the .app bundle so in-app hot updates do not wipe whitepin.ini.
    QString appData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (appData.isEmpty()) {
        appData = QDir::homePath() + QStringLiteral("/Library/Application Support/WhitePin");
    }
    QDir().mkpath(appData);
    targetIni = QDir(appData).filePath(QStringLiteral("whitepin.ini"));
#else
    const QString portableIni = QDir(exeDir).filePath(QStringLiteral("whitepin.ini"));
    const bool usePortable = QFileInfo::exists(portableIni) || QFileInfo(exeDir).isWritable();
    targetIni = portableIni;
    if (!usePortable) {
        const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(appData);
        targetIni = QDir(appData).filePath(QStringLiteral("whitepin.ini"));
    }
#endif

    if (!QFileInfo::exists(targetIni)) {
        const QString genericData = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        const QString bundlePortableIni = QDir(exeDir).filePath(QStringLiteral("whitepin.ini"));
        const QString legacyPortable = QDir(exeDir).filePath(QStringLiteral("snappin.ini"));
        const QString legacyAppData = genericData.isEmpty()
            ? QString()
            : QDir(genericData).filePath(QStringLiteral("SnapPin/SnapPin/snappin.ini"));
        for (const QString& legacy : {bundlePortableIni, legacyPortable, legacyAppData}) {
            if (!legacy.isEmpty() && legacy != targetIni && QFileInfo::exists(legacy)) {
                QFile::copy(legacy, targetIni);
                break;
            }
        }
    }
    return targetIni;
}

AppSettings defaultAppSettings() {
    AppSettings s;
    QString pics = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (pics.isEmpty()) pics = QDir::homePath();
    s.saveDir = QDir(pics).filePath(QStringLiteral("WhitePin"));
    return s;
}

AppSettings loadAppSettings() {
    return loadAppSettings(settingsFilePath());
}

AppSettings loadAppSettings(const QString& filePath) {
    AppSettings d = defaultAppSettings();
    QSettings ini(filePath, QSettings::IniFormat);

    d.hotkeyCapture = ini.value(QStringLiteral("hotkeys/capture"), d.hotkeyCapture).toString().trimmed();
    d.hotkeyTranslateCapture = ini.value(QStringLiteral("hotkeys/translateCapture"), d.hotkeyTranslateCapture).toString().trimmed();
    d.hotkeyPin = ini.value(QStringLiteral("hotkeys/pin"), d.hotkeyPin).toString().trimmed();
    d.hotkeyTogglePins = ini.value(QStringLiteral("hotkeys/togglePins"), d.hotkeyTogglePins).toString().trimmed();
    d.hotkeyDisableClickThrough = ini.value(QStringLiteral("hotkeys/disableClickThrough"), d.hotkeyDisableClickThrough).toString().trimmed();

    d.saveDir = ini.value(QStringLiteral("save/dir"), d.saveDir).toString().trimmed();
    d.saveFormat = ini.value(QStringLiteral("save/format"), d.saveFormat).toString().trimmed().toLower();
    if (d.saveFormat != QLatin1String("png") && d.saveFormat != QLatin1String("jpg") && d.saveFormat != QLatin1String("bmp")) {
        d.saveFormat = QStringLiteral("png");
    }
    d.jpegQuality = std::clamp(ini.value(QStringLiteral("save/jpegQuality"), d.jpegQuality).toInt(), 50, 100);
    d.captureCornerRadius = std::clamp(ini.value(QStringLiteral("capture/cornerRadius"), d.captureCornerRadius).toInt(), 0, 48);

    d.pinDoubleClickAction = ini.value(QStringLiteral("pin/doubleClick"), d.pinDoubleClickAction).toString().trimmed();
    if (d.pinDoubleClickAction != QLatin1String("close") && d.pinDoubleClickAction != QLatin1String("thumbnail")) {
        d.pinDoubleClickAction = QStringLiteral("close");
    }

    d.ocrLanguage = ini.value(QStringLiteral("ocr/language"), d.ocrLanguage).toString().trimmed();
    if (d.ocrLanguage.isEmpty()) d.ocrLanguage = QStringLiteral("auto");

    d.recordMode = ini.value(QStringLiteral("record/mode"), d.recordMode).toString().trimmed().toLower();
    if (d.recordMode != QLatin1String("region") &&
        d.recordMode != QLatin1String("window") &&
        d.recordMode != QLatin1String("fullscreen")) {
        d.recordMode = QStringLiteral("region");
    }
    d.recordFormat = ini.value(QStringLiteral("record/format"), d.recordFormat).toString().trimmed().toLower();
    if (d.recordFormat != QLatin1String("mov") &&
        d.recordFormat != QLatin1String("mp4") &&
        d.recordFormat != QLatin1String("gif")) {
        d.recordFormat = QStringLiteral("mp4");
    }
    d.recordFps = std::clamp(ini.value(QStringLiteral("record/fps"), d.recordFps).toInt(), 10, 120);
    d.recordCursor = ini.value(QStringLiteral("record/cursor"), d.recordCursor).toBool();

    d.scrollMode = ini.value(QStringLiteral("scroll/mode"), d.scrollMode).toString().trimmed().toLower();
    if (d.scrollMode != QLatin1String("auto") && d.scrollMode != QLatin1String("manual")) {
        d.scrollMode = QStringLiteral("auto");
    }
    d.scrollSpeed = ini.value(QStringLiteral("scroll/speed"), d.scrollSpeed).toString().trimmed().toLower();
    if (d.scrollSpeed != QLatin1String("slow") &&
        d.scrollSpeed != QLatin1String("medium") &&
        d.scrollSpeed != QLatin1String("fast")) {
        d.scrollSpeed = QStringLiteral("medium");
    }
    d.scrollMaxHeight = std::clamp(ini.value(QStringLiteral("scroll/maxHeight"), d.scrollMaxHeight).toInt(), 4000, 60000);
    d.scrollCropSidebars = ini.value(QStringLiteral("scroll/cropSidebars"), d.scrollCropSidebars).toBool();
    d.scrollAutoToTop = ini.value(QStringLiteral("scroll/autoToTop"), d.scrollAutoToTop).toBool();
    d.scrollAutoStop = ini.value(QStringLiteral("scroll/autoStop"), d.scrollAutoStop).toBool();

    d.translateProvider = ini.value(QStringLiteral("translate/provider"), d.translateProvider).toString().trimmed();
    const bool migratedRetiredBing = (d.translateProvider == QLatin1String("bing_free"));
    if (migratedRetiredBing || !translator_util::findProviderPreset(d.translateProvider)) {
        d.translateProvider = QStringLiteral("google_free");
    }
    d.translateServiceName = ini.value(QStringLiteral("translate/serviceName"), d.translateServiceName).toString().trimmed();
    d.translateDisplayMode = ini.value(QStringLiteral("translate/displayMode"), d.translateDisplayMode).toString().trimmed().toLower();
    if (d.translateDisplayMode != QLatin1String("overlay") &&
        d.translateDisplayMode != QLatin1String("compare") &&
        d.translateDisplayMode != QLatin1String("popup")) {
        d.translateDisplayMode = QStringLiteral("overlay");
    }
    d.translateApiUrl = ini.value(QStringLiteral("translate/apiUrl"), d.translateApiUrl).toString().trimmed();
    if (migratedRetiredBing) {
        d.translateApiUrl = QStringLiteral("https://translate.googleapis.com/translate_a/single");
    }
    d.translateApiKey = ini.value(QStringLiteral("translate/apiKey"), d.translateApiKey).toString();
    d.translateModel = ini.value(QStringLiteral("translate/model"), d.translateModel).toString().trimmed();
    d.translateCustomModelEnabled = ini.value(QStringLiteral("translate/customModel"), d.translateCustomModelEnabled).toBool();
    d.translateAppId = ini.value(QStringLiteral("translate/appId"), d.translateAppId).toString().trimmed();
    d.translateTargetLang = ini.value(QStringLiteral("translate/targetLang"), d.translateTargetLang).toString().trimmed();
    if (d.translateTargetLang.isEmpty()) d.translateTargetLang = QStringLiteral("zh-CN");
    d.translateTemperature = std::clamp(ini.value(QStringLiteral("translate/temperature"), d.translateTemperature).toDouble(), 0.0, 2.0);
    d.translateTopP = std::clamp(ini.value(QStringLiteral("translate/topP"), d.translateTopP).toDouble(), 0.0, 1.0);
    d.translateMaxTokens = std::clamp(ini.value(QStringLiteral("translate/maxTokens"), d.translateMaxTokens).toInt(), 0, 65536);
    d.translateThinkingLevel = ini.value(QStringLiteral("translate/thinkingLevel"), d.translateThinkingLevel).toString().trimmed().toLower();
    d.translateTimeoutSec = std::clamp(ini.value(QStringLiteral("translate/timeoutSec"), d.translateTimeoutSec).toInt(), 5, 120);
    d.translateMaxRps = std::clamp(ini.value(QStringLiteral("translate/maxRps"), d.translateMaxRps).toInt(), 1, 60);

    d.translatePromptPreset = ini.value(QStringLiteral("translate/promptPreset"), d.translatePromptPreset).toString().trimmed().toLower();
    if (d.translatePromptPreset != QLatin1String("general") &&
        d.translatePromptPreset != QLatin1String("academic") &&
        d.translatePromptPreset != QLatin1String("tech") &&
        d.translatePromptPreset != QLatin1String("concise") &&
        d.translatePromptPreset != QLatin1String("ui_game") &&
        d.translatePromptPreset != QLatin1String("finance_legal") &&
        d.translatePromptPreset != QLatin1String("custom")) {
        d.translatePromptPreset = QStringLiteral("general");
    }
    d.translateCustomPrompt = ini.value(QStringLiteral("translate/customPrompt"), d.translateCustomPrompt).toString();
    d.translateSystemPrompt = ini.value(QStringLiteral("translate/systemPrompt"), d.translateSystemPrompt).toString();
    if (d.translateSystemPrompt.trimmed().isEmpty() &&
        d.translatePromptPreset == QLatin1String("custom") &&
        !d.translateCustomPrompt.trimmed().isEmpty()) {
        d.translateSystemPrompt = d.translateCustomPrompt;
    }
    if (ini.contains(QStringLiteral("translate/userPrompt"))) {
        d.translateUserPrompt = ini.value(QStringLiteral("translate/userPrompt")).toString();
    }
    d.translateExtraBody = ini.value(QStringLiteral("translate/extraBody"), d.translateExtraBody).toString();
    d.translateExtraHeaders = ini.value(QStringLiteral("translate/extraHeaders"), d.translateExtraHeaders).toString();
    d.translateCustomBody = ini.value(QStringLiteral("translate/customBody"), d.translateCustomBody).toString();
    d.translateCustomResultPath = ini.value(QStringLiteral("translate/customResultPath"), d.translateCustomResultPath).toString().trimmed();
    d.translateCustomAuthHeader = ini.value(QStringLiteral("translate/customAuthHeader"), d.translateCustomAuthHeader).toString();

    d.autoCheckUpdates = ini.value(QStringLiteral("update/autoCheck"), d.autoCheckUpdates).toBool();
    d.suppressUpdatePrompts = ini.value(QStringLiteral("update/suppressPrompts"), d.suppressUpdatePrompts).toBool();
    d.updateMirrorMode = ini.value(QStringLiteral("update/mirrorMode"), d.updateMirrorMode).toString().trimmed().toLower();
    if (d.updateMirrorMode != QLatin1String("auto") &&
        d.updateMirrorMode != QLatin1String("mirror") &&
        d.updateMirrorMode != QLatin1String("direct")) {
        d.updateMirrorMode = QStringLiteral("auto");
    }
    d.ignoredUpdateVersion = ini.value(QStringLiteral("update/ignoredVersion"), d.ignoredUpdateVersion).toString().trimmed();
    d.lastSeenVersion = ini.value(QStringLiteral("update/lastSeenVersion"), d.lastSeenVersion).toString().trimmed();

    d.autostartElevated = ini.value(QStringLiteral("general/autostartElevated"), d.autostartElevated).toBool();
    const bool osAutostart = isAutostartEnabled();
    if (ini.contains(QStringLiteral("general/autostart"))) {
        d.autostart = ini.value(QStringLiteral("general/autostart")).toBool();
    } else {
        d.autostart = osAutostart;
    }
    if (d.autostart && !ini.contains(QStringLiteral("general/autostartElevated"))) {
        d.autostartElevated = isAutostartElevatedEnabled() || d.autostartElevated;
    }
    return d;
}

void saveAppSettings(const AppSettings& s) {
    saveAppSettings(s, settingsFilePath());
}

void saveAppSettings(const AppSettings& s, const QString& filePath) {
    QSettings ini(filePath, QSettings::IniFormat);
    ini.setValue(QStringLiteral("hotkeys/capture"), s.hotkeyCapture);
    ini.setValue(QStringLiteral("hotkeys/translateCapture"), s.hotkeyTranslateCapture);
    ini.setValue(QStringLiteral("hotkeys/pin"), s.hotkeyPin);
    ini.setValue(QStringLiteral("hotkeys/togglePins"), s.hotkeyTogglePins);
    ini.setValue(QStringLiteral("hotkeys/disableClickThrough"), s.hotkeyDisableClickThrough);

    ini.setValue(QStringLiteral("save/dir"), s.saveDir);
    ini.setValue(QStringLiteral("save/format"), s.saveFormat);
    ini.setValue(QStringLiteral("save/jpegQuality"), s.jpegQuality);
    ini.setValue(QStringLiteral("capture/cornerRadius"), std::clamp(s.captureCornerRadius, 0, 48));

    ini.setValue(QStringLiteral("pin/doubleClick"), s.pinDoubleClickAction);
    ini.setValue(QStringLiteral("ocr/language"), s.ocrLanguage);

    ini.setValue(QStringLiteral("general/autostart"), s.autostart);
    ini.setValue(QStringLiteral("general/autostartElevated"), s.autostartElevated);

    ini.setValue(QStringLiteral("record/mode"), s.recordMode);
    ini.setValue(QStringLiteral("record/format"), s.recordFormat);
    ini.setValue(QStringLiteral("record/fps"), std::clamp(s.recordFps, 10, 120));
    ini.setValue(QStringLiteral("record/cursor"), s.recordCursor);

    ini.setValue(QStringLiteral("scroll/mode"), s.scrollMode);
    ini.setValue(QStringLiteral("scroll/speed"), s.scrollSpeed);
    ini.setValue(QStringLiteral("scroll/maxHeight"), std::clamp(s.scrollMaxHeight, 4000, 60000));
    ini.setValue(QStringLiteral("scroll/cropSidebars"), s.scrollCropSidebars);
    ini.setValue(QStringLiteral("scroll/autoToTop"), s.scrollAutoToTop);
    ini.setValue(QStringLiteral("scroll/autoStop"), s.scrollAutoStop);

    ini.setValue(QStringLiteral("translate/provider"), s.translateProvider);
    ini.setValue(QStringLiteral("translate/serviceName"), s.translateServiceName);
    ini.setValue(QStringLiteral("translate/displayMode"), s.translateDisplayMode);
    ini.setValue(QStringLiteral("translate/apiUrl"), s.translateApiUrl);
    ini.setValue(QStringLiteral("translate/apiKey"), s.translateApiKey);
    ini.setValue(QStringLiteral("translate/model"), s.translateModel);
    ini.setValue(QStringLiteral("translate/customModel"), s.translateCustomModelEnabled);
    ini.setValue(QStringLiteral("translate/appId"), s.translateAppId);
    ini.setValue(QStringLiteral("translate/targetLang"), s.translateTargetLang);
    ini.setValue(QStringLiteral("translate/temperature"), s.translateTemperature);
    ini.setValue(QStringLiteral("translate/topP"), s.translateTopP);
    ini.setValue(QStringLiteral("translate/maxTokens"), s.translateMaxTokens);
    ini.setValue(QStringLiteral("translate/thinkingLevel"), s.translateThinkingLevel);
    ini.setValue(QStringLiteral("translate/timeoutSec"), s.translateTimeoutSec);
    ini.setValue(QStringLiteral("translate/maxRps"), s.translateMaxRps);
    ini.setValue(QStringLiteral("translate/promptPreset"), s.translatePromptPreset);
    ini.setValue(QStringLiteral("translate/systemPrompt"), s.translateSystemPrompt);
    ini.setValue(QStringLiteral("translate/userPrompt"), s.translateUserPrompt);
    ini.setValue(QStringLiteral("translate/customPrompt"), s.translateCustomPrompt);
    ini.setValue(QStringLiteral("translate/extraBody"), s.translateExtraBody);
    ini.setValue(QStringLiteral("translate/extraHeaders"), s.translateExtraHeaders);
    ini.setValue(QStringLiteral("translate/customBody"), s.translateCustomBody);
    ini.setValue(QStringLiteral("translate/customResultPath"), s.translateCustomResultPath);
    ini.setValue(QStringLiteral("translate/customAuthHeader"), s.translateCustomAuthHeader);

    ini.setValue(QStringLiteral("update/autoCheck"), s.autoCheckUpdates);
    ini.setValue(QStringLiteral("update/suppressPrompts"), s.suppressUpdatePrompts);
    ini.setValue(QStringLiteral("update/mirrorMode"), s.updateMirrorMode);
    ini.setValue(QStringLiteral("update/ignoredVersion"), s.ignoredUpdateVersion);
    ini.setValue(QStringLiteral("update/lastSeenVersion"), s.lastSeenVersion);
    ini.sync();
    // Protect stored translate/apiKey from being world-readable on Unix/macOS.
    QFile::setPermissions(filePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

bool syncPlatformAutostart(bool enabled, bool elevated, QString* statusNoteOut) {
    return setAutostartEnabled(enabled, elevated, statusNoteOut);
}
