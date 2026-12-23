#pragma once

#include <QString>

class SingleInstanceGuard {
public:
    explicit SingleInstanceGuard(const QString& mutexName, int retryWaitMs = 0);
    ~SingleInstanceGuard();

    SingleInstanceGuard(const SingleInstanceGuard&) = delete;
    SingleInstanceGuard& operator=(const SingleInstanceGuard&) = delete;

    bool isPrimary() const { return m_isPrimary; }

private:
    void* m_handle = nullptr;
    bool m_isPrimary = false;
};
