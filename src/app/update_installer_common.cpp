#include "app/update_installer.h"

#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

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
        return QStringLiteral("更新方式：应用内自动替换并重启（macOS）");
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

}  // namespace update_installer
