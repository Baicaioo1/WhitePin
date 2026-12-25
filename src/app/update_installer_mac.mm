#include "app/update_installer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStringList>

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

namespace update_installer {
namespace {

NSString* const kPendingUpdatedKey = @"pendingJustUpdatedVersion";
NSString* const kDismissedCleanupKey = @"dismissedCleanupPkgNames";

QString bundleIdentifierOrDefault() {
    @autoreleasepool {
        NSString* bid = [[NSBundle mainBundle] bundleIdentifier];
        if ([bid isKindOfClass:[NSString class]] && [bid length] > 0) {
            return QString::fromNSString(bid);
        }
    }
    return QStringLiteral("local.baicai.whitepin");
}

}  // namespace

QString defaultUpdateCacheDir() {
    QString baseDir;
    @autoreleasepool {
        NSArray<NSString*>* dirs =
            NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES);
        if ([dirs count] > 0) {
            baseDir = QString::fromNSString(dirs.firstObject);
        }
    }
    if (baseDir.isEmpty()) {
        baseDir = QDir::homePath() + QStringLiteral("/Library/Caches");
    }
    const QString updatesDir = QDir::cleanPath(
        QDir(baseDir).filePath(bundleIdentifierOrDefault() + QStringLiteral("/Updates")));
    QDir().mkpath(updatesDir);
    return updatesDir;
}

bool clearQuarantineAttribute(const QString& filePath) {
    if (filePath.isEmpty() || !QFileInfo::exists(filePath)) {
        return false;
    }
    QProcess proc;
    proc.start(QStringLiteral("/usr/bin/xattr"), {QStringLiteral("-d"), QStringLiteral("com.apple.quarantine"), filePath});
    if (!proc.waitForFinished(10000)) {
        proc.kill();
        return false;
    }
    return true;
}

bool openWithInstallerApp(const QString& pkgPath) {
    const QFileInfo fi(pkgPath);
    if (!fi.exists() || !fi.isFile()) {
        return false;
    }
    @autoreleasepool {
        NSURL* pkgUrl = [NSURL fileURLWithPath:fi.absoluteFilePath().toNSString()];
        NSString* installerPath = @"/System/Library/CoreServices/Installer.app";
        if ([[NSFileManager defaultManager] fileExistsAtPath:installerPath]) {
            NSURL* installerUrl = [NSURL fileURLWithPath:installerPath];
            NSWorkspaceOpenConfiguration* cfg = [NSWorkspaceOpenConfiguration configuration];
            cfg.activates = YES;
            [[NSWorkspace sharedWorkspace] openURLs:@[pkgUrl]
                               withApplicationAtURL:installerUrl
                                      configuration:cfg
                                  completionHandler:nil];
            return true;
        }
        return [[NSWorkspace sharedWorkspace] openURL:pkgUrl] == YES;
    }
}

bool revealInFinder(const QStringList& filePaths) {
    @autoreleasepool {
        NSMutableArray<NSURL*>* urls = [NSMutableArray array];
        for (const QString& path : filePaths) {
            const QFileInfo fi(path);
            if (fi.exists()) {
                [urls addObject:[NSURL fileURLWithPath:fi.absoluteFilePath().toNSString()]];
            }
        }
        if ([urls count] == 0) {
            return false;
        }
        [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:urls];
        return true;
    }
}

QString pendingUpdatedVersion() {
    @autoreleasepool {
        NSString* val = [[NSUserDefaults standardUserDefaults] stringForKey:kPendingUpdatedKey];
        if ([val isKindOfClass:[NSString class]]) {
            return QString::fromNSString(val).trimmed();
        }
    }
    return {};
}

void setPendingUpdatedVersion(const QString& version) {
    const QString clean = version.trimmed();
    if (clean.isEmpty()) return;
    @autoreleasepool {
        NSUserDefaults* ud = [NSUserDefaults standardUserDefaults];
        [ud setObject:clean.toNSString() forKey:kPendingUpdatedKey];
        [ud synchronize];
    }
}

void clearPendingUpdatedVersion() {
    @autoreleasepool {
        NSUserDefaults* ud = [NSUserDefaults standardUserDefaults];
        [ud removeObjectForKey:kPendingUpdatedKey];
        [ud synchronize];
    }
}

QStringList dismissedCleanupPackageNames() {
    QStringList out;
    @autoreleasepool {
        NSArray* arr = [[NSUserDefaults standardUserDefaults] stringArrayForKey:kDismissedCleanupKey];
        if ([arr isKindOfClass:[NSArray class]]) {
            for (id item in arr) {
                if ([item isKindOfClass:[NSString class]]) {
                    out.push_back(QString::fromNSString(item));
                }
            }
        }
    }
    return out;
}

void setDismissedCleanupPackageNames(const QStringList& names) {
    @autoreleasepool {
        NSMutableArray<NSString*>* arr = [NSMutableArray arrayWithCapacity:static_cast<NSUInteger>(names.size())];
        for (const QString& name : names) {
            [arr addObject:name.toNSString()];
        }
        NSUserDefaults* ud = [NSUserDefaults standardUserDefaults];
        [ud setObject:arr forKey:kDismissedCleanupKey];
        [ud synchronize];
    }
}

void clearDismissedCleanupPackageNames() {
    @autoreleasepool {
        NSUserDefaults* ud = [NSUserDefaults standardUserDefaults];
        [ud removeObjectForKey:kDismissedCleanupKey];
        [ud synchronize];
    }
}

void dismissBlockingModalsForTermination() {
    @autoreleasepool {
        [[NSUserDefaults standardUserDefaults] synchronize];
        if (NSApp == nil) return;
        if ([NSApp modalWindow] != nil) {
            [NSApp abortModal];
        }
        for (NSWindow* win in [NSApp windows]) {
            for (NSWindow* sheet in [win sheets]) {
                [win endSheet:sheet returnCode:NSModalResponseCancel];
                [sheet orderOut:nil];
            }
            NSWindow* attached = [win attachedSheet];
            if (attached != nil) {
                [win endSheet:attached returnCode:NSModalResponseCancel];
                [attached orderOut:nil];
            }
        }
    }
}

InstallResult prepareAndApplyUpdate(
    const QString& downloadedFilePath,
    const QString& assetName,
    const std::function<void(const QString&)>& onStatus,
    const QString& targetVersion) {
    InstallResult result;
    const QFileInfo fi(downloadedFilePath);
    const QString fallbackName = assetName.isEmpty() ? fi.fileName() : assetName;

    if (!downloadedFilePath.endsWith(QLatin1String(".pkg"), Qt::CaseInsensitive)) {
        result.outcome = InstallOutcome::ManualFallback;
        result.manualFilePath = fi.absoluteFilePath();
        result.message = QStringLiteral("已下载安装包，请打开并按提示完成安装。");
        return result;
    }

    if (onStatus) onStatus(QStringLiteral("正在校验安装包并移除系统隔离属性…"));
    if (!fi.exists() || !fi.isFile() || fi.size() < 64 || !hasValidPkgHeader(downloadedFilePath)) {
        QFile::remove(downloadedFilePath);
        result.outcome = InstallOutcome::Failed;
        result.message = QStringLiteral("安装包校验失败（文件损坏或非有效 .pkg），请重试下载或前往发布页手动下载。");
        return result;
    }

    clearQuarantineAttribute(downloadedFilePath);

    QString resolvedVersion = targetVersion.trimmed();
    if (resolvedVersion.isEmpty()) {
        resolvedVersion = packageVersionFromFilename(fallbackName);
    }
    if (!resolvedVersion.isEmpty()) {
        setPendingUpdatedVersion(resolvedVersion);
    }

    result.outcome = InstallOutcome::PkgReady;
    result.manualFilePath = QDir::cleanPath(fi.absoluteFilePath());
    const QString verTag = resolvedVersion.isEmpty() ? QString() : QStringLiteral(" v%1").arg(resolvedVersion);
    result.message = QStringLiteral(
        "WhitePin%1 安装包已下载并完成校验，已为您打开系统「安装器」。请按提示完成安装，随后重新打开 WhitePin 即可生效。"
        "安装完成后可点击「删除安装包」清理缓存，或在下次启动新版本时按提示一键删除。").arg(verTag);
    return result;
}

}  // namespace update_installer
