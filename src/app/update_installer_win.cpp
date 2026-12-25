#include "app/update_installer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace update_installer {
namespace {

QString stripTrailingSlashes(const QString& path) {
    QString out = QDir::toNativeSeparators(path);
    while (out.size() > 3 && (out.endsWith(QLatin1Char('\\')) || out.endsWith(QLatin1Char('/')))) {
        out.chop(1);
    }
    return out;
}

QString psSingleQuote(const QString& value) {
    QString out = value;
    out.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

bool writeUtf8BomFile(const QString& path, const QString& text) {
    const QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    static constexpr unsigned char kBom[3] = {0xEF, 0xBB, 0xBF};
    f.write(reinterpret_cast<const char*>(kBom), 3);
    const QByteArray utf8 = text.toUtf8();
    const qint64 written = f.write(utf8);
    f.flush();
    f.close();
    return written == utf8.size();
}

bool isValidPeExecutable(const QString& path) {
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile() || fi.size() < 65536) {
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    char magic[2]{};
    return f.read(magic, 2) == 2 && magic[0] == 'M' && magic[1] == 'Z';
}

bool isDirectoryWritableProbe(const QString& dirPath) {
    const QDir dir(dirPath);
    if (!dir.exists()) return false;
    const QString probePath = dir.filePath(
        QStringLiteral(".whitepin_upd_probe_%1.tmp")
            .arg(static_cast<qint64>(::GetCurrentProcessId())));
    QFile probe(probePath);
    if (!probe.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const qint64 wrote = probe.write("1", 1);
    probe.flush();
    probe.close();
    const bool removed = QFile::remove(probePath);
    return wrote == 1 && removed;
}

bool isDevBuildDirectory(const QString& appDir) {
    const QDir dir(appDir);
    if (QFileInfo::exists(dir.filePath(QStringLiteral("Qt6Core.dll")))) {
        return false;
    }
    return QFileInfo::exists(dir.filePath(QStringLiteral("CMakeCache.txt"))) ||
           QFileInfo::exists(dir.filePath(QStringLiteral("../CMakeCache.txt")));
}

QString resolveDownloadsTargetPath(const QString& filename) {
    QString dlDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dlDir.isEmpty()) {
        dlDir = QDir::tempPath();
    }
    QString name = QFileInfo(filename).fileName();
    if (name.isEmpty()) {
        name = QStringLiteral("WhitePin_update.bin");
    }
    return QDir::cleanPath(QDir(dlDir).filePath(name));
}

bool spawnHiddenPowerShell(
    const QString& scriptPath,
    const QString& workingDir,
    DWORD waitMs,
    DWORD* exitCodeOut = nullptr) {
    const std::wstring wScript = QDir::toNativeSeparators(scriptPath).toStdWString();
    const std::wstring wWork = stripTrailingSlashes(workingDir).toStdWString();
    std::wstring cmdLine =
        L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" +
        wScript + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    const BOOL ok = ::CreateProcessW(
        nullptr,
        cmdLine.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP,
        nullptr,
        wWork.empty() ? nullptr : wWork.c_str(),
        &si,
        &pi);
    if (!ok) {
        return false;
    }

    if (waitMs > 0) {
        const DWORD waitRes = ::WaitForSingleObject(pi.hProcess, waitMs);
        if (waitRes != WAIT_OBJECT_0) {
            ::TerminateProcess(pi.hProcess, 1);
            ::CloseHandle(pi.hThread);
            ::CloseHandle(pi.hProcess);
            return false;
        }
        if (exitCodeOut) {
            DWORD code = 1;
            ::GetExitCodeProcess(pi.hProcess, &code);
            *exitCodeOut = code;
        }
    }
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return true;
}

}  // namespace

bool extractPortableZip(const QString& zipPath, const QString& extractDir, QString* errorOut) {
    const QString cleanZip = stripTrailingSlashes(zipPath);
    const QString cleanDst = stripTrailingSlashes(extractDir);
    const QFileInfo dstInfo(cleanDst);
    const QString workDir = dstInfo.absolutePath().isEmpty() ? stagingDir() : dstInfo.absolutePath();
    const QString scriptPath = QDir(workDir).filePath(QStringLiteral("extract_zip.ps1"));
    const QString errPath = scriptPath + QStringLiteral(".err");
    QFile::remove(errPath);

    const QString script = QStringLiteral(
        "$ErrorActionPreference = 'Stop'\r\n"
        "try {\r\n"
        "    Add-Type -AssemblyName System.IO.Compression.FileSystem\r\n"
        "    if (Test-Path -LiteralPath %1) {\r\n"
        "        Remove-Item -LiteralPath %1 -Recurse -Force\r\n"
        "    }\r\n"
        "    [System.IO.Compression.ZipFile]::ExtractToDirectory(%2, %1)\r\n"
        "    exit 0\r\n"
        "} catch {\r\n"
        "    $_.Exception.Message | Set-Content -LiteralPath %3 -Encoding UTF8\r\n"
        "    exit 1\r\n"
        "}\r\n")
        .arg(psSingleQuote(cleanDst), psSingleQuote(cleanZip), psSingleQuote(stripTrailingSlashes(errPath)));

    if (!writeUtf8BomFile(scriptPath, script)) {
        if (errorOut) *errorOut = QStringLiteral("无法写入解压脚本");
        return false;
    }

    DWORD exitCode = 1;
    const bool launched = spawnHiddenPowerShell(scriptPath, workDir, 60000, &exitCode);
    QFile::remove(scriptPath);

    QString detail;
    if (QFileInfo::exists(errPath)) {
        QFile ef(errPath);
        if (ef.open(QIODevice::ReadOnly | QIODevice::Text)) {
            detail = QString::fromUtf8(ef.readAll()).trimmed();
        }
        QFile::remove(errPath);
    }

    if (!launched || exitCode != 0) {
        if (errorOut) {
            *errorOut = detail.isEmpty() ? QStringLiteral("解压更新包失败") : detail;
        }
        return false;
    }
    return true;
}

QString buildWindowsSetupScript(
    qint64 oldPid,
    const QString& setupPath,
    const QString& exePath,
    const QString& stageDir,
    const QString& fallbackDownloadPath) {
    const QString setupQ = psSingleQuote(stripTrailingSlashes(setupPath));
    const QString exeQ = psSingleQuote(stripTrailingSlashes(exePath));
    const QString stageQ = psSingleQuote(stripTrailingSlashes(stageDir));
    const QString fallbackQ = psSingleQuote(stripTrailingSlashes(fallbackDownloadPath));

    return QStringLiteral(
        "Wait-Process -Id %1 -Timeout 12 -ErrorAction SilentlyContinue\r\n"
        "$pOld = Get-Process -Id %1 -ErrorAction SilentlyContinue\r\n"
        "if ($pOld) {\r\n"
        "    Stop-Process -Id %1 -Force -ErrorAction SilentlyContinue\r\n"
        "    Start-Sleep -Milliseconds 300\r\n"
        "}\r\n"
        "$exePath = %3\r\n"
        "for ($w = 0; $w -lt 24; $w++) {\r\n"
        "    if (-not (Test-Path -LiteralPath $exePath)) { break }\r\n"
        "    try {\r\n"
        "        $fs = [System.IO.File]::Open($exePath, 'Open', 'ReadWrite', 'None')\r\n"
        "        $fs.Close()\r\n"
        "        break\r\n"
        "    } catch { Start-Sleep -Milliseconds 350 }\r\n"
        "}\r\n"
        "$code = -1\r\n"
        "try {\r\n"
        "    $p = Start-Process -FilePath %2 -ArgumentList '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/CLOSEAPPLICATIONS','/SP-' -Wait -PassThru\r\n"
        "    $code = $p.ExitCode\r\n"
        "} catch {\r\n"
        "    $code = -1\r\n"
        "}\r\n"
        "if ($code -eq 0 -and (Test-Path -LiteralPath $exePath)) {\r\n"
        "    Start-Sleep -Milliseconds 400\r\n"
        "    Remove-Item -LiteralPath %4 -Recurse -Force -ErrorAction SilentlyContinue\r\n"
        "    Start-Process -FilePath $exePath -ArgumentList '--post-update'\r\n"
        "} else {\r\n"
        "    $targetSetup = %2\r\n"
        "    $dlSetup = %5\r\n"
        "    if (-not [string]::IsNullOrWhiteSpace($dlSetup) -and $dlSetup -ne $targetSetup) {\r\n"
        "        try {\r\n"
        "            $dlParent = Split-Path -Path $dlSetup -Parent\r\n"
        "            if (-not (Test-Path -LiteralPath $dlParent)) { New-Item -ItemType Directory -Path $dlParent -Force | Out-Null }\r\n"
        "            Copy-Item -LiteralPath $targetSetup -Destination $dlSetup -Force\r\n"
        "            $targetSetup = $dlSetup\r\n"
        "        } catch {}\r\n"
        "    }\r\n"
        "    if (Test-Path -LiteralPath $targetSetup) { Start-Process -FilePath $targetSetup }\r\n"
        "}\r\n")
        .arg(QString::number(oldPid), setupQ, exeQ, stageQ, fallbackQ);
}

QString buildWindowsPortableScript(
    qint64 oldPid,
    const QString& srcRoot,
    const QString& appDir,
    const QString& exePath,
    const QString& stageDir,
    const QString& fallbackZipPath) {
    const QString srcQ = psSingleQuote(stripTrailingSlashes(srcRoot));
    const QString dstQ = psSingleQuote(stripTrailingSlashes(appDir));
    const QString exeQ = psSingleQuote(stripTrailingSlashes(exePath));
    const QString stageQ = psSingleQuote(stripTrailingSlashes(stageDir));
    const QString fallbackQ = psSingleQuote(stripTrailingSlashes(fallbackZipPath));

    return QStringLiteral(
        "Wait-Process -Id %1 -Timeout 12 -ErrorAction SilentlyContinue\r\n"
        "$pOld = Get-Process -Id %1 -ErrorAction SilentlyContinue\r\n"
        "if ($pOld) {\r\n"
        "    Stop-Process -Id %1 -Force -ErrorAction SilentlyContinue\r\n"
        "    Start-Sleep -Milliseconds 300\r\n"
        "}\r\n"
        "$exePath = %4\r\n"
        "for ($w = 0; $w -lt 30; $w++) {\r\n"
        "    if (-not (Test-Path -LiteralPath $exePath)) { break }\r\n"
        "    try {\r\n"
        "        $fs = [System.IO.File]::Open($exePath, 'Open', 'ReadWrite', 'None')\r\n"
        "        $fs.Close()\r\n"
        "        break\r\n"
        "    } catch { Start-Sleep -Milliseconds 350 }\r\n"
        "}\r\n"
        "$expectedSize = -1\r\n"
        "$srcExe = Join-Path %2 'WhitePin.exe'\r\n"
        "if (Test-Path -LiteralPath $srcExe) { $expectedSize = (Get-Item -LiteralPath $srcExe).Length }\r\n"
        "& robocopy %2 %3 /E /R:8 /W:1 /XF 'whitepin.ini' 'snappin.ini' /NFL /NDL /NJH /NJS /NP | Out-Null\r\n"
        "$rc = $LASTEXITCODE\r\n"
        "$sizeOk = ($expectedSize -le 0) -or ((Test-Path -LiteralPath $exePath) -and ((Get-Item -LiteralPath $exePath).Length -eq $expectedSize))\r\n"
        "if ($rc -lt 8 -and $sizeOk -and (Test-Path -LiteralPath $exePath)) {\r\n"
        "    Start-Sleep -Milliseconds 350\r\n"
        "    Remove-Item -LiteralPath %5 -Recurse -Force -ErrorAction SilentlyContinue\r\n"
        "    Start-Process -FilePath $exePath -ArgumentList '--post-update'\r\n"
        "} else {\r\n"
        "    $dlZip = %6\r\n"
        "    $stageZip = Get-ChildItem -LiteralPath %5 -Filter '*.zip' -File -ErrorAction SilentlyContinue | Select-Object -First 1\r\n"
        "    $selectPath = if ($stageZip) { $stageZip.FullName } else { '' }\r\n"
        "    if ($stageZip -and -not [string]::IsNullOrWhiteSpace($dlZip) -and $dlZip -ne $stageZip.FullName) {\r\n"
        "        try {\r\n"
        "            $dlParent = Split-Path -Path $dlZip -Parent\r\n"
        "            if (-not (Test-Path -LiteralPath $dlParent)) { New-Item -ItemType Directory -Path $dlParent -Force | Out-Null }\r\n"
        "            Copy-Item -LiteralPath $stageZip.FullName -Destination $dlZip -Force\r\n"
        "            $selectPath = $dlZip\r\n"
        "        } catch {}\r\n"
        "    }\r\n"
        "    if (-not [string]::IsNullOrWhiteSpace($selectPath)) {\r\n"
        "        Start-Process explorer.exe -ArgumentList ('/select,' + $selectPath)\r\n"
        "    }\r\n"
        "}\r\n")
        .arg(QString::number(oldPid), srcQ, dstQ, exeQ, stageQ, fallbackQ);
}

InstallResult prepareAndApplyUpdate(
    const QString& downloadedFilePath,
    const QString& assetName,
    const std::function<void(const QString&)>& onStatus,
    const QString& targetVersion) {
    Q_UNUSED(targetVersion);
    InstallResult result;
    const QString stage = stagingDir();
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString exePath = QCoreApplication::applicationFilePath();
    const qint64 pid = QCoreApplication::applicationPid();
    const QString fallbackName = assetName.isEmpty() ? QFileInfo(downloadedFilePath).fileName() : assetName;

    if (isDevBuildDirectory(appDir)) {
        const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
        result.outcome = InstallOutcome::ManualFallback;
        result.manualFilePath = dlPath;
        result.message = QStringLiteral("当前运行在开发构建目录，已将更新包保存至下载目录，请手动安装。");
        return result;
    }

    if (downloadedFilePath.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) {
        if (onStatus) onStatus(QStringLiteral("正在校验安装程序…"));
        if (!isValidPeExecutable(downloadedFilePath)) {
            result.outcome = InstallOutcome::Failed;
            result.message = QStringLiteral("下载的安装包不完整或已损坏，请重试。");
            return result;
        }

        const QString fallbackSetupPath = resolveDownloadsTargetPath(fallbackName);
        const QString ps1Path = QDir(stage).filePath(QStringLiteral("apply_setup_update.ps1"));
        const QString script = buildWindowsSetupScript(pid, downloadedFilePath, exePath, stage, fallbackSetupPath);
        if (!writeUtf8BomFile(ps1Path, script) || !spawnHiddenPowerShell(ps1Path, stage, 0)) {
            const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
            result.outcome = InstallOutcome::ManualFallback;
            result.manualFilePath = dlPath;
            result.message = QStringLiteral("无法启动后台静默安装，已将安装包保存至下载目录并为您打开安装向导。");
            return result;
        }

        result.outcome = InstallOutcome::ScheduledRelaunch;
        result.message = QStringLiteral("正在后台静默安装并自动重启 WhitePin…");
        return result;
    }

    if (downloadedFilePath.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive)) {
        if (!isDirectoryWritableProbe(appDir)) {
            const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
            result.outcome = InstallOutcome::ManualFallback;
            result.manualFilePath = dlPath;
            result.message = QStringLiteral("当前程序目录无写入权限，已将更新包保存至下载目录，请手动解压覆盖更新。");
            return result;
        }

        if (onStatus) onStatus(QStringLiteral("下载完成，正在解压并校验新版文件…"));
        const QString extractDir = QDir(stage).filePath(QStringLiteral("extracted"));
        QString extractErr;
        if (!extractPortableZip(downloadedFilePath, extractDir, &extractErr)) {
            result.outcome = InstallOutcome::Failed;
            result.message = QStringLiteral("解压更新包失败：%1").arg(extractErr);
            return result;
        }

        const QString srcRoot = findExtractedRoot(extractDir, QStringLiteral("WhitePin.exe"));
        const QString newExe = srcRoot.isEmpty() ? QString() : QDir(srcRoot).filePath(QStringLiteral("WhitePin.exe"));
        const QString newQt = srcRoot.isEmpty() ? QString() : QDir(srcRoot).filePath(QStringLiteral("Qt6Core.dll"));
        if (srcRoot.isEmpty() || !isValidPeExecutable(newExe) || !QFileInfo::exists(newQt)) {
            result.outcome = InstallOutcome::Failed;
            result.message = QStringLiteral("更新包校验失败：未找到有效的 WhitePin.exe 或运行库。");
            return result;
        }

        const QString fallbackZipPath = resolveDownloadsTargetPath(fallbackName);
        const QString ps1Path = QDir(stage).filePath(QStringLiteral("apply_portable_update.ps1"));
        const QString script = buildWindowsPortableScript(pid, srcRoot, appDir, exePath, stage, fallbackZipPath);
        if (!writeUtf8BomFile(ps1Path, script) || !spawnHiddenPowerShell(ps1Path, stage, 0)) {
            const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
            result.outcome = InstallOutcome::ManualFallback;
            result.manualFilePath = dlPath;
            result.message = QStringLiteral("无法启动自动替换脚本，已将更新包保存至下载目录，请手动解压更新。");
            return result;
        }

        result.outcome = InstallOutcome::ScheduledRelaunch;
        result.message = QStringLiteral("正在应用内替换更新文件并自动重启 WhitePin…");
        return result;
    }

    const QString dlPath = copyAssetToDownloads(downloadedFilePath, fallbackName);
    result.outcome = InstallOutcome::ManualFallback;
    result.manualFilePath = dlPath;
    result.message = QStringLiteral("该更新包格式需要手动完成安装，已保存至下载目录。");
    return result;
}

}  // namespace update_installer
