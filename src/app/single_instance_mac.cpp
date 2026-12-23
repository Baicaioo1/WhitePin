#include "app/single_instance.h"

#include <QDir>
#include <QString>

#include <cstdint>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>

SingleInstanceGuard::SingleInstanceGuard(const QString& mutexName, int retryWaitMs) {
    QString cleanName = mutexName;
    for (QChar& ch : cleanName) {
        if (!ch.isLetterOrNumber() && ch != QLatin1Char('_')) {
            ch = QLatin1Char('_');
        }
    }
    if (cleanName.isEmpty()) cleanName = QStringLiteral("WhitePin_Lock");

    // Use a fixed /tmp path keyed by UID so Aqua, root/osascript, and launchctl asuser
    // always share the exact same single-instance lock regardless of $TMPDIR differences.
    const QString lockPath = QStringLiteral("/tmp/WhitePin_%1_%2.lock")
                                 .arg(static_cast<qint64>(::getuid()))
                                 .arg(cleanName);
    const QByteArray utf8Path = lockPath.toUtf8();
    const int fd = ::open(utf8Path.constData(), O_CREAT | O_RDWR, 0600);
    if (fd >= 0) {
        int waitedMs = 0;
        const int maxWaitMs = std::max(0, retryWaitMs);
        while (true) {
            if (::flock(fd, LOCK_EX | LOCK_NB) == 0) {
                char pidBuf[32]{};
                const int len = std::snprintf(pidBuf, sizeof(pidBuf), "%ld\n", static_cast<long>(::getpid()));
                if (::ftruncate(fd, 0) == 0 && len > 0) {
                    (void)::lseek(fd, 0, SEEK_SET);
                    (void)::write(fd, pidBuf, static_cast<size_t>(len));
                }
                m_handle = reinterpret_cast<void*>(static_cast<intptr_t>(fd + 1));
                m_isPrimary = true;
                return;
            }
            if (waitedMs >= maxWaitMs) {
                ::close(fd);
                m_isPrimary = false;
                return;
            }
            ::usleep(100000);
            waitedMs += 100;
        }
    } else {
        m_isPrimary = true;
    }
}

SingleInstanceGuard::~SingleInstanceGuard() {
    if (m_handle != nullptr) {
        const int fd = static_cast<int>(reinterpret_cast<intptr_t>(m_handle) - 1);
        if (fd >= 0) {
            ::flock(fd, LOCK_UN);
            ::close(fd);
        }
        m_handle = nullptr;
    }
}
