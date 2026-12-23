#include "app/single_instance.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>

SingleInstanceGuard::SingleInstanceGuard(const QString& mutexName, int retryWaitMs) {
    const std::wstring wname = mutexName.toStdWString();
    int waitedMs = 0;
    const int maxWaitMs = std::max(0, retryWaitMs);
    while (true) {
        HANDLE h = ::CreateMutexW(nullptr, FALSE, wname.c_str());
        if (h != nullptr) {
            if (::GetLastError() != ERROR_ALREADY_EXISTS) {
                m_handle = static_cast<void*>(h);
                m_isPrimary = true;
                return;
            }
            ::CloseHandle(h);
            if (waitedMs >= maxWaitMs) {
                m_isPrimary = false;
                return;
            }
            ::Sleep(100);
            waitedMs += 100;
        } else {
            m_isPrimary = true;
            return;
        }
    }
}

SingleInstanceGuard::~SingleInstanceGuard() {
    if (m_handle != nullptr) {
        ::CloseHandle(static_cast<HANDLE>(m_handle));
        m_handle = nullptr;
    }
}
