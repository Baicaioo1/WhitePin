#include "app/single_instance.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

SingleInstanceGuard::SingleInstanceGuard(const QString& mutexName) {
    const std::wstring wname = mutexName.toStdWString();
    HANDLE h = ::CreateMutexW(nullptr, FALSE, wname.c_str());
    if (h != nullptr) {
        m_handle = static_cast<void*>(h);
        m_isPrimary = (::GetLastError() != ERROR_ALREADY_EXISTS);
    } else {
        m_isPrimary = true;
    }
}

SingleInstanceGuard::~SingleInstanceGuard() {
    if (m_handle != nullptr) {
        ::CloseHandle(static_cast<HANDLE>(m_handle));
        m_handle = nullptr;
    }
}
