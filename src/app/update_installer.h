#pragma once

#include <QMetaType>
#include <QString>
#include <QtGlobal>
#include <functional>

namespace update_installer {

enum class InstallOutcome {
    ScheduledRelaunch,
    ManualFallback,
    Failed
};

struct InstallResult {
    InstallOutcome outcome = InstallOutcome::Failed;
    QString message;
    QString manualFilePath;
};

QString stagingDir();
QString describeAutoUpdateMode(const QString& assetName);
QString findExtractedRoot(const QString& extractDir, const QString& markerRelPath);
QString copyAssetToDownloads(const QString& srcFilePath, const QString& suggestedName = {});
void openManualTarget(const QString& filePath);

InstallResult prepareAndApplyUpdate(
    const QString& downloadedFilePath,
    const QString& assetName,
    const std::function<void(const QString&)>& onStatus = {});

#ifdef Q_OS_WIN
bool extractPortableZip(const QString& zipPath, const QString& extractDir, QString* errorOut = nullptr);
QString buildWindowsSetupScript(
    qint64 oldPid,
    const QString& setupPath,
    const QString& exePath,
    const QString& stageDir,
    const QString& fallbackDownloadPath);
QString buildWindowsPortableScript(
    qint64 oldPid,
    const QString& srcRoot,
    const QString& appDir,
    const QString& exePath,
    const QString& stageDir,
    const QString& fallbackZipPath);
#endif

}  // namespace update_installer

Q_DECLARE_METATYPE(update_installer::InstallResult)
