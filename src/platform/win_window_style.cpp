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

#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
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
constexpr DWORD kDwmcpRound = 2;
constexpr DWORD kDwmcpRoundSmall = 3;
constexpr wchar_t kRunRegPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"WhitePin";
constexpr wchar_t kLegacyRunValueName[] = L"SnapPin";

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

bool setAutostartEnabled(bool enabled) {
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
        const std::wstring cmd = L"\"" + exePath.toStdWString() + L"\"";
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

bool isAutostartEnabled() {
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

double currentProcessWorkingSetMB() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (::GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }
    return 0.0;
}

void prepareCaptureOverlayWindow(QWidget*, const QRect&) {}

void prepareFloatingToolWindow(QWidget*) {}

void activateAppForDialog(QWidget*) {}
