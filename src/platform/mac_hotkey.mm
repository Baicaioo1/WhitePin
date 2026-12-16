#include "platform/win_hotkey.h"

#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#import <Carbon/Carbon.h>
#ifdef check
#undef check
#endif

#include <QMetaObject>
#include <QPointer>
#include <QStringList>
#include <mutex>
#include <unordered_map>

namespace {

constexpr OSType kWhitePinHotkeySig = 'WPIN';

struct RegisteredCarbonKey {
    EventHotKeyRef ref = nullptr;
    WinHotkeyManager* mgr = nullptr;
    QString actionId;
};

std::mutex g_hkMutex;
std::unordered_map<UInt32, RegisteredCarbonKey> g_hkMap;
UInt32 g_globalCarbonId = 1;
EventHandlerRef g_handlerRef = nullptr;

OSStatus carbonHotkeyCallback(EventHandlerCallRef, EventRef event, void*) {
    EventHotKeyID hkId{};
    if (GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, nullptr,
                          sizeof(hkId), nullptr, &hkId) != noErr) {
        return noErr;
    }
    if (hkId.signature != kWhitePinHotkeySig) return noErr;

    QPointer<WinHotkeyManager> mgr;
    QString actionId;
    {
        std::lock_guard<std::mutex> lock(g_hkMutex);
        auto it = g_hkMap.find(hkId.id);
        if (it == g_hkMap.end() || !it->second.mgr) return noErr;
        mgr = it->second.mgr;
        actionId = it->second.actionId;
    }

    if (mgr && !actionId.isEmpty()) {
        QMetaObject::invokeMethod(
            mgr,
            [mgr, actionId]() {
                if (mgr) emit mgr->hotkeyTriggered(actionId);
            },
            Qt::QueuedConnection);
    }
    return noErr;
}

void ensureCarbonHandlerInstalledLocked() {
    if (g_handlerRef) return;
    EventTypeSpec spec{};
    spec.eventClass = kEventClassKeyboard;
    spec.eventKind = kEventHotKeyPressed;
    InstallEventHandler(GetApplicationEventTarget(), &carbonHotkeyCallback, 1, &spec, nullptr, &g_handlerRef);
}

bool keyTokenToCarbonVk(const QString& token, unsigned int* vkOut) {
    const QString k = token.trimmed().toUpper();
    if (k.size() == 1) {
        const char ch = k.at(0).toLatin1();
        switch (ch) {
            case 'A': *vkOut = kVK_ANSI_A; return true;
            case 'B': *vkOut = kVK_ANSI_B; return true;
            case 'C': *vkOut = kVK_ANSI_C; return true;
            case 'D': *vkOut = kVK_ANSI_D; return true;
            case 'E': *vkOut = kVK_ANSI_E; return true;
            case 'F': *vkOut = kVK_ANSI_F; return true;
            case 'G': *vkOut = kVK_ANSI_G; return true;
            case 'H': *vkOut = kVK_ANSI_H; return true;
            case 'I': *vkOut = kVK_ANSI_I; return true;
            case 'J': *vkOut = kVK_ANSI_J; return true;
            case 'K': *vkOut = kVK_ANSI_K; return true;
            case 'L': *vkOut = kVK_ANSI_L; return true;
            case 'M': *vkOut = kVK_ANSI_M; return true;
            case 'N': *vkOut = kVK_ANSI_N; return true;
            case 'O': *vkOut = kVK_ANSI_O; return true;
            case 'P': *vkOut = kVK_ANSI_P; return true;
            case 'Q': *vkOut = kVK_ANSI_Q; return true;
            case 'R': *vkOut = kVK_ANSI_R; return true;
            case 'S': *vkOut = kVK_ANSI_S; return true;
            case 'T': *vkOut = kVK_ANSI_T; return true;
            case 'U': *vkOut = kVK_ANSI_U; return true;
            case 'V': *vkOut = kVK_ANSI_V; return true;
            case 'W': *vkOut = kVK_ANSI_W; return true;
            case 'X': *vkOut = kVK_ANSI_X; return true;
            case 'Y': *vkOut = kVK_ANSI_Y; return true;
            case 'Z': *vkOut = kVK_ANSI_Z; return true;
            case '0': *vkOut = kVK_ANSI_0; return true;
            case '1': *vkOut = kVK_ANSI_1; return true;
            case '2': *vkOut = kVK_ANSI_2; return true;
            case '3': *vkOut = kVK_ANSI_3; return true;
            case '4': *vkOut = kVK_ANSI_4; return true;
            case '5': *vkOut = kVK_ANSI_5; return true;
            case '6': *vkOut = kVK_ANSI_6; return true;
            case '7': *vkOut = kVK_ANSI_7; return true;
            case '8': *vkOut = kVK_ANSI_8; return true;
            case '9': *vkOut = kVK_ANSI_9; return true;
            default: break;
        }
    }
    if (k == QLatin1String("F1")) { *vkOut = kVK_F1; return true; }
    if (k == QLatin1String("F2")) { *vkOut = kVK_F2; return true; }
    if (k == QLatin1String("F3")) { *vkOut = kVK_F3; return true; }
    if (k == QLatin1String("F4")) { *vkOut = kVK_F4; return true; }
    if (k == QLatin1String("F5")) { *vkOut = kVK_F5; return true; }
    if (k == QLatin1String("F6")) { *vkOut = kVK_F6; return true; }
    if (k == QLatin1String("F7")) { *vkOut = kVK_F7; return true; }
    if (k == QLatin1String("F8")) { *vkOut = kVK_F8; return true; }
    if (k == QLatin1String("F9")) { *vkOut = kVK_F9; return true; }
    if (k == QLatin1String("F10")) { *vkOut = kVK_F10; return true; }
    if (k == QLatin1String("F11")) { *vkOut = kVK_F11; return true; }
    if (k == QLatin1String("F12")) { *vkOut = kVK_F12; return true; }
    if (k == QLatin1String("PRINTSCREEN") || k == QLatin1String("PRINT") || k == QLatin1String("PRTSC")) {
        *vkOut = kVK_F13;
        return true;
    }
    if (k == QLatin1String("SPACE")) { *vkOut = kVK_Space; return true; }
    if (k == QLatin1String("TAB")) { *vkOut = kVK_Tab; return true; }
    if (k == QLatin1String("RETURN") || k == QLatin1String("ENTER")) { *vkOut = kVK_Return; return true; }
    if (k == QLatin1String("ESC") || k == QLatin1String("ESCAPE")) { *vkOut = kVK_Escape; return true; }
    if (k == QLatin1String("LEFT")) { *vkOut = kVK_LeftArrow; return true; }
    if (k == QLatin1String("RIGHT")) { *vkOut = kVK_RightArrow; return true; }
    if (k == QLatin1String("UP")) { *vkOut = kVK_UpArrow; return true; }
    if (k == QLatin1String("DOWN")) { *vkOut = kVK_DownArrow; return true; }
    return false;
}

}  // namespace

WinHotkeyManager::WinHotkeyManager(QObject* parent) : QObject(parent) {
    std::lock_guard<std::mutex> lock(g_hkMutex);
    ensureCarbonHandlerInstalledLocked();
}

WinHotkeyManager::~WinHotkeyManager() {
    unregisterAll();
}

bool WinHotkeyManager::parseKeySequence(const QString& seq, unsigned int* modsOut, unsigned int* vkOut) {
    if (!modsOut || !vkOut) return false;
    *modsOut = 0;
    *vkOut = 0;

    const QString cleaned = seq.trimmed();
    if (cleaned.isEmpty()) return false;

    const QStringList parts = cleaned.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return false;

    unsigned int mods = 0;
    QString keyPart;
    for (int i = 0; i < parts.size(); ++i) {
        const QString tok = parts[i].trimmed();
        const QString up = tok.toUpper();
        if (up == QLatin1String("CTRL") || up == QLatin1String("CONTROL")) {
            mods |= controlKey;
        } else if (up == QLatin1String("META") || up == QLatin1String("CMD") || up == QLatin1String("COMMAND")) {
            mods |= cmdKey;
        } else if (up == QLatin1String("ALT") || up == QLatin1String("OPTION") || up == QLatin1String("OPT")) {
            mods |= optionKey;
        } else if (up == QLatin1String("SHIFT")) {
            mods |= shiftKey;
        } else {
            keyPart = tok;
        }
    }
    if (keyPart.isEmpty()) return false;

    unsigned int vk = 0;
    if (!keyTokenToCarbonVk(keyPart, &vk)) return false;

    *modsOut = mods;
    *vkOut = vk;
    return true;
}

bool WinHotkeyManager::registerHotkey(const QString& actionId, const QString& keySequence, QString* errorOut) {
    if (keySequence.trimmed().isEmpty()) {
        return true;
    }

    unsigned int mods = 0;
    unsigned int vk = 0;
    if (!parseKeySequence(keySequence, &mods, &vk)) {
        if (errorOut) *errorOut = QStringLiteral("无法解析快捷键：%1").arg(keySequence);
        return false;
    }

    std::lock_guard<std::mutex> lock(g_hkMutex);
    ensureCarbonHandlerInstalledLocked();

    const UInt32 carbonId = g_globalCarbonId++;
    EventHotKeyID hkId{kWhitePinHotkeySig, carbonId};
    EventHotKeyRef ref = nullptr;
    const OSStatus st = RegisterEventHotKey(
        static_cast<UInt32>(vk),
        static_cast<UInt32>(mods),
        hkId,
        GetApplicationEventTarget(),
        0,
        &ref);
    if (st != noErr || !ref) {
        if (errorOut) {
            *errorOut = QStringLiteral("快捷键 %1 注册失败或已被系统占用 (OSStatus=%2)")
                            .arg(keySequence)
                            .arg(static_cast<int>(st));
        }
        return false;
    }

    const int localId = m_nextId++;
    m_idToAction.insert(localId, actionId);
    g_hkMap.emplace(carbonId, RegisteredCarbonKey{ref, this, actionId});
    return true;
}

void WinHotkeyManager::unregisterAll() {
    std::lock_guard<std::mutex> lock(g_hkMutex);
    for (auto it = g_hkMap.begin(); it != g_hkMap.end();) {
        if (it->second.mgr == this) {
            if (it->second.ref) {
                UnregisterEventHotKey(it->second.ref);
            }
            it = g_hkMap.erase(it);
        } else {
            ++it;
        }
    }
    m_idToAction.clear();
}

bool WinHotkeyManager::nativeEventFilter(const QByteArray&, void*, qintptr*) {
    return false;
}
