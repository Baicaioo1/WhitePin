#include "platform/win_window_style.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QPainter>
#include <QRect>
#include <QWidget>

namespace {

bool isWindowsQpa() {
    return QGuiApplication::platformName() == QLatin1String("windows");
}

constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmCaptionColor = 35;
constexpr DWORD kDwmSystemBackdropType = 38;
constexpr DWORD kDwmSbtMainWindow = 2;
constexpr DWORD kDwmSbtTransientWindow = 3;
constexpr DWORD kDwmcpRound = 2;
constexpr DWORD kDwmcpRoundSmall = 3;
constexpr wchar_t kRunRegPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"WhitePin";
constexpr wchar_t kLegacyRunValueName[] = L"SnapPin";
constexpr wchar_t kTaskName[] = L"WhitePinAutoStart";

QString xmlEscape(const QString& s) {
    QString out = s;
    out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    out.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    return out;
}

bool setRunRegistryAutostart(bool enabled) {
    HKEY hKey = nullptr;
    const LONG openRes = ::RegCreateKeyExW(
        HKEY_CURRENT_USER,
        kRunRegPath,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE,
        nullptr,
        &hKey,
        nullptr);
    if (openRes != ERROR_SUCCESS || !hKey) {
        return false;
    }

    bool ok = false;
    ::RegDeleteValueW(hKey, kLegacyRunValueName);
    if (enabled) {
        const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        const std::wstring cmd = L"\"" + exePath.toStdWString() + L"\" --autostart";
        const DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        ok = (::RegSetValueExW(
                  hKey,
                  kRunValueName,
                  0,
                  REG_SZ,
                  reinterpret_cast<const BYTE*>(cmd.c_str()),
                  bytes) == ERROR_SUCCESS);
    } else {
        const LONG delRes = ::RegDeleteValueW(hKey, kRunValueName);
        ok = (delRes == ERROR_SUCCESS || delRes == ERROR_FILE_NOT_FOUND);
    }

    ::RegCloseKey(hKey);
    return ok;
}

bool isRunRegistryAutostartEnabled() {
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    const LONG res = ::RegQueryValueExW(hKey, kRunValueName, nullptr, &type, nullptr, &size);
    ::RegCloseKey(hKey);
    return res == ERROR_SUCCESS && type == REG_SZ && size > sizeof(wchar_t);
}

bool runSchtasksHidden(const std::wstring& args, DWORD timeoutMs, DWORD* exitCodeOut = nullptr) {
    std::wstring cmd = L"schtasks.exe " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(
            nullptr,
            cmd.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &si,
            &pi)) {
        return false;
    }
    const DWORD waitRes = ::WaitForSingleObject(pi.hProcess, timeoutMs);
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
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return true;
}

bool runSchtasksCaptureOutput(const std::wstring& args, DWORD timeoutMs, QString* outputOut) {
    if (outputOut) outputOut->clear();
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!::CreatePipe(&hRead, &hWrite, &sa, 0)) {
        return false;
    }
    ::SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmd = L"schtasks.exe " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    PROCESS_INFORMATION pi{};
    const BOOL started = ::CreateProcessW(
        nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    ::CloseHandle(hWrite);
    if (!started) {
        ::CloseHandle(hRead);
        return false;
    }

    QByteArray raw;
    char buf[2048];
    DWORD bytesRead = 0;
    const DWORD waitRes = ::WaitForSingleObject(pi.hProcess, timeoutMs);
    if (waitRes == WAIT_OBJECT_0) {
        while (::ReadFile(hRead, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
            raw.append(buf, static_cast<int>(bytesRead));
            if (raw.size() > 65536) break;
        }
    } else {
        ::TerminateProcess(pi.hProcess, 1);
    }
    DWORD exitCode = 1;
    ::GetExitCodeProcess(pi.hProcess, &exitCode);
    ::CloseHandle(hRead);
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);

    if (waitRes != WAIT_OBJECT_0 || exitCode != 0) {
        return false;
    }
    if (outputOut) {
        // schtasks /XML outputs UTF-16LE with BOM or system ANSI/UTF-8 depending on Windows locale
        if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF && static_cast<unsigned char>(raw[1]) == 0xFE) {
            *outputOut = QString::fromUtf16(
                reinterpret_cast<const char16_t*>(raw.constData() + 2),
                (raw.size() - 2) / 2);
        } else {
            *outputOut = QString::fromLocal8Bit(raw);
        }
    }
    return true;
}

bool runSchtasksElevated(const std::wstring& args, DWORD timeoutMs, DWORD* exitCodeOut = nullptr) {
    if (isProcessElevated()) {
        return runSchtasksHidden(args, timeoutMs, exitCodeOut);
    }
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = L"schtasks.exe";
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!::ShellExecuteExW(&sei) || !sei.hProcess) {
        return false;
    }
    const DWORD waitRes = ::WaitForSingleObject(sei.hProcess, timeoutMs);
    if (waitRes != WAIT_OBJECT_0) {
        ::TerminateProcess(sei.hProcess, 1);
        ::CloseHandle(sei.hProcess);
        return false;
    }
    if (exitCodeOut) {
        DWORD code = 1;
        ::GetExitCodeProcess(sei.hProcess, &code);
        *exitCodeOut = code;
    }
    ::CloseHandle(sei.hProcess);
    return true;
}

bool writeAutostartTaskXml(const QString& xmlPath, const QString& exePath) {
    const QString xml = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        "  <Triggers>\r\n"
        "    <LogonTrigger>\r\n"
        "      <Enabled>true</Enabled>\r\n"
        "    </LogonTrigger>\r\n"
        "  </Triggers>\r\n"
        "  <Principals>\r\n"
        "    <Principal id=\"Author\">\r\n"
        "      <LogonType>InteractiveToken</LogonType>\r\n"
        "      <RunLevel>HighestAvailable</RunLevel>\r\n"
        "    </Principal>\r\n"
        "  </Principals>\r\n"
        "  <Settings>\r\n"
        "    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        "    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        "    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        "    <AllowHardTerminate>false</AllowHardTerminate>\r\n"
        "    <StartWhenAvailable>true</StartWhenAvailable>\r\n"
        "    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
        "    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        "    <Enabled>true</Enabled>\r\n"
        "    <Hidden>false</Hidden>\r\n"
        "    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
        "    <Priority>5</Priority>\r\n"
        "  </Settings>\r\n"
        "  <Actions Context=\"Author\">\r\n"
        "    <Exec>\r\n"
        "      <Command>\"%1\"</Command>\r\n"
        "      <Arguments>--autostart</Arguments>\r\n"
        "    </Exec>\r\n"
        "  </Actions>\r\n"
        "</Task>\r\n").arg(xmlEscape(QDir::toNativeSeparators(exePath)));

    QFile f(xmlPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const unsigned char bom[2] = {0xFF, 0xFE};
    f.write(reinterpret_cast<const char*>(bom), 2);
    f.write(reinterpret_cast<const char*>(xml.utf16()), xml.size() * 2);
    f.flush();
    f.close();
    return true;
}

struct WinAccentPolicy {
    int accentState;
    int accentFlags;
    DWORD gradientColor;  // AABBGGRR
    int animationId;
};

struct WinWindowCompAttrData {
    int attribute;
    PVOID data;
    SIZE_T sizeOfData;
};

bool enableWin10AcrylicBlur(HWND hwnd, DWORD abgrColor) {
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (!user32) return false;
    using SetWcaFn = BOOL(WINAPI*)(HWND, WinWindowCompAttrData*);
    auto fn = reinterpret_cast<SetWcaFn>(::GetProcAddress(user32, "SetWindowCompositionAttribute"));
    if (!fn) return false;
    WinAccentPolicy policy{};
    policy.accentState = 4;  // ACCENT_ENABLE_ACRYLICBLURBEHIND
    policy.accentFlags = 2;  // ACCENT_ENABLE_GRADIENT_COLOR
    policy.gradientColor = abgrColor;
    WinWindowCompAttrData data{};
    data.attribute = 19;  // WCA_ACCENT_POLICY
    data.data = &policy;
    data.sizeOfData = sizeof(policy);
    return fn(hwnd, &data) == TRUE;
}

class WinAcrylicClearFilter final : public QObject {
public:
    explicit WinAcrylicClearFilter(QWidget* target) : QObject(target), m_target(target) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == m_target && event->type() == QEvent::Paint) {
            // Write 0x00000000 pixels and consume the top-level QDialog background fill so
            // Qt's QSS does not stamp opaque 0xFF alpha over Win10/11 DWM Acrylic blur.
            QPainter p(m_target);
            p.setCompositionMode(QPainter::CompositionMode_Clear);
            p.fillRect(m_target->rect(), Qt::transparent);
            return true;
        }
        return false;
    }

private:
    QWidget* m_target = nullptr;
};

}  // namespace

void setClickThrough(QWidget* w, bool enabled) {
    if (!w || !isWindowsQpa()) return;
    HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (!hwnd) return;

    LONG_PTR exStyle = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (enabled) {
        exStyle |= (WS_EX_TRANSPARENT | WS_EX_LAYERED);
    } else {
        exStyle &= ~WS_EX_TRANSPARENT;
        if (w->windowOpacity() >= 0.999 && !w->testAttribute(Qt::WA_TranslucentBackground)) {
            exStyle &= ~WS_EX_LAYERED;
        }
    }
    ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
    ::SetWindowPos(
        hwnd,
        nullptr,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void setExcludeFromCapture(QWidget* w, bool exclude) {
    if (!w || !isWindowsQpa()) return;
    HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (!hwnd) return;
    constexpr DWORD kWdaNone = 0x00000000u;
    constexpr DWORD kWdaExcludeFromCapture = 0x00000011u;
    ::SetWindowDisplayAffinity(hwnd, exclude ? kWdaExcludeFromCapture : kWdaNone);
}

void applyWin11RoundedCorners(QWidget* w, bool smallRadius, const QColor& borderColor) {
    if (!w || !isWindowsQpa()) return;
    HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (!hwnd) return;

    const DWORD pref = smallRadius ? kDwmcpRoundSmall : kDwmcpRound;
    ::DwmSetWindowAttribute(hwnd, kDwmWindowCornerPreference, &pref, sizeof(pref));

    if (borderColor.isValid()) {
        const COLORREF colorRef = RGB(borderColor.red(), borderColor.green(), borderColor.blue());
        ::DwmSetWindowAttribute(hwnd, kDwmBorderColor, &colorRef, sizeof(colorRef));
    }
}

void applyWin11DarkWindowChrome(QWidget* w, const QColor& captionColor, const QColor& borderColor) {
    if (!w || !isWindowsQpa()) return;
    HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (!hwnd) return;

    const BOOL dark = TRUE;
    ::DwmSetWindowAttribute(hwnd, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));

    const DWORD pref = kDwmcpRound;
    ::DwmSetWindowAttribute(hwnd, kDwmWindowCornerPreference, &pref, sizeof(pref));

    if (captionColor.isValid()) {
        const COLORREF capRef = RGB(captionColor.red(), captionColor.green(), captionColor.blue());
        ::DwmSetWindowAttribute(hwnd, kDwmCaptionColor, &capRef, sizeof(capRef));
    }
    if (borderColor.isValid()) {
        const COLORREF brdRef = RGB(borderColor.red(), borderColor.green(), borderColor.blue());
        ::DwmSetWindowAttribute(hwnd, kDwmBorderColor, &brdRef, sizeof(brdRef));
    }
}

void prepareLiquidGlassDialog(QWidget* w) {
    if (!w || !isWindowsQpa()) return;
    w->setProperty("liquidGlass", true);
}

void applyLiquidGlassBackdrop(QWidget* w, bool acrylic) {
    if (!w || !isWindowsQpa()) return;
    // Leave captionColor invalid so Win11 Acrylic extends seamlessly into the dark titlebar.
    applyWin11DarkWindowChrome(w, QColor(), QColor(48, 48, 56));
    HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (!hwnd) return;

    // Extend DWM glass frame across the entire client area for true GPU frosted glass blur
    const MARGINS margins = {-1, -1, -1, -1};
    ::DwmExtendFrameIntoClientArea(hwnd, &margins);

    const DWORD backdrop = acrylic ? kDwmSbtTransientWindow : kDwmSbtMainWindow;
    bool blurOk = SUCCEEDED(::DwmSetWindowAttribute(hwnd, kDwmSystemBackdropType, &backdrop, sizeof(backdrop)));
    if (!blurOk) {
        // Windows 10 / Win11 21H2 fallback: genuine Acrylic blur-behind (AABBGGRR: ~80% near-black obsidian)
        blurOk = enableWin10AcrylicBlur(hwnd, 0xCC090707u);
    }

    if (blurOk) {
        w->setAttribute(Qt::WA_NoSystemBackground, true);
        w->setAutoFillBackground(false);
        if (!w->property("_wpAcrylicFilter").toBool()) {
            w->setProperty("_wpAcrylicFilter", true);
            w->installEventFilter(new WinAcrylicClearFilter(w));
        }
        w->update();
    } else {
        w->setWindowOpacity(0.90);
    }
}

bool isProcessElevated() {
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elev{};
    DWORD retLen = 0;
    const BOOL ok = ::GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &retLen);
    ::CloseHandle(token);
    return ok && elev.TokenIsElevated != 0;
}

bool isAutostartElevatedEnabled() {
    DWORD exitCode = 1;
    const std::wstring args = std::wstring(L"/Query /TN \"") + kTaskName + L"\"";
    return runSchtasksHidden(args, 1500, &exitCode) && exitCode == 0;
}

bool setAutostartEnabled(bool enabled, bool elevated, QString* errorOut) {
    if (errorOut) errorOut->clear();
    if (!enabled) {
        bool ok = setRunRegistryAutostart(false);
        if (isAutostartElevatedEnabled()) {
            DWORD exitCode = 1;
            const std::wstring delArgs = std::wstring(L"/Delete /TN \"") + kTaskName + L"\" /F";
            if (!runSchtasksElevated(delArgs, 15000, &exitCode) || exitCode != 0) {
                if (errorOut) *errorOut = QStringLiteral("移除高权限自启任务未完成（可能需要管理员授权）");
                ok = false;
            }
        }
        return ok;
    }

    if (elevated) {
        const QString exePath = QCoreApplication::applicationFilePath();
        const QString xmlPath = QDir(QDir::tempPath()).filePath(QStringLiteral("whitepin_autostart_task.xml"));
        if (writeAutostartTaskXml(xmlPath, exePath)) {
            DWORD exitCode = 1;
            const std::wstring nativeXml = QDir::toNativeSeparators(xmlPath).toStdWString();
            const std::wstring createArgs =
                std::wstring(L"/Create /TN \"") + kTaskName + L"\" /XML \"" + nativeXml + L"\" /F";
            const bool created = runSchtasksElevated(createArgs, 20000, &exitCode) && exitCode == 0;
            QFile::remove(xmlPath);
            if (created) {
                setRunRegistryAutostart(false);
                return true;
            }
        }
        const bool fallbackOk = setRunRegistryAutostart(true);
        if (errorOut) {
            *errorOut = fallbackOk
                ? QStringLiteral("已回退为普通开机自启（未授予管理员权限）")
                : QStringLiteral("无法配置开机自启");
        }
        return fallbackOk;
    }

    if (isAutostartElevatedEnabled()) {
        DWORD exitCode = 1;
        const std::wstring delArgs = std::wstring(L"/Delete /TN \"") + kTaskName + L"\" /F";
        runSchtasksElevated(delArgs, 15000, &exitCode);
    }
    return setRunRegistryAutostart(true);
}

bool isAutostartEnabled() {
    return isRunRegistryAutostartEnabled() || isAutostartElevatedEnabled();
}

bool isAutostartPathCurrent() {
    const QString curExe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    if (isAutostartElevatedEnabled()) {
        QString xmlOut;
        const std::wstring args = std::wstring(L"/Query /TN \"") + kTaskName + L"\" /XML";
        if (runSchtasksCaptureOutput(args, 1500, &xmlOut)) {
            return xmlOut.contains(curExe, Qt::CaseInsensitive);
        }
        return true;
    }
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    bool matches = false;
    if (::RegQueryValueExW(hKey, kRunValueName, nullptr, &type, nullptr, &size) == ERROR_SUCCESS &&
        type == REG_SZ && size > sizeof(wchar_t) && size <= 4096) {
        std::wstring buf(size / sizeof(wchar_t), L'\0');
        if (::RegQueryValueExW(
                hKey, kRunValueName, nullptr, &type,
                reinterpret_cast<LPBYTE>(buf.data()), &size) == ERROR_SUCCESS) {
            const QString regVal = QString::fromWCharArray(buf.c_str());
            matches = regVal.contains(curExe, Qt::CaseInsensitive);
        }
    }
    ::RegCloseKey(hKey);
    return matches;
}

bool relaunchElevated() {
    const std::wstring exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exePath.c_str();
    sei.lpParameters = L"--post-update";
    sei.nShow = SW_SHOWNORMAL;
    return ::ShellExecuteExW(&sei) == TRUE;
}

double currentProcessWorkingSetMB() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (::GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }
    return 0.0;
}

void prepareCaptureOverlayWindow(QWidget*, const QRect&) {}

void revealCaptureOverlayWindow(QWidget* w, const QRect& targetLogicalRect, bool makeKey) {
    if (!w) return;
    if (!targetLogicalRect.isEmpty() && w->geometry() != targetLogicalRect) {
        w->setGeometry(targetLogicalRect);
    }
    if (makeKey) {
        w->raise();
        w->activateWindow();
        w->setFocus();
    }
}

QPoint captureOverlayOriginOffset(const QWidget* w, const QRect& targetLogicalRect) {
    return w ? (w->pos() - targetLogicalRect.topLeft()) : QPoint(0, 0);
}

void prepareFloatingToolWindow(QWidget*) {}

void activateAppForDialog(QWidget*) {}
