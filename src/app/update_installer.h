#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>
#include <functional>
#include <optional>

namespace update_installer {

enum class InstallOutcome {
    ScheduledRelaunch,
    PkgReady,
    ManualFallback,
    Failed
};

struct InstallResult {
    InstallOutcome outcome = InstallOutcome::Failed;
    QString message;
    QString manualFilePath;
};

struct CacheMeta {
    QString version;
    QString assetName;
    qint64 size = 0;
    QString sha256;
};

struct CachedPackageItem {
    QString filePath;
    QString fileName;
    qint64 size = 0;
};

inline constexpr char kCacheMetaFileName[] = "cache_meta.json";

QString stagingDir();
QString defaultUpdateCacheDir();
QString describeAutoUpdateMode(const QString& assetName);
QString findExtractedRoot(const QString& extractDir, const QString& markerRelPath);
QString copyAssetToDownloads(const QString& srcFilePath, const QString& suggestedName = {});
void openManualTarget(const QString& filePath);

bool hasValidPkgHeader(const QString& filePath);
bool atomicRenameFile(const QString& srcPath, const QString& dstPath);
std::optional<CacheMeta> readCacheMeta(const QString& cacheDir);
bool writeCacheMeta(const CacheMeta& meta, const QString& cacheDir);
QString packageVersionFromFilename(const QString& fileName);
QString findCachedPackage(
    const QString& version,
    const QString& assetName,
    qint64 expectedSize = 0,
    const QString& expectedSha256 = {},
    const QString& cacheDirOverride = {});
QVector<CachedPackageItem> findSpentPackages(
    const QString& currentVersion,
    const QString& cacheDirOverride = {});
qint64 deletePackageFiles(
    const QStringList& filePaths,
    const QString& cacheDirOverride = {});
void cleanupObsoleteCache(
    const QString& keepVersion,
    const QString& currentVersion,
    bool preserveSpentPackages = false,
    const QString& cacheDirOverride = {});

bool clearQuarantineAttribute(const QString& filePath);
bool openWithInstallerApp(const QString& pkgPath);
bool revealInFinder(const QStringList& filePaths);

QString pendingUpdatedVersion();
void setPendingUpdatedVersion(const QString& version);
void clearPendingUpdatedVersion();

QStringList dismissedCleanupPackageNames();
void setDismissedCleanupPackageNames(const QStringList& names);
void clearDismissedCleanupPackageNames();

void dismissBlockingModalsForTermination();

InstallResult prepareAndApplyUpdate(
    const QString& downloadedFilePath,
    const QString& assetName,
    const std::function<void(const QString&)>& onStatus = {},
    const QString& targetVersion = {});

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
