#include "app/update_installer.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>

#import <Foundation/Foundation.h>
#include <unistd.h>

namespace update_installer {
namespace {

QString shellSingleQuote(const QString& value) {
    QString out = value;
    out.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

QString appleScriptEscape(const QString& value) {
    QString out = value;
    out.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    out.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return out;
}

bool writeExecutableScript(const QString& path, const QString& scriptText) {
    const QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return false;
    }
    const QByteArray bytes = scriptText.toUtf8();
    const qint64 wrote = f.write(bytes);
    f.flush();
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    f.close();
    return wrote == bytes.size();
}

void appendUpdateLog(const QString& logPath, const QString& line) {
    QDir().mkpath(QFileInfo(logPath).absolutePath());
    QFile f(logPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        const QString ts = QDateTime::currentDateTime().toString(Qt::ISODate);
        f.write(QStringLiteral("[%1] %2\n").arg(ts, line).toUtf8());
        f.flush();
        f.close();
    }
}

QString currentAppBundlePath() {
    @autoreleasepool {
        NSURL* bundleUrl = [[NSBundle mainBundle] bundleURL];
        NSURL* stdUrl = bundleUrl ? [bundleUrl URLByStandardizingPath] : nil;
        NSString* path = stdUrl ? [stdUrl path] : nil;
        return path ? QString::fromNSString(path) : QString();
    }
}

QString readBundleShortVersionFromDisk(const QString& appBundlePath) {
    // Always read Info.plist directly from disk so NSBundle's cached value never masks an un-replaced app.
    const QString plistPath = QDir(appBundlePath).filePath(QStringLiteral("Contents/Info.plist"));
    if (!QFileInfo::exists(plistPath)) {
        return {};
    }
    @autoreleasepool {
        NSDictionary* info = [NSDictionary dictionaryWithContentsOfFile:plistPath.toNSString()];
        if (![info isKindOfClass:[NSDictionary class]]) {
            return {};
        }
        NSString* ver = info[@"CFBundleShortVersionString"];
        return [ver isKindOfClass:[NSString class]] ? QString::fromNSString(ver).trimmed() : QString();
    }
}

bool canProbeWriteDirectory(const QString& dirPath) {
    const QDir dir(dirPath);
    if (!dir.exists()) return false;
    const QString probePath = dir.filePath(
        QStringLiteral(".whitepin_upd_probe_%1.tmp").arg(QCoreApplication::applicationPid()));
    QFile f(probePath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const qint64 wrote = f.write("1", 1);
    f.flush();
    f.close();
    const bool removed = QFile::remove(probePath);
    return wrote == 1 && removed;
}

QString extractAndValidateAppFromPkg(
    const QString& pkgPath,
    const QString& stageDir,
    QString* extractedVersionOut,
    QString* errorOut) {
    if (extractedVersionOut) extractedVersionOut->clear();
    const QString expanded = QDir(stageDir).filePath(QStringLiteral("expanded"));
    QDir(expanded).removeRecursively();

    QProcess pkgProc;
    pkgProc.start(QStringLiteral("/usr/sbin/pkgutil"), {QStringLiteral("--expand-full"), pkgPath, expanded});
    if (!pkgProc.waitForFinished(60000) || pkgProc.exitStatus() != QProcess::NormalExit || pkgProc.exitCode() != 0) {
        if (errorOut) {
            const QString errTxt = QString::fromUtf8(pkgProc.readAllStandardError()).trimmed();
            *errorOut = errTxt.isEmpty() ? QStringLiteral("解压安装包失败") : QStringLiteral("解压安装包失败：%1").arg(errTxt);
        }
        return {};
    }

    QString foundApp;
    QString foundVersion;
    QDirIterator it(expanded, {QStringLiteral("WhitePin.app")}, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString cand = it.next();
        const QString binPath = QDir(cand).filePath(QStringLiteral("Contents/MacOS/WhitePin"));
        const QString plistPath = QDir(cand).filePath(QStringLiteral("Contents/Info.plist"));
        if (!QFileInfo::exists(binPath) || !QFileInfo::exists(plistPath)) {
            continue;
        }
        @autoreleasepool {
            NSDictionary* info = [NSDictionary dictionaryWithContentsOfFile:plistPath.toNSString()];
            NSString* bid = [info isKindOfClass:[NSDictionary class]] ? info[@"CFBundleIdentifier"] : nil;
            if ([bid isKindOfClass:[NSString class]] && [bid isEqualToString:@"local.baicai.whitepin"]) {
                foundApp = QDir::cleanPath(cand);
                NSString* ver = info[@"CFBundleShortVersionString"];
                if ([ver isKindOfClass:[NSString class]]) {
                    foundVersion = QString::fromNSString(ver).trimmed();
                }
                break;
            }
        }
    }

    if (foundApp.isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("安装包校验失败：未找到有效的 WhitePin.app");
        }
        return {};
    }

    QProcess signProc;
    signProc.start(QStringLiteral("/usr/bin/codesign"), {QStringLiteral("--verify"), QStringLiteral("--deep"), QStringLiteral("--strict"), foundApp});
    if (!signProc.waitForFinished(30000) || signProc.exitStatus() != QProcess::NormalExit || signProc.exitCode() != 0) {
        if (errorOut) {
            const QString errTxt = QString::fromUtf8(signProc.readAllStandardError()).trimmed();
            *errorOut = errTxt.isEmpty()
                ? QStringLiteral("新版应用代码签名校验失败，已中止安装")
                : QStringLiteral("新版应用代码签名校验失败：%1").arg(errTxt);
        }
        return {};
    }

    QProcess::execute(QStringLiteral("/usr/bin/xattr"), {QStringLiteral("-dr"), QStringLiteral("com.apple.quarantine"), foundApp});
    if (extractedVersionOut) *extractedVersionOut = foundVersion;
    return foundApp;
}

QString buildSynchronousReplaceScript(
    const QString& newApp,
    const QString& targetApp,
    const QString& stagedNew,
    const QString& backupApp,
    const QString& appDataDir,
    qint64 uid,
    bool runChown) {
    return QStringLiteral(
        "#!/bin/sh\n"
        "NEW_APP=%1\n"
        "TARGET=%2\n"
        "STAGED_NEW=%3\n"
        "BACKUP=%4\n"
        "APPDATA=%5\n"
        "USER_ID=%6\n"
        "RUN_CHOWN=%7\n"
        "if [ -f \"$TARGET/Contents/MacOS/whitepin.ini\" ] && [ ! -f \"$APPDATA/whitepin.ini\" ]; then\n"
        "  mkdir -p \"$APPDATA\" 2>/dev/null || true\n"
        "  cp \"$TARGET/Contents/MacOS/whitepin.ini\" \"$APPDATA/whitepin.ini\" 2>/dev/null || true\n"
        "  if [ \"$RUN_CHOWN\" = \"1\" ]; then chown \"$USER_ID\" \"$APPDATA\" \"$APPDATA/whitepin.ini\" 2>/dev/null || true; fi\n"
        "fi\n"
        "rm -rf \"$STAGED_NEW\" \"$BACKUP\" 2>/dev/null || true\n"
        "if ! /usr/bin/ditto \"$NEW_APP\" \"$STAGED_NEW\"; then\n"
        "  rm -rf \"$STAGED_NEW\" 2>/dev/null || true\n"
        "  echo \"[WhitePin Update] ditto staging failed\"\n"
        "  exit 1\n"
        "fi\n"
        "if [ ! -x \"$STAGED_NEW/Contents/MacOS/WhitePin\" ] || [ ! -f \"$STAGED_NEW/Contents/Info.plist\" ]; then\n"
        "  rm -rf \"$STAGED_NEW\" 2>/dev/null || true\n"
        "  echo \"[WhitePin Update] staged bundle invalid\"\n"
        "  exit 1\n"
        "fi\n"
        "if [ -d \"$TARGET\" ]; then\n"
        "  if ! mv \"$TARGET\" \"$BACKUP\"; then\n"
        "    rm -rf \"$STAGED_NEW\" 2>/dev/null || true\n"
        "    echo \"[WhitePin Update] backup mv failed\"\n"
        "    exit 1\n"
        "  fi\n"
        "fi\n"
        "if ! mv \"$STAGED_NEW\" \"$TARGET\"; then\n"
        "  if [ -d \"$BACKUP\" ]; then mv \"$BACKUP\" \"$TARGET\" 2>/dev/null || true; fi\n"
        "  rm -rf \"$STAGED_NEW\" 2>/dev/null || true\n"
        "  echo \"[WhitePin Update] swap mv failed\"\n"
        "  exit 1\n"
        "fi\n"
        "rm -rf \"$BACKUP\" 2>/dev/null || true\n"
        "if [ \"$RUN_CHOWN\" = \"1\" ]; then\n"
        "  chown -R \"$USER_ID\" \"$TARGET\" 2>/dev/null || true\n"
        "fi\n"
        "/usr/bin/xattr -dr com.apple.quarantine \"$TARGET\" 2>/dev/null || true\n"
        "/usr/bin/touch \"$TARGET\" \"$TARGET/Contents/Info.plist\" \"$TARGET/Contents/Resources/AppIcon.icns\" 2>/dev/null || true\n"
        "/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f -R -trusted \"$TARGET\" 2>/dev/null || true\n"
        "echo \"[WhitePin Update] replaced OK\"\n"
        "exit 0\n")
        .arg(shellSingleQuote(newApp),
             shellSingleQuote(targetApp),
             shellSingleQuote(stagedNew),
             shellSingleQuote(backupApp),
             shellSingleQuote(appDataDir),
             QString::number(uid),
             runChown ? QStringLiteral("1") : QStringLiteral("0"));
}

bool verifyBundleReplaced(const QString& targetApp, const QString& expectedVersion, QString* actualVersionOut) {
    const QString binPath = QDir(targetApp).filePath(QStringLiteral("Contents/MacOS/WhitePin"));
    const QString diskVer = readBundleShortVersionFromDisk(targetApp);
    if (actualVersionOut) *actualVersionOut = diskVer;
    if (!QFileInfo::exists(binPath)) {
        return false;
    }
    if (!expectedVersion.isEmpty() && diskVer != expectedVersion) {
        return false;
    }
    return true;
}

}  // namespace

InstallResult prepareAndApplyUpdate(
    const QString& downloadedFilePath,
    const QString& assetName,
    const std::function<void(const QString&)>& onStatus) {
    InstallResult result;
    const QString stage = stagingDir();
    const QString fallbackName = assetName.isEmpty() ? QFileInfo(downloadedFilePath).fileName() : assetName;

    if (!downloadedFilePath.endsWith(QLatin1String(".pkg"), Qt::CaseInsensitive)) {
        const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
        result.outcome = InstallOutcome::ManualFallback;
        result.manualFilePath = dlPath;
        result.message = QStringLiteral("已下载磁盘映像安装包，请打开后将 WhitePin 拖入“应用程序”文件夹完成更新。");
        return result;
    }

    const QString currentApp = currentAppBundlePath();
    if (!currentApp.endsWith(QLatin1String(".app"), Qt::CaseInsensitive)) {
        const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
        result.outcome = InstallOutcome::ManualFallback;
        result.manualFilePath = dlPath;
        result.message = QStringLiteral("当前以开发或命令行模式运行，已将安装包保存至下载目录并为您打开安装向导。");
        return result;
    }
    if (currentApp.startsWith(QLatin1String("/Volumes/")) ||
        currentApp.contains(QLatin1String("/AppTranslocation/"))) {
        const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
        result.outcome = InstallOutcome::ManualFallback;
        result.manualFilePath = dlPath;
        result.message = QStringLiteral("当前从只读磁盘映像或系统隔离路径运行，无法直接替换，已为您打开安装向导手动更新。");
        return result;
    }

    QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (appDataDir.isEmpty()) {
        appDataDir = QDir::homePath() + QStringLiteral("/Library/Application Support/WhitePin");
    }
    QDir().mkpath(appDataDir);
    const QString logPath = QDir(appDataDir).filePath(QStringLiteral("last_update.log"));
    const qint64 pid = QCoreApplication::applicationPid();
    const qint64 uid = static_cast<qint64>(::getuid());

    if (onStatus) onStatus(QStringLiteral("正在解压并校验新版应用…"));
    QString extractedVersion;
    QString extractErr;
    const QString extractedApp =
        extractAndValidateAppFromPkg(downloadedFilePath, stage, &extractedVersion, &extractErr);
    if (extractedApp.isEmpty()) {
        appendUpdateLog(logPath, QStringLiteral("extract failed: %1").arg(extractErr));
        result.outcome = InstallOutcome::Failed;
        result.message = extractErr;
        return result;
    }
    appendUpdateLog(
        logPath,
        QStringLiteral("extracted target=%1 expectedVer=%2 currDiskVer=%3")
            .arg(currentApp, extractedVersion, readBundleShortVersionFromDisk(currentApp)));

    const QString parentDir = QFileInfo(currentApp).absolutePath();
    const QString stagedNew = QDir(parentDir).filePath(QStringLiteral(".WhitePin-new-%1.app").arg(pid));
    const QString backupApp = QDir(parentDir).filePath(QStringLiteral(".WhitePin-old-%1.app").arg(pid));

    // Phase 1: Synchronous direct replacement (only when real file write probe succeeds).
    bool replacedOk = false;
    QString actualDiskVer;
    const bool probeOk = canProbeWriteDirectory(parentDir) &&
                         canProbeWriteDirectory(QDir(currentApp).filePath(QStringLiteral("Contents")));
    if (probeOk) {
        if (onStatus) onStatus(QStringLiteral("正在同步替换新版应用…"));
        const QString directScriptPath = QDir(stage).filePath(QStringLiteral("replace_direct.sh"));
        const QString directScript = buildSynchronousReplaceScript(
            extractedApp, currentApp, stagedNew, backupApp, appDataDir, uid, false);
        if (writeExecutableScript(directScriptPath, directScript)) {
            QProcess proc;
            proc.start(QStringLiteral("/bin/sh"), {directScriptPath});
            const bool finished = proc.waitForFinished(60000);
            const QString out = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
            const QString err = QString::fromUtf8(proc.readAllStandardError()).trimmed();
            appendUpdateLog(
                logPath,
                QStringLiteral("direct finished=%1 exit=%2 out=[%3] err=[%4]")
                    .arg(finished ? 1 : 0)
                    .arg(proc.exitCode())
                    .arg(out, err));
            if (finished && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0) {
                replacedOk = verifyBundleReplaced(currentApp, extractedVersion, &actualDiskVer);
            }
        }
    } else {
        appendUpdateLog(logPath, QStringLiteral("direct write probe failed (likely App Management TCC); escalating"));
    }

    // Phase 2: Automatic synchronous admin escalation whenever direct replace did not verify.
    if (!replacedOk) {
        if (onStatus) onStatus(QStringLiteral("正在请求系统管理员授权以替换安装新版…"));
        const QString adminScriptPath = QDir(stage).filePath(QStringLiteral("replace_admin.sh"));
        const QString adminScript = buildSynchronousReplaceScript(
            extractedApp, currentApp, stagedNew, backupApp, appDataDir, uid, true);
        if (writeExecutableScript(adminScriptPath, adminScript)) {
            const QString shellCmd = QStringLiteral("/bin/sh %1").arg(shellSingleQuote(adminScriptPath));
            const QString appleScript =
                QStringLiteral("do shell script \"%1\" with administrator privileges").arg(appleScriptEscape(shellCmd));
            QProcess osaProc;
            osaProc.start(QStringLiteral("/usr/bin/osascript"), {QStringLiteral("-e"), appleScript});
            const bool finished = osaProc.waitForFinished(120000);
            const QString out = QString::fromUtf8(osaProc.readAllStandardOutput()).trimmed();
            const QString err = QString::fromUtf8(osaProc.readAllStandardError()).trimmed();
            appendUpdateLog(
                logPath,
                QStringLiteral("admin finished=%1 exit=%2 out=[%3] err=[%4]")
                    .arg(finished ? 1 : 0)
                    .arg(osaProc.exitCode())
                    .arg(out, err));
            if (finished && osaProc.exitStatus() == QProcess::NormalExit && osaProc.exitCode() == 0) {
                replacedOk = verifyBundleReplaced(currentApp, extractedVersion, &actualDiskVer);
            }
        }
    }

    // Phase 3: Strict disk verification gate — NEVER close old app if version on disk did not advance.
    if (!replacedOk) {
        appendUpdateLog(
            logPath,
            QStringLiteral("verify FAILED expected=%1 actual=%2; falling back to manual install")
                .arg(extractedVersion, actualDiskVer));
        const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
        result.outcome = InstallOutcome::ManualFallback;
        result.manualFilePath = dlPath;
        result.message = QStringLiteral(
            "未能完成应用内自动替换（未授予管理员权限或受系统应用管理限制），已将安装包保存至下载目录并为您打开安装向导。");
        return result;
    }

    appendUpdateLog(
        logPath,
        QStringLiteral("verify OK diskVer=%1; scheduling user relauncher").arg(actualDiskVer));
    QDir(stage).removeRecursively();

    const QString relaunchScript = QStringLiteral(
        "PID=\"$1\"\n"
        "TARGET=\"$2\"\n"
        "i=0\n"
        "while kill -0 \"$PID\" 2>/dev/null; do\n"
        "  i=$((i + 1))\n"
        "  [ \"$i\" -ge 50 ] && break\n"
        "  sleep 0.15\n"
        "done\n"
        "sleep 0.25\n"
        "/usr/bin/open \"$TARGET\" --args --post-update\n");
    QProcess::startDetached(
        QStringLiteral("/bin/sh"),
        {QStringLiteral("-c"), relaunchScript, QStringLiteral("_"), QString::number(pid), currentApp});

    result.outcome = InstallOutcome::ScheduledRelaunch;
    result.message = extractedVersion.isEmpty()
        ? QStringLiteral("新版已替换完成，正在自动重启 WhitePin…")
        : QStringLiteral("新版 v%1 已替换完成，正在自动重启 WhitePin…").arg(extractedVersion);
    return result;
}

}  // namespace update_installer
