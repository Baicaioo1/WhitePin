#include "platform/win_hotkey.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QCoreApplication>
#include <QStringList>

namespace {

unsigned int tokenToVk(const QString& rawToken) {
    const QString t = rawToken.trimmed().toUpper();
    if (t.isEmpty()) return 0;

    if (t.startsWith(QLatin1Char('F')) && t.size() <= 3) {
        bool ok = false;
        const int num = t.mid(1).toInt(&ok);
        if (ok && num >= 1 && num <= 24) {
            return static_cast<unsigned int>(VK_F1 + (num - 1));
        }
    }

    if (t.size() == 1) {
        const QChar ch = t.at(0);
        if (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z')) {
            return static_cast<unsigned int>(ch.unicode());
        }
        if (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) {
            return static_cast<unsigned int>(ch.unicode());
        }
        const SHORT vkScan = ::VkKeyScanW(static_cast<wchar_t>(ch.unicode()));
        if (vkScan != -1) {
            return static_cast<unsigned int>(LOBYTE(vkScan));
        }
    }

    if (t == QLatin1String("PRINTSCREEN") || t == QLatin1String("PRTSC") || t == QLatin1String("PRINT")) {
        return VK_SNAPSHOT;
    }
    if (t == QLatin1String("SPACE")) return VK_SPACE;
    if (t == QLatin1String("RETURN") || t == QLatin1String("ENTER")) return VK_RETURN;
    if (t == QLatin1String("ESC") || t == QLatin1String("ESCAPE")) return VK_ESCAPE;
    if (t == QLatin1String("TAB")) return VK_TAB;
    if (t == QLatin1String("BACKSPACE") || t == QLatin1String("BACK")) return VK_BACK;
    if (t == QLatin1String("INSERT") || t == QLatin1String("INS")) return VK_INSERT;
    if (t == QLatin1String("DELETE") || t == QLatin1String("DEL")) return VK_DELETE;
    if (t == QLatin1String("HOME")) return VK_HOME;
    if (t == QLatin1String("END")) return VK_END;
    if (t == QLatin1String("PGUP") || t == QLatin1String("PAGEUP")) return VK_PRIOR;
    if (t == QLatin1String("PGDOWN") || t == QLatin1String("PAGEDOWN")) return VK_NEXT;
    if (t == QLatin1String("LEFT")) return VK_LEFT;
    if (t == QLatin1String("RIGHT")) return VK_RIGHT;
    if (t == QLatin1String("UP")) return VK_UP;
    if (t == QLatin1String("DOWN")) return VK_DOWN;
    if (t == QLatin1String("PAUSE")) return VK_PAUSE;

    return 0;
}

}  // namespace

WinHotkeyManager::WinHotkeyManager(QObject* parent) : QObject(parent) {
    if (auto* app = QCoreApplication::instance()) {
        app->installNativeEventFilter(this);
        m_filterInstalled = true;
    }
}

WinHotkeyManager::~WinHotkeyManager() {
    unregisterAll();
    if (m_filterInstalled) {
        if (auto* app = QCoreApplication::instance()) {
            app->removeNativeEventFilter(this);
        }
    }
}

bool WinHotkeyManager::parseKeySequence(const QString& seq, unsigned int* modsOut, unsigned int* vkOut) {
    if (!modsOut || !vkOut) return false;
    *modsOut = MOD_NOREPEAT;
    *vkOut = 0;

    const QString cleaned = seq.trimmed();
    if (cleaned.isEmpty()) return false;

    const QStringList parts = cleaned.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return false;

    unsigned int mods = MOD_NOREPEAT;
    unsigned int vk = 0;

    for (int i = 0; i < parts.size(); ++i) {
        const QString tok = parts[i].trimmed().toUpper();
        if (tok == QLatin1String("CTRL") || tok == QLatin1String("CONTROL")) {
            mods |= MOD_CONTROL;
        } else if (tok == QLatin1String("ALT")) {
            mods |= MOD_ALT;
        } else if (tok == QLatin1String("SHIFT")) {
            mods |= MOD_SHIFT;
        } else if (tok == QLatin1String("WIN") || tok == QLatin1String("META") || tok == QLatin1String("SUPER")) {
            mods |= MOD_WIN;
        } else if (i == parts.size() - 1) {
            vk = tokenToVk(parts[i]);
        } else {
            return false;
        }
    }

    if (vk == 0) return false;
    *modsOut = mods;
    *vkOut = vk;
    return true;
}

bool WinHotkeyManager::registerHotkey(const QString& actionId, const QString& keySequence, QString* errorOut) {
    if (keySequence.trimmed().isEmpty()) {
        return true;  // disabled hotkey
    }

    unsigned int mods = 0;
    unsigned int vk = 0;
    if (!parseKeySequence(keySequence, &mods, &vk)) {
        if (errorOut) {
            *errorOut = QStringLiteral("无法解析快捷键：%1").arg(keySequence);
        }
        return false;
    }

    const int id = m_nextId++;
    if (!::RegisterHotKey(nullptr, id, mods, vk)) {
        const DWORD err = ::GetLastError();
        if (errorOut) {
            *errorOut = QStringLiteral("快捷键 %1 注册失败（可能已被其他程序占用，错误码 %2）")
                            .arg(keySequence)
                            .arg(static_cast<qulonglong>(err));
        }
        return false;
    }

    m_idToAction.insert(id, actionId);
    return true;
}

void WinHotkeyManager::unregisterAll() {
    for (auto it = m_idToAction.cbegin(); it != m_idToAction.cend(); ++it) {
        ::UnregisterHotKey(nullptr, it.key());
    }
    m_idToAction.clear();
}

bool WinHotkeyManager::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) {
    Q_UNUSED(result);
    if (eventType != "windows_generic_MSG" || message == nullptr) {
        return false;
    }
    const auto* msg = static_cast<const MSG*>(message);
    if (msg->message == WM_HOTKEY) {
        const int id = static_cast<int>(msg->wParam);
        const auto it = m_idToAction.constFind(id);
        if (it != m_idToAction.constEnd()) {
            emit hotkeyTriggered(it.value());
            return true;
        }
    }
    return false;
}
