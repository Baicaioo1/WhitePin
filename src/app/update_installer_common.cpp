#include "app/update_installer.h"

#include "app/updater.h"

#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>
#include <cstdio>

namespace update_installer {

QString stagingDir() {
    const QString dir = QDir(QDir::tempPath()).filePath(QStringLiteral("WhitePinUpdate"));
    QDir().mkpath(dir);
    return QDir::cleanPath(dir);
}

QString describeAutoUpdateMode(const QString& assetName) {
    if (assetName.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) {
        return QStringLiteral("更新方式：应用内静默安装并自动重启（安装版）");
    }
    if (assetName.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive)) {
        return QStringLiteral("更新方式：应用内自动替换更新并重启（便携版）");
    }
    if (assetName.endsWith(QLatin1String(".pkg"), Qt::CaseInsensitive)) {
        return QStringLiteral("更新方式：下载 .pkg 至专属缓存并调用系统安装器（macOS）");
    }
    if (assetName.endsWith(QLatin1String(".dmg"), Qt::CaseInsensitive)) {
        return QStringLiteral("更新方式：下载磁盘映像后手动拖入应用程序（DMG）");
    }
    return QStringLiteral("更新方式：应用内下载并更新");
}

QString findExtractedRoot(const QString& extractDir, const QString& markerRelPath) {
    if (extractDir.isEmpty() || markerRelPath.isEmpty()) {
        return {};
    }
    QString cleanMarker = markerRelPath;
    while (cleanMarker.startsWith(QLatin1Char('/')) || cleanMarker.startsWith(QLatin1Char('\\'))) {
        cleanMarker.remove(0, 1);
    }
    const QDir base(extractDir);
    if (!base.exists()) {
        return {};
    }
    if (QFileInfo::exists(base.filePath(cleanMarker))) {
        return QDir::cleanPath(base.absolutePath());
    }

    const QFileInfoList subDirs = base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (subDirs.size() == 1) {
        const QString candidate = subDirs.first().absoluteFilePath();
        if (QFileInfo::exists(QDir(candidate).filePath(cleanMarker))) {
            return QDir::cleanPath(candidate);
        }
    }

    const QString rootClean = QDir::cleanPath(base.absolutePath());
    QDirIterator it(rootClean, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString dirPath = QDir::cleanPath(it.next());
        QString rel = dirPath.mid(rootClean.size());
        while (rel.startsWith(QLatin1Char('/')) || rel.startsWith(QLatin1Char('\\'))) {
            rel.remove(0, 1);
        }
        const int depth = rel.isEmpty() ? 0 : (rel.count(QLatin1Char('/')) + rel.count(QLatin1Char('\\')) + 1);
        if (depth <= 4 && QFileInfo::exists(QDir(dirPath).filePath(cleanMarker))) {
            return dirPath;
        }
    }
    return {};
}

QString copyAssetToDownloads(const QString& srcFilePath, const QString& suggestedName) {
    QString dlDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dlDir.isEmpty()) {
        dlDir = QDir::tempPath();
    }
    QDir().mkpath(dlDir);

    QString name = QFileInfo(suggestedName).fileName();
    if (name.isEmpty()) {
        name = QFileInfo(srcFilePath).fileName();
    }
    if (name.isEmpty()) {
        name = QStringLiteral("WhitePin_update.bin");
    }

    const QString dest = QDir::cleanPath(QDir(dlDir).filePath(name));
    const QString srcClean = QDir::cleanPath(QFileInfo(srcFilePath).absoluteFilePath());
    if (srcClean == dest) {
        return dest;
    }
    if (QFileInfo::exists(dest)) {
        QFile::remove(dest);
    }
    if (QFile::copy(srcFilePath, dest)) {
        return dest;
    }
    return srcFilePath;
}

void openManualTarget(const QString& filePath) {
    if (filePath.isEmpty()) return;
    const QFileInfo fi(filePath);
#ifdef Q_OS_WIN
    if (fi.exists()) {
        if (fi.suffix().compare(QLatin1String("exe"), Qt::CaseInsensitive) == 0 &&
            QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()))) {
            return;
        }
        if (QProcess::startDetached(
                QStringLiteral("explorer.exe"),
                {QStringLiteral("/select,") + QDir::toNativeSeparators(fi.absoluteFilePath())})) {
            return;
        }
    }
#elif defined(Q_OS_MACOS)
    if (fi.exists()) {
        if ((fi.suffix().compare(QLatin1String("pkg"), Qt::CaseInsensitive) == 0 ||
             fi.suffix().compare(QLatin1String("dmg"), Qt::CaseInsensitive) == 0) &&
            QProcess::startDetached(QStringLiteral("/usr/bin/open"), {fi.absoluteFilePath()})) {
            return;
        }
        if (QProcess::startDetached(
                QStringLiteral("/usr/bin/open"),
                {QStringLiteral("-R"), fi.absoluteFilePath()})) {
            return;
        }
    }
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absolutePath()));
}

bool hasValidPkgHeader(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray head = f.read(4);
    return head.size() == 4 && head == QByteArrayLiteral("xar!");
}

bool atomicRenameFile(const QString& srcPath, const QString& dstPath) {
    if (srcPath.isEmpty() || dstPath.isEmpty()) {
        return false;
    }
#ifdef Q_OS_WIN
    if (QFileInfo::exists(dstPath)) {
        QFile::remove(dstPath);
    }
    return QFile::rename(srcPath, dstPath);
#else
    const QByteArray srcEnc = QFile::encodeName(srcPath);
    const QByteArray dstEnc = QFile::encodeName(dstPath);
    return ::rename(srcEnc.constData(), dstEnc.constData()) == 0;
#endif
}

std::optional<CacheMeta> readCacheMeta(const QString& cacheDir) {
    if (cacheDir.isEmpty()) return std::nullopt;
    const QString metaPath = QDir(cacheDir).filePath(QString::fromLatin1(kCacheMetaFileName));
    QFile f(metaPath);
    if (!f.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::nullopt;
    }
    const QJsonObject obj = doc.object();
    CacheMeta meta;
    meta.version = obj.value(QStringLiteral("version")).toString().trimmed();
    meta.assetName = QFileInfo(obj.value(QStringLiteral("assetName")).toString().trimmed()).fileName();
    meta.size = static_cast<qint64>(obj.value(QStringLiteral("size")).toDouble(0.0));
    meta.sha256 = updater_util::normalizeSha256Hex(obj.value(QStringLiteral("sha256")).toString());
    if (meta.version.isEmpty() || meta.assetName.isEmpty() || meta.size <= 0) {
        return std::nullopt;
    }
    return meta;
}

bool writeCacheMeta(const CacheMeta& meta, const QString& cacheDir) {
    if (cacheDir.isEmpty() || meta.version.isEmpty() || meta.assetName.isEmpty() || meta.size <= 0) {
        return false;
    }
    QDir().mkpath(cacheDir);
    const QString metaPath = QDir(cacheDir).filePath(QString::fromLatin1(kCacheMetaFileName));
    const QString tmpPath = metaPath + QStringLiteral(".tmp");

    QJsonObject obj;
    obj.insert(QStringLiteral("version"), meta.version);
    obj.insert(QStringLiteral("assetName"), QFileInfo(meta.assetName).fileName());
    obj.insert(QStringLiteral("size"), static_cast<double>(meta.size));
    obj.insert(QStringLiteral("sha256"), updater_util::normalizeSha256Hex(meta.sha256));

    QFile f(tmpPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const qint64 wrote = f.write(payload);
    f.flush();
    f.close();
    if (wrote != payload.size()) {
        QFile::remove(tmpPath);
        return false;
    }
    if (!atomicRenameFile(tmpPath, metaPath)) {
        QFile::remove(tmpPath);
        return false;
    }
    return true;
}

QString packageVersionFromFilename(const QString& fileName) {
    static const QRegularExpression re(
        QStringLiteral("^WhitePin-v?([0-9]+(?:\\.[0-9]+)*)-"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = re.match(QFileInfo(fileName).fileName());
    return m.hasMatch() ? m.captured(1) : QString();
}

QString findCachedPackage(
    const QString& version,
    const QString& assetName,
    qint64 expectedSize,
    const QString& expectedSha256,
    const QString& cacheDirOverride) {
    const QString dir = cacheDirOverride.isEmpty() ? defaultUpdateCacheDir() : cacheDirOverride;
    const QString safeName = QFileInfo(assetName).fileName();
    if (dir.isEmpty() || version.isEmpty() || safeName.isEmpty()) {
        return {};
    }
    const std::optional<CacheMeta> meta = readCacheMeta(dir);
    if (!meta.has_value() || meta->version != version || meta->assetName != safeName) {
        return {};
    }

    const QString dest = QDir(dir).filePath(safeName);
    const QFileInfo fi(dest);
    if (!fi.exists() || !fi.isFile()) {
        return {};
    }
    const qint64 actualSize = fi.size();
    if (actualSize <= 0 || actualSize != meta->size) {
        return {};
    }
    if (expectedSize > 0 && actualSize != expectedSize) {
        return {};
    }
    const QString metaSha = updater_util::normalizeSha256Hex(meta->sha256);
    const QString expSha = updater_util::normalizeSha256Hex(expectedSha256);
    if (metaSha.isEmpty() || (!expSha.isEmpty() && metaSha != expSha)) {
        return {};
    }
    if (!hasValidPkgHeader(dest)) {
        return {};
    }
    const QString actualSha = updater_util::computeFileSha256(dest);
    if (actualSha.isEmpty() || actualSha != metaSha || (!expSha.isEmpty() && actualSha != expSha)) {
        return {};
    }
    return QDir::cleanPath(dest);
}

QVector<CachedPackageItem> findSpentPackages(
    const QString& currentVersion,
    const QString& cacheDirOverride) {
    QVector<CachedPackageItem> items;
    const QString dirPath = cacheDirOverride.isEmpty() ? defaultUpdateCacheDir() : cacheDirOverride;
    const QDir dir(dirPath);
    if (dirPath.isEmpty() || !dir.exists() || currentVersion.isEmpty()) {
        return items;
    }

    const std::optional<CacheMeta> meta = readCacheMeta(dirPath);
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : entries) {
        if (fi.suffix().compare(QLatin1String("pkg"), Qt::CaseInsensitive) != 0) {
            continue;
        }
        const QString name = fi.fileName();
        bool isSpent = false;
        if (meta.has_value() && meta->assetName == name) {
            isSpent = !updater_util::isNewerVersion(meta->version, currentVersion);
        } else {
            const QString fileVer = packageVersionFromFilename(name);
            if (!fileVer.isEmpty()) {
                isSpent = !updater_util::isNewerVersion(fileVer, currentVersion);
            }
        }
        if (isSpent && fi.size() > 0) {
            items.push_back(CachedPackageItem{
                QDir::cleanPath(fi.absoluteFilePath()),
                name,
                fi.size()});
        }
    }
    std::sort(items.begin(), items.end(), [](const CachedPackageItem& a, const CachedPackageItem& b) {
        return a.fileName < b.fileName;
    });
    return items;
}

qint64 deletePackageFiles(const QStringList& filePaths, const QString& cacheDirOverride) {
    const QString dirPath = cacheDirOverride.isEmpty() ? defaultUpdateCacheDir() : cacheDirOverride;
    qint64 freed = 0;
    QSet<QString> removedNames;

    for (const QString& rawPath : filePaths) {
        if (rawPath.isEmpty()) continue;
        const QString partPath = rawPath + QStringLiteral(".part");
        const QFileInfo partFi(partPath);
        if (partFi.exists() && partFi.isFile()) {
            const qint64 sz = partFi.size();
            if (QFile::remove(partPath)) {
                freed += std::max<qint64>(0, sz);
            }
        }
        const QFileInfo fi(rawPath);
        if (fi.exists() && fi.isFile()) {
            const qint64 sz = fi.size();
            if (QFile::remove(rawPath)) {
                freed += std::max<qint64>(0, sz);
                removedNames.insert(fi.fileName());
            }
        }
    }

    if (!dirPath.isEmpty()) {
        const std::optional<CacheMeta> meta = readCacheMeta(dirPath);
        if (meta.has_value()) {
            const QString target = QDir(dirPath).filePath(meta->assetName);
            if (removedNames.contains(meta->assetName) || !QFileInfo::exists(target)) {
                QFile::remove(QDir(dirPath).filePath(QString::fromLatin1(kCacheMetaFileName)));
                QFile::remove(QDir(dirPath).filePath(QString::fromLatin1(kCacheMetaFileName) + QStringLiteral(".tmp")));
            }
        }
    }
    return freed;
}

void cleanupObsoleteCache(
    const QString& keepVersion,
    const QString& currentVersion,
    bool preserveSpentPackages,
    const QString& cacheDirOverride) {
    const QString dirPath = cacheDirOverride.isEmpty() ? defaultUpdateCacheDir() : cacheDirOverride;
    const QDir dir(dirPath);
    if (dirPath.isEmpty() || !dir.exists()) {
        return;
    }

    const QString metaName = QString::fromLatin1(kCacheMetaFileName);
    const std::optional<CacheMeta> meta = readCacheMeta(dirPath);
    QSet<QString> keepNames;
    QString keepVerPrefix;

    if (!keepVersion.isEmpty()) {
        keepVerPrefix = QStringLiteral("WhitePin-v%1-").arg(keepVersion);
        if (meta.has_value() && meta->version == keepVersion) {
            keepNames.insert(meta->assetName);
            keepNames.insert(meta->assetName + QStringLiteral(".part"));
            keepNames.insert(metaName);
        }
    } else if (!currentVersion.isEmpty()) {
        if (meta.has_value() && updater_util::isNewerVersion(meta->version, currentVersion)) {
            keepNames.insert(meta->assetName);
            keepNames.insert(meta->assetName + QStringLiteral(".part"));
            keepNames.insert(metaName);
        }
        if (preserveSpentPackages) {
            const QVector<CachedPackageItem> spent = findSpentPackages(currentVersion, dirPath);
            for (const CachedPackageItem& item : spent) {
                keepNames.insert(item.fileName);
            }
            if (meta.has_value() && keepNames.contains(meta->assetName)) {
                keepNames.insert(metaName);
            }
        }
    } else {
        return;
    }

    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : entries) {
        const QString name = fi.fileName();
        if (keepNames.contains(name)) {
            continue;
        }
        if (!keepVerPrefix.isEmpty() && !meta.has_value() &&
            name.startsWith(keepVerPrefix, Qt::CaseInsensitive) &&
            name.endsWith(QLatin1String(".part"), Qt::CaseInsensitive)) {
            continue;
        }
        if (fi.isDir()) {
            QDir(fi.absoluteFilePath()).removeRecursively();
        } else {
            QFile::remove(fi.absoluteFilePath());
        }
    }
}

#ifndef Q_OS_MACOS
QString defaultUpdateCacheDir() {
    return stagingDir();
}

bool clearQuarantineAttribute(const QString&) {
    return true;
}

bool openWithInstallerApp(const QString& pkgPath) {
    openManualTarget(pkgPath);
    return true;
}

bool revealInFinder(const QStringList& filePaths) {
    if (filePaths.isEmpty()) return false;
    openManualTarget(filePaths.first());
    return true;
}

QString pendingUpdatedVersion() {
    QSettings s(QStringLiteral("WhitePin"), QStringLiteral("WhitePinUpdateState"));
    return s.value(QStringLiteral("pendingJustUpdatedVersion")).toString().trimmed();
}

void setPendingUpdatedVersion(const QString& version) {
    QSettings s(QStringLiteral("WhitePin"), QStringLiteral("WhitePinUpdateState"));
    s.setValue(QStringLiteral("pendingJustUpdatedVersion"), version.trimmed());
    s.sync();
}

void clearPendingUpdatedVersion() {
    QSettings s(QStringLiteral("WhitePin"), QStringLiteral("WhitePinUpdateState"));
    s.remove(QStringLiteral("pendingJustUpdatedVersion"));
    s.sync();
}

QStringList dismissedCleanupPackageNames() {
    QSettings s(QStringLiteral("WhitePin"), QStringLiteral("WhitePinUpdateState"));
    return s.value(QStringLiteral("dismissedCleanupPkgNames")).toStringList();
}

void setDismissedCleanupPackageNames(const QStringList& names) {
    QSettings s(QStringLiteral("WhitePin"), QStringLiteral("WhitePinUpdateState"));
    s.setValue(QStringLiteral("dismissedCleanupPkgNames"), names);
    s.sync();
}

void clearDismissedCleanupPackageNames() {
    QSettings s(QStringLiteral("WhitePin"), QStringLiteral("WhitePinUpdateState"));
    s.remove(QStringLiteral("dismissedCleanupPkgNames"));
    s.sync();
}

void dismissBlockingModalsForTermination() {}
#endif

}  // namespace update_installer
