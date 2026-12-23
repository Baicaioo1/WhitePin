#include "app/update_installer.h"

#include <QCoreApplication>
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

QString currentAppBundlePath() {
    @autoreleasepool {
        NSURL* bundleUrl = [[NSBundle mainBundle] bundleURL];
        NSURL* stdUrl = bundleUrl ? [bundleUrl URLByStandardizingPath] : nil;
        NSString* path = stdUrl ? [stdUrl path] : nil;
        return path ? QString::fromNSString(path) : QString();
    }
}

QString extractAndValidateAppFromPkg(const QString& pkgPath, const QString& stageDir, QString* errorOut) {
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

    QProcess::execute(QStringLiteral("/usr/bin/xattr"), {QStringLiteral("-dr"), QStringLiteral("com.apple.quarantine"), foundApp});
    return foundApp;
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

    const QString parentDir = QFileInfo(currentApp).absolutePath();
    bool canWriteDirect = false;
    @autoreleasepool {
        NSFileManager* fm = [NSFileManager defaultManager];
        canWriteDirect =
            ([fm isWritableFileAtPath:currentApp.toNSString()] == YES) &&
            ([fm isWritableFileAtPath:parentDir.toNSString()] == YES) &&
            (::access(currentApp.toUtf8().constData(), W_OK) == 0) &&
            (::access(parentDir.toUtf8().constData(), W_OK) == 0);
    }

    QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (appDataDir.isEmpty()) {
        appDataDir = QDir::homePath() + QStringLiteral("/Library/Application Support/WhitePin");
    }
    const qint64 pid = QCoreApplication::applicationPid();

    if (onStatus) onStatus(QStringLiteral("正在解压并校验新版应用…"));
    QString extractErr;
    const QString extractedApp = extractAndValidateAppFromPkg(downloadedFilePath, stage, &extractErr);
    if (extractedApp.isEmpty()) {
        result.outcome = InstallOutcome::Failed;
        result.message = extractErr;
        return result;
    }

    const QString backupApp = QDir(parentDir).filePath(QStringLiteral(".WhitePin-old-%1.app").arg(pid));

    if (canWriteDirect) {
        if (onStatus) onStatus(QStringLiteral("正在应用内替换并自动重启 WhitePin…"));
        const QString scriptPath = QDir(stage).filePath(QStringLiteral("apply_update.sh"));
        const QString script = QStringLiteral(
            "#!/bin/sh\n"
            "PID=%1\n"
            "NEW_APP=%2\n"
            "TARGET=%3\n"
            "BACKUP=%4\n"
            "STAGE=%5\n"
            "APPDATA=%6\n"
            "i=0\n"
            "while kill -0 \"$PID\" 2>/dev/null; do\n"
            "  i=$((i + 1))\n"
            "  if [ \"$i\" -ge 40 ]; then\n"
            "    kill -TERM \"$PID\" 2>/dev/null || true\n"
            "    sleep 2\n"
            "    kill -KILL \"$PID\" 2>/dev/null || true\n"
            "    break\n"
            "  fi\n"
            "  sleep 0.2\n"
            "done\n"
            "if pgrep -x WhitePin >/dev/null 2>&1; then\n"
            "  pkill -TERM -x WhitePin 2>/dev/null || true\n"
            "  j=0\n"
            "  while pgrep -x WhitePin >/dev/null 2>&1 && [ \"$j\" -lt 10 ]; do\n"
            "    j=$((j + 1))\n"
            "    sleep 0.2\n"
            "  done\n"
            "  pkill -KILL -x WhitePin 2>/dev/null || true\n"
            "fi\n"
            "sleep 0.2\n"
            "if [ -f \"$TARGET/Contents/MacOS/whitepin.ini\" ] && [ ! -f \"$APPDATA/whitepin.ini\" ]; then\n"
            "  mkdir -p \"$APPDATA\" 2>/dev/null || true\n"
            "  cp \"$TARGET/Contents/MacOS/whitepin.ini\" \"$APPDATA/whitepin.ini\" 2>/dev/null || true\n"
            "fi\n"
            "rm -rf \"$BACKUP\" 2>/dev/null || true\n"
            "if [ -d \"$TARGET\" ]; then\n"
            "  mv \"$TARGET\" \"$BACKUP\" || exit 1\n"
            "fi\n"
            "if mv \"$NEW_APP\" \"$TARGET\"; then\n"
            "  rm -rf \"$BACKUP\" 2>/dev/null || true\n"
            "  /usr/bin/xattr -dr com.apple.quarantine \"$TARGET\" 2>/dev/null || true\n"
            "  /usr/bin/touch \"$TARGET\" \"$TARGET/Contents/Info.plist\" \"$TARGET/Contents/Resources/AppIcon.icns\" 2>/dev/null || true\n"
            "  /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f -R -trusted \"$TARGET\" 2>/dev/null || true\n"
            "  if [ -x \"$TARGET/Contents/MacOS/WhitePin\" ]; then\n"
            "    sleep 0.3\n"
            "    /usr/bin/open \"$TARGET\" --args --post-update\n"
            "  fi\n"
            "  rm -rf \"$STAGE\" 2>/dev/null || true\n"
            "else\n"
            "  [ -d \"$BACKUP\" ] && mv \"$BACKUP\" \"$TARGET\"\n"
            "  exit 1\n"
            "fi\n")
            .arg(QString::number(pid),
                 shellSingleQuote(extractedApp),
                 shellSingleQuote(currentApp),
                 shellSingleQuote(backupApp),
                 shellSingleQuote(stage),
                 shellSingleQuote(appDataDir));

        if (!writeExecutableScript(scriptPath, script) ||
            !QProcess::startDetached(QStringLiteral("/bin/sh"), {scriptPath}, stage)) {
            const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
            result.outcome = InstallOutcome::ManualFallback;
            result.manualFilePath = dlPath;
            result.message = QStringLiteral("无法启动自动替换脚本，已将安装包保存至下载目录并为您打开安装向导。");
            return result;
        }

        result.outcome = InstallOutcome::ScheduledRelaunch;
        result.message = QStringLiteral("正在应用内替换新版并自动重启 WhitePin…");
        return result;
    }

    if (onStatus) onStatus(QStringLiteral("正在请求系统管理员授权以自动替换并重启…"));
    QDir().mkpath(appDataDir);
    const uid_t uid = ::getuid();
    const QString logPath = QDir(appDataDir).filePath(QStringLiteral("last_update.log"));
    const QString scriptPath = QDir(stage).filePath(QStringLiteral("apply_admin_update.sh"));
    const QString script = QStringLiteral(
        "#!/bin/sh\n"
        "PID=%1\n"
        "USER_ID=%2\n"
        "NEW_APP=%3\n"
        "TARGET=%4\n"
        "BACKUP=%5\n"
        "STAGE=%6\n"
        "APPDATA=%7\n"
        "echo \"[WhitePin Update] start pid=$PID target=$TARGET\"\n"
        "i=0\n"
        "while kill -0 \"$PID\" 2>/dev/null; do\n"
        "  i=$((i + 1))\n"
        "  if [ \"$i\" -ge 40 ]; then\n"
        "    kill -TERM \"$PID\" 2>/dev/null || true\n"
        "    sleep 2\n"
        "    kill -KILL \"$PID\" 2>/dev/null || true\n"
        "    break\n"
        "  fi\n"
        "  sleep 0.2\n"
        "done\n"
        "if pgrep -x WhitePin >/dev/null 2>&1; then\n"
        "  pkill -TERM -x WhitePin 2>/dev/null || true\n"
        "  j=0\n"
        "  while pgrep -x WhitePin >/dev/null 2>&1 && [ \"$j\" -lt 10 ]; do\n"
        "    j=$((j + 1))\n"
        "    sleep 0.2\n"
        "  done\n"
        "  pkill -KILL -x WhitePin 2>/dev/null || true\n"
        "fi\n"
        "sleep 0.2\n"
        "if [ -f \"$TARGET/Contents/MacOS/whitepin.ini\" ] && [ ! -f \"$APPDATA/whitepin.ini\" ]; then\n"
        "  mkdir -p \"$APPDATA\" 2>/dev/null || true\n"
        "  cp \"$TARGET/Contents/MacOS/whitepin.ini\" \"$APPDATA/whitepin.ini\" 2>/dev/null || true\n"
        "  chown \"$USER_ID\" \"$APPDATA\" \"$APPDATA/whitepin.ini\" 2>/dev/null || true\n"
        "fi\n"
        "rm -rf \"$BACKUP\" 2>/dev/null || true\n"
        "if [ -d \"$TARGET\" ]; then\n"
        "  mv \"$TARGET\" \"$BACKUP\" || { echo \"[WhitePin Update] backup mv failed\"; exit 1; }\n"
        "fi\n"
        "if mv \"$NEW_APP\" \"$TARGET\"; then\n"
        "  rm -rf \"$BACKUP\" 2>/dev/null || true\n"
        "  chown -R \"$USER_ID\" \"$TARGET\" 2>/dev/null || true\n"
        "  /usr/bin/xattr -dr com.apple.quarantine \"$TARGET\" 2>/dev/null || true\n"
        "  /usr/bin/touch \"$TARGET\" \"$TARGET/Contents/Info.plist\" \"$TARGET/Contents/Resources/AppIcon.icns\" 2>/dev/null || true\n"
        "  /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f -R -trusted \"$TARGET\" 2>/dev/null || true\n"
        "  if [ -x \"$TARGET/Contents/MacOS/WhitePin\" ]; then\n"
        "    sleep 0.3\n"
        "    /bin/launchctl asuser \"$USER_ID\" /usr/bin/open \"$TARGET\" --args --post-update\n"
        "  fi\n"
        "  rm -rf \"$STAGE\" 2>/dev/null || true\n"
        "  echo \"[WhitePin Update] success\"\n"
        "else\n"
        "  echo \"[WhitePin Update] replace mv failed, rolling back\"\n"
        "  [ -d \"$BACKUP\" ] && mv \"$BACKUP\" \"$TARGET\"\n"
        "  exit 1\n"
        "fi\n")
        .arg(QString::number(pid),
             QString::number(static_cast<qint64>(uid)),
             shellSingleQuote(extractedApp),
             shellSingleQuote(currentApp),
             shellSingleQuote(backupApp),
             shellSingleQuote(stage),
             shellSingleQuote(appDataDir));

    if (writeExecutableScript(scriptPath, script)) {
        const QString shellCmd =
            QStringLiteral("/usr/bin/nohup /bin/sh %1 </dev/null >%2 2>&1 &")
                .arg(shellSingleQuote(scriptPath), shellSingleQuote(logPath));
        const QString appleScript =
            QStringLiteral("do shell script \"%1\" with administrator privileges").arg(appleScriptEscape(shellCmd));
        QProcess osaProc;
        osaProc.start(QStringLiteral("/usr/bin/osascript"), {QStringLiteral("-e"), appleScript});
        if (osaProc.waitForFinished(120000) &&
            osaProc.exitStatus() == QProcess::NormalExit &&
            osaProc.exitCode() == 0) {
            result.outcome = InstallOutcome::ScheduledRelaunch;
            result.message = QStringLiteral("已获得授权，正在自动替换安装并重启 WhitePin…");
            return result;
        }
    }

    const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
    result.outcome = InstallOutcome::ManualFallback;
    result.manualFilePath = dlPath;
    result.message = QStringLiteral("未授予管理员自动替换权限，已为您打开安装向导手动完成更新。");
    return result;
}

}  // namespace update_installer
